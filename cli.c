/* cli.c - command-line front end; output matches the original Python tool.
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "srs.h"
#include "lists.h"
#include "mem_timings.h"
#ifdef SRS_HAVE_SECTIONS
#include "sec.h"
#endif
#include <strings.h>
#include "gpu_backend.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* a number option (seconds, a temperature limit, a size): the whole text one finite number, else -1, which every range
   check of the options refuses. 3.0 Codex review run 3 F12: atof() took "nan" (every comparison with NaN is false, so
   --limit nan turned the temperature stop off and --seconds nan never ended), "inf" and "10x". (The Windows build has
   none of these commands: unused there) */
#ifdef __GNUC__
__attribute__((unused))
#endif
static double opt_num(const char *v)
{
    char *e;
    double d;
    if (!v || !*v) return -1;
    d = strtod(v, &e);
    return e != v && !*e && isfinite(d) ? d : -1;
}
#ifdef _WIN32
#include <io.h>
#define ISATTY_STDOUT() _isatty(_fileno(stdout))
#else
#include <unistd.h>
#define ISATTY_STDOUT() isatty(1)
#endif

static const char *USAGE =
    "usage: sysreport-search [-h] [--version] [--report-issue] {id,find,devices,-save,--list,burn,cycle,co-search,memtest,bench,ipi,latency,pi,crypto,prime,cachemem,storage,os-latency,compute,work,net,gpu,gpu-burn,gpu-compare,gpu-tune,cpu,cpu-tune,burner,cuda-toolkit,gpu-top,big-top,ir,update-lists,explain,sensors,resets,boot-check} ...\n";

static const char *HELP =
    "SIV-style search for the native system report (srs-sysreport).\n"
    "\n"
    "  --report-issue\n"
    "        how to report a problem: the GitHub issue-form address and what the form asks for\n"
    "        (prints only; SRS opens nothing and sends nothing)\n"
    "  id VVVV[:DDDD[:SSSS:ssss]][:RR] [--bus pci|usb] [--mode tree|scan|info]\n"
    "        hierarchical device-ID lookup, most specific key first\n"
    "  find PATTERN [--report DIR] [-i] [-F] [--max N] [--color auto|always|never]\n"
    "        regex search across a report's sections with highlighted matches\n"
    "  devices [--bus pci|usb|all]\n"
    "        resolve every local PCI/USB device\n"
#ifdef SRS_HAVE_SECTIONS
    "\n"
    "System information items (SIV syntax; quote the argument in zsh/fish, [..] is a glob):\n"
    "  -save[=[item][item:arg]...][=FILE|STDOUT] [--no-redact | --redact]\n"
    "        render items as text (no items = SIV's default set, [all] = every item)\n"
    "        identifiers are masked by default (serial numbers, UUIDs, MAC addresses with the\n"
    "        vendor prefix kept, boot/machine IDs, the host name); --no-redact keeps them\n"
    "  --list\n"
    "        every item: id, category, bucket (linux/absent/windows-only), group, title\n"
    "  guide [ITEM] [--print]\n"
    "        open the user guide at ITEM's section (PDF viewer, else the HTML guide);\n"
    "        --print only shows the section and the command that would run\n"
#ifdef __linux__
    "\n"
    "Benchmarks and Stress (load the CPU, the drive, the network or the GPU; run only when you ask):\n"
    "  burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load whetstone|matmul|sha256|sqrt] [--limit C]\n"
    "       [--accept-high-limit] [--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]\n"
    "        CPU burn-in with a temperature limit (default 10 s, limit 90 C); optional memory, sync and disk-write loads\n"
    "  cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps] [--threads one|both|cycle]\n"
    "        [--cores 0,2,3] [--resume] [--skip-late-wait] [--yes]\n"
    "        Core Cycler: tests one physical core at a time under checked loads (the rest of the CPU idles) and says which\n"
    "        core is not stable at its Curve Optimizer setting; Ctrl+C stops it; --resume continues a run a crash cut short\n"
    "  co-search [--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait] [--ignore-smu-tool]\n"
    "            [--accept-current-co] [--yes]  |  co-search agree [--show | --withdraw]  |  co-search status\n"
    "            |  co-search --check-write CORE\n"
    "        CO Search: finds, core by core, how far each Curve Optimizer value can go down and still pass the checked\n"
    "        loads, through SRS's service (srs-burnerd); every value is put back when it ends. Needs the CPU agreement\n"
    "        (co-search agree). Ctrl+C stops it; --resume continues after a crash or a Stop; exit 3 = a safety stop or start values not confirmed back\n"
    "  memtest [--profile quick|light|standard|heavy|extreme|FILE] [--cycles N] [--time-pct P] [--workers N] [--memory-gb G | --per-worker-mb MB]\n"
    "          [--headroom-mb MB] [--stop-on-error] [--no-lock] [--resume] [--skip-late-wait] [--no-redact] [--yes]  |  --list-profiles\n"
    "          |  --import FILE.cfg --print  |  --discard-record [--yes]\n"
    "        Memory Test: tests the RAM with software test patterns; Ctrl+C stops it; --resume continues a run a crash cut short;\n"
    "        exit 0 green, 1 errors found, 3 less certain, 130 stopped, 2 not started\n"
    "  bench {ac,as,dd,dw,ec,ep,lc,lp,pc,pp} [--seconds S] [--run-on all|ccd0|ccd1] [--yes]\n"
    "        Dhrystone / Whetstone in a SIV benchmark mode (S = 0.1..60 s per measurement);\n"
    "        --run-on: the whole CPU (default) or one CCD of an AMD CPU with two CCDs; asks first, --yes starts at once\n"
    "  ipi [--cpus N] [--rounds R] [--yes]\n"
    "        core-to-core (cache-line ping-pong) latency matrix; asks first, --yes starts at once\n"
    "  latency [--max MB] [--yes]\n"
    "        memory latency by block size on 4 KiB and on 2 MiB pages, up to MB (1..4096, default 256);\n"
    "        asks first, --yes starts at once\n"
    "  pi [--digits 128k|1m|..|32m|16ki|..|1mi|..|32mi|N] [--threads N] [--method chudnovsky|agm] [--save-digits FILE]\n"
    "     [--yes]\n"
    "        SRS Pi: pi to N decimal places (default 1m, 1 thread), every digit checked;\n"
    "        ki / mi = SuperPi sizes (powers of two): 1mi = 1,048,576 digits, 32mi = 33,554,432;\n"
    "        asks first (with the time and the memory it needs), --yes starts at once\n"
    "  crypto [--threads N] [--seconds S] [--all-threads-only] [--yes]\n"
    "        AES-128 and SHA-256 speed, plain C and with AES-NI / SHA-NI (default all threads, 1 s);\n"
    "        --all-threads-only skips the 1-thread pass (the GUI's All Cores; about half the time);\n"
    "        asks first, --yes starts at once\n"
    "  cachemem [--threads N] [--seconds S] [--isa avx512|avx2|sse2] [--mem-mib M] [--only mem,l1,l2,l3]\n"
    "           [--tests read,write,copy,latency] [--mib] [--mem-write auto|clzero|stream] [--run-on all|ccd0|ccd1] [--yes]\n"
    "        Cache & Memory Benchmark: Read / Write / Copy and Latency of the RAM and L1-L3 (all threads,\n"
    "        ~20 s; --run-on: the whole CPU or one CCD of a two-CCD AMD CPU; asks first, --yes starts at once)\n"
    "  storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--allow-usb] [--yes]\n"
    "  storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]\n"
    "        read / write speed of the drive holding FOLDER, on a temporary test file (default 1024 MB,\n"
    "        5 s per test); never touches existing files; asks first, --yes starts at once\n"
    "        --slc: SLC cache size - one long write until the speed drops (tens of GB; keeps 5 % (20-50 GB)\n"
    "        free; at most 512 GB, or N GB with --slc-max-gb 4..512)\n"
    "  os-latency [--samples N] [--tick-seconds S] [--only syscall,switch,spawn,wake,timer,memory,files] [--yes]\n"
    "        how quickly the OS answers: system calls, context switches, thread / process start, wake-ups,\n"
    "        timer lateness (with the CPU scheduler in use), page faults, file create / stat / unlink\n"
    "        (default 20000 samples, 3 s tick test; ~6 s on one or two CPUs; asks first, --yes starts at once)\n"
    "  compute [--threads N] [--seconds S] [--tests sgemm,dgemm,fma-sp,fma-dp,fft-sp,fft-dp,nbody,mandelbrot,raytrace]\n"
    "          [--code auto|c|sse2|avx2|avx512] [--single | --all-threads-only] [--yes]\n"
    "        CPU Compute: matrix multiply, peak multiply-add, FFT, N-body, Mandelbrot, ray tracer in GFLOPS /\n"
    "        Mpixels/s, 1 thread and N threads (default all), every answer checked; ~10 s, all threads 100%\n"
    "        busy (--single: one thread; --all-threads-only: N threads only, as All Cores); asks first,\n"
    "        --yes starts at once\n"
    "  work [--threads N] [--seconds S] [--only compress,sort,hash,text,interp] [--libs zlib,zstd,lz4,xz]\n"
    "       [--single | --all-threads-only] [--part-kib K] [--yes]\n"
    "        Everyday work: compression (system zlib / zstd / lz4 / xz), sorting, checksums, text processing\n"
    "        and a bytecode interpreter, 1 thread and N threads (default all; --all-threads-only: N threads\n"
    "        only, as All Cores), every result checked;\n"
    "        generated data only; asks first, --yes starts at once\n"
    "  net [--local] [--internet] [--seconds S] [--streams N] [--samples N] [--max-mb MB] [-4|-6]\n"
    "      [--server URL] [--hosts HOST[:PORT],...] [--yes] [--yes-internet]\n"
    "        Network: loopback TCP / UDP speed and round trip (default; nothing leaves the computer);\n"
    "        --internet adds DNS, connect, HTTPS, download and upload tests against speed.cloudflare.com\n"
    "        (up to ~1000 MB of data). Asks first; --yes answers the loopback question, the internet test\n"
    "        asks separately and only --yes-internet skips that question\n"
    "  gpu [--device N] [--seconds S] [--only fp32,fp16,fp16s,fp64,int32,read,write,copy,upload,download,latency]\n"
    "      [--mem-mib M] [--list] [--yes]\n"
    "        GPU compute (Vulkan): FP32 / FP16 (packed pairs and one at a time) / FP64 / INT32 multiply-add\n"
    "        (GFLOPS / GIOPS), video memory read / write / copy and upload / download (GB/s), dispatch\n"
    "        latency (us), every result checked;\n"
    "        ~18 s at full GPU load; Vulkan is loaded at run time; asks first, --yes starts at once\n"
    "  gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR] [--fp32|--fp64]\n"
    "           [--load compute|vram] [--probe-reps N] [--limit C] [--accept-high-limit] [--pulse ON:OFF] [--list] [--yes]\n"
    "           [--json] [--json-live] [--watch-kernel] [--allow-rocm-rdna4 | --skip-rocm-rdna4]\n"
    "        GPU Burnin: repeated matrix multiplications at full GPU load, compute errors counted\n"
    "        (0 = PASS), live temperature / power / clock; stops at the temperature limit (default\n"
    "        100 C), on a driver error or a GPU that stops answering; never changes clocks, voltages\n"
    "        or fans (default 60 s); asks first, --yes starts at once. --json / --json-live: the result\n"
    "        as JSON for programs, with exit codes 0 PASS, 10 stopped, 11 FAIL, 12 could not start, 13 ended\n"
    "        early, 14 GPU reset in the kernel log, 15 temperature limit or a temperature sensor that stopped\n"
    "        answering. --watch-kernel: a GPU reset or ring timeout in the kernel log during the run fails it,\n"
    "        also when it hit another program\n"
    "        --load vram: VRAM pattern (checked) - most of the free video memory filled with changing\n"
    "        patterns and read back, every value compared (it stops at the first wrong value: FAIL), then\n"
    "        a bandwidth probe (the median of timed runs of copies); Vulkan only\n"
    "  gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes]\n"
    "              [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]\n"
    "        GPU Compute comparison: the same tests (matrix multiply with the own kernel and the vendor\n"
    "        library, and FP16 on the matrix units (vendor library; on Vulkan SRS's own kernel), multiply-add,\n"
    "        copy, upload / download, launch time) through every installed back end on the same GPU, side by\n"
    "        side: fastest marked, % of Vulkan; asks first, --yes starts at once. --matrix-large\n"
    "        4096|8192|auto adds the FP32 / FP16 matrix rows at that size after the 1024 ones (default\n"
    "        off).\n"
    "        ROCm (HIP and OpenCL) on an RDNA4 card has hung the GPU: without one of the two flags the run is\n"
    "        refused (exit 2) as soon as ROCm would run on such a card, and nothing is opened on it (the\n"
    "        earlier names --allow-rocm-opencl-rdna4 / --skip-rocm-opencl-rdna4 still work)\n"
    "  burner status [--json] [--pci ADDR | --all] [--wake]      (gpu-tune status is the same command)\n"
    "        SRS Burner (GPU Tuning), read-only: what the graphics card is set to right now (voltage offset, clock\n"
    "        offset, memory clock, power limit), the driver's ranges, the limits and state of SRS's GPU service\n"
    "        (srs-burnerd), LACT's state and saved values, and \"Modified from stock\". It only reads\n"
    "  burner agree [--show | --withdraw]\n"
    "        the one-time GPU tuning agreement (at your own risk: damage, warranty, your responsibility); type\n"
    "        I ACCEPT on a terminal. Until then SRS offers no tuning control\n"
    "  burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W]\n"
    "               [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock] [--override-lact] [--confirm WHAT=VALUE]... [--yes]\n"
    "        try a setting through SRS's GPU service (srs-burnerd): a warning for every change, the typed number\n"
    "        past a rated limit (power above factory, clock above +500 MHz), then one request to the service.\n"
    "        NVIDIA (UNTESTED on real cards): core and memory clock offsets, a power limit at or below factory, a clock lock\n"
    "  burner curve [--pci ADDR] [--json]\n"
    "        an NVIDIA card's voltage / clock curve, as SRS's GPU service reads it; read only (UNTESTED on real cards)\n"
    "  burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes]\n"
    "        go back to how it was / to factory settings / to LACT's settings (LACT's own command, as you)\n"
    "  burner plan [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--factory]\n"
    "              [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock]\n"
    "              [--override-lact] [--past-suggested-cap] [--above-factory-power] [--wake] [--json]\n"
    "        what SRS's GPU service would write for these values, in its own order and by its own checks\n"
    "        (driver range, undervolt floor, clock ceiling, factory power limit, LACT); changes nothing\n"    "  burner events [--pci ADDR] [--json]\n"
    "        the GPU resets SRS's GPU service has seen since it started (the kernel's device events), and how\n"
    "        long changes still wait after one (15 s); only reads\n"
    "  burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N] [--margin MV]\n"
    "                          [--final-check S] [--pulse ON:OFF] [--backend B] [--plan] [--yes] [--events]\n"
    "                          | search stop | forget-crash\n"
    "        Find a safe undervolt: the voltage offset step by step through SRS's GPU service, GPU Burnin at every\n"
    "        step, stop at the first failure, suggestion = deepest pass + 20 mV margin (never past -110 mV, or past a\n"
    "        floor the administrator moved deeper), final\n"
    "        check, the card ends on its start values. CAN CRASH THE PC OR THE DRIVER: save your work first\n"
    "  burner search overclock [--start MHZ] [--step MHZ] [--to MHZ] [--margin MHZ] [--drop PCT] [...]\n"
    "        Find a safe overclock: the core clock offset up in 25 MHz steps, ONLY the clock (never the power limit,\n"
    "        never the voltage); ends at the first failure or when a step is slower than the one before; PAUSES at\n"
    "        the suggested cap (+500 MHz) until its last value is typed then (search continue). CAN CRASH THE PC\n"
    "  burner search efficiency [--start W] [--step W] [--to W] [--keep PCT] [...]\n"
    "        Find best efficiency: a table of LOWER power limits (never above the limit now or the factory limit),\n"
    "        the best work per watt that keeps 90 % of the speed; SRS never suggests more power\n"
    "  burner search vram [--start MHZ] [--step MHZ] [--to MHZ] [...]\n"
    "        Find best VRAM speed: the highest memory clock up in 25 MHz steps (1 % of the start above 2500 MHz),\n"
    "        ONLY the memory clock; GPU Burnin's checked VRAM pattern load and a bandwidth probe at every step;\n"
    "        ends at the first wrong value or when the bandwidth stops rising; suggestion = one step below the\n"
    "        best bandwidth. CAN CRASH THE PC\n"
    "  burner search continue --confirm to=MHZ | --no\n"
    "        answer the pause of a running overclock search\n"
    "  burner history [--json]\n"
    "        the searches that ran, newest first; only reads\n"
    "  burner fan [status] | curve T:S,... [--confirm fan=C] | zero-rpm on|off [--stop C] | auto  [--yes]\n"
    "        the card's OverDrive fan curve and zero RPM, through SRS's GPU service: every point at least 15 %,\n"
    "        full speed at 85 C or lower; never while LACT or CoolerControl runs or is set to start; never pwm1\n"
    "  burner live [--seconds N] [--interval-ms MS] [--csv FILE|-]   /   burner csv RUN [--out FILE]\n"
    "        the live values and what limits the card (power, current, temperature); a search's steps as CSV;\n"
    "        only read\n"
    "  burner launch-options NAME\n"
    "        prints the launch line for a game (burner profile apply NAME --until-exit --yes -- %command%);\n"
    "        never edits Steam's or a launcher's files\n"
    "  burner profile list | show NAME | save NAME ... | import-result RUN | apply NAME [...] | rename | tier | delete\n"
    "                 | save-for-lact NAME | import-tux-burner        (burner profile --help names every option)\n"
    "        named sets of values for one card; only apply changes the card (the same warnings as burner apply;\n"
    "        --until-exit -- COMMAND holds it while a game runs)\n"
    "  burner startup status | on NAME [--yes] | off | run\n"
    "        the start-up profile: ONE checked profile SRS's GPU service applies again after each start of the PC\n"
    "        (after you log in); off by default. burner startup off turns it off\n"
    "  burner expert [status | on | off]   /   burner expert clock-limits [--json]\n"
    "  burner expert power-details [--json] [--pci ADDR]\n"
    "        the expert GPU pages, read only (off until \"burner expert on\": the agreement again, I ACCEPT): the\n"
    "        exact clock floor / ceiling of a patched kernel, the driver's power details\n"
    "  burner vrm [--json]\n"
    "        Power stages (VRM), detection only: prints a large warning FIRST, every time; never sends anything to\n"
    "        the regulator chips (no I2C, no SMBus, no module load)\n"
    "  cuda-toolkit [--check|--install|--ask-again|--never-ask]\n"
    "        the optional NVIDIA CUDA toolkit (its runtime compiler, NVRTC): whether it is installed, what it\n"
    "        is for, the install command for this distribution; --install runs that command after you type\n"
    "        yes (needs a terminal; warns and asks twice when ZLUDA is in use; not offered without an NVIDIA card). SRS's CUDA tests are built\n"
    "        in, so it is optional. --ask-again / --never-ask: whether the GUI may ask about it\n"
    "  gpu-top [--list|--dump|--gpu-metrics|--drm-info|--pp-table|--process|--xdna|--smi|--tui] [-J] [--device N [--wake]]\n"
    "          [--pc] [--interval MS] [-n COUNT]       (big-top is the same command)\n"
    "        The Big Top's GPU part: activity, GRBM blocks, VRAM, sensors, gpu_metrics and processes of every GPU (AMD like\n"
    "        amdgpu_top; NVIDIA through NVML); read-only, changes nothing\n"
    "  ir [--status|--list|--send REMOTE BUTTON [--repeat N]|--send-code HEX [--nec]|--learn [--save REMOTE BUTTON]|\n"
    "     --probe|--reset|--export FILE|--import FILE [--replace]] [--dry-run] [--yes]\n"
    "        IR Blaster: ELK Smart / OCRUSTAR USB infrared dongles - learn and send remote-control codes, kept in IR\n"
    "        Remote's remotes.json (shared with that app); --send and --learn ask first, --yes starts at once\n"
    "  explain [--boot|--prev-boot|--since 24h|7d] [--kernel|--services] [--all] [--json]\n"
    "  explain --line TEXT [--line TEXT ...] [--json]      (--line - reads lines from standard input)\n"
    "        Problems and errors: the PC's warnings and errors from the kernel log and the journal, repeats\n"
    "        grouped, each explained in plain words or marked unknown; --line explains one line from any PC;\n"
    "        --entries lists the explanations. Read only; identifiers removed unless --no-redact\n"
    "  resets [--boots N]\n"
    "        Reset history (why did my PC restart?): the last N start-ups (default 20, at most 100) from the systemd\n"
    "        journal - when each started and ended, how it ended (a clean restart, power off or shutdown, or a log\n"
    "        that just stops), the AMD chipset's reset reason the next start-up logged, machine checks and pstore\n"
    "        records. Read only. Exit codes: 0 shown; 1 the journal's list of start-ups could not be read; 2 usage\n"
    "  boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]\n"
    "        Boot Check: what changed since your good settings (CO, PBO, FCLK, EXPO, memory interleaving, BIOS, GPU\n"
    "        tuning) and since the previous start-up, and how the last start-up ended. --accept marks this start-up's\n"
    "        settings as good; --keep keeps just those changes; --notify is the login step (one desktop notification\n"
    "        through srs-gui). Read only on the hardware. Exit codes: 0 nothing to report; 1 changes or an ending worth\n"
    "        reporting; 2 error or usage; 3 --notify could not show its notification (the text is printed)\n"
    "  cpu status [--json]\n"
    "  cpu monitor [--once | --count N] [--interval S] [--json | --csv] [--pm-index LIST]\n"
    "  cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]\n"
    "  cpu mce [--follow]\n"
    "        CPU views. status: what can be read on this PC and why not (driver, PM table fields, the CO read, SRS's GPU\n"
    "        service and its CPU abilities, MSR CPUs, ec_sys, the machine-check log); reads no hardware. monitor: the CPU\n"
    "        Monitor's sample every second (never faster: the PM table is read at most once a second) until Ctrl+C; --pm-index\n"
    "        adds raw PM table floats, labelled raw, not interpreted. checks: CPU loads that watch what the CPU does under\n"
    "        them; asks first, --yes starts at once; another SRS load refuses it (exit 3); Ctrl+C stops it; the table is\n"
    "        saved to ~/.cache/srs/cpu-check-*.txt. mce: the kernel log's machine-check reports since boot, counted per core,\n"
    "        bank and kind in plain words (a wrapped log: its older lines from the systemd journal); a log this user cannot\n"
    "        read, lost lines or a wrapped log the journal cannot fill are said, never shown as no errors; --follow keeps\n"
    "        reading and prints each new report.\n"
    "        Exit codes: 0 done, nothing found; 1 a check found something or mce saw errors; 2 usage; 3 not possible here,\n"
    "        refused by the load gate, or not read completely; 130 a check was interrupted\n"
    "  sensors --log FILE|- [--interval S] [--duration D] [--sensors PATTERN[,PATTERN...]] [--pm-table]  |  sensors --columns\n"
    "        Sensor log: the Sensors page's readings to a CSV file every S seconds (default 1, 0.5..60) until Ctrl+C or for D\n"
    "        (10m, 2h); a \"run\" column names the SRS test running at each row; FILE.summary.txt gets min / average / max per\n"
    "        column when it ends. Each row is on the disk at once (survives a crash). Only reads; sensors --help says more\n"
    "  update-lists [--list] [--yes]\n"
    "        download fresh pci.ids, usb.ids and pnp.ids from their official sources into\n"
    "        ~/.local/share/srs/lists (no root); SRS then uses the newer of these and the system's copies.\n"
    "        Each download is checked first; a failed one leaves the copy in use. --list shows the copies in\n"
    "        use and their versions; asks first, --yes downloads at once\n"
    "  prime [--limit 1e8|1e9|1e10|1e11|N] [--threads N] [--yes]\n"
    "        count the primes up to the limit, checked against the known count (default 1e9, all threads);\n"
    "        asks first, --yes starts at once\n"
#endif
    "\n"
    "srs-gui only: --gui-open=ITEM[,ITEM|stressburn|burnin|stress|bench|ipi|latency|pi|crypto|prime|cachemem|storagebench|oslatency|compute|work|netbench|gpubench|gpuburn|gpucompare|gputune|gputune-vrm|cputune|cudatoolkit|loadterms|sensors|idlookup|find|explain]\n"
    "        open those panels / tools at start (also SRS_OPEN=...), --gui-tray start in the tray\n"
    "        --gui-classic start in the classic SIV-style main window, --gui-new in the new one\n"
    "        --gui-open=power-cost the Power & Cost page; --power-recorder record its history with no window\n"
#endif
    ;

static int usage_error(const char *msg)
{
    fputs(USAGE, stderr);
    fprintf(stderr, "sysreport-search: error: %s\n", msg);
    return 2;
}

typedef struct {
    const char *pos[4]; int npos;
    const char *bus, *mode, *report, *color;
    int icase, fixed, max;
    char err[200];
} opts;

static int parse(int argc, char **argv, int first, opts *o)
{
    int i;
    for (i = first; i < argc; i++) {
        const char *a = argv[i], *val = NULL;
        const char *eq = strchr(a, '=');
        char name[32] = "";
        if (a[0] == '-' && a[1] == '-' && a[2]) {
            size_t l = eq ? (size_t)(eq - a) : strlen(a);
            snprintf(name, sizeof name, "%.*s", (int)l, a);
            if (eq) val = eq + 1;
        }
        if (!strcmp(a, "-i") || !strcmp(a, "--ignore-case")) { o->icase = 1; continue; }
        if (!strcmp(a, "-F") || !strcmp(a, "--fixed")) { o->fixed = 1; continue; }
        if (!strcmp(name, "--bus") || !strcmp(name, "--mode") || !strcmp(name, "--report") ||
            !strcmp(name, "--max") || !strcmp(name, "--color")) {
            if (!val) {
                if (i + 1 >= argc) { snprintf(o->err, sizeof o->err, "argument %s: expected one argument", name); return -1; }
                val = argv[++i];
            }
            if (!strcmp(name, "--bus")) o->bus = val;
            else if (!strcmp(name, "--mode")) o->mode = val;
            else if (!strcmp(name, "--report")) o->report = val;
            else if (!strcmp(name, "--color")) o->color = val;
            else {
                char *end;
                o->max = (int)strtol(val, &end, 10);
                if (*end || !*val) { snprintf(o->err, sizeof o->err, "argument --max: invalid int value: '%s'", val); return -1; }
            }
            continue;
        }
        if (a[0] == '-' && a[1] && !(a[1] >= '0' && a[1] <= '9')) {
            snprintf(o->err, sizeof o->err, "unrecognized arguments: %s", a);
            return -1;
        }
        if (o->npos == 4) { snprintf(o->err, sizeof o->err, "unrecognized arguments: %s", a); return -1; }
        o->pos[o->npos++] = a;
    }
    return 0;
}

static int choice(const char *v, const char *a, const char *b, const char *c)
{
    return !strcmp(v, a) || !strcmp(v, b) || (c && !strcmp(v, c));
}

static int cmd_id(opts *o)
{
    enum srs_bus bus = !strcmp(o->bus, "usb") ? BUS_USB : BUS_PCI;
    char err[256], recs[32];
    srs_db db;
    srs_result r;
    int i;

    if (!strcmp(o->mode, "info")) {
        srs_info in;
        int rc = srs_info_lookup(bus, o->pos[0], &in);
        printf("Query      %s\n", in.query);
        if (in.err[0]) printf("Error      %s\n", in.err);
        printf("Vendor     %s\n", in.vendor[0] ? in.vendor : "-");
        printf("Resolved   %s\n", in.model[0] ? in.model : "-");
        printf("info mode (%s) in %.2f ms\n", strncmp(in.query, "SetupAPI", 8) ? "systemd-hwdb" : "SetupAPI", in.ms);
        return rc;
    }
    if (srs_db_load(&db, bus)) {
        fprintf(stderr, "cannot find %s.ids (beside the program or in the hwdata directory)\n", srs_bus_name(bus));
        return 2;
    }
    if (srs_resolve(&db, o->pos[0], !strcmp(o->mode, "scan") ? MODE_SCAN : MODE_TREE, &r, err, sizeof err)) {
        fprintf(stderr, "%s\n", err);
        srs_db_free(&db);
        return 2;
    }
    for (i = 0; i < r.nchain; i++)
        printf("  %c %-24s %s\n", i == r.matched ? '<' : ' ', r.chain[i], r.name[i][0] ? r.name[i] : "(no entry)");
    printf("Vendor     %s\n", r.vendor[0] ? r.vendor : "-");
    if (r.subvendor[0]) printf("Subsystem  %s\n", r.subvendor);
    printf("Stock      %s\n", r.stock[0] ? r.stock : "-");
    if (r.resolved[0]) printf("Resolved   %s\n", r.resolved);
    else printf("Resolved   No Matches for %s\n", o->pos[0]);
    srs_thousands(db.n, recs, sizeof recs);
    printf("%s mode: %s records loaded in %.1f ms, lookup %.3f ms\n", o->mode, recs, db.load_ms, r.lookup_ms);
    srs_db_free(&db);
    return r.resolved[0] ? 0 : 1;
}

static void print_highlighted(const srs_hit *h, int color)
{
    int k, at = 0;
    if (!color) { fputs(h->text, stdout); return; }
    for (k = 0; k < h->nspan; k++) {
        fwrite(h->text + at, 1, (size_t)(h->spans[k].so - at), stdout);
        fputs("\033[1;30;43m", stdout);
        fwrite(h->text + h->spans[k].so, 1, (size_t)(h->spans[k].eo - h->spans[k].so), stdout);
        fputs("\033[0m", stdout);
        at = h->spans[k].eo;
    }
    fputs(h->text + at, stdout);
}

static int cmd_find(opts *o)
{
    srs_findres fr;
    char err[1400];
    int i, j, color;
    int rc = srs_find(o->report, o->pos[0], o->icase, o->fixed, o->max, &fr, err, sizeof err);
    if (rc) { fprintf(stderr, "%s\n", err); return rc; }
    color = !strcmp(o->color, "always") || (!strcmp(o->color, "auto") && ISATTY_STDOUT());
    printf("Searching %s for \"%s\"\n", fr.report, o->pos[0]);
    for (i = 0; i < fr.nsec; i++) {
        const srs_section *s = &fr.secs[i];
        printf("\n== %s - %d Match%s\n", s->file, s->count, s->count != 1 ? "es" : "");
        for (j = 0; j < s->nshown; j++) {
            printf("%7d: ", s->hits[j].lineno);
            print_highlighted(&s->hits[j], color);
            putchar('\n');
        }
        if (s->count > o->max) printf("         ... %d more (raise --max)\n", s->count - o->max);
    }
    if (!fr.total) {
        printf("No Matches for %s\n", o->pos[0]);
        srs_find_free(&fr);
        return 1;
    }
    printf("\n%d Matches in %d of %d sections\n", fr.total, fr.nsec, fr.nfiles);
    srs_find_free(&fr);
    return 0;
}

static int cmd_devices(opts *o)
{
    enum srs_bus buses[2];
    int nb = 0, b, unresolved = 0;
    if (strcmp(o->bus, "usb")) buses[nb++] = BUS_PCI;
    if (strcmp(o->bus, "pci")) buses[nb++] = BUS_USB;
    for (b = 0; b < nb; b++) {
        srs_db db;
        srs_dev *devs;
        char recs[32], bus[4];
        int n, i;
        if (srs_db_load(&db, buses[b])) {
            fprintf(stderr, "cannot find %s.ids\n", srs_bus_name(buses[b]));
            return 2;
        }
        n = srs_devices(buses[b], &devs);
        if (n < 0) n = 0;
        snprintf(bus, sizeof bus, "%s", buses[b] == BUS_USB ? "USB" : "PCI");
        srs_thousands(db.n, recs, sizeof recs);
        printf("[%s] %d devices, %s records (%s)\n", bus, n, recs, db.path);
        printf("%-14s %-26s %-20s %-28s Resolved\n", "Slot", "ID", "Matched", "Vendor");
        for (i = 0; i < n; i++) {
            srs_result r;
            char err[128], vend[160], name[600];
            int vendor_only;
            if (srs_resolve(&db, devs[i].key, MODE_TREE, &r, err, sizeof err)) { memset(&r, 0, sizeof r); r.matched = -1; }
            vendor_only = r.matched < 0 || !strchr(r.chain[r.matched], ':');
            snprintf(name, sizeof name, "%s", vendor_only ? "Unknown Device" : r.resolved);
            if (r.matched >= 0 && r.subvendor[0]) {
                const char *m = r.chain[r.matched];
                int colons = 0;
                for (; *m; m++) colons += *m == ':';
                if (colons < 3) {
                    size_t l = strlen(name);
                    snprintf(name + l, sizeof name - l, "  [subsystem: %s]", r.subvendor);
                }
            }
            unresolved += vendor_only;
            srs_utf8_pad(vend, sizeof vend, r.vendor[0] ? r.vendor : "Unknown Vendor", 28);
            printf("%-14s %-26s %-20s %s %s\n", devs[i].slot, devs[i].key,
                   r.matched >= 0 ? r.chain[r.matched] : "-", vend, name);
        }
        putchar('\n');
        free(devs);
        srs_db_free(&db);
    }
    printf("%d device(s) resolved only to vendor or not at all\n", unresolved);
    return 0;
}

#if defined(__linux__) && defined(SRS_HAVE_SECTIONS)
#include "burner.h"
#include "burner_pulse.h"
static void cuda_toolkit_hint(void);   /* the NVIDIA CUDA toolkit note after a CUDA run (cuda-toolkit command, below) */
#include <signal.h>
#include <unistd.h>

static volatile sig_atomic_t g_int;
static void on_int(int s) { (void)s; g_int = 1; }

/* burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--limit C] [--cool S] [--cycles N] */
/* 2.3.1: the short "use at your own risk" notice of every load test (the GUI asks once, with I Agree / I Disagree) */
static const char g_risk[] = "Use at your own risk: SRS comes without any warranty, and its authors are not responsible for any damage "
                             "(see the licence, GNU GPL v3).";
static const char g_risk_yes[] = "--yes starts without asking; using it counts as agreeing to that.";
static void help_risk(void) { puts(g_risk); puts(g_risk_yes); }
/* 2.4: stop limits 50..100 C as before; 101..110 only with --accept-high-limit (the GUI asks once, Yes / No) */
static const char g_hot_help[] = "--accept-high-limit  allow a --limit of 101..110 C: above 100 C many CPUs and GPUs are already at or near\n"
                                 "                     their own maximum; you accept the risk of running there";
static int limit_ok(const char *cmd, double lim, int accept)
{
    if (!(lim >= 50 && lim <= 110)) { fprintf(stderr, "%s: --limit must be 50..110 (C)\n", cmd); return 0; }   /* (also NaN: F12) */
    if (lim > 100 && !accept) {
        fprintf(stderr, "%s: a --limit over 100 C needs --accept-high-limit (above 100 C many CPUs and GPUs are already at or near "
                        "their own maximum; using it means you accept that risk)\n", cmd);
        return 0;
    }
    return 1;
}

static int cmd_burn(int argc, char **argv)
{
    burn_cfg c;
    burn_status st;
    int i, threads = -1, rc, hot = 0;
    const char *cpus = NULL;
    burn_cfg_default(&c);
    c.burn_s = 10;
    c.cool_s = 0;
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load NAME] [--limit C]\n"
                 "                             [--accept-high-limit] [--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N]\n"
                 "                             [--disk N [--disk-mb MB]] [--disk-dir DIR]\n"
                 "  starts at once (no question): makes the chosen CPUs 100 % busy, stops at the temperature limit (default 90 C,\n"
                 "  50..100; up to 110 with --accept-high-limit) or Ctrl+C\n"
                 "  --load      what each CPU thread runs: whetstone (default), matmul (checked double-precision matrix multiply\n"
                 "              with the CPU's widest vector units - the hottest), sha256 (checked SHA-256 hashing) or sqrt (checked\n"
                 "              square roots). A wrong result from matmul, sha256 or sqrt fails the run.\n"
                 "  --memory N  N workers that each write a block of memory and read it back (--memory-mb, default 256 MB each;\n"
                 "              at most 75 % of the free memory in all). A wrong value read back fails the run.\n"
                 "              For a thorough memory check use Memory Test.\n"
                 "  --sync N    N workers that rewrite 64 KB of a file and flush it to the disk, over and over\n"
                 "  --disk N    N workers that each write a file of --disk-mb MB (default 1024) over and over, flushed every 16 MB.\n"
                 "              An SSD wears with every write: a fast NVMe drive can take 1-2 TB in 15 minutes - run it briefly.\n"
                 "  --disk-dir  folder for the sync and disk files (default ~/.cache/srs); the files have no name there and are\n"
                 "              gone when the run ends. The side loads follow the burn / cool phases; --cpus none runs them\n"
                 "              with no CPU load.");
            puts(g_hot_help);
            puts(g_risk);
            puts("Starting it counts as agreeing to that.");
            return 0;
        }
        if (!strcmp(a, "--threads") && v) { threads = atoi(v); i++; }
        else if (!strcmp(a, "--cpus") && v) { cpus = v; i++; }
        else if (!strcmp(a, "--seconds") && v) { c.burn_s = opt_num(v); i++; }
        else if (!strcmp(a, "--cool") && v) { c.cool_s = opt_num(v); i++; }
        else if (!strcmp(a, "--cycles") && v) { c.cycles = atoi(v); i++; }
        else if (!strcmp(a, "--limit") && v) { c.temp_limit_c = opt_num(v); i++; }
        else if (!strcmp(a, "--accept-high-limit")) hot = 1;
        else if (!strcmp(a, "--mode") && v) { c.mode = !strcmp(v, "swap") ? BURN_SWAP : BURN_SAME; i++; }
        else if (!strcmp(a, "--load") && v) {
            int k, found = -1;
            for (k = 0; k < BURN_NWL; k++) if (!strcmp(v, burn_wl_id[k])) found = k;
            if (found < 0) return usage_error("burn --load whetstone|matmul|sha256|sqrt");
            c.workload = found;
            i++;
        }
        else if (!strcmp(a, "--memory") && v) { c.mem_workers = atoi(v); i++; }
        else if (!strcmp(a, "--memory-mb") && v) { c.mem_mb = atoi(v); i++; }
        else if (!strcmp(a, "--sync") && v) { c.sync_workers = atoi(v); i++; }
        else if (!strcmp(a, "--disk") && v) { c.disk_workers = atoi(v); i++; }
        else if (!strcmp(a, "--disk-mb") && v) { c.disk_mb = atoi(v); i++; }
        else if (!strcmp(a, "--disk-dir") && v) { c.disk_dir = v; i++; }
        else return usage_error("burn [--threads N | --cpus 0,2,5] [--seconds S] [--mode same|swap] [--load NAME] [--limit C] [--accept-high-limit] "
                                "[--cool S] [--cycles N] [--memory N [--memory-mb MB]] [--sync N] [--disk N [--disk-mb MB]] [--disk-dir DIR]");
    }
    if (c.burn_s <= 0 || c.burn_s > 750.0 * 3600) return usage_error("--seconds must be 1..2700000");
    if (c.cool_s < 0) return usage_error("--cool must be 0 or more (seconds)");
    if (c.mem_workers < 0 || c.mem_workers > 32 || c.sync_workers < 0 || c.sync_workers > 16 || c.disk_workers < 0 || c.disk_workers > 16)
        return usage_error("--memory must be 0..32, --sync and --disk 0..16");
    if (c.mem_mb < 0 || c.disk_mb < 0) return usage_error("--memory-mb and --disk-mb must be 1 or more");
    if (c.mem_workers > 0 && c.mem_mb <= 0) c.mem_mb = 256;
    if (c.disk_workers > 0 && c.disk_mb <= 0) c.disk_mb = 1024;
    if (!limit_ok("burn", c.temp_limit_c, hot)) return 2;
    if (cpus) {
        char tmp[1024], *t;
        memset(c.enabled, 0, sizeof c.enabled);
        snprintf(tmp, sizeof tmp, "%s", cpus);
        if (strcmp(cpus, "none"))   /* "none": only the side loads (or the GPU) */
            for (t = strtok(tmp, ","); t; t = strtok(NULL, ",")) { int n = atoi(t); if (n >= 0 && n < c.ncpu) c.enabled[n] = 1; }
    } else if (threads > 0) {
        for (i = 0; i < c.ncpu; i++) c.enabled[i] = i < threads;
    }
    signal(SIGINT, on_int);
    fprintf(stderr, "%s\n", g_risk);
    burn_tick(&st);                      /* prime the CPU-usage counters */
    if (burn_start(&c)) {
        burn_tick(&st);
        if (strstr(st.status, "not started:") || !strncmp(st.status, "Not run", 7)) fprintf(stderr, "burn: %s\n", st.status);
        else fprintf(stderr, "burn: nothing to run (no CPUs selected, already running, or a GPU burn-in / benchmark is running)\n");
        return 2;
    }
    burn_tick(&st);
    printf("%s, %s mode, %.0f s burn, limit %.0f C\n", st.status, c.mode == BURN_SWAP ? "swap" : "same", c.burn_s, c.temp_limit_c);
    while (burn_active()) {
        sleep(1);
        if (g_int) burn_stop();
        burn_tick(&st);
        printf("%6.0fs  load %5.1f%%  %s %.1f C  %s %.1f C  CPU %.0f MHz  GPU %.0f%% %.1f C  %s\n", st.elapsed, st.cur.cpu_load,
               st.cur.cpu_temp_name, st.cur.cpu_temp, st.cur.sio_name, st.cur.sio_temp, st.cur.cpu_mhz, st.cur.gpu_load,
               st.cur.gpu_temp, burn_active() ? (st.state == BURN_COOLING ? "Cooling" : "Burning") : st.status);
        fflush(stdout);
    }
    if (st.nthreads) {
        int d = st.workload == BURN_WL_MATMUL || st.workload == BURN_WL_SQRT;   /* GFLOPS, M/s: one decimal */
        printf("\n%s%s%s%s\n", burn_wl_name[st.workload], st.load_note[0] ? " (" : "", st.load_note, st.load_note[0] ? ")" : "");
        printf("%-8s %-8s %-8s %10s %10s %10s %10s  %s\n", "Thread", "CPU", "Passes", burn_wl_unit[st.workload], "Average", "Min", "Max", "Check");
        for (i = 0; i < st.nthreads; i++) {
            char chk[32];
            if (st.th[i].errors) snprintf(chk, sizeof chk, "%ld wrong", st.th[i].errors);
            else snprintf(chk, sizeof chk, "%s", st.th[i].apic_errors ? "FAIL (affinity)" : "ok");
            printf("%-8d CPU-%-4d %-8ld %10.*f %10.*f %10.*f %10.*f  %s\n", i, st.th[i].cpu, st.th[i].passes, d, st.th[i].mwips_last,
                   d, st.th[i].mwips_avg, d, st.th[i].mwips_min, d, st.th[i].mwips_max, chk);
        }
    }
    if (st.mem_workers > 0)
        printf("Memory: %d x %d MB, %ld passes, %.1f GB written and read back, %ld wrong\n", st.mem_workers, st.mem_mb, st.mem_passes, st.mem_gb, st.mem_errors);
    if (st.sync_workers > 0) printf("Sync: %d worker%s, %ld flushes (in %s)\n", st.sync_workers, st.sync_workers == 1 ? "" : "s", st.sync_count, st.disk_dir);
    if (st.disk_workers > 0) printf("Disk write: %d x %d MB, %.1f GB written, %.0f MB/s (in %s)\n", st.disk_workers, st.disk_mb, st.disk_gb,
                                    st.side_s > 1 ? st.disk_gb * 1024.0 / st.side_s : 0, st.disk_dir);
    printf("Maximum: load %.1f%%  CPU %.1f C  board %.1f C  %.0f MHz\nStatus: %s\n", st.max.cpu_load, st.max.cpu_temp,
           st.max.sio_temp, st.max.cpu_mhz, st.status);
    {
        char path[1100];
        if (burn_save_summary(&st, path, sizeof path) == 0) printf("Summary saved to %s\n", path);
    }
    rc = st.state == BURN_PASS ? 0 : st.state == BURN_STOPPED ? 130 : 1;
    return rc;
}
#include "bench.h"

/* ask before a benchmark starts: 1 = yes. Without a terminal it does not start (pass --yes). */
/* 4.0 (owner): ROCm (HIP and OpenCL) on an RDNA4 card has hung the GPU. On a terminal (stdin and stderr) the command asks - the answer is typed,
   the default is the safe one, --yes does not answer it. Not on a terminal: 0 (the caller prints the refusal). 1 = answered (the choice is
   set; run again) */
static int rocm_cli_ask(const char *cmd)
{
    char ans[64];
    if (!gb_rocm_pending() || !isatty(0) || !isatty(2)) return 0;
    fprintf(stderr, "%s: %s\n  Type CARRY ON to use ROCm anyway, or SKIP (or just press Enter) to skip ROCm (HIP and OpenCL) for this run: ", cmd, gb_rocm_warning());
    fflush(stderr);
    if (!fgets(ans, sizeof ans, stdin)) return 0;
    {
        char *e = ans + strlen(ans);
        while (e > ans && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ')) *--e = 0;
    }
    gb_rocm_pending_set(0);
    gb_rocm_choice_set(!strcasecmp(ans, "carry on") || !strcasecmp(ans, "carry on anyway") ? GB_ROCM_ALLOW : GB_ROCM_AVOID);
    return 1;
}

static int ask_start(const char *cmd, const char *what)
{
    char ans[16];
    if (!isatty(0)) {
        fprintf(stderr, "%s: not started - %s\n%s\n%*s  Run it from a terminal to be asked, or pass --yes to start without asking "
                "(that counts as agreeing).\n", cmd, what, g_risk, (int)strlen(cmd), "");
        return 0;
    }
    fprintf(stderr, "%s\n%s\nStart now (and agree)? [y/N] ", what, g_risk);
    fflush(stderr);
    if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { fprintf(stderr, "%s: not started\n", cmd); return 0; }
    return 1;
}

/* ---- cycle (3.2): the Core Cycler, one physical core at a time under checked loads. Taking bench.lock here (not in the
   generic list below) so that "--resume" can say "going in another SRS window" before the lock question. ---- */
#include "cycler.h"
#include "cpu_loads.h"
#include "cpu_topo.h"
#include "cpu_smu.h"
#include "gpu_tune.h"
#include "load_gate.h"
#include "sensor_log.h"   /* 4.2.1: sensors --log (sensor_log_src.c) */

static int cycle_usage(const char *msg)
{
    char b[300];
    snprintf(b, sizeof b, "cycle: %s", msg);
    return usage_error(b);
}

static void cycle_line(const cc_status *st, const cc_cfg *c, const ct_core *k, int nk)
{
    static const char *const step[3] = { "first thread", "second thread", "both threads" };
    char cpus[64] = "";
    int i, j;
    for (i = 0; i < nk; i++)
        if (k[i].index == st->cur_core)
            for (j = 0; j < k[i].ncpu; j++) snprintf(cpus + strlen(cpus), sizeof cpus - strlen(cpus), "%s%d", j ? "," : "", k[i].cpu[j]);
    if (st->phase == 1) { printf("Waiting for late errors, %.0f s left\n", ceil(st->late_left_s)); return; }
    if (st->cur_core < 0 || st->cur_load < 0) { printf("%s\n", st->status); return; }
    printf("Core %d (CPUs %s)  %s  %s  %.0f s left\n", st->cur_core, cpus, cl_name[st->cur_load],
           c->threads == CC_T_BOTH ? "both threads" : step[st->cur_thread_step < 0 || st->cur_thread_step > 2 ? 0 : st->cur_thread_step],
           ceil(st->step_left_s));
}

/* (release check S4) a quit signal the command was started with ignored (nohup's SIGHUP, SIGINT in a background job of a
   non-interactive shell) stays ignored, as in the window (gui_gtk.c): only the others stop the run */
static void cycle_signals(void)
{
    static const int qs[3] = { SIGINT, SIGTERM, SIGHUP };
    int i;
    signal(SIGPIPE, SIG_IGN);
    for (i = 0; i < 3; i++) {
        struct sigaction old;
        if (sigaction(qs[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN) continue;
        signal(qs[i], on_int);
    }
}

static int cycle_go(int resume, const cc_status *old, const cc_cfg *want, const cc_cfg *rec, int skip, const ct_core *all, int nall)
{
    cc_status st;
    srs_out o;
    char why[300], path[1100];
    const cc_cfg *c = resume ? rec : want;
    int last_core = -2, last_load = -2, last_step = -2, last_phase = -2, by_signal = 0, running, i, said_lost = 0;
    {   /* 3.2 (design 13): each core's CO, read now (through SRS's GPU service; read only) and kept with the run */
        static cs_read co;
        char line[300];
        gtune_cpu_co(&co);
        cc_co_reading(&co);
        cs_line(&co, line, sizeof line);
        printf("%s\n", line);
        /* 3.2.1 D6: the reason once. cs_line already holds it for a failed read / nothing asked ("CO: not read - WHY"); the
           other states have a fixed sentence, so their detail (when there is one) goes under it */
        if (co.state != COS_OK && co.state != COS_NOT_YET && co.state != COS_FAILED && co.state != COS_NOT_ASKED && co.why[0])
            printf("      (%s)\n", co.why);
        if (getenv("SRS_DEBUG_CO") && !strcmp(getenv("SRS_DEBUG_CO"), "1")) {   /* each core's raw 32-bit answer word (0xFFFFFFE7 = -25) */
            static char raw[4400];
            cs_raw_text(&co, raw, sizeof raw);
            printf("CO raw answers: %s\n", raw[0] ? raw : "none (no read message was answered)");
        }
        fflush(stdout);
    }
    if (resume) {
        cycle_signals();   /* before the run exists */
        if (cc_resume(why, sizeof why)) { fprintf(stderr, "cycle: not started - %s\n", why); return 2; }
        printf("%s\nResuming.\n", old->status);
        cc_tick(&st);
        if (st.co_changed[0]) printf("%s\n", st.co_changed);
    } else {
        if (old) printf("Note: %s\n      Starting a new run replaces that record; \"sysreport-search cycle --resume\" continues it instead.\n", old->status);
        cycle_signals();
        if (cc_start(want, why, sizeof why)) { fprintf(stderr, "cycle: not started - %s\n", why); return 2; }
    }
    fprintf(stderr, "%s\n", g_risk);
    for (;;) {
        running = cc_tick(&st);
        if (g_int && running && !by_signal) { by_signal = 1; cc_stop(); running = cc_tick(&st); }   /* never from the handler */
        if (running && (st.cur_core != last_core || st.cur_load != last_load || st.cur_thread_step != last_step || st.phase != last_phase)) {
            cycle_line(&st, c, all, nall);
            last_core = st.cur_core; last_load = st.cur_load; last_step = st.cur_thread_step; last_phase = st.phase;
            fflush(stdout);
        }
        if (running && st.log_lost && st.errors_checked && !said_lost) {   /* the kernel log overran: said at once, and in the report */
            printf("Some kernel log lines were lost - machine-check errors may have been missed.\n");
            fflush(stdout);
            said_lost = 1;
        }
        if (!running) break;
        if (skip) cc_skip_late_wait();
        sleep(1);
    }
    putchar('\n');
    so_text_init(&o, stdout);
    cc_render(&o, &st, c);
    if (o.col) putchar('\n');
    if (st.end_why[0]) printf("The run ended early: %s\n", st.end_why);
    if (cc_save_summary(&st, c, path, sizeof path) == 0) printf("Summary saved to %s\n", path);
    fflush(stdout);
    for (i = 0; i < st.nrows; i++) if (st.row[i].state == CC_FAIL) return 1;   /* a failed core is never hidden by a stop */
    return by_signal || st.stopped || st.end_why[0] ? 130 : 0;
}

static int cmd_cycle(int argc, char **argv)
{
    cc_cfg c, rec;
    cc_status old;
    ct_core all[CT_MAX_CORES];
    char why[300], who[100], what[300];
    int i, j, nall, resume = 0, skip = 0, yes = 0, rc, have, crashed = 0, preset_set = 0, minutes = 0, pid = 0, threads_set = 0;
    unsigned loads = 0;
    const char *cores = NULL, *loadlist = NULL;
    cc_cfg_default(&c);
    nall = ct_cores(all, CT_MAX_CORES);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search cycle [--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps]\n"
                 "                             [--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--yes]\n"
                 "  Core Cycler: tests one physical core at a time under checked single-thread loads (the rest of the CPU idles),\n"
                 "  and says which core is not stable at its Curve Optimizer / voltage setting. A wrong result, a load that\n"
                 "  stops responding, a machine-check error the kernel logs or a crash fails that core.\n"
                 "  --preset    quick (default, 2 min per core), standard (6 min per core) or overnight (rounds until Ctrl+C)\n"
                 "  --minutes   N minutes per core, 1 to 120 (a custom run; not with --preset)\n"
                 "  --loads     which loads to run (default: every one this CPU can run)\n"
                 "  --threads   one (the first thread of each core), both (all its threads at once) or cycle (first, second, both)\n"
                 "  --cores     only these cores, in this order (\"Core N\" as the report names them; default every core)\n"
                 "  --resume    continue a run that a crash or a closed SRS cut short\n"
                 "  --skip-late-wait  do not wait at the end for late errors\n"
                 "  Starts at once when no other SRS load runs (--yes starts anyway). Ctrl+C stops it and keeps the results so far.\n"
                 "  Exit codes: 0 no core failed, 1 a core failed, 130 stopped, 2 not started / usage error.");
            puts(g_risk);
            puts("Starting it counts as agreeing to that.");
            return 0;
        }
        if (!strcmp(a, "--resume")) resume = 1;
        else if (!strcmp(a, "--skip-late-wait")) skip = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--preset") && v) {
            if (!strcmp(v, "quick")) c.preset = CC_QUICK;
            else if (!strcmp(v, "standard")) c.preset = CC_STANDARD;
            else if (!strcmp(v, "overnight")) c.preset = CC_OVERNIGHT;
            else return cycle_usage("--preset must be quick, standard or overnight");
            preset_set = 1; i++;
        }
        else if (!strcmp(a, "--minutes") && v) {
            char *e;
            long m = strtol(v, &e, 10);
            if (*e || m < 1 || m > 120) return cycle_usage("--minutes must be a whole number from 1 to 120");
            minutes = (int)m; i++;
        }
        else if (!strcmp(a, "--threads") && v) {
            if (!strcmp(v, "one")) c.threads = CC_T_ONE;
            else if (!strcmp(v, "both")) c.threads = CC_T_BOTH;
            else if (!strcmp(v, "cycle")) c.threads = CC_T_CYCLE;
            else return cycle_usage("--threads must be one, both or cycle");
            threads_set = 1; i++;
        }
        else if (!strcmp(a, "--loads") && v) { loadlist = v; i++; }
        else if (!strcmp(a, "--cores") && v) { cores = v; i++; }
        else return cycle_usage("[--preset quick|standard|overnight] [--minutes N] [--loads int,fp,avx2,avx512,sha,steps] "
                                "[--threads one|both|cycle] [--cores 0,2,3] [--resume] [--skip-late-wait] [--yes]");
    }
    if (minutes && preset_set) return cycle_usage("use either --preset or --minutes, not both");
    if (minutes) { c.preset = CC_CUSTOM; c.minutes = minutes; }
    if (resume && (minutes || preset_set || threads_set || loadlist || cores))
        return cycle_usage("--resume continues the run as it was set up; it takes no --preset, --minutes, --threads, --loads or --cores");
    if (loadlist) {
        char *tmp = strdup(loadlist), *t, *sv = NULL;   /* the whole list, however long (never cut short) */
        if (!tmp) return cycle_usage("out of memory");
        why[0] = 0;
        for (t = strtok_r(tmp, ",", &sv); t && !why[0]; t = strtok_r(NULL, ",", &sv)) {
            for (j = 0; j < CL_N && strcmp(t, cl_id[j]); j++) ;
            if (j == CL_N) snprintf(why, sizeof why, "unknown load \"%.40s\" (int, fp, avx2, avx512, sha, steps)", t);
            else if (!cl_available(j)) snprintf(why, sizeof why, "%s: this CPU does not have it", cl_name[j]);
            else loads |= 1u << j;
        }
        free(tmp);
        if (why[0]) return cycle_usage(why);
        if (!loads) return cycle_usage("--loads names no load");
        c.loads = loads;
    }
    if (cores) {
        char *tmp = strdup(cores), *t, *sv = NULL;   /* the whole list, however long (never cut short) */
        if (!tmp) return cycle_usage("out of memory");
        why[0] = 0;
        c.ncores = 0;
        for (t = strtok_r(tmp, ",", &sv); t && !why[0]; t = strtok_r(NULL, ",", &sv)) {
            char *e;
            long n = strtol(t, &e, 10);
            int found = 0, dup = 0;
            for (j = 0; j < nall; j++) if (all[j].index == n) found = 1;
            if (*e || !found) { snprintf(why, sizeof why, "core \"%.40s\" does not exist on this CPU", t); break; }
            for (j = 0; j < c.ncores; j++) if (c.cores[j] == n) dup = 1;
            if (!dup && c.ncores < CT_MAX_CORES) c.cores[c.ncores++] = (int)n;
        }
        free(tmp);
        if (why[0]) return cycle_usage(why);
        if (!c.ncores) return cycle_usage("--cores names no core");
    }

    memset(&old, 0, sizeof old);
    memset(&rec, 0, sizeof rec);
    have = cc_record_get(&old, &rec, &crashed);
    if (have && old.rec_kind == CC_REC_LIVE) {
        fprintf(stderr, "cycle: not started - A Core Cycler run is going in another SRS window. Stop it there first (one run per PC).\n");
        return 2;
    }
    if (resume && !(have && crashed)) {
        fprintf(stderr, "cycle: nothing to resume - there is no interrupted Core Cycler run (the last one finished or was stopped).\n");
        return 2;
    }
    if (bench_lock_other(who, sizeof who, &pid)) {
        snprintf(what, sizeof what, "another SRS benchmark (%s, PID %d) is running; two loads at once skew each other's results.", who, pid);
        if (yes) fprintf(stderr, "cycle: warning - %s Starting anyway (--yes).\n", what);
        else if (!ask_start("cycle", what)) return 2;
    }
    bench_lock_take("cycle");
    rc = cycle_go(resume, have && crashed ? &old : NULL, &c, &rec, skip, all, nall);
    bench_lock_release();
    return rc;
}

/* ---- co-search (4.0 chain A, Task 12): the CO search on the command line, through cor_* (co_run.h) and ctune_* (cpu_tune.h). The
   writes go through srs-burnerd only; nothing here sends an SMU command. Exit codes (first match wins): 3 a safety stop, 130 stopped
   (a signal, a Stop, a refusal that can be retried: resumable), 2 not started / usage, 1 finished but not every searched core has a found
   value with nothing making it less certain (also an orange result), 0 finished and certain. ---- */
#include "co_run.h"
#include "cpu_tune.h"
#include "cpu_agree.h"
#include "run_record.h"
static int burner_ask(const char *prompt, char *out, size_t n);

static const char co_usage_args[] = "[--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait] [--ignore-smu-tool] "
                                    "[--accept-current-co] [--yes]";

static int co_usage(const char *msg)
{
    char b[400];
    snprintf(b, sizeof b, "co-search: %s", msg);
    return usage_error(b);
}

static int co_help(void)
{
    puts("usage: sysreport-search co-search " "[--cores 0,2,3] [--floor N] [--resume | --start-over] [--skip-late-wait] [--ignore-smu-tool]\n"
         "                                 [--accept-current-co] [--yes]\n"
         "       sysreport-search co-search agree [--show | --withdraw]\n"
         "       sysreport-search co-search status\n"
         "       sysreport-search co-search --check-write CORE [--yes] [--ignore-smu-tool] [--accept-current-co]\n"
         "  CO search: finds, core by core, how far each core's Curve Optimizer (CO) can go down (undervolt) and still pass the\n"
         "  checked loads. Every value is written by SRS's service (srs-burnerd) and put back when the search ends. The loads and\n"
         "  threads are fixed: every checked load this CPU can run, one thread per core, its sibling idle.\n"
         "  The first pass goes down 2 at a time; near the first failure SRS tests 1 at a time; a value that fails is backed off 2\n"
         "  counts and tested again (never above the core's BIOS value, and never above 0).\n"
         "  agree         show the agreement and accept it: type " CPU_AGREEMENT_WORDS " (needs a terminal; once per user). --show only shows it,\n"
         "                --withdraw takes your acceptance back. Nothing runs without it, and --yes never accepts it.\n"
         "  status        the service's CPU block in plain words\n"
         "  --check-write CORE   a first, small check of the write path: begin a session, move CORE one step toward 0 (never away\n"
         "                from it), read every core and print the raw answers, wait 2 s, end the session and read every core again\n"
         "  --cores       only these cores, in this order (\"Core N\" as the report names them; default every core)\n"
         "  --floor N     a lowest CO of your own, -50 to -1, stricter (closer to 0) than the service's floor (default -30)\n"
         "  --resume      continue a search that a crash of the PC, a closed SRS or a Stop cut short (never a safety stop)\n"
         "  --start-over  clear that record (it is kept aside) and begin a new search\n"
         "  --skip-late-wait   do not wait at the end for late errors (the result is then less certain)\n"
         "  --ignore-smu-tool  carry on although another program that sends SMU commands is running (your choice, written in the\n"
         "                report), for the programs the warning named only: one that starts later is asked about again. In a terminal you are asked instead: type CARRY ON\n"
         "  --accept-current-co  answers ONLY the question \"the CPU still holds the last session's test values\" (or a damaged earlier\n"
         "                record) that this very run is asked: the present values then become the start values\n"
         "  --yes         start without the YES question. It does not accept the agreement and does not carry on past an SMU program\n"
         "  A plain co-search with a crash, stopped, safety-stop or unusable record prints its text and starts nothing (a safety stop: --start-over). Starting asks YES in a terminal;\n"
         "  without a terminal it needs --yes. Ctrl+C (or SIGTERM / SIGHUP) stops the search, waits for the service to put the\n"
         "  values back and reports.\n"
         "  Exit codes: 0 finished, every searched core found and nothing makes the result less certain; 1 finished but not every\n"
         "  core has a found value (unstable at its BIOS value, BIOS CO above 0, not confirmed after two crashes) or something makes\n"
         "  the result less certain; 3 a safety stop (never resumed), or the start values not confirmed back (also core 0 started at 0 and put back to 0; check every core's CO; restart the PC); 130 stopped (Ctrl+C, a signal), resumable; 2 not started or a\n"
         "  usage error (also a begin the service gave no readable answer to: a begin writes nothing).");
    return 0;
}

/* the words of the CO agreement and a terminal: what ask_start's y/N cannot say */
static int co_typed(const char *prompt, const char *word)
{
    char line[80];
    if (!isatty(0)) return 0;
    if (!burner_ask(prompt, line, sizeof line)) return 0;
    return !strcmp(line, word);
}

static int co_agreed(void)
{
    return ctune_agreement_get(NULL, 0) == CPU_AGREEMENT_VERSION;
}

static int co_need_agreement(void)
{
    if (co_agreed()) return 0;
    fprintf(stderr, "co-search: not started - you have not accepted the CPU agreement (once per user). Run\n"
                    "  sysreport-search co-search agree\nin a terminal, where you type " CPU_AGREEMENT_WORDS ". --yes does not accept it.\n");
    return 2;
}

static void co_print_agreement(void)
{
    const char *head, *t;
    int i;
    printf("%s\n\n", CPU_AGREEMENT_TITLE);
    for (i = 0; (t = ctune_agreement_par(i, &head)); i++) printf("%s%s%s\n\n", head && *head ? head : "", head && *head ? " " : "", t);
}

static int cmd_co_search_agree(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search co-search agree [--show | --withdraw]\n"
        "  (none)      show the CPU agreement and accept it: type " CPU_AGREEMENT_WORDS " (needs a terminal)\n"
        "  --show      only show it, and whether you have accepted it\n"
        "  --withdraw  take your acceptance back: SRS's window and command line start no CO search until you accept it again\n"
        "Accepting is stored for you (SRSDEF.ini \"CPU Tuning Agreement\"). SRS's service also needs the administrator's acceptance once:\n"
        "pkexec /usr/lib/srs/srs-burnerd --setup " CPU_ACCEPT_OPT "\n"
        "Exit codes: 0 accepted (or shown), 1 not accepted (other words typed), 2 no terminal or a wrong option.";
    char date[40], line[80];
    int show = 0, withdraw = 0, i, v;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        else if (!strcmp(argv[i], "--show")) show = 1;
        else if (!strcmp(argv[i], "--withdraw")) withdraw = 1;
        else { fprintf(stderr, "co-search agree: unknown option '%s'\n%s\n", argv[i], usage); return 2; }
    }
    if (show && withdraw) return co_usage("agree: --show and --withdraw do not go together");
    date[0] = 0;
    v = ctune_agreement_get(date, sizeof date);
    if (withdraw) {
        if (ctune_agreement_withdraw()) { fprintf(stderr, "co-search agree: SRSDEF.ini could not be written\n"); return 2; }
        puts("Your acceptance of the CPU agreement is withdrawn: no CO search starts until you accept it again.");
        return 0;
    }
    co_print_agreement();
    if (show) {
        printf("You %s this agreement%s%s.\n", v == CPU_AGREEMENT_VERSION ? "have accepted" : "have NOT accepted", v == CPU_AGREEMENT_VERSION && date[0] ? " on " : "",
               v == CPU_AGREEMENT_VERSION ? date : "");
        return 0;
    }
    if (v == CPU_AGREEMENT_VERSION) {
        printf("You accepted this agreement%s%s. Nothing to do (--withdraw takes it back).\n", date[0] ? " on " : "", date);
        return 0;
    }
    if (!isatty(0)) {
        fprintf(stderr, "co-search agree: not accepted - this needs a terminal, where you type " CPU_AGREEMENT_WORDS ". Run\n"
                        "  sysreport-search co-search agree\nin a terminal.\n");
        return 2;
    }
    if (!burner_ask("\nType " CPU_AGREEMENT_WORDS " to accept (anything else: not accepted): ", line, sizeof line) || strcmp(line, CPU_AGREEMENT_WORDS)) {
        puts("Not accepted. Nothing was changed.");
        return 1;
    }
    if (ctune_agreement_set()) { fprintf(stderr, "co-search agree: SRSDEF.ini could not be written; not accepted\n"); return 2; }
    puts("Accepted. The CO search may now be started (each start still shows its warnings and asks).");
    return 0;
}

static int cmd_co_search_status(int argc, char **argv)
{
    ctune_svc sv;
    cor_status old;
    char run[160] = "", boot[300] = "", date[40] = "";
    int i, have, crashed = 0, v;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("usage: sysreport-search co-search status\n  the SRS service's CPU block, your agreement, the SMU programs found and the search record, in plain words.\n"
                 "  Exit codes: 0 read, 1 the service could not be read, 2 a wrong option.");
            return 0;
        }
        fprintf(stderr, "co-search status: unknown option '%s'\n", argv[i]);
        return 2;
    }
    memset(&sv, 0, sizeof sv);
    v = ctune_agreement_get(date, sizeof date);
    printf("Your agreement: %s%s%s\n", v == CPU_AGREEMENT_VERSION ? "accepted" : "not accepted (sysreport-search co-search agree)",
           v == CPU_AGREEMENT_VERSION && date[0] ? " on " : "", v == CPU_AGREEMENT_VERSION ? date : "");
    if (ctune_status(&sv)) {
        printf("SRS's service: cannot be used for the CPU - %s\n", sv.msg[0] ? sv.msg : "no answer");
        return 1;
    }
    printf("SRS's service: running (protocol 1.%d)\n", sv.proto_minor);
    printf("Agreement in the service (the administrator's): %s\n", sv.agreement ? "accepted" : "not accepted (pkexec /usr/lib/srs/srs-burnerd --setup " CPU_ACCEPT_OPT ")");
    printf("Lowest CO allowed (floor): %d (%s)\n", sv.floor, sv.floor_source[0] ? sv.floor_source : "default");
    printf("CO writes on this CPU: %s%s%s\n", sv.write_ok ? "allowed" : "read only", sv.write_why[0] ? " - " : "", sv.write_why);
    if (sv.sess_open) printf("A CO session is open (%s)%s\n", sv.sess_mine ? "yours" : "another program's", sv.sess_returning ? ", being put back" : "");
    else printf("No CO session is open.\n");
    if (sv.last_have && sv.last_ok && sv.last_core0_unconf)   /* round 2: the service itself says Core 0 cannot be confirmed - never "confirmed back" */
        printf("The last session's values were NOT confirmed back: %s\n", CTU_CORE0_WORDS);
    else if (sv.last_have) printf("The last session's values %s%s%s\n", sv.last_ok ? "were confirmed back" : "were NOT confirmed back", sv.last_why[0] ? ": " : ".", sv.last_why);
    if (sv.prev) {   /* (final review M-1) the words name what was set (CO, limits, boost), never "Core -1" */
        char cs[700];
        ctune_crash_sentence(sv.prev_raw[0] ? sv.prev_raw : NULL, cs, sizeof cs);
        printf("An earlier boot's session was not ended before the PC went down (phase %s). %s\n", sv.prev_phase, cs);
    }
    if (ctune_tools(run, sizeof run, boot, sizeof boot) != 0 || run[0] || boot[0]) {
        printf("SMU programs running now: %s\n", run[0] ? run : "none found");
        printf("SMU programs enabled at boot: %s\n", boot[0] ? boot : "none found");
    }
    memset(&old, 0, sizeof old);
    have = cor_record_get(&old, NULL, &crashed);
    if (have == 1)
        printf("Search record: %s%s\n", old.rec_kind == COR_REC_DONE ? "the last search finished" : old.rec_kind == COR_REC_STOPPED ? "stopped (--resume goes on)" :
               old.rec_kind == COR_REC_SAFETY ? "a safety stop (not resumed; --start-over begins again)" : old.rec_kind == COR_REC_LIVE ? "a search is going now" :
               old.rec_kind == COR_REC_CRASH ? "the PC went down during a search (--resume or --start-over)" : "a search was cut short (--resume or --start-over)",
               old.began && !old.returned && (old.rec_kind == COR_REC_DONE || old.rec_kind == COR_REC_STOPPED || old.rec_kind == COR_REC_SAFETY) ?
               "; its start values were NOT confirmed back (check every core's CO, or reboot)" : "");
    else if (have < 0) printf("Search record: %s\n", old.status);
    else printf("Search record: none\n");
    return 0;
}

/* the colour order of the exit code (first match wins; see the comment above) */
static int co_exit_code(const cor_status *st, int by_signal)
{
    if (st->safety_stop || (st->began && !st->returned)) return 3;   /* I-1: the start values not confirmed back is as serious as a safety stop */
    if (by_signal || st->stopped) return 130;
    if (st->not_started) return 2;
    return cor_verdict_color(st) == C_GREEN ? 0 : 1;
}

static void co_line(const cor_status *st, const cor_cfg *c, const ct_core *k, int nk)
{
    char cpus[64] = "", v[40] = "";
    int i, j;
    (void)c;
    if (st->phase == CSR_PH_LATE) { printf("Waiting for late errors, %.0f s left\n", ceil(st->late_left_s)); return; }
    if (st->cur_core < 0 || st->cur_load < 0) { printf("%s\n", st->status); return; }
    for (i = 0; i < nk; i++)
        if (k[i].index == st->cur_core)
            for (j = 0; j < k[i].ncpu; j++) snprintf(cpus + strlen(cpus), sizeof cpus - strlen(cpus), "%s%d", j ? "," : "", k[i].cpu[j]);
    for (i = 0; i < st->nrows; i++)
        if (st->row[i].core == st->cur_core && st->row[i].now_testing != CS_CO_NONE) snprintf(v, sizeof v, "  CO %d", st->row[i].now_testing);
    printf("Core %d (CPUs %s)  %s  %s%s%s  %.0f s left\n", st->cur_core, cpus, cl_name[st->cur_load], st->phase == CSR_PH_FINAL ? "final run" :
           st->cur_set == CSR_STANDARD ? "Standard set" : "Quick set", v, st->phase == CSR_PH_FINAL ? "  (all found values together)" : "", ceil(st->step_left_s));
}

/* the service's question, in words, and the answer: 1 = the user chose Continue (a terminal, typed words; or the flag that answers exactly this
   question, once) */
static int co_answer_smu(const cor_status *st, int flag_ok)
{
    fprintf(stderr, "WARNING: %s\n", st->end_why[0] ? st->end_why : "another program that sends SMU commands is running or started");
    if (flag_ok) return 1;
    if (co_typed("Type CARRY ON to go on with it running (your choice, written in the report; anything else: not started): ", "CARRY ON")) return 1;
    return 0;
}
static int co_answer_current(const cor_status *st, int flag_ok, int *typed)
{
    fprintf(stderr, "WARNING: %s\n", st->end_why[0] ? st->end_why : "the CPU still holds the last session's test values");
    *typed = 0;
    if (flag_ok) return 1;
    if (co_typed("Type CONTINUE to keep the CPU's present values as this search's start values (anything else: not started): ", "CONTINUE")) { *typed = 1; return 1; }
    return 0;
}

/* a quit signal the command was started with ignored (nohup's SIGHUP) stays ignored, as in cycle (release check S4) */
static void co_signals(void) { cycle_signals(); }

typedef struct { int skip, ignore, accept, smu_ok; char smu_names[96]; } co_flags;   /* smu_names: the programs the user was shown (the choice covers only them) */

/* Start or Resume, to the end. Every question (an SMU program, the CPU not reset / a damaged record) is answered at most once per kind in this
   run, by the user's typed words or by the flag meant for exactly it. Returns the exit code. */
static int co_go(int resume, cor_cfg *c, const cor_cfg *reccfg, const co_flags *fl, const ct_core *all, int nall)
{
    cor_status st;
    srs_out o;
    char why[400], path[1100];
    const cor_cfg *rc_cfg = resume ? reccfg : c;
    int last_core = -2, last_load = -2, last_set = -2, last_phase = -9, last_began = -1, by_signal = 0, running, said_lost = 0, said_earlier = 0;
    int asked_smu = 0, asked_cur = 0, tries;
    int smu_ok = resume ? fl->smu_ok : 0;   /* the user's answer on an SMU program, once the warning was shown (flag or typed) */
    char smu_names[96];                     /* ... for exactly the programs that warning named */
    snprintf(smu_names, sizeof smu_names, "%s", resume ? fl->smu_names : "");
    for (tries = 0; tries < 4; tries++) {
        int rc;
        co_signals();   /* before the run exists */
        if (g_int) { fprintf(stderr, "co-search: not %s - stopped by a signal before it began.\n", resume ? "resumed" : "started"); return 130; }
        if (resume) {
            if (smu_ok) cor_resume_ignore_smu_tool(smu_names);   /* consumed by every cor_resume: armed again for each */
            rc = cor_resume(why, sizeof why);
            if (rc && strstr(why, "SMU commands") && !asked_smu) {   /* the stop was smu-tool-new: the user decides (R-g), Resume never answers it */
                asked_smu = 1;
                fprintf(stderr, "WARNING: %s\n", why);
                if (fl->ignore || co_typed("Type CARRY ON to resume with it running (your choice, written in the report; anything else: not resumed): ", "CARRY ON")) {
                    smu_ok = 1;
                    cor_resume_ask_tools(smu_names, sizeof smu_names);   /* the programs the warning above named */
                    continue;
                }
                fprintf(stderr, "co-search: not resumed - close that program, or pass --ignore-smu-tool (or type CARRY ON in a terminal) to resume with it running.\n");
                return 2;
            }
        } else rc = cor_start(c, why, sizeof why);
        if (rc) { fprintf(stderr, "co-search: not started - %s\n", why); return 2; }
        for (;;) {
            running = cor_tick(&st);
            if (g_int && running && !by_signal) {
                by_signal = 1;
                fprintf(stderr, "co-search: stopping - waiting for the service to put the start values back (this can take a while)...\n");
                cor_stop();   /* never from the handler; returns at once */
                running = cor_tick(&st);
            }
            if (st.earlier[0] && !said_earlier) {   /* an earlier session of this window that was not confirmed back: said before the session begins */
                said_earlier = 1;
                printf("Note: %s\n", st.earlier);
                fflush(stdout);
            }
            if (st.co_changed[0] && resume && last_began < 1 && st.began) { printf("%s\n", st.co_changed); fflush(stdout); }
            if (st.began != last_began) { last_began = st.began; if (st.began) { printf("%s\n", resume ? "Resuming." : "The search has begun."); fflush(stdout); } }
            if (running && st.began && (st.cur_core != last_core || st.cur_load != last_load || st.cur_set != last_set || st.phase != last_phase)) {
                co_line(&st, rc_cfg, all, nall);
                last_core = st.cur_core; last_load = st.cur_load; last_set = st.cur_set; last_phase = st.phase;
                fflush(stdout);
            }
            if (running && st.log_lost && st.errors_checked && !said_lost) {
                printf("Some kernel log lines were lost - machine-check errors may have been missed.\n");
                fflush(stdout);
                said_lost = 1;
            }
            if (!running) break;
            if (fl->skip) cor_skip_late_wait();
            usleep(200000);
        }
        if (st.not_started && st.ask && !by_signal) {   /* a question: the user decides (a terminal, or the flag for exactly this question) */
            int yes = 0, typed;
            c->accept_current = 0;   /* a Start's Continue is for the one question it answered: a different one is asked afresh */
            if (st.ask == CTUNE_ASK_SMU_TOOL && !asked_smu) {
                asked_smu = 1;
                yes = co_answer_smu(&st, fl->ignore);
                if (yes) {
                    if (resume) { smu_ok = 1; snprintf(smu_names, sizeof smu_names, "%s", st.ask_tools); }
                    else { c->ignore_smu_tool = 1; snprintf(c->answered_tools, sizeof c->answered_tools, "%s", st.ask_tools); }
                    continue;
                }
            } else if (st.ask == CTUNE_ASK_CURRENT && !asked_cur) {
                asked_cur = 1;
                yes = co_answer_current(&st, fl->accept, &typed);
                if (yes) {
                    if (resume) { if (cor_resume_accept_current(1) == 0) continue; }
                    else { c->accept_current = 1; continue; }   /* only right after this run's own question, and only for exactly it */
                }
            } else if (st.ask == CTUNE_ASK_RETRY) fprintf(stderr, "WARNING: %s\n", st.end_why);
            else fprintf(stderr, "WARNING: %s\n", st.end_why);
            cor_cancel_ask();
            fprintf(stderr, "co-search: not %s - %s%s\n", resume ? "resumed" : "started", st.ask == CTUNE_ASK_SMU_TOOL ?
                    "close that program, or pass --ignore-smu-tool (a terminal asks CARRY ON) to go on with it running." :
                    st.ask == CTUNE_ASK_CURRENT ? "pass --accept-current-co (a terminal asks CONTINUE) to keep the CPU's present values as the start values." :
                    "try again later.", "");
            return 2;
        }
        break;
    }
    putchar('\n');
    if (fl->accept && !asked_cur) fprintf(stderr, "co-search: --accept-current-co was not needed: the service did not ask that question.\n");
    if (st.not_started && !by_signal) {
        fprintf(stderr, "co-search: not %s - %s\n", resume ? "resumed" : "started", st.end_why[0] ? st.end_why : st.status);
        if (st.back_why[0]) fprintf(stderr, "%s\n", st.back_why);
        return 2;
    }
    so_text_init(&o, stdout);
    cor_render(&o, &st, rc_cfg);
    if (o.col) putchar('\n');
    if (st.began && !st.returned) printf("WARNING: the start values are NOT confirmed back%s%s. Check every core's CO (restart the PC if they differ).\n", st.back_why[0] ? ": " : "", st.back_why);
    if (cor_save_summary(&st, rc_cfg, path, sizeof path) == 0) printf("Summary saved to %s\n", path);
    fflush(stdout);
    return co_exit_code(&st, by_signal);
}

/* the cores of --cores, checked against this CPU's */
static int co_parse_cores(const char *list, cor_cfg *c, const ct_core *all, int nall, char *why, size_t wn)
{
    char *tmp = strdup(list), *t, *sv = NULL;
    int j;
    if (!tmp) { snprintf(why, wn, "out of memory"); return -1; }
    c->ncores = 0;
    for (t = strtok_r(tmp, ",", &sv); t; t = strtok_r(NULL, ",", &sv)) {
        char *e;
        long n = strtol(t, &e, 10);
        int found = 0, dup = 0;
        for (j = 0; j < nall; j++) if (all[j].index == n) found = 1;
        if (*e || !found) { snprintf(why, wn, "core \"%.40s\" does not exist on this CPU", t); free(tmp); return -1; }
        for (j = 0; j < c->ncores; j++) if (c->cores[j] == n) dup = 1;
        if (!dup && c->ncores < CT_MAX_CORES) c->cores[c->ncores++] = (int)n;
    }
    free(tmp);
    if (!c->ncores) { snprintf(why, wn, "--cores names no core"); return -1; }
    return 0;
}

static void co_hours(double s, char *b, size_t n)
{
    int m = (int)(s / 60 + 0.5);
    if (m >= 60) snprintf(b, n, "%d h %02d min", m / 60, m % 60);
    else snprintf(b, n, "%d min", m < 1 ? 1 : m);
}

/* the lowest CO this search will use: the user's own, else the service's floor, else the default */
static int co_floor_eff(int user_floor)
{
    ctune_svc sv;
    if (user_floor) return user_floor;
    memset(&sv, 0, sizeof sv);
    if (ctune_status(&sv) == 0 && sv.floor) return sv.floor;
    return CSR_FLOOR_DEFAULT;
}

/* what the user is told before every start: the limits, the time, the honesty line */
static void co_print_start(const cor_cfg *c, const cs_read *co, int floor_eff, const ct_core *all, int nall)
{
    cc_cfg q;
    char t[40], cl[200] = "";
    double qs, ss, total = 0;
    int nl = __builtin_popcount(c->loads), i, j, n = c->ncores ? c->ncores : nall, l, k = 0;
    memset(&q, 0, sizeof q);
    q.preset = CC_QUICK; q.loads = c->loads;
    qs = (double)cc_step_seconds(&q, nl) * nl;
    q.preset = CC_STANDARD;
    ss = (double)cc_step_seconds(&q, nl) * nl;
    for (i = 0; i < n; i++) {
        int core = c->ncores ? c->cores[i] : all[i].index, b = -10;
        for (j = 0; co && j < co->n; j++) if (co->core[j] == core) b = co->co[j];
        if (b > 0) continue;
        { int steps = (b - floor_eff + 1) / 2; total += ss + qs * ((steps > 0 ? steps : 0) + 2) + 2 * ss; }   /* the BIOS check, the steps and a refine, the confirm and a back-off or two */
        total += ss;                                                  /* its turn in the final run */
    }
    for (l = 0; l < CL_N; l++) if (c->loads & (1u << l)) snprintf(cl + strlen(cl), sizeof cl - strlen(cl), "%s%s", k++ ? ", " : "", cl_name[l]);
    co_hours(total, t, sizeof t);
    printf("CO search: finds how far each core's Curve Optimizer can go down and still pass the checked loads.\n"
           "Loads: %s - one thread per core, its sibling idle (fixed). The first pass goes down 2 at a time from the core's BIOS value to the floor\n"
           "(%d); near the first failure it tests 1 at a time; a value that fails is backed off 2 counts and tested again with the Standard set,\n"
           "never above the core's BIOS value (and never above 0). Then every found value is tested together.\n"
           "Time: about %s for %d core%s, plus the wait for late errors (a core that fails early takes much less; repeats add to it).\n"
           "Tested on one PC: the CO read and a first CO write (one core, one step toward 0 and back) were checked on one real PC (a Ryzen 7 7800X3D). Yours may behave differently.\n"
           "Changing the CO is at your own risk, as in the agreement you accepted: a core with too little voltage can crash or restart the PC and\n"
           "unsaved work can be lost. SRS puts the values back when the search ends; a full restart brings back the BIOS values.\n",
           cl[0] ? cl : "-", floor_eff, t, n, n == 1 ? "" : "s");
}

static void co_warn_smu(const char *run)
{
    printf("WARNING: another program that sends SMU commands is running: %s. It and SRS share the driver's command buffer (smu_args), which has no lock\n"
           "between programs, so two commands can mix and change the wrong core's value. Close it before the search.\n", run);
}

/* --check-write CORE: Task 16's Stage A. Begin a session, move CORE one step toward 0, read every core, wait 2 s, end it, read every core again.
   The session is ended on every path after the begin. */
static int co_check_write(int core, const co_flags *fl, int yes)
{
    static ctune_session s;
    static cs_read co, after, mid;
    char why[400], who[100], what[300], raw[4400];
    char smu_run[160] = "";
    int smu_ok = 0, i, idx = -1, start, want, rc, lockfd = -1, pid = 0, r, ret = 0, asked_smu = 0, asked_cur = 0, mismatch = 0, ended = 0, session_open = 0;
    double t0;
    if ((r = co_need_agreement())) return r;
    memset(&co, 0, sizeof co);
    gtune_cpu_co(&co);
    {
        char line[400];
        cs_line(&co, line, sizeof line);
        printf("%s\n", line);
    }
    if (co.state != COS_OK) { fprintf(stderr, "co-search: not started - the CO cannot be read%s%s.\n", co.why[0] ? ": " : "", co.why); return 2; }
    if (!co.layout_ok) { fprintf(stderr, "co-search: not started - this CPU is read-only for SRS: core numbering not verified on this CPU's layout.\n"); return 2; }
    for (i = 0; i < co.n; i++) if (co.core[i] == core) idx = i;
    if (idx < 0) { fprintf(stderr, "co-search: core %d does not exist on this CPU.\n", core); return 2; }
    start = co.co[idx];
    if (start >= 0) {
        fprintf(stderr, "co-search: not started - Core %d is at CO %d. --check-write moves a core one step toward 0 (the safe direction) and a core at 0 or above has no step that way.\n", core, start);
        return 2;
    }
    want = start + 1;
    if (lg_blocked(LG_CO_SEARCH, why, sizeof why)) { fprintf(stderr, "co-search: not started - %s\n", why); return 2; }
    printf("--check-write: Core %d goes from CO %d to CO %d (one step toward 0), every core is read, SRS waits 2 s, then it is put back to CO %d and every core is read again.\n"
           "Tested on one PC: the CO read and a first CO write (one core, one step toward 0 and back) were checked on one real PC (a Ryzen 7 7800X3D). Changing the CO is at your own risk, as in the agreement you accepted.\n", core, start, want, start);
    {   /* the SMU-tool warning first: the flag / CARRY ON answer only a warning that was shown (I-3) */
        char run[160] = "", boot[300] = "";
        if (ctune_tools(run, sizeof run, boot, sizeof boot) == 1 && run[0]) {
            co_warn_smu(run);
            snprintf(smu_run, sizeof smu_run, "%s", run);
        }
    }
    if (lg_ask(LG_CO_SEARCH, what, sizeof what)) printf("WARNING: %s\n", what);
    if (!yes && !co_typed("Type YES to go on (anything else: not started): ", "YES")) {
        fprintf(stderr, "co-search: not started - %s\n", isatty(0) ? "YES was not typed." : "nothing is asked without a terminal: type YES in a terminal, or pass --yes (it does not accept the agreement).");
        return 2;
    }
    if (smu_run[0]) {
        if (fl->ignore || co_typed("Type CARRY ON to go on with it running (anything else: not started): ", "CARRY ON")) smu_ok = 1;
        else { fprintf(stderr, "co-search: not started - %s is running. Close it, or pass --ignore-smu-tool (a terminal asks CARRY ON).\n", smu_run); return 2; }
    }
    if ((lockfd = rr_lock_take("co-search.lock")) < 0) { fprintf(stderr, "co-search: not started - a CO search is going in this or another SRS window; wait for it or press Stop on its page.\n"); return 2; }
    if (lg_blocked(LG_CO_SEARCH, why, sizeof why)) { close(lockfd); fprintf(stderr, "co-search: not started - %s\n", why); return 2; }
    bench_lock_take("co-search");
    cycle_signals();
    memset(&s, 0, sizeof s);
    for (;;) {
        rc = ctune_begin_accept(&s, smu_ok ? smu_run : NULL, 0, asked_cur == 1);   /* the choice covers only the programs the warning named */
        if (rc == CTUNE_REFUSED && s.ask == CTUNE_ASK_SMU_TOOL && !asked_smu) {
            asked_smu = 1;
            fprintf(stderr, "WARNING: %s\n", s.msg);
            if (!fl->ignore && !co_typed("Type CARRY ON to go on with it running (anything else: not started): ", "CARRY ON")) { asked_smu = 2; break; }
            smu_ok = 1;
            snprintf(smu_run, sizeof smu_run, "%s", s.ask_tools);   /* the programs this question named */
            continue;
        }
        if (rc == CTUNE_REFUSED && s.ask == CTUNE_ASK_CURRENT && !asked_cur) {
            asked_cur = 1;
            fprintf(stderr, "WARNING: %s\n", s.msg);
            if (fl->accept || co_typed("Type CONTINUE to keep the CPU's present values as the start values (anything else: not started): ", "CONTINUE")) continue;
            asked_cur = 2;
        }
        break;
    }
    if (rc != CTUNE_OK) {
        fprintf(stderr, "co-search: not started - %s%s\n", s.msg[0] ? s.msg : "the service did not begin a session",
                s.ask == CTUNE_ASK_SMU_TOOL ? " Close that program, or pass --ignore-smu-tool to go on with it running." :
                s.ask == CTUNE_ASK_CURRENT ? " Pass --accept-current-co (a terminal asks CONTINUE) to keep the CPU's present values as the start values." : "");
        if (rc == CTUNE_UNKNOWN) fprintf(stderr, "co-search: the service gave no readable answer to the begin. If it began a session it puts the start values back about 20 s after the last heartbeat; check every core's CO.\n");
        if (s.open || (s.pub[0] && !s.returned)) { session_open = 1; ret = 3; goto out; }   /* a session began and is not confirmed ended: out: ends it; never a lesser code */
        ret = 2;   /* a begin writes nothing: "not started" is 2 here as in co-search, also when the answer was unreadable (the note above says what to check) */
        goto out;
    }
    session_open = 1;
    for (i = 0; i < s.n; i++) if (s.core[i] == core) idx = i;
    if (idx < 0 || s.start[idx] != start) {   /* the session's own start values are the truth */
        fprintf(stderr, "co-search: --check-write stopped before any write: the session reports Core %d at %d, not the %d read before.\n", core, idx >= 0 ? s.start[idx] : 0, start);
        ret = 1;
        goto out;
    }
    printf("Session begun (start values noted). Core %d: CO %d -> %d ...\n", core, start, want);
    fflush(stdout);
    rc = ctune_set(&s, core, want, 0, &mid);
    if (rc != CTUNE_OK) {
        fprintf(stderr, "co-search: the write was %s: %s\n", rc == CTUNE_STOPPED ? "stopped by the service (a safety stop)" : "not confirmed", s.msg);
        ret = rc == CTUNE_STOPPED ? 3 : 1;
        if (rc == CTUNE_STOPPED) {
            session_open = s.open; if (!s.open) ended = 1;
            if (!s.returned) printf("WARNING: the start values are NOT confirmed back: %s. Check every core's CO (restart the PC if they differ).\n", s.msg[0] ? s.msg : "no confirmation");
        }
    } else {
        memset(&after, 0, sizeof after);
        gtune_cpu_co(&after);
        cs_line(&after, raw, sizeof raw);
        printf("After the write: %s\n", raw);
        raw[0] = 0;
        cs_raw_text(&after, raw, sizeof raw);
        printf("Raw answers (each core's first 32-bit word, 0xFFFFFFF6 = -10): %s\n", raw[0] ? raw : "none");
        if (after.state != COS_OK) mismatch = 1;
        for (i = 0; i < s.n && !mismatch; i++) {
            int k, got = CS_CO_NONE;
            for (k = 0; k < after.n; k++) if (after.core[k] == s.core[i]) got = after.co[k];
            if (got != (s.core[i] == core ? want : s.start[i])) { mismatch = 1; printf("MISMATCH: Core %d reads %d, expected %d.\n", s.core[i], got, s.core[i] == core ? want : s.start[i]); }
        }
        printf("Waiting 2 s with nothing running ...\n");
        fflush(stdout);
        for (t0 = 0; t0 < 2.0 && !g_int; t0 += 0.1) usleep(100000);
        if (mismatch) ret = 1;   /* the write did not land as asked; the end below says whether the values are back (then 3) */
        else if (g_int) ret = 130;
    }
out:
    if (session_open && !ended) {
        int er = ctune_end(&s), k;
        for (k = 0; er && k < 40 && s.returning; k++) {   /* the service is still putting the values back: poll, bounded */
            usleep(500000);
            if (ctune_return_check(&s) == CTUNE_CHECK_BACK) { er = 0; break; }
        }
        if (er && s.open) er = ctune_end(&s);
        if (er || !s.returned) ret = 3;   /* the start values not confirmed back: never turned into a lesser code */
        if (!s.returned) printf("WARNING: the start values are NOT confirmed back: %s. Check every core's CO (restart the PC if they differ).\n", s.msg[0] ? s.msg : "no confirmation");
        else printf("Session ended: the service confirmed every core back at its start value.\n");
        if (s.unsaved) printf("(The service could not save its state file: %s)\n", s.saved_why);
    }
    if (session_open) {
        memset(&after, 0, sizeof after);
        gtune_cpu_co(&after);
        raw[0] = 0;
        cs_raw_text(&after, raw, sizeof raw);
        cs_line(&after, who, sizeof who);
        printf("Every core now: %s\nRaw answers: %s\n", who, raw[0] ? raw : "none");
        for (i = 0; i < s.n; i++) {
            int k, got = CS_CO_NONE;
            for (k = 0; k < after.n; k++) if (after.core[k] == s.core[i]) got = after.co[k];
            if (after.state != COS_OK || got != s.start[i]) { printf("MISMATCH: Core %d reads %d, its start value was %d.\n", s.core[i], got, s.start[i]); ret = 3; }
        }
        if (ret == 0) printf("--check-write: ok.\n");
    }
    if (lockfd >= 0) { bench_lock_release(); close(lockfd); }
    (void)pid;
    return ret;
}

static int cmd_co_search(int argc, char **argv)
{
    cor_cfg c, rec;
    cor_status old;
    ct_core all[CT_MAX_CORES];
    co_flags fl = { 0, 0, 0, 0, "" };
    char why[400], who[100], what[300];
    int i, nall, resume = 0, start_over = 0, yes = 0, have, crashed = 0, pid = 0, floor_set = 0, check = 0, check_core = -1, rc;
    const char *cores = NULL;
    if (argc >= 3 && !strcmp(argv[2], "agree")) return cmd_co_search_agree(argc, argv);
    if (argc >= 3 && !strcmp(argv[2], "status")) return cmd_co_search_status(argc, argv);
    cor_cfg_default(&c);
    nall = ct_cores(all, CT_MAX_CORES);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) return co_help();
        if (!strcmp(a, "--resume")) resume = 1;
        else if (!strcmp(a, "--start-over")) start_over = 1;
        else if (!strcmp(a, "--skip-late-wait")) fl.skip = 1;
        else if (!strcmp(a, "--ignore-smu-tool")) fl.ignore = 1;
        else if (!strcmp(a, "--accept-current-co")) fl.accept = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--cores") && v) { cores = v; i++; }
        else if (!strcmp(a, "--floor") && v) {
            char *e;
            long f = strtol(v, &e, 10);
            if (*e || f < CS_CO_MIN || f > -1) { char b[120]; snprintf(b, sizeof b, "--floor must be a whole number from %d to -1", CS_CO_MIN); return co_usage(b); }
            c.co_floor = (int)f; floor_set = 1; i++;
        }
        else if (!strcmp(a, "--check-write") && v) {
            char *e;
            long n = strtol(v, &e, 10);
            if (*e || n < 0 || n > 255) return co_usage("--check-write needs a core number");
            check = 1; check_core = (int)n; i++;
        }
        else {
            char b[300];
            snprintf(b, sizeof b, "unknown option or missing value \"%.60s\" (%s)", a, co_usage_args);
            return co_usage(b);
        }
    }
    if (resume && start_over) return co_usage("use either --resume or --start-over, not both");
    if (check && (resume || start_over || cores || floor_set || fl.skip))
        return co_usage("--check-write takes no --resume, --start-over, --cores, --floor or --skip-late-wait");
    if (resume && (cores || floor_set))
        return co_usage("--resume continues the search as it was set up; it takes no --cores or --floor");
    if (cores) {
        why[0] = 0;
        if (co_parse_cores(cores, &c, all, nall, why, sizeof why)) return co_usage(why);
    }
    if (floor_set) {   /* stricter only: closer to 0 than the service's floor (when the service says it) */
        ctune_svc sv;
        memset(&sv, 0, sizeof sv);
        if (ctune_status(&sv) == 0 && sv.floor && c.co_floor < sv.floor) {
            snprintf(why, sizeof why, "--floor can only be stricter than the service's floor (%d), not lower", sv.floor);
            return co_usage(why);
        }
    }
    if (check) return co_check_write(check_core, &fl, yes);
    if ((rc = co_need_agreement())) return rc;

    memset(&old, 0, sizeof old);
    memset(&rec, 0, sizeof rec);
    have = cor_record_get(&old, &rec, &crashed);
    if (have == 1 && old.rec_kind == COR_REC_LIVE) {
        fprintf(stderr, "co-search: not started - a CO search is going in this or another SRS window. Stop it there first (one search per PC).\n");
        return 2;
    }
    if (resume) {
        if (have < 0) { fprintf(stderr, "co-search: not resumed - %s\n", old.status); return 2; }
        if (have == 0 || old.rec_kind == COR_REC_DONE) {
            fprintf(stderr, "co-search: nothing to resume - there is no stopped or interrupted CO search (the last one finished).\n");
            return 2;
        }
        if (old.rec_kind == COR_REC_SAFETY) {
            fprintf(stderr, "co-search: not resumed - a safety stop is not resumed%s%s. Look at the cause, then start over: sysreport-search co-search --start-over\n",
                    old.end_why[0] ? ": " : "", old.end_why);
            return 2;
        }
    } else if (!start_over) {
        const char *how = "";
        if (have < 0) {
            fprintf(stderr, "co-search: not started - %s\n      --start-over clears that record (it is kept aside) and starts a new search.\n", old.status);
            return 2;
        }
        if (have == 1 && old.rec_kind != COR_REC_DONE) {
            how = old.rec_kind == COR_REC_SAFETY ? "A safety stop is not resumed: look at the cause, then --start-over begins a new search." :
                  "--resume continues it; --start-over clears it (kept aside) and begins a new search.";
            printf("The last CO search was not finished%s%s\n", old.end_why[0] ? ": " : ".", old.end_why);
            if (old.crash_text[0]) printf("%s\n", old.crash_text);
            if (old.earlier_boot[0]) printf("%s\n", old.earlier_boot);
            if (old.co_changed[0]) printf("%s\n", old.co_changed);
            printf("%s\n", how);
            fprintf(stderr, "co-search: not started - a CO search record is there (see above).\n");
            return 2;
        }
    }
    if (resume) {   /* the record's own settings; its words first */
        if (old.crash_text[0]) printf("%s\n", old.crash_text);
        if (old.earlier_boot[0]) printf("%s\n", old.earlier_boot);
        if (old.end_why[0] && old.rec_kind == COR_REC_STOPPED) printf("The search was stopped: %s\n", old.end_why);
        if (lg_blocked(LG_CO_SEARCH, why, sizeof why)) { fprintf(stderr, "co-search: not resumed - %s\n", why); return 2; }
        {   /* the same start steps as a Start (limits, the SMU-tool warning, the bench.lock question), then YES, then the SMU choice */
            cs_read co;
            char run[160] = "", boot[300] = "";
            int benched;
            memset(&co, 0, sizeof co);
            gtune_cpu_co(&co);
            co_print_start(&rec, &co, co_floor_eff(rec.co_floor), all, nall);
            if (ctune_tools(run, sizeof run, boot, sizeof boot) == 1 && (run[0] || boot[0])) {
                if (run[0]) co_warn_smu(run);
                if (boot[0] && strncmp(boot, "unknown", 7))
                    printf("Note: enabled at boot to set CO or power values: %s. The BIOS values SRS reads may be that program's values, and the search puts those back.\n", boot);
            }
            benched = lg_ask(LG_CO_SEARCH, what, sizeof what);
            if (benched) printf("WARNING: %s\n", what);
            if (!yes && !co_typed("Type YES to resume the search (anything else: not resumed): ", "YES")) {
                fprintf(stderr, "co-search: not resumed - %s%s%s\n", isatty(0) ? "YES was not typed." : "nothing is asked without a terminal: type YES in a terminal, or pass --yes (it does not accept the agreement, and it does not carry on past an SMU program).",
                        benched ? " " : "", benched ? what : "");
                return 2;
            }
            if (run[0]) {   /* warn, don't refuse: the choice is the user's, only after the warning above */
                if (fl.ignore || co_typed("Type CARRY ON to resume with it running (your choice, written in the report; anything else: not resumed): ", "CARRY ON")) { fl.smu_ok = 1; snprintf(fl.smu_names, sizeof fl.smu_names, "%s", run); }
                else {
                    fprintf(stderr, "co-search: not resumed - %s is running. Close it, or pass --ignore-smu-tool (a terminal asks CARRY ON) to resume with it running.\n", run);
                    return 2;
                }
            }
        }
    } else {
        cs_read co;
        char run[160] = "", boot[300] = "", line[400], lgwhy[300];
        int floor_eff = co_floor_eff(c.co_floor), benched;
        memset(&co, 0, sizeof co);
        gtune_cpu_co(&co);   /* each core's CO as it reads now, through SRS's service; read only */
        cs_line(&co, line, sizeof line);
        printf("%s\n", line);
        if (co.state == COS_OK && !co.layout_ok) {
            fprintf(stderr, "co-search: not started - this CPU is read-only for SRS (the service only writes the tested layout): core numbering not verified on this CPU's layout.\n");
            return 2;
        }
        if (co.state != COS_OK) {
            fprintf(stderr, "co-search: not started - the CPU's CO cannot be read%s%s.\n", co.why[0] ? ": " : "", co.why);
            return 2;
        }
        if (lg_blocked(LG_CO_SEARCH, lgwhy, sizeof lgwhy)) { fprintf(stderr, "co-search: not started - %s\n", lgwhy); return 2; }
        co_print_start(&c, &co, floor_eff, all, nall);
        if (ctune_tools(run, sizeof run, boot, sizeof boot) == 1 && (run[0] || boot[0])) {
            if (run[0]) co_warn_smu(run);
            if (boot[0] && strncmp(boot, "unknown", 7))
                printf("Note: enabled at boot to set CO or power values: %s. The BIOS values SRS reads may be that program's values, and the search puts those back.\n", boot);
        }
        benched = lg_ask(LG_CO_SEARCH, what, sizeof what);
        if (benched) printf("WARNING: %s\n", what);
        if (!yes && !co_typed("Type YES to start the CO search (anything else: not started): ", "YES")) {
            fprintf(stderr, "co-search: not started - %s%s%s\n", isatty(0) ? "YES was not typed." : "nothing is asked without a terminal: type YES in a terminal, or pass --yes (it does not accept the agreement, and it does not carry on past an SMU program).",
                    benched ? " " : "", benched ? what : "");
            return 2;
        }
        if (run[0]) {   /* warn, don't refuse: the user chooses, after the warning above; the choice goes into the report */
            if (!fl.ignore && !co_typed("Type CARRY ON to go on with it running (your choice, written in the report; anything else: not started): ", "CARRY ON")) {
                fprintf(stderr, "co-search: not started - %s is running. Close it, or pass --ignore-smu-tool (a terminal asks CARRY ON) to go on with it running (your choice, written in the report).\n", run);
                return 2;
            }
            c.ignore_smu_tool = 1;
            snprintf(c.answered_tools, sizeof c.answered_tools, "%s", run);   /* only the programs the warning named */
        }   /* with no program seen, --ignore-smu-tool waits for the service's own question (co_go) */
        if (start_over) {
            cor_record_clear();
            printf("The old record was set aside (co-search-run.cleared.json).\n");
            if (cor_record_get(NULL, NULL, NULL) != 0) { fprintf(stderr, "co-search: not started - the old record could not be cleared (a search may be going in another SRS window).\n"); return 2; }
        }
    }
    (void)pid; (void)who;
    bench_lock_take("co-search");
    rc = co_go(resume, &c, &rec, &fl, all, nall);
    bench_lock_release();
    return rc;
}

/* ---- 4.3 Task 33 (spec F4): "Run on" - the whole CPU or one CCD of a two-CCD AMD chip, for the CPU Benchmark (bench) and
   Cache & Memory (cachemem): --run-on all|ccd0|ccd1. Only the benchmark's own threads are pinned, by the engines (bench.h,
   bench_run_cfg / cm_cfg.ccd); the CPU is read as x3d_read reads it (SRS_TEST_SYSFS_ROOT with SRS_TESTING=1). ---- */
#include "x3d_cache.h"
#include <ctype.h>

/* the value of --run-on -> *ccd (X3D_RUN_ALL = the whole CPU: pin nothing). 0 = good; 2 = refused, said on stderr: a word
   other than all / ccd0 / ccd1, or ccd0 / ccd1 where Run on is not offered (x3d_run_parse: AMD CPUs with exactly two CCDs).
   "all" is good on every CPU and reads nothing. The refusal says what this CPU has: one CCD (one L3 cache - Intel's
   one-L3 chips too), no L3 cache SRS could read, two L3 caches on a CPU that is not AMD's (or /proc/cpuinfo unread), or
   three CCDs and more (Threadripper / EPYC). */
static int cli_run_on(const char *cmd, const char *v, int *ccd)
{
    x3d_info *x;
    int got = X3D_RUN_ALL;
    if (strcmp(v, "all") && strcmp(v, "ccd0") && strcmp(v, "ccd1")) {
        fprintf(stderr, "%s: unknown --run-on value '%s' (valid: all, ccd0, ccd1)\n", cmd, v);
        return 2;
    }
    *ccd = X3D_RUN_ALL;
    if (!strcmp(v, "all")) return 0;
    if (!(x = calloc(1, sizeof *x))) { fprintf(stderr, "%s: out of memory\n", cmd); return 2; }
    x3d_read(x);
    if (!x3d_run_parse(v, x, &got)) { *ccd = got; free(x); return 0; }   /* the return says it, never got (all = -1) */
    if (x->nccd == 1) fprintf(stderr, "%s: this CPU has one CCD: --run-on is for two-CCD chips\n", cmd);
    else if (x->nccd < 1) fprintf(stderr, "%s: this CPU's CCDs (its L3 caches) could not be read: --run-on is for two-CCD chips\n", cmd);
    else if (x->nccd == 2) fprintf(stderr, "%s: this CPU is not an AMD chip (or /proc/cpuinfo could not be read): --run-on is for two-CCD AMD chips\n", cmd);
    else fprintf(stderr, "%s: this CPU has %d CCDs: --run-on is for two-CCD chips\n", cmd, x->nccd);
    free(x);
    return 2;
}

static void runon_time(double s, char *b, size_t n)   /* bench.c's ask_time: the same words */
{
    if (s < 1) snprintf(b, n, "under a second");
    else if (s < 1.5) snprintf(b, n, "about a second");
    else if (s < 90) snprintf(b, n, "about %.0f seconds", s);
    else if (s < 5400) snprintf(b, n, "about %.0f minutes", s / 60);
    else snprintf(b, n, "about %.1f hours", s / 3600);
}

/* The CPU Benchmark's start question (bench_ask_text, BA_BENCH) for a run on one CCD: bench_ask_text counts the whole
   CPU's threads; on one CCD only k CPU threads (bench_ccd_cpus' count) take part, so the count and the time follow that
   CCD: "on 8 CPU threads of CCD 1, ...". A mode that keeps only some CPUs (physical / logical cores) keeps the same share
   of the CCD (two-CCD chips have the same CPUs on both CCDs). Changes body in place; a text this does not recognise gets
   a sentence added instead. Shared with the window (gui_gtk.c). Stop-gap: this function (and its hand-written prototype in
   gui_gtk.c) goes away once stream C's bench_ask gets a CCD field and bench_ask_text counts that CCD itself (requested,
   Task 33); tests/run-on-cli-test.sh checks its result for modes as, pc and dd. */
void srs_runon_ask_fix(int mode, double secs, int k, const char *label, char *body, size_t bn)
{
    char out[2400], t[64], *p = body, *q, *e;
    long nall = -1;
    int ncpu = burn_ncpu(), nk, conc = mode == BM_AC || mode == BM_PC || mode == BM_LC || mode == BM_EC;
    size_t l;
    if (k <= 0 || !label || !label[0] || !bn) return;
    if (ncpu > BURN_MAXCPU) ncpu = BURN_MAXCPU;
    for (; (p = strstr(p, " on ")); p += 4)   /* " on <n> CPU thread" */
        if (isdigit((unsigned char)p[4])) { nall = strtol(p + 4, &q, 10); if (!strncmp(q, " CPU thread", 11)) break; nall = -1; }
    if (nall < 1) {
        l = strlen(body);
        snprintf(body + l, bn - l, "\n\nRun on %s: only its %d CPU thread%s take part.", label, k, k == 1 ? "" : "s");
        return;
    }
    nk = nall >= ncpu ? k : (int)((nall * k + ncpu / 2) / ncpu);
    if (nk < 1) nk = 1;
    q += 11;
    if (*q == 's') q++;
    l = (size_t)(p - body);
    snprintf(out, sizeof out, "%.*s on %d CPU thread%s of %s", (int)l, body, nk, nk == 1 ? "" : "s", label);
    if (!conc && (e = strstr(q, "per measurement: ")) && strstr(e, ". ")) {   /* one CPU (or one core) at a time: the time follows */
        double s = (mode == BM_DD || mode == BM_DW ? (strstr(body, "two halves of one core") ? (k + 1) / 2 : k) : nk) * 2 * secs + 0.5;
        runon_time(s, t, sizeof t);
        e += 17;
        l = strlen(out);
        snprintf(out + l, sizeof out - l, "%.*s%s%s", (int)(e - q), q, t, strstr(e, ". "));
    } else {
        l = strlen(out);
        snprintf(out + l, sizeof out - l, "%s", q);
    }
    snprintf(body, bn, "%s", out);
}

/* ask with the shared benchmark question (bench_ask_text), wrapped for a terminal: 1 = start. Run on one CCD: k of its CPU
   threads (bench_ccd_cpus), label "CCD 1"; k 0 = the whole CPU */
static int ask_bench_ccd(const char *cmd, const bench_ask *a, int k, const char *label)
{
    char title[200], body[2048], what[2400];
    size_t i, k2 = 0, col = strlen(cmd) + 16, last = 0;   /* the first line starts after "cmd: not started - " */
    if (bench_ask_text(a, title, sizeof title, body, sizeof body) < 0) return 1;   /* nothing would run: the run says so */
    if (a->kind == BA_BENCH && k > 0) srs_runon_ask_fix(a->mode, a->secs, k, label, body, sizeof body);
    for (i = 0; body[i] && k2 + 2 < sizeof what; i++) {   /* wrap at about 100 columns on spaces */
        what[k2] = body[i];
        if (body[i] == '\n') col = last = 0;
        else if (body[i] == ' ') last = k2;
        if (++col > 100 && last && what[last] == ' ') { what[last] = '\n'; col = k2 - last; last = 0; }
        k2++;
    }
    what[k2] = 0;
    return ask_start(cmd, what);
}

/* ask with the shared benchmark question (bench_ask_text), wrapped for a terminal: 1 = start */
static int ask_bench(const char *cmd, const bench_ask *a) { return ask_bench_ccd(cmd, a, 0, NULL); }

/* bench MODE [--seconds S] [--run-on all|ccd0|ccd1] | ipi [--cpus N] [--rounds R] | latency [--max MB] - explicit runs
   only; asks first unless --yes */
static int cmd_bench(int argc, char **argv)
{
    srs_out o;
    bench_ask q;
    bench_cpu_cfg cfg;
    const char *cmd = argv[1], *mode = NULL, *runon = NULL;
    double secs = 1;
    long mb = 256;
    int i, m, yes = 0, cpus = 0, rounds = 20000;
    memset(&q, 0, sizeof q);
    bench_cpu_cfg_default(&cfg);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = (!strcmp(cmd, "bench") && (!strcmp(a, "--seconds") || !strcmp(a, "--run-on"))) ||
                   (!strcmp(cmd, "ipi") && (!strcmp(a, "--cpus") || !strcmp(a, "--rounds"))) ||
                   (!strcmp(cmd, "latency") && !strcmp(a, "--max"));
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts(!strcmp(cmd, "bench") ? "usage: sysreport-search bench {ac,as,dd,dw,ec,ep,lc,lp,pc,pp} [--seconds S] [--run-on all|ccd0|ccd1] [--yes]\n"
                 "  --run-on: the whole CPU (all, the default) or one CCD of an AMD CPU with two CCDs (ccd0 / ccd1);\n"
                 "  only the benchmark's own threads are kept on that CCD while it runs" :
                 !strcmp(cmd, "ipi") ? "usage: sysreport-search ipi [--cpus N] [--rounds R] [--yes]" :
                 "usage: sysreport-search latency [--max MB] [--yes]\n"
                 "  times random memory reads by block size, on 4 KiB pages and then on 2 MiB pages;\n"
                 "  --max MB = the largest block (1..4096, default 256)");
            help_risk();
            return 0;
        }
        if (!strcmp(a, "--yes") || !strcmp(a, "-y")) { yes = 1; continue; }
        if (need && !v) { fprintf(stderr, "%s: %s needs a value\n", cmd, a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--seconds") && need) secs = opt_num(v);
        else if (!strcmp(a, "--run-on") && need) runon = v;
        else if (!strcmp(a, "--cpus") && need) cpus = atoi(v);
        else if (!strcmp(a, "--rounds") && need) rounds = atoi(v);
        else if (!strcmp(a, "--max") && need) mb = atol(v);
        else if (!strcmp(cmd, "bench") && !mode && a[0] != '-') mode = a;
        else { fprintf(stderr, "%s: unknown option '%s'\n", cmd, a); return 2; }
    }
    if (!strcmp(cmd, "bench")) {
        if (!mode) return usage_error("bench {ac,as,dd,dw,ec,ep,lc,lp,pc,pp} [--seconds S]");
        if (secs < 0.1 || secs > 60) return usage_error("--seconds must be 0.1..60");
        if (runon && cli_run_on("bench", runon, &cfg.ccd)) return 2;
        for (m = 0; m < BM_COUNT; m++)
            if (!strcmp(mode, bench_mode_id((bench_mode)m) + 10)) {
                int k = 0, ccpu[BURN_MAXCPU];
                char label[48], why[256];
                q.kind = BA_BENCH; q.mode = m; q.secs = secs;
                /* Run on one CCD: the engine's own check, before the question (it says why and starts nothing: exit 1, as the
                   run itself would refuse it) */
                if (cfg.ccd != X3D_RUN_ALL && (k = bench_ccd_cpus(cfg.ccd, ccpu, BURN_MAXCPU, label, sizeof label, why, sizeof why)) < 0) {
                    so_err(&o, why);
                    return 1;
                }
                if (!yes && !ask_bench_ccd("bench", &q, k, label)) return 2;
                return bench_run_cfg((bench_mode)m, secs, &cfg, &o) ? 1 : 0;   /* -1 refused (Run on, no E-cores), 1 stopped */
            }
        return usage_error("bench: unknown mode");
    }
    if (!strcmp(cmd, "ipi")) {
        q.kind = BA_IPI; q.cpus = cpus; q.rounds = rounds;
        if (!yes && !ask_bench("ipi", &q)) return 2;
        i = bench_ipi(cpus, rounds, &o);
        return i < 0 ? 2 : i ? 1 : 0;   /* -1: not started (one CPU: no pair) */
    }
    if (mb < 1 || mb > 4096) return usage_error("--max must be 1..4096 MB");
    q.kind = BA_LAT; q.max_mb = (double)mb;
    if (!yes && !ask_bench("latency", &q)) return 2;
    return bench_latency(mb * 1024 * 1024, &o) ? 1 : 0;
}

/* "1m" -> 1000000, "128k" -> 128000, "1e9" -> 10^9, plain numbers as they are; 0 = not a number */
static double parse_count(const char *s)
{
    char *e;
    double v = strtod(s, &e);
    if (e == s || v <= 0) return 0;
    if (*e == 'k' || *e == 'K') { v *= 1e3; e++; }
    else if (*e == 'm' || *e == 'M') { v *= 1e6; e++; }
    else if (*e == 'g' || *e == 'G') { v *= 1e9; e++; }
    if (*e == 'i' && e > s && strchr("kKmMgG", e[-1])) {   /* binary: 1ki = 1024, 1mi = 1,048,576 (SuperPi sizes) */
        v = v / (e[-1] == 'k' || e[-1] == 'K' ? 1e3 : e[-1] == 'm' || e[-1] == 'M' ? 1e6 : 1e9) *
            (e[-1] == 'k' || e[-1] == 'K' ? 1024.0 : e[-1] == 'm' || e[-1] == 'M' ? 1048576.0 : 1073741824.0);
        e++;
    }
    return *e ? 0 : v;
}

#include "bench_cachemem.h"

/* "a,b,c" -> bit mask over names[]; 0 and a message for an unknown word */
static int cm_parse_list(const char *opt, const char *v, const char *const *names, const int *bits, const char *valid, unsigned *mask)
{
    char w[32];
    while (*v) {
        size_t l = strcspn(v, ","), k;
        int found = 0;
        snprintf(w, sizeof w, "%.*s", (int)(l < sizeof w - 1 ? l : sizeof w - 1), v);
        for (k = 0; names[k]; k++) if (!strcmp(w, names[k])) { *mask |= 1u << bits[k]; found = 1; }
        if (l && !found) { fprintf(stderr, "cachemem: unknown %s value '%s' (valid: %s)\n", opt, w, valid); return 0; }
        v += l + (v[l] == ',');
    }
    if (!*mask) { fprintf(stderr, "cachemem: %s needs a value (valid: %s)\n", opt, valid); return 0; }
    return 1;
}

/* cachemem [options] - Cache & Memory benchmark; asks before it starts unless --yes */
static int cmd_cachemem(int argc, char **argv)
{
    srs_out o;
    cm_cfg c;
    unsigned lvmask = 0, temask = 0;
    int i, lv, te, yes = 0, rc, k = 0, ccpu[BURN_MAXCPU];
    const char *runon = NULL;
    char label[48] = "", why[256];
    so_text_init(&o, stdout);
    cm_cfg_default(&c);
    for (i = 2; i < argc; i++) {
        static const char *const lvn[] = { "mem", "l1", "l2", "l3", NULL }, *const ten[] = { "read", "write", "copy", "latency", "lat", NULL };
        static const int lvb[] = { CM_MEM, CM_L1, CM_L2, CM_L3 }, teb[] = { CM_READ, CM_WRITE, CM_COPY, CM_LAT, CM_LAT };
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--threads") || !strcmp(a, "--seconds") || !strcmp(a, "--mem-mib") || !strcmp(a, "--mem-write") ||
                   !strcmp(a, "--isa") || !strcmp(a, "--only") || !strcmp(a, "--tests") || !strcmp(a, "--run-on");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search cachemem [--threads N] [--seconds S] [--isa avx512|avx2|sse2] [--mem-mib M]\n"
                 "                                 [--only mem,l1,l2,l3] [--tests read,write,copy,latency] [--mib]\n"
                 "                                 [--mem-write auto|clzero|stream] [--run-on all|ccd0|ccd1] [--yes]\n"
                 "  --run-on: the whole CPU (all, the default) or one CCD of an AMD CPU with two CCDs (ccd0 / ccd1);\n"
                 "  only the benchmark's own threads are kept on that CCD while it runs (--threads is cut to its CPU threads)");
            help_risk();
            return 0;
        }
        if (need && !v) { fprintf(stderr, "cachemem: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--threads")) c.threads = atoi(v);
        else if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--mem-mib")) c.mem_mib = atol(v);
        else if (!strcmp(a, "--mib")) c.mb = 1048576.0;
        else if (!strcmp(a, "--run-on")) runon = v;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--mem-write")) {
            if (!strcmp(v, "stream")) c.mem_write = CM_MW_STREAM;
            else if (!strcmp(v, "clzero")) c.mem_write = CM_MW_CLZERO;
            else if (!strcmp(v, "auto")) c.mem_write = CM_MW_AUTO;
            else { fprintf(stderr, "cachemem: unknown --mem-write value '%s' (valid: auto, clzero, stream)\n", v); return 2; }
        } else if (!strcmp(a, "--isa")) {
            if (!strcmp(v, "avx512")) c.isa = CM_ISA_AVX512;
            else if (!strcmp(v, "avx2")) c.isa = CM_ISA_AVX2;
            else if (!strcmp(v, "sse2")) c.isa = CM_ISA_SSE2;
            else { fprintf(stderr, "cachemem: unknown --isa value '%s' (valid: avx512, avx2, sse2)\n", v); return 2; }
        } else if (!strcmp(a, "--only")) {
            if (!cm_parse_list("--only", v, lvn, lvb, "mem, l1, l2, l3", &lvmask)) return 2;
        } else if (!strcmp(a, "--tests")) {
            if (!cm_parse_list("--tests", v, ten, teb, "read, write, copy, latency (or lat)", &temask)) return 2;
        } else { fprintf(stderr, "cachemem: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 0.1 || c.seconds > 60) return usage_error("cachemem: --seconds must be 0.1..60");
    if (runon && cli_run_on("cachemem", runon, &c.ccd)) return 2;
    /* Run on one CCD: the engine's own check, before the question (it says why and starts nothing: exit 1, as the run would) */
    if (c.ccd != X3D_RUN_ALL && (k = bench_ccd_cpus(c.ccd, ccpu, BURN_MAXCPU, label, sizeof label, why, sizeof why)) < 0) {
        so_err(&o, why);
        return 1;
    }
    if (lvmask || temask) {
        if (!lvmask) lvmask = 0xF;
        if (!temask) temask = 0xF;
        for (lv = 0; lv < CM_NLEVEL; lv++)
            for (te = 0; te < CM_NTEST; te++)
                if ((lvmask >> lv & 1) && (temask >> te & 1)) c.run_mask |= 1u << (lv * CM_NTEST + te);
    }
    if (!cm_available()) { bench_cachemem(&c, &o, NULL); return 1; }
    if (!yes) {
        char ans[16];
        char load[120];
        int nt = c.threads > 0 && c.threads < k ? c.threads : k;
        if (k > 0) snprintf(load, sizeof load, "%d CPU thread%s of %s", nt, nt == 1 ? "" : "s", label);
        else snprintf(load, sizeof load, "every CPU thread");
        if (!isatty(0)) {
            fprintf(stderr, "cachemem: not started - it loads %s and the memory bus for about 20 s.\n"
                            "          Run it from a terminal to be asked, or pass --yes to start without asking.\n", load);
            return 2;
        }
        fprintf(stderr, "The Cache & Memory benchmark loads %s and the memory bus for about 20 seconds.\n"
                        "Close other programs (and other benchmarks) for accurate results. Start now? [y/N] ", load);
        fflush(stderr);
        if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { fprintf(stderr, "cachemem: not started\n"); return 2; }
    }
    rc = bench_cachemem(&c, &o, NULL);
    if (rc < 0) fprintf(stderr, "cachemem: could not allocate the test memory\n");   /* (2 = not started: Run on refused, said in o) */
    return rc == 0 ? 0 : 1;
}

/* memtest (4.0): the Memory Test; memtest_cli.c holds the command, the engine child is "--memtest-engine" (below) */
#include "memtest.h"
#include "memtest_engine.h"
#include "load_gate.h"   /* lg_blocked: the load block below (Task 11) */
static int cmd_memtest(int argc, char **argv) { return mtest_cli_main(argc, argv, g_risk, ask_start); }

/* 4.2: storage --slc can run up to 2 hours with nothing on the screen. A helper thread prints the engine's own stage text
   ("SLC cache test: 42.0 GB written, 1850 MB/s now") to stderr about every 10 s of real time. It only reads
   storage_stage(); it never touches stdout or the report, and the engine clears the stage before the report is printed. */
#include <errno.h>
#include <pthread.h>
#include <time.h>
typedef struct { pthread_mutex_t mu; pthread_cond_t cv; int stop; } slc_progress;
static void *slc_progress_main(void *p)
{
    slc_progress *g = p;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    pthread_mutex_lock(&g->mu);
    while (!g->stop) {
        char s[128];
        t.tv_sec += 10;
        while (!g->stop && pthread_cond_timedwait(&g->cv, &g->mu, &t) != ETIMEDOUT) { }
        if (g->stop) break;
        snprintf(s, sizeof s, "%.127s", storage_stage());   /* a copy at once: the engine flips two buffers */
        if (!strncmp(s, "SLC cache test:", 15)) fprintf(stderr, "%s\n", s);
    }
    pthread_mutex_unlock(&g->mu);
    return NULL;
}
static int slc_run_with_progress(const slc_cfg *sc, srs_out *o, char *why, size_t wn)
{
    slc_progress g;
    pthread_condattr_t ca;
    pthread_t th;
    int rc, on = 0;
    memset(&g, 0, sizeof g);
    if (!pthread_mutex_init(&g.mu, NULL)) {
        if (!pthread_condattr_init(&ca)) {
            if (!pthread_condattr_setclock(&ca, CLOCK_MONOTONIC) && !pthread_cond_init(&g.cv, &ca)) {
                on = !pthread_create(&th, NULL, slc_progress_main, &g);
                if (!on) pthread_cond_destroy(&g.cv);
            }
            pthread_condattr_destroy(&ca);
        }
        if (!on) pthread_mutex_destroy(&g.mu);
    }
    rc = bench_storage_slc(sc, o, NULL, why, wn);   /* no thread: the run goes on without progress lines */
    if (on) {
        pthread_mutex_lock(&g.mu);
        g.stop = 1;
        pthread_cond_signal(&g.cv);
        pthread_mutex_unlock(&g.mu);
        pthread_join(th, NULL);
        pthread_cond_destroy(&g.cv);
        pthread_mutex_destroy(&g.mu);
    }
    return rc;
}

/* storage --dir FOLDER ... - explicit runs only; asks first */
static int cmd_storage(int argc, char **argv)
{
    srs_out o;
    storage_cfg c;
    storage_where w;
    char why[300];
    int i, yes = 0, rc, slc = 0, speed_opt = 0;
    double slc_max = 0;
    memset(&c, 0, sizeof c);
    c.size_mb = 1024;
    c.secs = 5;
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--dir") || !strcmp(a, "--size") || !strcmp(a, "--seconds") || !strcmp(a, "--profile") || !strcmp(a, "--slc-max-gb");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search storage --dir FOLDER [--size MB] [--seconds S] [--profile standard|light] [--allow-usb] [--yes]\n"
                 "       sysreport-search storage --dir FOLDER --slc [--slc-max-gb N] [--allow-usb] [--yes]\n"
                 "  --slc: SLC cache size - one long write until the speed drops (tens of GB; keeps 5 % (20-50 GB) free;\n"
                 "         at most 512 GB, or N GB with --slc-max-gb 4..512)");
            help_risk();
            return 0;
        }
        if (need && !v) { fprintf(stderr, "storage: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--dir")) c.dir = v;
        else if (!strcmp(a, "--size")) { c.size_mb = opt_num(v); speed_opt = 1; }
        else if (!strcmp(a, "--seconds")) { c.secs = opt_num(v); speed_opt = 1; }
        else if (!strcmp(a, "--profile")) {
            speed_opt = 1;
            if (!strcmp(v, "light")) c.profile = 1;
            else if (!strcmp(v, "standard")) c.profile = 0;
            else return usage_error("storage: --profile is standard or light");
        } else if (!strcmp(a, "--slc")) slc = 1;
        else if (!strcmp(a, "--slc-max-gb")) {
            slc_max = opt_num(v);
            if (!(slc_max >= 4 && slc_max <= 512)) return usage_error("storage: --slc-max-gb must be 4..512 (GB)");
        } else if (!strcmp(a, "--allow-usb")) c.allow_usb = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else { fprintf(stderr, "storage: unknown option '%s'\n", a); return 2; }
    }
    if (!c.dir) return usage_error("storage: --dir FOLDER is required (a folder on the drive to test)");
    if (slc_max > 0 && !slc) return usage_error("storage: --slc-max-gb needs --slc");
    if (slc) {   /* 4.2: SLC cache size; its own checks (slc_ask_text / bench_storage_slc share them) */
        slc_cfg sc;
        if (speed_opt) return usage_error("storage: --slc does not take --size, --seconds or --profile");
        memset(&sc, 0, sizeof sc);
        sc.dir = c.dir;
        sc.max_gb = slc_max;
        sc.allow_usb = c.allow_usb;
        if (!yes) {
            char title[200], body[2400], ans[16];
            if (!slc_ask_text(&sc, title, sizeof title, body, sizeof body)) { fprintf(stderr, "storage: not started - %s\n", body); return 2; }
            if (!isatty(0)) { fprintf(stderr, "storage: not started - run it from a terminal to be asked, or pass --yes\n"); return 2; }
            fprintf(stderr, "%s\n\n%s\n\nStart now? [y/N] ", title, body);
            fflush(stderr);
            if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { fprintf(stderr, "storage: not started\n"); return 2; }
        }
        rc = slc_run_with_progress(&sc, &o, why, sizeof why);   /* a progress line on stderr about every 10 s */
        if (rc < 0 && why[0]) fprintf(stderr, "storage: %s%s\n", rc == -1 ? "not started - " : "", why);
        return rc == 0 ? 0 : rc == 1 ? 1 : rc == -1 ? 2 : 1;
    }
    if (c.size_mb < 16 || c.size_mb > 65536) return usage_error("storage: --size must be 16..65536 MB");
    if (c.secs < 0.5 || c.secs > 60) return usage_error("storage: --seconds must be 0.5..60");
    if (!storage_probe(c.dir, &w)) { fprintf(stderr, "storage: not started - %s\n", w.problem); return 2; }
    if (w.usb && !c.allow_usb) {
        fprintf(stderr, "storage: not started - %s is on a USB drive (%s). Pass --allow-usb to test it anyway.\n", w.folder, w.model);
        return 2;
    }
    if (!yes) {
        char ans[16];
        if (!isatty(0)) { fprintf(stderr, "storage: not started - run it from a terminal to be asked, or pass --yes\n"); return 2; }
        fprintf(stderr, "Storage benchmark on %s (%s, %s, file system %s).\n"
                        "It writes a new temporary test file of %.0f MB in %s and then reads and rewrites it\n"
                        "for %.0f s per test (6 tests). Existing files are not touched; the test file is removed at the end.\n"
                        "%sStart now? [y/N] ", w.model[0] ? w.model : w.disk, w.transport, w.folder, w.fstype, c.size_mb, w.folder, c.secs,
                w.rotational ? "This is a hard disk: the random tests will be slow and noisy. " : "");
        fflush(stderr);
        if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) { fprintf(stderr, "storage: not started\n"); return 2; }
    }
    rc = bench_storage(&c, &o, NULL, why, sizeof why);
    if (rc < 0 && why[0]) fprintf(stderr, "storage: %s\n", why);
    return rc == 0 ? 0 : rc == -1 ? 2 : 1;
}

#include "bench_os.h"

/* os-latency [options] - OS latency benchmark; light (one or two CPUs, about 6 s); asks first unless --yes */
static int cmd_os_latency(int argc, char **argv)
{
    srs_out o;
    os_cfg c;
    int i, rc, yes = 0;
    char what[400];
    os_cfg_default(&c);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--samples") || !strcmp(a, "--tick-seconds") || !strcmp(a, "--only");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search os-latency [--samples N] [--tick-seconds S]\n"
                 "                                   [--only syscall,switch,spawn,wake,timer,memory,files] [--yes]");
            help_risk();
            return 0;
        }
        if (need && !v) { fprintf(stderr, "os-latency: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--samples")) c.samples = atol(v);
        else if (!strcmp(a, "--tick-seconds")) c.jitter_secs = opt_num(v);
        else if (!strcmp(a, "--only")) {
            char buf[256], *t, *sp;
            snprintf(buf, sizeof buf, "%s", v);
            for (t = strtok_r(buf, ",", &sp); t; t = strtok_r(NULL, ",", &sp)) {
                int g;
                for (g = 0; g < OS_NGROUP && strcmp(t, os_group_id(g)); g++) ;
                if (g == OS_NGROUP) {
                    fprintf(stderr, "os-latency: unknown --only value '%s' (valid: syscall, switch, spawn, wake, timer, memory, files)\n", t);
                    return 2;
                }
                c.run_mask |= 1u << g;
            }
            if (!c.run_mask) return usage_error("os-latency: --only needs at least one test group");
        } else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else { fprintf(stderr, "os-latency: unknown option '%s'\n", a); return 2; }
    }
    if (c.samples < 100 || c.samples > 1000000) return usage_error("os-latency: --samples must be 100..1000000");
    if (c.jitter_secs < 0.1 || c.jitter_secs > 60) return usage_error("os-latency: --tick-seconds must be 0.1..60");
    if (!os_available()) { bench_os(&c, NULL, &o, NULL); return 2; }
    snprintf(what, sizeof what, "The OS latency benchmark times system calls, task switches, thread and program starts, wake-ups,\n"
             "timers, page faults and small-file operations for about %.0f s on one or two CPUs (light load).\n"
             "Nothing on the system is changed; the file test uses a temporary folder in ~/.cache/srs that is removed.",
             1 + 2.4 * (double)c.samples / 20000 + (!c.run_mask || (c.run_mask >> OS_G_TIMER & 1) ? c.jitter_secs : 0));
    if (!yes && !ask_start("os-latency", what)) return 2;
    rc = bench_os(&c, NULL, &o, NULL);
    return rc == 0 ? 0 : rc == 1 ? 1 : 2;
}

#include "bench_compute.h"

/* compute [options] - CPU Compute benchmark; asks first unless --yes */
static int cmd_compute(int argc, char **argv)
{
    srs_out o;
    cp_cfg c;
    int i, rc, yes = 0;
    char what[600];
    cp_cfg_default(&c);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--threads") || !strcmp(a, "--seconds") || !strcmp(a, "--tests") || !strcmp(a, "--code");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search compute [--threads N] [--seconds S]\n"
                 "                                [--tests sgemm,dgemm,fma-sp,fma-dp,fft-sp,fft-dp,nbody,mandelbrot,raytrace]\n"
                 "                                [--code auto|c|sse2|avx2|avx512] [--single | --all-threads-only] [--yes]\n"
                 "  --all-threads-only  skip the 1-thread pass (the GUI's All Cores): only the N-threads column, about half the time");
            help_risk();
            return 0;
        }
        if (need && !v) { fprintf(stderr, "compute: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--threads")) c.threads = atoi(v);
        else if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--single")) c.single_only = 1;
        else if (!strcmp(a, "--all-threads-only")) c.multi_only = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--code")) {
            int k;
            for (k = 0; k < CP_NISA && strcmp(v, cp_isa_id(k)); k++) ;
            if (k == CP_NISA) { fprintf(stderr, "compute: unknown --code value '%s' (valid: auto, c, sse2, avx2, avx512)\n", v); return 2; }
            c.isa = k;
        } else if (!strcmp(a, "--tests")) {
            char buf[256], *t, *sp;
            snprintf(buf, sizeof buf, "%s", v);
            for (t = strtok_r(buf, ",", &sp); t; t = strtok_r(NULL, ",", &sp)) {
                int k;
                for (k = 0; k < CP_NTEST && strcmp(t, cp_test_id[k]); k++) ;
                if (k == CP_NTEST) {
                    fprintf(stderr, "compute: unknown --tests value '%s' (valid: sgemm, dgemm, fma-sp, fma-dp, fft-sp, fft-dp, nbody, mandelbrot, raytrace)\n", t);
                    return 2;
                }
                c.run_mask |= 1u << k;
            }
            if (!c.run_mask) return usage_error("compute: --tests needs at least one test");
        } else { fprintf(stderr, "compute: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 0.1 || c.seconds > 60) return usage_error("compute: --seconds must be 0.1..60");
    if (c.threads < 0 || c.threads > BURN_MAXCPU) return usage_error("compute: --threads must be 1 or more (0 = all)");
    if (c.single_only && c.multi_only) return usage_error("compute: --single and --all-threads-only exclude each other");
    if (!cp_available()) { bench_compute(&c, &o, NULL); return 2; }
    snprintf(what, sizeof what, "CPU Compute runs matrix multiply, multiply-add, FFT, N-body, Mandelbrot and a ray tracer for about %.0f s,\n"
             "%s%s\nAn unstable overclock or undervolt can crash the PC under this load (--single keeps it light).",
             cp_estimate_seconds(&c), c.single_only ? "on one thread only." : c.multi_only ? "on all chosen threads at once only (the 1-thread pass is skipped): every CPU 100% busy."
             : "on one thread and then on all chosen threads at once: every CPU 100% busy.",
             cp_isa_best() == CP_ISA_AVX512 && (c.isa == CP_ISA_AUTO || c.isa == CP_ISA_AVX512) ? " It uses AVX-512, which draws a lot of power." : "");
    if (!yes && !ask_start("compute", what)) return 2;
    rc = bench_compute(&c, &o, NULL);
    if (rc == -1) fprintf(stderr, "compute: not started - Stress & Burnin is running, or out of memory\n");
    return rc == 0 ? 0 : rc == -1 ? 2 : 1;
}

#include "bench_work.h"

/* "a,b" -> bits over ids[0..n-1]; 0 and a message for an unknown word */
static int parse_ids(const char *cmd, const char *opt, const char *v, const char *const *ids, int n, unsigned *mask)
{
    char buf[256], *t, *sp;
    snprintf(buf, sizeof buf, "%s", v);
    for (t = strtok_r(buf, ",", &sp); t; t = strtok_r(NULL, ",", &sp)) {
        int k;
        for (k = 0; k < n && strcmp(t, ids[k]); k++) ;
        if (k == n) {
            int i;
            fprintf(stderr, "%s: unknown %s value '%s' (valid:", cmd, opt, t);
            for (i = 0; i < n; i++) fprintf(stderr, "%s %s", i ? "," : "", ids[i]);
            fprintf(stderr, ")\n");
            return 0;
        }
        *mask |= 1u << k;
    }
    if (!*mask) { fprintf(stderr, "%s: %s needs a value\n", cmd, opt); return 0; }
    return 1;
}

/* work [options] - Everyday work benchmark; asks first unless --yes */
static int cmd_work(int argc, char **argv)
{
    srs_out o;
    wk_cfg c;
    int i, rc, yes = 0;
    char what[600];
    wk_cfg_default(&c);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--threads") || !strcmp(a, "--seconds") || !strcmp(a, "--only") || !strcmp(a, "--libs") ||
                   !strcmp(a, "--part-kib");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            puts("usage: sysreport-search work [--threads N] [--seconds S] [--only compress,sort,hash,text,interp]\n"
                 "                             [--libs zlib,zstd,lz4,xz] [--single | --all-threads-only] [--part-kib K] [--yes]\n"
                 "  --all-threads-only  skip the 1-thread pass (the GUI's All Cores): only the N-threads column, about half the time");
            help_risk();
            return 0;
        }
        if (need && !v) { fprintf(stderr, "work: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--threads")) c.threads = atoi(v);
        else if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--part-kib")) c.part_kib = atol(v);
        else if (!strcmp(a, "--single")) c.single_only = 1;
        else if (!strcmp(a, "--all-threads-only")) c.multi_only = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--only")) { if (!parse_ids("work", "--only", v, wk_group_id, WK_NGROUP, &c.run_mask)) return 2; }
        else if (!strcmp(a, "--libs")) { if (!parse_ids("work", "--libs", v, wk_lib_id, WK_NLIB, &c.codec_mask)) return 2; }
        else { fprintf(stderr, "work: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 0.1 || c.seconds > 60) return usage_error("work: --seconds must be 0.1..60");
    if (c.part_kib < 64 || c.part_kib > 16384) return usage_error("work: --part-kib must be 64..16384");
    if (c.threads < 0 || c.threads > BURN_MAXCPU) return usage_error("work: --threads must be 1 or more (0 = all)");
    if (c.single_only && c.multi_only) return usage_error("work: --single and --all-threads-only exclude each other");
    if (!wk_available()) { bench_work(&c, &o, NULL); return 2; }
    snprintf(what, sizeof what, "Everyday work runs compression, sorting, checksum, text and interpreter tests for about %.0f s,\n"
             "%s\nThe test data is generated; none of your files are read or written (only the result is saved).",
             wk_estimate_seconds(&c), c.single_only ? "on one thread only." : c.multi_only ?
             "on all chosen threads at once only (the 1-thread pass is skipped): every CPU 100% busy, up to ~100 MB of memory per thread." :
             "on one thread and then on all chosen threads at once: every CPU 100% busy, up to ~100 MB of memory per thread.");
    if (!yes && !ask_start("work", what)) return 2;
    rc = bench_work(&c, &o, NULL);
    if (rc == -1) fprintf(stderr, "work: not started - Stress & Burnin or another run is active, or out of memory\n");
    return rc == 0 ? 0 : rc == -1 ? 2 : 1;
}

#include "bench_net.h"

/* net [--local] [--internet] ... - loopback by default; asks first; the internet part asks separately */
static int cmd_net(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search net [--local] [--internet] [--seconds S] [--streams N] [--samples N] [--max-mb MB] [-4|-6]\n"
        "                            [--server URL] [--hosts HOST[:PORT],...] [--yes] [--yes-internet]\n"
        "  --local         loopback TCP / UDP speed and round trip (the default; nothing leaves the computer)\n"
        "  --internet      DNS, connect, HTTPS, download and upload tests against speed.cloudflare.com\n"
        "  --yes           start the loopback test without asking\n"
        "  --yes-internet  start the internet test without asking (it uses up to ~4 x --max-mb MB of data)";
    srs_out o;
    net_cfg c;
    net_where w;
    char why[300], ask[2048], what[500];
    int i, yes = 0, yes_inet = 0, rc, chose = 0;
    net_cfg_default(&c);
    c.local = 0;
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--seconds") || !strcmp(a, "--streams") || !strcmp(a, "--samples") || !strcmp(a, "--max-mb") ||
                   !strcmp(a, "--server") || !strcmp(a, "--hosts");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); help_risk(); return 0; }
        if (need && !v) { fprintf(stderr, "net: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--local")) { c.local = 1; chose = 1; }
        else if (!strcmp(a, "--internet")) { c.internet = 1; chose = 1; }
        else if (!strcmp(a, "--seconds")) c.secs = opt_num(v);
        else if (!strcmp(a, "--streams")) c.streams = atoi(v);
        else if (!strcmp(a, "--samples")) c.samples = atoi(v);
        else if (!strcmp(a, "--max-mb")) c.max_mb = opt_num(v);
        else if (!strcmp(a, "--server")) c.server = v;
        else if (!strcmp(a, "--hosts")) c.hosts = v;
        else if (!strcmp(a, "-4")) c.ipv = 4;
        else if (!strcmp(a, "-6")) c.ipv = 6;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--yes-internet")) yes_inet = 1;
        else { fprintf(stderr, "net: unknown option '%s'\n", a); return 2; }
    }
    if (!chose) c.local = 1;   /* never the internet unless asked for */
    if (c.secs < 0.1 || c.secs > 60) return usage_error("net: --seconds must be 0.1..60");
    if (c.streams < 1 || c.streams > NET_MAX_STREAMS) return usage_error("net: --streams must be 1..32");
    if (c.samples < 1 || c.samples > 100) return usage_error("net: --samples must be 1..100");
    if (c.max_mb < 0) return usage_error("net: --max-mb must be 0 (no cap) or more");
    if (c.internet && !net_probe(&c, &w)) { fprintf(stderr, "net: internet test not started - %s\n", w.problem); return 2; }
    if (c.local) {
        snprintf(what, sizeof what, "The network test on this computer sends data between two programs on this PC (loopback, 127.0.0.1):\n"
                 "TCP speed with 1 and %d streams, UDP speed and loss, round trip time - about %.0f s, up to %d CPUs busy.\n"
                 "Nothing leaves the computer.%s", c.streams, 3 * c.secs + 2 * (c.secs < 1 ? c.secs : 1) + 1, c.streams + 1,
                 c.internet ? " (The internet test is asked about separately.)" : "");
        if (!yes && !ask_start("net", what)) return 2;
    }
    if (c.internet) {   /* its own question: --yes does not answer it */
        net_ask_text(&c, &w, ask, sizeof ask);
        fprintf(stderr, "%s\n", ask);   /* what it contacts and how much data, also with --yes-internet */
        if (!yes_inet) {
            char ans[16];
            if (!isatty(0)) {
                fprintf(stderr, "net: internet test not started - run it from a terminal to be asked, or pass --yes-internet\n");
                return 2;
            }
            fprintf(stderr, "Run the internet speed test now? [y/N] ");
            fflush(stderr);
            if (!fgets(ans, sizeof ans, stdin) || (ans[0] != 'y' && ans[0] != 'Y')) {
                fprintf(stderr, "net: internet test not started\n");
                if (!c.local) return 2;
                c.internet = 0;
            }
        }
    }
    why[0] = 0;
    rc = bench_net(&c, &o, NULL, why, sizeof why);
    if (rc < 0 && why[0]) fprintf(stderr, "net: %s\n", why);
    return rc == 0 ? 0 : rc == -1 ? 2 : 1;
}

#include "bench_gpu.h"

/* parse "--device N" for the GPU commands; -1 = default */
static int gpu_parse_device(const char *cmd, const char *v, int *dev)
{
    char *e;
    long n = strtol(v, &e, 10);
    if (*e || n < 0 || n >= GPU_MAXDEV) { fprintf(stderr, "%s: --device must be a number 0..%d (see --list)\n", cmd, GPU_MAXDEV - 1); return 0; }
    *dev = (int)n;
    return 1;
}

/* gpu [--device N] [--seconds S] [--only ...] [--mem-mib M] [--list] [--yes] - Vulkan compute benchmark; asks first */
static int cmd_gpu(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search gpu [--device N] [--seconds S] [--only fp32,fp16,fp16s,fp64,int32,read,write,copy,upload,download,latency]\n"
        "                            [--mem-mib M] [--list] [--yes]\n"
        "  --device N   the Vulkan device to test (number from --list; default: the first discrete GPU)\n"
        "  --seconds S  GPU time per test, 0.1..60 (default 1)\n"
        "  --only ...   run only these tests (comma-separated)\n"
        "  --mem-mib M  buffer size of the memory and transfer tests in MiB, 1..4096 (default: 256, less on small cards)\n"
        "  --list       list the Vulkan devices and exit (runs nothing on the GPU)\n"
        "  --yes        start without asking";
    srs_out o;
    gpu_cfg c;
    gpu_dev d[GPU_MAXDEV];
    char why[300], what[900];
    int i, yes = 0, list = 0, rc, n, k, ntests = 0;
    gpu_cfg_default(&c);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--device") || !strcmp(a, "--seconds") || !strcmp(a, "--only") || !strcmp(a, "--mem-mib");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); help_risk(); return 0; }
        if (need && !v) { fprintf(stderr, "gpu: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--device")) { if (!gpu_parse_device("gpu", v, &c.device)) return 2; }
        else if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--mem-mib")) c.mem_mib = opt_num(v);
        else if (!strcmp(a, "--list")) list = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--only")) {
            char buf[256], *t, *sp;
            snprintf(buf, sizeof buf, "%s", v);
            for (t = strtok_r(buf, ",", &sp); t; t = strtok_r(NULL, ",", &sp)) {
                for (k = 0; k < GT_N && strcmp(t, gpu_test_id[k]); k++) ;
                if (k == GT_N) {
                    fprintf(stderr, "gpu: unknown --only value '%s' (valid: fp32, fp16, fp16s, fp64, int32, read, write, copy, upload, download, latency)\n", t);
                    return 2;
                }
                c.tests |= 1u << k;
            }
            if (!c.tests) return usage_error("gpu: --only needs at least one test");
        } else { fprintf(stderr, "gpu: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 0.1 || c.seconds > 60) return usage_error("gpu: --seconds must be 0.1..60");
    if (c.mem_mib < 0 || c.mem_mib > 4096) return usage_error("gpu: --mem-mib must be 1..4096 (0 = auto)");
    gpu_quiet_layers();   /* main thread, before any Vulkan call: no overlays (MangoHud ...) in the run */
    if (getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1")) c.software_only = 1;
    n = gpu_list(d, GPU_MAXDEV, why, sizeof why);
    if (n < 0) { fprintf(stderr, "gpu: not available - %s\n", why); return 2; }
    if (list) {
        if (n == 0) printf("No Vulkan device found%s%s\n", why[0] ? ": " : "", why);
        for (i = 0; i < n; i++)
            printf("%d  %s  (%s, %.1f GB video memory%s%s)\n", i, d[i].name, d[i].type, d[i].vram_bytes / 1e9,
                   d[i].driver[0] ? ", " : "", d[i].driver);
        return 0;
    }
    if (n == 0) { fprintf(stderr, "gpu: not started - no Vulkan device found%s%s\n", why[0] ? ": " : "", why); return 2; }
    if (c.device >= n) { fprintf(stderr, "gpu: not started - there is no device %d (see --list)\n", c.device); return 2; }
    k = c.device >= 0 ? c.device : gpu_default_device(d, n);
    for (i = 0; i < GT_N; i++) if (!c.tests || (c.tests >> i & 1)) ntests++;
    snprintf(what, sizeof what, "GPU compute benchmark on %s: runs short GPU kernels and copies for about %.0f s\n"
             "(%d tests, %.1f s of GPU time each, in pieces of about 25 ms). The GPU works at full load while a test runs.\n"
             "An unstable GPU overclock or undervolt can crash the PC or the display driver under this load.",
             d[k].name, ntests * c.seconds * 1.5 + 2, ntests, c.seconds);
    if (!yes && !ask_start("gpu", what)) return 2;
    why[0] = 0;
    rc = bench_gpu(&c, &o, NULL, why, sizeof why);
    if (rc < 0 && why[0]) fprintf(stderr, "gpu: %s%s\n", rc == -1 ? "not started - " : "", why);
    return rc == 0 ? 0 : rc == -1 ? 2 : 1;
}

#include "bench_gpuburn.h"

static volatile int g_gpu_cancel;
static void on_int_gpu(int s) { (void)s; g_gpu_cancel = 1; }

/* "-" when the sensor is not available, else "47 C" */
static const char *gb_c(char *b, size_t n, double v, const char *unit)
{
    if (v < 0) snprintf(b, n, "-");
    else snprintf(b, n, "%.0f %s", v, unit);
    return b;
}

/* live line on a terminal, about twice a second (called on the thread that runs bench_gpuburn) */
static void gpuburn_live(const gpuburn_snap *s, void *ud)
{
    char t[24], j[24], p[24], c[24];
    long err = 0;
    int i;
    const gpuburn_dev *d = &s->dev[0];
    if (!s->ndev) return;   /* (ud != NULL: the VRAM pattern load, in GB/s and wrong values) */
    for (i = 0; i < s->ndev; i++) err += s->dev[i].errors;
    fprintf(stderr, ud ? "\r%5.0f / %.0f s  %s%s: %7.1f GB/s  %ld wrong value%s  edge %s  hotspot %s  %s  %s%s   " :
                         "\r%5.0f / %.0f s  %s%s: %7.1f GFLOPS  %ld error%s  edge %s  hotspot %s  %s  %s%s   ",
            s->elapsed, s->total, d->label, s->ndev > 1 ? " (+ more)" : "", d->gflops, err, err == 1 ? "" : "s",
            gb_c(t, sizeof t, d->now.edge_c, "C"), gb_c(j, sizeof j, d->now.junction_c, "C"),
            gb_c(p, sizeof p, d->now.power_w, "W"), gb_c(c, sizeof c, d->now.clock_mhz, "MHz"),
            d->no_temp ? "  (no temperature sensor: limit not active)" : "");
    fflush(stderr);
}

#include "kmsg_watch.h"
#include <time.h>

/* ---- gpu-burn --json / --json-live (2.6.0): one JSON object on stdout when the run is over (and one line every half
   second while it runs), and exit codes a program can act on. Without --json the command behaves as before. ---- */
enum { GBX_PASS = 0, GBX_STOPPED = 10, GBX_FAIL = 11, GBX_NOTSTARTED = 12, GBX_EARLY = 13, GBX_KERNEL = 14, GBX_TEMP = 15 };

static void gbj_str(FILE *f, const char *s) { srs_json_str(f, s); }   /* always valid JSON, see core.c */
/* "key":value, or null for a sensor the card does not have (-1) */
static void gbj_num(FILE *f, const char *key, double v, int prec)
{
    if (v < 0) fprintf(f, "\"%s\":null", key);
    else fprintf(f, "\"%s\":%.*f", key, prec, v);
}
static void gbj_max(FILE *f, const gpu_sensors *m)
{
    fputc('{', f);
    gbj_num(f, "edge_c", m->edge_c, 0); fputc(',', f);
    gbj_num(f, "junction_c", m->junction_c, 0); fputc(',', f);
    gbj_num(f, "power_w", m->power_w, 0); fputc(',', f);
    gbj_num(f, "clock_mhz", m->clock_mhz, 0);
    fputc('}', f);
}
/* the hottest / highest reading of every device of the run */
static void gbj_fold(gpu_sensors *m, const gpu_sensors *s)
{
    if (s->edge_c > m->edge_c) m->edge_c = s->edge_c;
    if (s->junction_c > m->junction_c) m->junction_c = s->junction_c;
    if (s->power_w > m->power_w) m->power_w = s->power_w;
    if (s->clock_mhz > m->clock_mhz) m->clock_mhz = s->clock_mhz;
    if (s->vddgfx_mv > m->vddgfx_mv) m->vddgfx_mv = s->vddgfx_mv;
}

typedef struct {
    int tty, live; double last; kw *k;
    int vram;           /* 3.0: the VRAM pattern load (the samples carry its bandwidth as gbs) */
    int nl;             /* the terminal's live line has been ended */
    int judged, kev;    /* --watch-kernel: the verdict was asked for; the kernel events of this run's card */
    int pulse;          /* 4.2.1: --pulse (the samples say "load" or "idle") */
    char ksum[300];
} gbj_ctx;

/* the run's callback, about four times a second: the terminal line, and with --json-live one JSON line every 0.5 s */
static void gpuburn_cb_cli(const gpuburn_snap *s, void *ud)
{
    gbj_ctx *x = ud;
    kw_poll(x->k);   /* --watch-kernel: read what the kernel wrote since the last call */
    if (x->tty) gpuburn_live(s, x->vram ? x : NULL);
    if (x->live && s->ndev && s->elapsed - x->last >= 0.5) {
        gpu_sensors m = { -1, -1, -1, -1, -1, -1, -1 };
        long err = 0, it = 0;
        double gf = 0;
        int i, idle = 0;
        x->last = s->elapsed;
        for (i = 0; i < s->ndev; i++) { err += s->dev[i].errors; it += s->dev[i].iterations; gf += s->dev[i].gflops; gbj_fold(&m, &s->dev[i].now); idle |= s->dev[i].pulse_idle; }
        if (x->vram) printf("{\"event\":\"sample\",\"t_s\":%.1f,\"planned_seconds\":%.0f,\"iterations\":%ld,\"errors\":%ld,\"gflops\":0.0,\"gbs\":%.1f,", s->elapsed, s->total, it, err, gf);
        else
        printf("{\"event\":\"sample\",\"t_s\":%.1f,\"planned_seconds\":%.0f,\"iterations\":%ld,\"errors\":%ld,\"gflops\":%.1f,", s->elapsed, s->total, it, err, gf);
        gbj_num(stdout, "edge_c", m.edge_c, 0); putchar(',');
        gbj_num(stdout, "junction_c", m.junction_c, 0); putchar(',');
        gbj_num(stdout, "power_w", m.power_w, 0); putchar(',');
        gbj_num(stdout, "clock_mhz", m.clock_mhz, 0); putchar(',');
        gbj_num(stdout, "vddgfx_mv", m.vddgfx_mv, 0);   /* 4.2.1: the core voltage (null = not reported) */
        if (x->pulse) printf(",\"pulse\":\"%s\"", idle ? "idle" : "load");   /* 4.2.1, --pulse: which part of the pulse */
        puts("}");
        fflush(stdout);
    }
}

/* --watch-kernel: the engine asks this when the load has ended and before it saves the report and the history line.
   The seconds after the load ends are a known moment for hangs (the clocks change), so the log is watched a little
   longer; then: 1 and the summary when the kernel reported trouble with this run's card (the run is a failure). */
static int gpuburn_kernel_verdict(void *ud, int rc, const char *pci, char *msg, size_t n)
{
    gbj_ctx *x = ud;
    /* (tests: a shorter wait - only in a test, SRS_TESTING=1, as every other seam; RTM review L84: a search's step test
       inherits the environment, and this changed every step's watch after the load) */
    double tail = kw_tail_s();
    int ticks = rc == -1 ? 0 : (int)(tail * 10);        /* nothing ran: nothing to wait for */
    if (!x->k) return 0;
    if (x->tty && !x->nl) { fputc('\n', stderr); x->nl = 1; }
    g_gpu_cancel = 0;                                   /* Ctrl+C now ends the wait */
    if (ticks > 0 && x->tty) fprintf(stderr, "gpu-burn: watching the kernel log for %.0f more seconds (Ctrl+C skips it)\n", tail);
    while (ticks-- > 0 && !g_gpu_cancel) { struct timespec ts = { 0, 100000000L }; nanosleep(&ts, NULL); kw_poll(x->k); }
    kw_poll(x->k);
    x->judged = 1;
    /* uncapped: another card's flood of lines cannot hide this card's. Only reset lines count (RTM review M27): a program's
       lost GPU context from an earlier reset ("Failed to initialize parser") is listed, not this run's failure */
    x->kev = (int)kw_count_card_resets(x->k, pci);
    kw_summary(x->k, pci, x->ksum, sizeof x->ksum);
    if (kw_lost(x->k) > 0)   /* (F8: said plainly; a search's own reader gives such a step no verdict) */
        fprintf(stderr, "gpu-burn: note - %ld kernel-log line%s lost (the log overran the watch, or it could not be read): a GPU reset among "
                        "them would not have been seen\n", kw_lost(x->k), kw_lost(x->k) == 1 ? "" : "s");
    if (x->kev) {
        fprintf(stderr, "gpu-burn: FAIL - %s\n", x->ksum);
        kw_print_card(stderr, x->k, pci);   /* (kmsg_watch.c: unit-tested) */
        snprintf(msg, n, "%s", x->ksum);
        return 1;
    }
    /* 3.0 RTM final fixes (F8, the assistant's call queued for the owner): a run that would have passed while the watch lost
       lines is no clean PASS - it ends without a verdict (exit 13 with --json, "end":"incomplete"; 1 without) */
    if (kw_lost(x->k) > 0 && rc == 0) {
        snprintf(msg, n, "kernel log lines were lost - a GPU fault could have been missed (%ld line%s)", kw_lost(x->k), kw_lost(x->k) == 1 ? "" : "s");
        return 2;
    }
    return 0;
}

/* the exit code of a --json run, from what the engine said */
static int gbj_exit(const gpuburn_result *r)
{
    switch (r->rc) {
    case 0: return GBX_PASS;
    case 1: return GBX_STOPPED;
    case 2: return GBX_FAIL;
    case -1: return GBX_NOTSTARTED;
    default: return r->end == GBE_TEMP ? GBX_TEMP : r->end == GBE_NOTSTARTED ? GBX_NOTSTARTED : GBX_EARLY;
    }
}

/* watch: 0 = --watch-kernel not given, 1 = watched, -1 = asked for but the kernel log cannot be read (note says so) */
static void gbj_result(const gpuburn_cfg *c, const gpuburn_result *r, int code, const char *reason, int watch, const kw *k, const char *note)
{
    static const char *const endw[] = { "completed", "stopped", "compute-errors", "not-started", "temperature-limit", "no-answer", "device-lost", "runtime-error",
                                        "incomplete" };
    static const char *const statew[] = { "running", "done", "stopped", "ended-early", "failed" };
    const char *res = code == GBX_PASS ? "pass" : code == GBX_STOPPED ? "stopped" : code == GBX_NOTSTARTED ? "not-started" :
                      code == GBX_EARLY || code == GBX_TEMP ? "ended-early" : "fail";   /* fail: wrong results, or a reset in the kernel log */
    gpu_sensors m = { -1, -1, -1, -1, -1, -1, -1 };
    long err = 0, it = 0;
    double gf = 0;
    int i, be = r->backend >= 0 ? r->backend : c->backend;
    FILE *f = stdout;
    for (i = 0; i < r->snap.ndev; i++) { err += r->snap.dev[i].errors; it += r->snap.dev[i].iterations; gf += r->snap.dev[i].gflops_avg; gbj_fold(&m, &r->snap.dev[i].max); }
    fprintf(f, "{\"tool\":\"srs gpu-burn\",\"version\":\"%s\",\"result\":\"%s\",\"exit\":%d,\"reason\":", SRS_VERSION, res, code);
    gbj_str(f, reason);
    fprintf(f, ",\"end\":\"%s\",\"backend\":", endw[r->end >= 0 && r->end <= GBE_INCOMPLETE ? r->end : GBE_RUNTIME]);
    if (be >= 0 && be < GB_N) gbj_str(f, gb_id[be]); else fputs("null", f);
    fputs(",\"device\":", f);
    if (r->snap.ndev) gbj_str(f, r->snap.dev[0].device); else fputs("null", f);
    fputs(",\"pci\":", f);
    if (r->pci[0]) gbj_str(f, r->pci); else if (c->device_pci[0]) gbj_str(f, c->device_pci); else fputs("null", f);
    if (c->load == GPUBURN_LOAD_VRAM) {   /* 3.0: the VRAM pattern load: wrong values read back, the fill, the bandwidth probe */
        const gpuburn_dev *d0 = r->snap.ndev ? &r->snap.dev[0] : NULL;
        fprintf(f, ",\"load\":\"vram\",\"seconds\":%.1f,\"planned_seconds\":%.0f,\"limit_c\":%.0f,\"iterations\":%ld,\"errors\":%ld,\"gflops_avg\":0.0,"
                "\"pattern_gbs_avg\":%.1f,\"fill_mb\":%.0f,\"fill_parts\":%d,", r->snap.elapsed, c->seconds, c->limit_c, it, err, gf, d0 ? d0->fill_mb : 0,
                d0 ? d0->fill_parts : 0);
        /* 3.0 phase 9 triple check: whole passes over the fill and the closing check (a pass needs both), the first device's */
        fprintf(f, "\"passes\":%ld,\"closing_check\":%s,", d0 ? d0->passes : 0, d0 && d0->closing ? "true" : "false");
        /* 3.0 RTM L57: a graphics card with less than 1 GiB filled: only part of its video memory was tested */
        fprintf(f, "\"partial_fill\":%s,", d0 && d0->partial ? "true" : "false");
        if (d0 && d0->bw > 0 && r->snap.ndev == 1) fprintf(f, "\"bandwidth_gbs\":%.2f,\"probe_mb\":%d,\"probe_runs\":%d,\"probe_reps\":%d,\"max\":", d0->bw, d0->probe_mb, d0->probe_runs, d0->probe_reps);
        else fputs("\"bandwidth_gbs\":null,\"max\":", f);   /* (no probe, or several GPUs: their bandwidths are per device below) */
    } else
    fprintf(f, ",\"seconds\":%.1f,\"planned_seconds\":%.0f,\"precision\":\"%s\",\"limit_c\":%.0f,\"iterations\":%ld,\"errors\":%ld,\"gflops_avg\":%.1f,\"max\":",
            r->snap.elapsed, c->seconds, c->prec == GP_FP64 ? "fp64" : "fp32", c->limit_c, it, err, gf);
    gbj_max(f, &m);
    fputs(",\"devices\":[", f);
    for (i = 0; i < r->snap.ndev; i++) {
        const gpuburn_dev *d = &r->snap.dev[i];
        fputs(i ? ",{\"device\":" : "{\"device\":", f);
        gbj_str(f, d->device);
        fprintf(f, ",\"state\":\"%s\",\"iterations\":%ld,\"errors\":%ld,\"gflops_avg\":%.1f,\"matrix\":%d,\"temperature_limit_active\":%s,\"max\":",
                d->not_started ? "not-started" : statew[d->state >= 0 && d->state <= GBS_FAILED ? d->state : GBS_ABORTED], d->iterations, d->errors,
                c->load == GPUBURN_LOAD_VRAM ? 0.0 : d->gflops_avg, d->n, d->no_temp ? "false" : "true");   /* (the VRAM load: its speed is GB/s, below) */
        gbj_max(f, &d->max);
        if (c->load == GPUBURN_LOAD_VRAM) {
            fprintf(f, ",\"pattern_gbs_avg\":%.1f,\"passes\":%ld,\"closing_check\":%s,\"fill_mb\":%.0f,\"partial_fill\":%s,", d->gflops_avg, d->passes,
                    d->closing ? "true" : "false", d->fill_mb, d->partial ? "true" : "false");
            gbj_num(f, "bandwidth_gbs", d->bw, 2);
        }
        fputs(",\"note\":", f);
        gbj_str(f, d->note);
        fputc('}', f);
    }
    fprintf(f, "],\"kernel_watch\":\"%s\"", watch > 0 ? "on" : watch < 0 ? "unreadable" : "off");
    if (watch < 0) { fputs(",\"kernel_watch_note\":", f); gbj_str(f, note); }
    if (watch) {
        const kw_event *ev;
        const char *const *other;
        const char *set = r->pcis[0] ? r->pcis : r->pci;   /* (All GPUs: every device of the run, F16) */
        int n = kw_events(k, &ev), no = kw_others(k, &other), first = 1, elsewhere = (int)(kw_count_all(k) - kw_count_card(k, set));
        fputs(",\"kernel_events\":[", f);
        for (i = 0; i < n; i++) {
            if (!kw_event_for(&ev[i], set)) continue;   /* another card's trouble is not this run's (counted, uncapped, above) */
            fprintf(f, "%s{\"t_s\":%.1f,\"kind\":\"%s\",\"pci\":", first ? "" : ",", ev[i].t_s, ev[i].kind);
            first = 0;
            if (ev[i].pci[0]) gbj_str(f, ev[i].pci); else fputs("null", f);
            if (ev[i].detail[0]) { fputs(",\"detail\":", f); gbj_str(f, ev[i].detail); }
            if (ev[i].process[0]) { fputs(",\"process\":", f); gbj_str(f, ev[i].process); }
            if (!strncmp(ev[i].kind, "gpu-reset", 9)) fprintf(f, ",\"vram_lost\":%s", ev[i].vram_lost ? "true" : "false");
            fputs(",\"text\":", f);
            gbj_str(f, ev[i].text);
            fputc('}', f);
        }
        /* (3.0 Codex review run 3 F8: kernel lines the watch lost - the log overran it, or it could not be read) */
        fprintf(f, "],\"kernel_events_other_cards\":%d,\"kernel_records_lost\":%ld,\"kernel_other\":[", elsewhere, kw_lost(k));
        for (i = 0; i < no; i++) { if (i) fputc(',', f); gbj_str(f, other[i]); }
        fputc(']', f);
    }
    fputs("}\n", f);
    fflush(f);
}

/* a PCI address as the kernel writes it (0000:03:00.0), lower case in out: 1 ok */
static int pci_addr_ok(const char *v, char *out, size_t n)
{
    static const char shape[] = "hhhh:hh:hh.d";
    size_t i;
    if (strlen(v) != sizeof shape - 1 || n < sizeof shape) return 0;
    for (i = 0; shape[i]; i++) {
        char ch = v[i];
        if (shape[i] == 'h') { if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) return 0; }
        else if (shape[i] == 'd') { if (ch < '0' || ch > '7') return 0; }
        else if (ch != shape[i]) return 0;
        out[i] = ch >= 'A' && ch <= 'F' ? (char)(ch + 32) : ch;
    }
    out[i] = 0;
    return 1;
}

/* gpu-burn [--seconds N] [--backend ...] [--device N|all] [--pci ADDR] [--fp32|--fp64] [--limit C] [--list] [--yes]
            [--json] [--json-live] [--watch-kernel] */
static int cmd_gpu_burn(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search gpu-burn [--seconds N] [--backend vulkan|hip|cuda|opencl|auto] [--device N|all | --pci ADDR]\n"
        "                                 [--fp32|--fp64] [--load compute|vram] [--probe-reps N] [--limit C]\n"
        "                                 [--accept-high-limit] [--mem-limit C] [--pulse ON:OFF] [--list] [--yes] [--json] [--json-live]\n"
        "                                 [--watch-kernel]\n"
        "  --seconds N   how long, 1..86400 (default 60)\n"
        "  --backend B   vulkan, hip (ROCm), cuda, opencl or auto (default: Vulkan when it has a GPU)\n"
        "  --device N    the device number of that back end (see --list), or all (default: the first)\n"
        "  --pci ADDR    the GPU at this PCI address (as in 0000:03:00.0) instead of a device number\n"
        "  --fp32/--fp64 the precision of the matrix multiplications (default fp32)\n"
        "  --load L      compute (default): repeated matrix multiplications, every result compared;\n"
        "                vram: VRAM pattern (checked) - most of the free video memory is filled with changing\n"
        "                patterns, every value is read back and compared (it stops at the first wrong value:\n"
        "                FAIL; a pass needs one whole pass over the fill and a closing check of every part),\n"
        "                then a bandwidth probe (timed runs of copies, the median). Vulkan only\n"
        "  --probe-reps N  --load vram: copies in each timed run of the bandwidth probe, 1..256 (default:\n"
        "                worked out from the first copy; SRS Burner's VRAM search keeps it the same in every step)\n"
        "  --limit C     stop when the GPU reaches this temperature in C, 50..100 (default 100;\n"
        "                hotspot / junction when the card reports it, else edge; --load vram: the memory's\n"
        "                own sensor too); up to 110 with\n"
        "  --accept-high-limit  (above 100 C many GPUs are already at or near their own maximum)\n"
        "  --mem-limit C --load vram: stop at this memory temperature instead of --limit, 50..--limit\n"
        "                (SRS Burner's VRAM search sets it to the memory's own critical temperature minus 5 C)\n"
        "  --pulse ON:OFF  a pulsed load (compute only): ON seconds of full load, then OFF seconds idle, again and\n"
        "                again (1..30 each, as in 2:2), so the GPU goes through many sudden changes from idle to full\n"
        "                load; --seconds counts the idle parts too. Every check and stop goes on in the idle parts\n"
        "  --list        list the devices of each installed back end and exit (starts each runtime;\n"
        "                runs no work on a GPU). On a PC with an RDNA4 card ROCm's HIP and CUDA through ZLUDA\n"
        "                are not started for the list without --allow-rocm-rdna4\n"
        "  --yes         start without asking\n"
        "  --allow-rocm-rdna4  carry on with ROCm (HIP and OpenCL) on an RDNA4 card: it has hung the GPU on the\n"
        "                author's PC before (a full GPU reset: the screen goes black for a moment, video memory is lost), so\n"
        "                without this flag the run is refused (exit 2) and nothing is opened on it; --skip-rocm-rdna4 leaves\n"
        "                ROCm out on that card: another OpenCL platform's entry, or else the Vulkan back end, runs on it (the\n"
        "                report says so).\n"
        "                The earlier names --allow-rocm-opencl-rdna4 / --skip-rocm-opencl-rdna4 still work\n"
        "  --json        for programs: print one JSON object on standard output when the run is over\n"
        "                (nothing else goes there) and use the exit codes below; needs --yes\n"
        "  --json-live   --json, plus one JSON line every half second while it runs\n"
        "  --watch-kernel  also watch the kernel log (/dev/kmsg, read only) during the run and for 5 s after it:\n"
        "                a GPU reset or a ring timeout there fails the run, even when it hit another program\n"
        "                (the desktop) and the test's own numbers were right; kernel-log lines it lost (the log\n"
        "                overran it) leave a run that would have passed without a verdict\n"
        "GPU Burnin never changes clocks, voltages or fans. Ctrl+C stops it.\n"
        "Exit codes: 0 PASS, 1 stopped / compute errors / ended early / no verdict, 2 not started or a wrong option.\n"
        "With --json: 0 PASS, 10 stopped, 11 FAIL (compute errors, or wrong values read back from video memory),\n"
        "12 could not start, 13 ended early or no verdict (the GPU did not answer, device lost, runtime error;\n"
        "--load vram: too short to read every part back; the set-up took more than half of --seconds; --watch-kernel:\n"
        "kernel-log lines lost), 14 a GPU reset\n"
        "or ring timeout in the kernel log (--watch-kernel), 15 ended early at the temperature limit (or a temperature sensor\n"
        "stopped answering); 2 a wrong option.";
    srs_out o;
    gpuburn_cfg c;
    gpuburn_result res;
    gbj_ctx jx = { 0 };
    char why[1000], what[1200], dev[300], bk[80], kwhy[300] = "", ksum[300] = "";
    int i, yes = 0, list = 0, rc, hot = 0, json = 0, dev_set = 0, watch = 0, kev = 0;
    gpuburn_cfg_default(&c);
    memset(&res, 0, sizeof res);
    res.backend = -1;
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--seconds") || !strcmp(a, "--backend") || !strcmp(a, "--device") || !strcmp(a, "--limit") ||
                   !strcmp(a, "--limit-c") || !strcmp(a, "--pci") || !strcmp(a, "--load") || !strcmp(a, "--probe-reps") || !strcmp(a, "--mem-limit") ||
                   !strcmp(a, "--pulse");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); help_risk(); return 0; }
        if (need && !v) { fprintf(stderr, "gpu-burn: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--pulse")) {   /* 4.2.1: the pulsed load (burner_pulse.h) */
            int on, off;
            if (!bpl_parse(v, &on, &off)) { fprintf(stderr, "gpu-burn: --pulse needs ON:OFF in whole seconds, %d..%d each (as in 2:2; got '%s')\n", BPL_MIN_S, BPL_MAX_S, v); return 2; }
            c.pulse_on_s = on; c.pulse_off_s = off; jx.pulse = 1;
        }
        else if (!strcmp(a, "--limit") || !strcmp(a, "--limit-c")) c.limit_c = opt_num(v);
        else if (!strcmp(a, "--mem-limit")) c.mem_limit_c = opt_num(v);
        else if (!strcmp(a, "--fp32")) c.prec = GP_FP32;
        else if (!strcmp(a, "--fp64")) c.prec = GP_FP64;
        else if (!strcmp(a, "--load")) {   /* 3.0: the VRAM pattern load */
            if (!strcmp(v, "compute")) c.load = GPUBURN_LOAD_COMPUTE;
            else if (!strcmp(v, "vram")) c.load = GPUBURN_LOAD_VRAM;
            else { fprintf(stderr, "gpu-burn: unknown --load '%s' (valid: compute, vram)\n", v); return 2; }
        }
        else if (!strcmp(a, "--probe-reps")) {   /* 3.0 phase 9 triple check: the VRAM search keeps its probe the same in every step */
            char *e;
            long n = strtol(v, &e, 10);
            if (e == v || *e || n < 1 || n > GPU_BURN_PROBE_REPS_MAX) { fprintf(stderr, "gpu-burn: --probe-reps must be 1..%d\n", GPU_BURN_PROBE_REPS_MAX); return 2; }
            c.probe_reps = (int)n;
        }
        else if (!strcmp(a, "--list")) list = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (gb_rocm_flag(a) >= 0) gb_rocm_choice_set(gb_rocm_flag(a));   /* 4.0: --allow- / --skip-rocm-rdna4 (and the pre-release -opencl- names) */
        else if (!strcmp(a, "--accept-high-limit")) hot = 1;
        else if (!strcmp(a, "--json")) json = 1;
        else if (!strcmp(a, "--json-live")) json = jx.live = 1;
        else if (!strcmp(a, "--watch-kernel")) watch = 1;
        else if (!strcmp(a, "--pci")) {
            if (!pci_addr_ok(v, c.device_pci, sizeof c.device_pci)) { fprintf(stderr, "gpu-burn: --pci needs a PCI address such as 0000:03:00.0 (got '%s')\n", v); return 2; }
        } else if (!strcmp(a, "--device")) {
            dev_set = 1;
            if (!strcmp(v, "all")) c.device = GPUBURN_ALL;
            else if (!gpu_parse_device("gpu-burn", v, &c.device)) return 2;
        } else if (!strcmp(a, "--backend")) {
            int k;
            if (!strcmp(v, "auto")) c.backend = GPUBURN_AUTO;
            else {
                for (k = 0; k < GB_N && strcmp(v, gb_id[k]); k++) ;
                if (k == GB_N) { fprintf(stderr, "gpu-burn: unknown --backend '%s' (valid: vulkan, hip, cuda, opencl, auto)\n", v); return 2; }
                c.backend = k;
            }
        } else { fprintf(stderr, "gpu-burn: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 1 || c.seconds > 86400) return usage_error("gpu-burn: --seconds must be 1..86400");
    if (!limit_ok("gpu-burn", c.limit_c, hot)) return 2;
    if (c.mem_limit_c != 0 && !(c.mem_limit_c >= 50 && c.mem_limit_c <= c.limit_c))
        return usage_error("gpu-burn: --mem-limit must be 50 .. the --limit (C)");
    if (c.device_pci[0] && dev_set) return usage_error("gpu-burn: --pci and --device do not go together (both name the GPU)");
    if (json && list) return usage_error("gpu-burn: --json and --list do not go together");
    if (json && !yes) return usage_error("gpu-burn: --json runs with no question, so it needs --yes (that counts as agreeing)");
    if (c.load == GPUBURN_LOAD_VRAM) {   /* the VRAM pattern load is built for the Vulkan back end only */
        if (c.backend == GPUBURN_AUTO) c.backend = GB_VULKAN;
        if (c.backend != GB_VULKAN) return usage_error("gpu-burn: --load vram runs on the Vulkan back end only (--backend vulkan or auto)");
        if (c.prec == GP_FP64) return usage_error("gpu-burn: --fp64 belongs to the compute load (the VRAM pattern load has no precision)");
        jx.vram = 1;
        if (jx.pulse) return usage_error("gpu-burn: --pulse belongs to the compute load (the VRAM pattern load has its own passes)");
    } else if (c.probe_reps) return usage_error("gpu-burn: --probe-reps belongs to the VRAM pattern load (--load vram)");
    gpu_quiet_layers();
    if (getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1")) c.software_only = 1;
    if (getenv("SRS_TEST_GB_NMAX")) c.n_max = atoi(getenv("SRS_TEST_GB_NMAX"));   /* tests: small matrices on lavapipe */
    if (list) {
        for (i = 0; i < GB_N; i++) {
            gb_info l[GB_LISTMAX];
            int n, k;
            if (c.backend != GPUBURN_AUTO && c.backend != i) continue;
            n = gpuburn_list(i, l, GB_LISTMAX, why, sizeof why);
            printf("%s:", gb_name[i]);
            if (n < 0) { printf(" %s\n", why); continue; }
            if (n == 0) { printf(" no device%s%s\n", why[0] ? " - " : "", why); continue; }
            putchar('\n');
            for (k = 0; k < n; k++)
                printf("  %d  %s  (%s, %s%s%s)%s\n", k, l[k].device, l[k].label, l[k].kind, l[k].runtime[0] ? ", " : "", l[k].runtime,
                       !l[k].rocm_rdna4 ? "" : gb_rocm_choice() == GB_ROCM_ALLOW ? "  - ROCm on RDNA4: allowed (your choice)"
                       : gb_rocm_choice() == GB_ROCM_AVOID ? "  - ROCm on RDNA4: skipped (your choice)" : "  - ROCm on RDNA4: asked before use");
                /* (fix round 4: ROCm's OpenCL names are listed, no context; fix round 5, M-3: the suffix says what the run would do) */
        }
        return 0;
    }
    /* name the device without starting a HIP / CUDA / OpenCL runtime before the user said yes:
       only the Vulkan device list (no work is sent) is read here */
    snprintf(bk, sizeof bk, "%s", c.backend == GPUBURN_AUTO ? "Vulkan (or the first back end that has a GPU)" : gb_name[c.backend]);
    if (c.device == GPUBURN_ALL) snprintf(dev, sizeof dev, "every GPU of that back end");
    else if (c.device >= 0) snprintf(dev, sizeof dev, "device %d", c.device);
    else if (c.device_pci[0]) snprintf(dev, sizeof dev, "the GPU at PCI %s", c.device_pci);
    else snprintf(dev, sizeof dev, "the first GPU");
    if (c.backend == GB_VULKAN || c.backend == GPUBURN_AUTO) {
        gpu_dev d[GPU_MAXDEV];
        int n = gpu_list(d, GPU_MAXDEV, why, sizeof why);
        int k, gpu = -1;
        char nostart[400] = "";
        for (k = 0; k < n; k++) if (d[k].dtype != GPU_CPU) { gpu = k; break; }   /* the default skips software renderers */
        if (n > 0 && c.device >= 0 && c.device < n) snprintf(dev, sizeof dev, "%.250s", d[c.device].name);
        else if (n > 0 && c.device == -1 && !c.device_pci[0] && (gpu >= 0 || c.software_only)) snprintf(dev, sizeof dev, "%.250s", d[gpu >= 0 ? gpu : 0].name);
        if (n > 0 && gpu < 0 && !c.software_only && c.backend == GB_VULKAN)
            snprintf(nostart, sizeof nostart, "Vulkan lists no GPU, only %.200s (a software renderer, which GPU Burnin does not burn)", d[0].name);
        else if (n <= 0 && c.backend == GB_VULKAN) snprintf(nostart, sizeof nostart, "no Vulkan device: %.200s", why[0] ? why : "none found");
        if (nostart[0]) {
            fprintf(stderr, "gpu-burn: not started - %s\n", nostart);
            if (!json) return 2;
            res.rc = -1;
            res.end = GBE_NOTSTARTED;
            gbj_result(&c, &res, GBX_NOTSTARTED, nostart, 0, NULL, "");
            return GBX_NOTSTARTED;
        }
    }
    if (c.load == GPUBURN_LOAD_VRAM)
        snprintf(what, sizeof what,
                 "GPU Burnin's VRAM pattern load on %s via %s for %.0f s: fills most of the free video memory with changing\n"
                 "patterns (70 %% of what the driver reports free; half of the video memory when the driver gives no free figure;\n"
                 "an integrated GPU at most 512 MiB), reads every value back and compares it (it stops at the first wrong\n"
                 "value: FAIL), then measures the bandwidth (high load and heat on the memory; other programs that need video\n"
                 "memory meanwhile, the desktop too, can become slow, stutter or fail).\n"
                 "It stops by itself at %.0f C (hotspot or edge, and the memory's own sensor when the card has one), on a driver\n"
                 "error, when the GPU stops answering, or on Ctrl+C.\n"
                 "It never changes clocks, voltages or fans. A bad memory overclock can crash the PC under this load,\n"
                 "and a weak power supply or poor cooling can make it shut down.",
                 dev, bk, c.seconds, c.limit_c);
    else
    snprintf(what, sizeof what,
             "GPU Burnin on %s via %s for %.0f s: keeps the GPU fully busy with large %s matrix multiplications\n"
             "(high power draw and heat; the fans will speed up) and counts compute errors.\n"
             "It stops by itself at %.0f C, on a driver error, when the GPU stops answering, or on Ctrl+C.\n"
             "It never changes clocks, voltages or fans. A bad GPU overclock or undervolt can crash the PC under this load,\n"
             "and a weak power supply or poor cooling can make it shut down.",
             dev, bk, c.seconds, c.prec == GP_FP64 ? "FP64" : "FP32", c.limit_c);
    if (!yes && !ask_start("gpu-burn", what)) return 2;
    jx.tty = isatty(2);
    if (watch && !(jx.k = kw_open(kwhy, sizeof kwhy))) {   /* said plainly: never a silent "nothing seen" */
        watch = -1;
        fprintf(stderr, "gpu-burn: %s\n", kwhy);
    }
    if (jx.tty || jx.live || jx.k) { c.cb = gpuburn_cb_cli; c.ud = &jx; }
    c.res = &res;
    signal(SIGINT, on_int_gpu);
    if (json) signal(SIGTERM, on_int_gpu);   /* a program that ends the run gets its JSON and exit 10, not a dead child */
    why[0] = 0;
    if (jx.k) c.verdict = gpuburn_kernel_verdict;   /* asked before the report file and the history line are written */
    rc = bench_gpuburn(&c, json ? NULL : &o, &g_gpu_cancel, why, sizeof why);   /* --json: standard output is the JSON alone */
    if (rc == -1 && !json && rocm_cli_ask("gpu-burn")) { why[0] = 0; rc = bench_gpuburn(&c, &o, &g_gpu_cancel, why, sizeof why); }   /* 4.0: asked, then again with the answer */
    if (jx.tty && !jx.nl) fputc('\n', stderr);
    if (jx.k && !jx.judged) {   /* nothing ran (not started): no wait, but what the log said so far still counts */
        kw_poll(jx.k);
        jx.kev = (int)kw_count_card_resets(jx.k, res.pcis[0] ? res.pcis : res.pci);
        kw_summary(jx.k, res.pcis[0] ? res.pcis : res.pci, jx.ksum, sizeof jx.ksum);
        if (jx.kev) fprintf(stderr, "gpu-burn: FAIL - %s\n", jx.ksum);
    }
    kev = jx.kev;
    snprintf(ksum, sizeof ksum, "%s", jx.ksum);
    signal(SIGINT, SIG_DFL);
    if (json) signal(SIGTERM, SIG_DFL);
    if (rc < 0 && why[0]) fprintf(stderr, "gpu-burn: %s%s\n", rc == -1 ? "not started - " : "ended early - ", why);
    else if (rc >= 0 && why[0]) fprintf(stderr, "gpu-burn: note - %s\n", why);   /* All GPUs: a card that could not start */
    if (c.backend == GB_CUDA) cuda_toolkit_hint();
    if (json) {
        /* a reset seen in the kernel log makes the run a failure whatever the test itself said; wrong results stay
           exit 11 (the more exact finding), and the kernel events are in the JSON either way */
        int code = gbj_exit(&res);
        if (kev && code != GBX_FAIL) code = GBX_KERNEL;
        gbj_result(&c, &res, code, code == GBX_KERNEL ? ksum : rc < 0 ? why : res.reason, watch, jx.k, kwhy);
        kw_close(jx.k);
        return code;
    }
    kw_close(jx.k);
    return rc == 0 ? (kev ? 1 : 0) : rc == -1 ? 2 : 1;
}

#include "gpu_tune.h"
#include "runenv.h"

#include <errno.h>
#include <fcntl.h>

/* a whole number for a plan option (an optional sign, digits, nothing else) */
static int plan_int(const char *opt, const char *s, long lo, long hi, int *out)
{
    char *e;
    long v;
    errno = 0;
    v = strtol(s, &e, 10);
    if (errno || e == s || *e || v < lo || v > hi) { fprintf(stderr, "burner plan: %s needs a whole number from %ld to %ld (got '%s')\n", opt, lo, hi, s); return 0; }
    *out = (int)v;
    return 1;
}

/* burner plan ...: what SRS's GPU service would write for these values (gtune_plan, burner_plan.c). Changes nothing. */
/* 3.0, NVIDIA (untested on real cards): --memory-offset MHZ, --clock-lock MIN:MAX, --clock-unlock. 1 = taken, 0 = not one of
   them, -1 = a wrong value (said) */
static int nv_opt(int argc, char **argv, int *i, bp_want *w, const char *cmd)
{
    const char *a = argv[*i];
    if (!strcmp(a, "--clock-unlock")) { w->unlock = 1; return 1; }
    if (strcmp(a, "--memory-offset") && strcmp(a, "--clock-lock")) return 0;
    if (*i + 1 >= argc) { fprintf(stderr, "burner %s: %s needs a value\n", cmd, a); return -1; }
    if (!strcmp(a, "--memory-offset")) { if (!plan_int(a, argv[++*i], -10000, 10000, &w->nvmem_off_mhz)) return -1; w->has_nvmem = 1; return 1; }
    {
        char *e, *e2;
        const char *v = argv[++*i];
        long lo = strtol(v, &e, 10), hi;
        if (e == v || *e != ':' || (hi = strtol(e + 1, &e2, 10), e2 == e + 1) || *e2 || lo < 1 || hi < 1 || lo > 100000 || hi > 100000) {
            fprintf(stderr, "burner %s: --clock-lock takes MIN:MAX in MHz, as in --clock-lock 210:2520 (got '%s')\n", cmd, v);
            return -1;
        }
        w->has_lock = 1; w->lock_min_mhz = (int)lo; w->lock_max_mhz = (int)hi;
    }
    return 1;
}
#define NV_ANY(w) ((w).has_nvmem || (w).has_lock || (w).unlock)

static int cmd_burner_plan(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner plan [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ]\n"
        "                                    [--power-limit W] [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock]\n"
        "                                    [--factory] [--override-lact] [--past-suggested-cap]\n"
        "                                    [--above-factory-power] [--wake] [--json]\n"
        "  --voltage-offset MV   the voltage offset (0 or less: an undervolt), as amdgpu's OverDrive takes it\n"
        "  --sclk-offset MHZ     the core clock offset (RDNA 4)\n"
        "  --mclk MHZ            the highest memory clock\n"
        "  --power-limit W       the power limit in watts\n"
        "  --memory-offset MHZ   NVIDIA (untested): the memory clock offset; --sclk-offset is the core clock offset there\n"
        "  --clock-lock MIN:MAX  NVIDIA (untested): lock the core clock between MIN and MAX MHz; --clock-unlock removes it\n"
        "  --factory             back to factory settings (no value with it)\n"
        "  --override-lact       as a request that says \"test anyway\" while LACT runs\n"
        "  --past-suggested-cap  as a request whose user confirmed a clock offset above the suggested cap (+500 MHz)\n"
        "  --above-factory-power as a request whose user confirmed a power limit above the factory limit\n"
        "  --pci ADDR            the card (default: the first card with tuning controls); --wake also reads a sleeping card\n"
        "                        (with --pci only that card is woken; without it every sleeping card)\n"
        "  --json                the plan as JSON\n"
        "It shows the writes SRS's GPU service (srs-burnerd) would make, in the service's own order (memory clock,\n"
        "core clock, voltage, commit, power limit last) and by the service's own checks, with the limits the service\n"
        "reports. NOTHING IS WRITTEN and nothing is sent to the service but two read requests.\n"
        "Exit codes: 0 the service would write this (or nothing needs writing), 1 it would refuse, 2 a wrong option or no card.";
    bp_want w;
    char pci[16] = "";
    int i, r, json = 0, wake = 0;
    memset(&w, 0, sizeof w);
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        else if (!strcmp(a, "--json") || !strcmp(a, "-J")) json = 1;
        else if (!strcmp(a, "--wake")) wake = 1;
        else if (!strcmp(a, "--factory")) w.reset = 1;
        else if (!strcmp(a, "--override-lact")) w.override_lact = 1;
        else if (!strcmp(a, "--past-suggested-cap")) w.past_suggested_cap = 1;
        else if (!strcmp(a, "--above-factory-power")) w.above_factory_power = 1;
        else if ((r = nv_opt(argc, argv, &i, &w, "plan"))) { if (r < 0) return 2; }
        else if (i + 1 >= argc && (!strcmp(a, "--pci") || !strcmp(a, "--voltage-offset") || !strcmp(a, "--sclk-offset") || !strcmp(a, "--mclk") || !strcmp(a, "--power-limit"))) {
            fprintf(stderr, "burner plan: %s needs a value\n", a); return 2;
        } else if (!strcmp(a, "--pci")) {
            if (!pci_addr_ok(argv[++i], pci, sizeof pci)) { fprintf(stderr, "burner plan: --pci needs a PCI address such as 0000:03:00.0 (got '%s')\n", argv[i]); return 2; }
        } else if (!strcmp(a, "--voltage-offset")) { if (!plan_int(a, argv[++i], -2000, 2000, &w.vo_mv)) return 2; w.has_vo = 1; }
        else if (!strcmp(a, "--sclk-offset")) { if (!plan_int(a, argv[++i], -10000, 10000, &w.sclk_off_mhz)) return 2; w.has_sclk = 1; }
        else if (!strcmp(a, "--mclk")) { if (!plan_int(a, argv[++i], 1, 100000, &w.mclk_max_mhz)) return 2; w.has_mclk = 1; }
        else if (!strcmp(a, "--power-limit")) { if (!plan_int(a, argv[++i], 1, 100000, &w.power_w)) return 2; w.has_power = 1; }
        else { fprintf(stderr, "burner plan: unknown option '%s'\n%s\n", a, usage); return 2; }
    }
    if (!w.reset && !w.has_vo && !w.has_sclk && !w.has_mclk && !w.has_power && !NV_ANY(w)) { fprintf(stderr, "burner plan: name a value to plan (or --factory)\n%s\n", usage); return 2; }
    if (w.reset && (w.has_vo || w.has_sclk || w.has_mclk || w.has_power || NV_ANY(w))) return usage_error("burner plan: --factory takes no values");
    if (w.has_lock && w.unlock) return usage_error("burner plan: --clock-lock or --clock-unlock, not both");
    return gtune_plan(stdout, json, pci, &w, wake);
}

#include "burner_agree.h"
#include "burner_warn.h"

/* ---- 3.0 phase 4: burner agree / apply / restore. The command line never writes to a card itself: it shows the same
   warnings as the window (burner_warn.c), asks on the terminal, and sends ONE request to srs-burnerd (gtune_send).
   Scripts pass --yes and, past a rated limit, --confirm WHAT=VALUE per item (power=350, clock=650, voltage=-120: the
   number the window makes the user type for that item); without a
   terminal and without those, nothing is sent. The user's one-time agreement must exist first (burner agree). */

/* a line typed on the terminal (stdin), without its newline; 0 = none (no terminal, or end of input) */
static int burner_ask(const char *prompt, char *out, size_t n)
{
    if (!isatty(0)) return 0;
    fputs(prompt, stdout);
    fflush(stdout);
    if (!fgets(out, (int)n, stdin)) return 0;
    out[strcspn(out, "\r\n")] = 0;
    return 1;
}

static void burner_print_agreement(void)
{
    const char *head, *t;
    char b[3000];
    int i;
    printf("%s  (SRS Burner agreement, version %d)\n\n", BURNER_AGREEMENT_TITLE, BURNER_AGREEMENT_VERSION);
    for (i = 0; (t = gtune_agreement_par(i, &head)); i++) {
        bw_list l;
        memset(&l, 0, sizeof l);
        l.n = 1;
        snprintf(l.it[0].title, sizeof l.it[0].title, "%s", head[0] ? head : "");
        snprintf(l.it[0].body, sizeof l.it[0].body, "%s", t);
        bw_text(&l, b, sizeof b, 100);
        fputs(head[0] ? b : b + strspn(b, " \n"), stdout);
    }
}

/* burner agree [--show | --withdraw] */
static int cmd_burner_agree(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner agree [--show | --withdraw]\n"
        "  (none)      show the GPU tuning agreement and accept it: type " BURNER_AGREEMENT_WORDS " (needs a terminal)\n"
        "  --show      only show it, and whether you have accepted it\n"
        "  --withdraw  take your acceptance back: SRS's window and command line offer no tuning controls again\n"
        "Accepting is stored for you (SRSDEF.ini \"GPU Tuning Agreement\"); the window's Unlock GPU tuning... does the same.\n"
        "SRS's GPU service also needs the administrator's acceptance once: pkexec /usr/lib/srs/srs-burnerd --setup " BURNER_ACCEPT_OPT "\n"
        "Exit codes: 0 accepted (or shown), 1 not accepted (other words typed), 2 no terminal or a wrong option.";
    char date[40], line[80], ctext[2400], res[1800];
    int show = 0, withdraw = 0, i, v;
    gtune_status *cst;
    gtune_conflicts confl;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        else if (!strcmp(argv[i], "--show")) show = 1;
        else if (!strcmp(argv[i], "--withdraw")) withdraw = 1;
        else { fprintf(stderr, "burner agree: unknown option '%s'\n%s\n", argv[i], usage); return 2; }
    }
    if (show && withdraw) return usage_error("burner agree: --show and --withdraw do not go together");
    v = gtune_agreement_get(date, sizeof date);
    if (withdraw) {
        if (gtune_agreement_withdraw()) { fprintf(stderr, "burner agree: SRSDEF.ini could not be written\n"); return 2; }
        puts("Your acceptance of the GPU tuning agreement is withdrawn: SRS offers no tuning controls until you accept it again.");
        return 0;
    }
    burner_print_agreement();
    /* (3.0, owner F4) the programs that conflict with SRS's GPU service: named here; their services are switched off only
       after I ACCEPT (one pkexec systemctl disable --now) */
    memset(&confl, 0, sizeof confl);
    if ((cst = calloc(1, sizeof *cst))) { gtune_read(cst, 0); gtune_conflicts_read(cst, &confl); free(cst); }
    gtune_conflicts_text(&confl, ctext, sizeof ctext);
    if (ctext[0]) printf("\nPROGRAMS THAT CONFLICT WITH GPU TUNING\n%s", ctext);
    if (show) {
        printf("\nYou have %s this agreement%s%s.\n", v ? "accepted" : "NOT accepted", v && date[0] ? " on " : "", v ? date : "");
        return 0;
    }
    if (v) {
        printf("\nYou accepted this agreement%s%s. Nothing to do (--withdraw takes it back).\n", date[0] ? " on " : "", date);
        if (confl.nunit) printf("To switch the programs above off: sudo systemctl disable --now %s (or Switch them off... on the SRS Burner "
                                "tab's Try a setting page).\n", confl.units);
        return 0;
    }
    if (!isatty(0)) {
        fprintf(stderr, "\nburner agree: not accepted - this needs a terminal, where you type " BURNER_AGREEMENT_WORDS ". Run\n"
                        "  sysreport-search burner agree\nin a terminal, or press Unlock GPU tuning... on the SRS Burner tab.\n");
        return 2;
    }
    if (!burner_ask("\nType " BURNER_AGREEMENT_WORDS " to accept (anything else: not accepted): ", line, sizeof line) || strcmp(line, BURNER_AGREEMENT_WORDS)) {
        puts("Not accepted. Nothing was changed.");
        return 1;
    }
    if (gtune_agreement_set()) { fprintf(stderr, "burner agree: SRSDEF.ini could not be written; not accepted\n"); return 2; }
    puts("Accepted. SRS's window and command line now offer GPU tuning (each change still shows its warning first).");
    if (confl.nunit) {   /* the agreement stays saved whatever this gives */
        printf("Switching off: systemctl disable --now %s (the administrator password is asked once)\n", confl.units);
        gtune_switch_off_run(&confl, res, sizeof res);
        printf("%s\n", res);
    }
    return 0;
}

/* 3.0: the expert pages (burner_expert.h; design 4.9 and 7.t item 2). "burner vrm" (= "burner expert vrm") prints the VRM
   page's large warning FIRST, every time, before anything else - also when the expert pages are off and it then refuses,
   and (3.0 phase 12 triple check) before --help, a wrong option, an extra word or a bad --pci is answered. If the warning
   cannot be written (a full disk, a closed output), nothing more is done: exit 3. All three pages only read; nothing here
   sends I2C or SMBus traffic, loads a module or starts a program */
#include "burner_expert.h"
static int burner_expert_run(int argc, char **argv, int first, const char *page);
static int cmd_burner_expert(int argc, char **argv, int first, const char *page)
{
    int rc, fd;
    /* a closed standard output or error (">&-"): put a read-only stand-in in its place, so that no file SRS opens later
       gets that number and the page's text in it; the writes then fail and are seen as failed */
    for (fd = 0; fd <= 2; fd++) if (fcntl(fd, F_GETFD) < 0 && errno == EBADF) {
        int n = open("/dev/null", O_RDONLY | O_CLOEXEC);
        if (n >= 0 && n != fd) { dup2(n, fd); close(n); }
    }
    rc = burner_expert_run(argc, argv, first, page);
    if (fflush(stdout) || ferror(stdout) || fflush(stderr) || ferror(stderr)) {
        if (!rc) rc = 3;
    }
    return rc;
}
/* the warning, first: --json sends it to standard error (stdout stays one JSON object). 0 = written */
static int expert_warn_first(int json)
{
    FILE *f = json ? stderr : stdout;
    be_warn_print(f);
    fputc('\n', f);
    if (fflush(f) || ferror(f)) return -1;
    if (json) { fflush(stdout); }
    return 0;
}
static int burner_expert_run(int argc, char **argv, int first, const char *page)
{
    static const char usage[] =
        "usage: sysreport-search burner expert [status | on | off]\n"
        "       sysreport-search burner expert vrm [--json]              (the same as: burner vrm)\n"
        "       sysreport-search burner expert clock-limits [--json]\n"
        "       sysreport-search burner expert power-details [--json] [--pci ADDR]\n"
        "  status         whether the expert GPU pages are on for you (the default command)\n"
        "  on             show the GPU tuning agreement again with one more paragraph about the expert pages, and turn\n"
        "                 them on: type " BURNER_AGREEMENT_WORDS " (needs a terminal); the window's Options > Show expert GPU pages\n"
        "                 does the same\n"
        "  off            turn the expert GPU pages off again\n"
        "  vrm            Power stages (VRM): detection only. It ALWAYS prints its large warning first, then the page\n"
        "  clock-limits   Exact clock floor / ceiling: whether the kernel has fpsflow's debugfs.patch (looks only)\n"
        "  power-details  Driver power details: which limit holds the card back, the power limits, temperatures and their\n"
        "                 limits, the full firmware readings (gpu_metrics); a sleeping card is not woken\n"
        "  --json         the page as one JSON object (vrm: the warning goes to standard error first, and is the object's\n"
        "                 first member)\n"
        "  --pci ADDR     power-details: only the card at this PCI address\n"
        "The three pages only read. They send no I2C or SMBus traffic, open no I2C device, load no kernel module, start no\n"
        "program and change nothing. They need the expert GPU pages turned on (burner expert on).\n"
        "With --json and the expert pages off, standard output gets one JSON object with \"error\": \"expert-pages-off\".\n"
        "Exit codes: 0 shown (or done), 1 not accepted (other words typed), 2 the expert pages are off, no terminal, a wrong\n"
        "option, no graphics card at --pci, or SRSDEF.ini could not be written (or is a link: SRS does not replace it), 3 the\n"
        "output could not be written (for example a full disk); vrm then shows nothing more.";
    char date[40], line[80], pci[16] = "";
    int i, json = 0, on;
    if (!page) {
        if (first < argc && argv[first][0] != '-') page = argv[first++];
        else page = "status";
    }
    for (i = first; i < argc; i++) if (!strcmp(argv[i], "--json") || !strcmp(argv[i], "-J")) json = 1;
    if (!strcmp(page, "vrm") && expert_warn_first(json)) return 3;   /* the warning FIRST (design 7.t item 2): before anything */
    for (i = first; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        else if (!strcmp(argv[i], "--json") || !strcmp(argv[i], "-J")) json = 1;
        else if (!strcmp(argv[i], "--pci") && !strcmp(page, "power-details")) {
            if (i + 1 >= argc) { fprintf(stderr, "burner expert: --pci needs a value\n"); return 2; }
            if (!pci_addr_ok(argv[++i], pci, sizeof pci)) { fprintf(stderr, "burner expert: --pci needs a PCI address such as 0000:03:00.0 (got '%s')\n", argv[i]); return 2; }
        } else { fprintf(stderr, "burner expert %s: unknown option '%s'\n%s\n", page, argv[i], usage); return 2; }
    }
    on = gtune_expert_get(date, sizeof date);
    if (!strcmp(page, "status")) {
        printf("The expert GPU pages are %s for you%s%s%s.\n", on ? "ON" : "OFF", on && date[0] ? " (since " : "", on ? date : "", on && date[0] ? ")" : "");
        if (on) printf("They are: burner vrm (Power stages, detection only; it shows a large warning first, every time),\n"
                       "burner expert clock-limits and burner expert power-details. All three only read.\n");
        else printf("Turn them on with: sysreport-search burner expert on (or Options > Show expert GPU pages in the window).\n");
        return 0;
    }
    if (!strcmp(page, "off")) {
        if (gtune_expert_withdraw()) { fprintf(stderr, "burner expert off: SRSDEF.ini could not be written\n"); return 2; }
        puts("The expert GPU pages are off.");
        return 0;
    }
    if (!strcmp(page, "on")) {
        const char *h, *t;
        if (on) {
            printf("The expert GPU pages are already on%s%s%s. Nothing to do (burner expert off turns them off).\n", date[0] ? " (since " : "",
                   date, date[0] ? ")" : "");
            return 0;
        }
        burner_print_agreement();
        t = be_expert_par(&h);
        {
            bw_list l;
            char b[3000];
            memset(&l, 0, sizeof l);
            l.n = 1;
            snprintf(l.it[0].title, sizeof l.it[0].title, "%s", h);
            snprintf(l.it[0].body, sizeof l.it[0].body, "%s", t);
            bw_text(&l, b, sizeof b, 100);
            fputs(b, stdout);
        }
        if (!isatty(0)) {
            fprintf(stderr, "\nburner expert on: not turned on - this needs a terminal, where you type " BURNER_AGREEMENT_WORDS ". Run\n"
                            "  sysreport-search burner expert on\nin a terminal, or use Options > Show expert GPU pages in the window.\n");
            return 2;
        }
        if (!burner_ask("\nType " BURNER_AGREEMENT_WORDS " to turn the expert GPU pages on (anything else: they stay off): ", line, sizeof line) ||
            strcmp(line, BURNER_AGREEMENT_WORDS)) {
            puts("Not accepted. The expert GPU pages stay off; nothing was changed.");
            return 1;
        }
        if (gtune_expert_set()) { fprintf(stderr, "burner expert on: SRSDEF.ini could not be written; they stay off\n"); return 2; }
        puts("The expert GPU pages are on: burner vrm, burner expert clock-limits and burner expert power-details (and the\n"
             "Expert pages row on the window's SRS Burner tab). They only read.");
        return 0;
    }
    if (strcmp(page, "vrm") && strcmp(page, "clock-limits") && strcmp(page, "power-details")) {
        fprintf(stderr, "burner expert: '%s' is not an expert command\n%s\n", page, usage);
        return 2;
    }
    if (!on) {
        fprintf(stderr, "burner %s%s: the expert GPU pages are off, so nothing is shown. Turn them on with\n"
                        "  sysreport-search burner expert on\nor Options > Show expert GPU pages in the window.\n",
                strcmp(page, "vrm") ? "expert " : "", page);
        if (json) {   /* standard output is still one JSON object (vrm: the warning its first member, as always) */
            if (!strcmp(page, "vrm")) be_vrm_json_off(stdout);
            else printf("{\"page\":\"%s\",\"expert_pages\":false,\"error\":\"expert-pages-off\",\"message\":\"The expert GPU pages are off, "
                          "so nothing is shown. Turn them on with: sysreport-search burner expert on\"}\n", page);
        }
        return 2;
    }
    {
        const char *root = be_root();
        srs_out o;
        so_text_init(&o, stdout);
        if (!strcmp(page, "vrm")) {
            be_vrm *v = calloc(1, sizeof *v);
            if (!v) return 2;
            be_vrm_read(root, v);
            if (json) be_vrm_json(stdout, v, 1); else be_vrm_render(&o, v);
            free(v);
        } else if (!strcmp(page, "clock-limits")) {
            be_clk *k = calloc(1, sizeof *k);
            if (!k) return 2;
            be_clk_read(root, NULL, k);
            if (json) be_clk_json(stdout, k); else be_clk_render(&o, k);
            free(k);
        } else {
            be_pwr *p = calloc(1, sizeof *p);
            if (!p) return 2;
            be_pwr_read(root, p);
            if (pci[0]) {   /* only that card */
                int j, m = 0;
                for (j = 0; j < p->ncards; j++) {
                    if (!strcasecmp(p->c[j].pci, pci)) { if (m != j) { be_pwr_card t = p->c[m]; p->c[m] = p->c[j]; p->c[j] = t; } m++; }
                }
                for (j = m; j < p->ncards; j++) { free(p->c[j].metrics); p->c[j].metrics = NULL; }
                if (!m) { fprintf(stderr, "burner expert power-details: no graphics card at PCI %s\n", pci); be_pwr_free(p); free(p); return 2; }
                p->ncards = m;
            }
            if (json) be_pwr_json(stdout, p); else be_pwr_render(&o, p);
            be_pwr_free(p);
            free(p);
        }
    }
    return 0;
}

static void burner_values(const int v[GTV_N], char *b, size_t n)
{
    char p[4][40];
    snprintf(p[0], sizeof p[0], v[GTV_VO] == GTN_NONE ? "-" : "%+d mV", v[GTV_VO]);
    snprintf(p[1], sizeof p[1], v[GTV_SCLK] == GTN_NONE ? "-" : "%+d MHz", v[GTV_SCLK]);
    snprintf(p[2], sizeof p[2], v[GTV_MCLK] == GTN_NONE ? "-" : "%d MHz", v[GTV_MCLK]);
    snprintf(p[3], sizeof p[3], v[GTV_POWER] == GTN_NONE ? "-" : "%d W", v[GTV_POWER]);
    snprintf(b, n, "voltage offset %s, core clock offset %s, memory clock %s, power limit %s", p[0], p[1], p[2], p[3]);
}

/* set by burner profile apply while it applies a CHECKED profile's own values: how they were checked (the warning says
   so instead of "not checked") */
static const char *g_change_checked;
/* ... and, for a checked profile whose "checked with" values the card does not have now, why it counts as not checked */
static char g_unchecked_why[400];
/* 3.0: burner profile apply --until-exit - the change is sent in a tuning session of its own, held while the game runs
   (begun right before the change; NULL = no session, as every other command) */
static gtune_session *g_until_sess;

/* the common part of apply / restore: warnings, LACT, typed confirmations, the last question, the request, the answer.
   confirm[]: what --confirm gave, "WHAT=VALUE" each (checked by burner_opt); an item takes only its own. Returns the
   command's exit code */
static int burner_change(gtune_status *st, int idx, bp_want *w, int yes, char confirm[][24], int nconfirm, const char *cmd, const char *what)
{
    const gtune_gpu *g = &st->gpu[idx];
    bw_list l;
    gtune_result r;
    char *txt, why[400], line[80], vals[300];
    int i, k, n, rc;
    if (srs_runenv_get()->sandbox && !gtune_can_write(st, idx, why, sizeof why)) {   /* first: no agreement asked for what cannot work */
        fprintf(stderr, "burner %s: nothing can be changed now: %s\nNothing was sent.\n", cmd, why);
        return 2;
    }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) {   /* design 4.3: asked here on a terminal, else refused */
        if (!isatty(0)) {
            fprintf(stderr, "burner %s: you have not accepted the GPU tuning agreement yet. Read it and accept it first (on a terminal):\n"
                            "  sysreport-search burner agree\nNothing was sent.\n", cmd);
            return 2;
        }
        burner_print_agreement();
        if (!burner_ask("\nType " BURNER_AGREEMENT_WORDS " to accept it and go on (anything else: nothing is sent): ", line, sizeof line) ||
            strcmp(line, BURNER_AGREEMENT_WORDS)) {
            puts("Not accepted. Nothing was sent.");
            return 2;
        }
        if (gtune_agreement_set()) { fprintf(stderr, "burner %s: SRSDEF.ini could not be written; nothing was sent\n", cmd); return 2; }
        puts("Accepted.\n");
    }
    if (!gtune_can_write(st, idx, why, sizeof why)) { fprintf(stderr, "burner %s: nothing can be changed now: %s\nNothing was sent.\n", cmd, why); return 2; }
    if (!strcmp(g->svc_session, "yours")) {   /* 3.0 phase 5: a window (or search) of this user holds the card's tuning session */
        fprintf(stderr, "burner %s: an SRS window (or a search) of yours holds a tuning session on this card, so only it may change the card\n"
                        "now - or one that closed unexpectedly a moment ago, whose start values SRS's GPU service puts back after\n"
                        "the quiet wait (about 35 s; longer while it cannot write them: LACT runs, the card sleeps, a GPU reset - at\n"
                        "most 1 hour; burner status shows it). Change it there, or close that window first. Nothing was sent.\n", cmd);
        return 2;
    }
    if (!w->reset) {   /* every named OverDrive value is sent, also one the card's file shows already: the file shows the
                          driver's STAGED table, which may never have been committed. Only an equal power limit is left out */
        bw_drop_equal_power(g, w);
        if (!w->has_vo && !w->has_sclk && !w->has_mclk && !w->has_power && !w->has_nvmem && !w->has_lock && !w->unlock) {
            printf("Nothing to change: the card already has this power limit (read from the card's firmware).\n");
            return 0;
        }
    }
    n = w->reset ? bw_factory_fan(g, st->lact.running, gtune_reset_keeps_fan(st, idx), &l) : bw_build(g, w, st->lact.running, &l);
    if (!w->reset && g_change_checked) bw_checked(&l, g_change_checked);   /* burner profile apply of a checked profile */
    else if (!w->reset && g_unchecked_why[0]) bw_unchecked_with(&l, g_unchecked_why);
    w->past_suggested_cap = l.past_cap;
    w->above_factory_power = l.above_factory;
    if (st->lact.running) {   /* LACT runs: a test only, asked for every change (--override-lact), and only if root allows it */
        if (!w->override_lact) {
            fprintf(stderr, "burner %s: LACT is running and controls this card. A change while it runs is a test only (LACT puts its own values\n"
                            "back at its next apply) and needs --override-lact. Nothing was sent.\n", cmd);
            return 2;
        }
        if (!l.lact_allowed) {
            fprintf(stderr, "burner %s: %s\nNothing was sent.\n", cmd, l.lact);
            return 2;
        }
    }
    /* first what the service would do, by its own checks: a change it would refuse is not sent */
    {
        FILE *mf;
        char *mb = NULL;
        size_t ml = 0;
        bp_want pw = *w;
        int prc = 2;
        if ((mf = open_memstream(&mb, &ml))) {
            prc = gtune_plan(mf, 0, g->pci, &pw, 0);
            fclose(mf);
            if (prc == 1) {   /* exit 2: nothing was sent (as every "nothing was sent" case) */
                fputs(mb, stdout);
                free(mb);
                printf("\nThe GPU service would refuse this change, so nothing was sent. Nothing was changed.\n");
                return 2;
            }
            free(mb);
        }
        if (prc) {   /* RTM review L32: the check could not be made (the card could not be read again, no memory): not sent */
            fprintf(stderr, "burner %s: the change could not be checked the way SRS's GPU service checks it (the card could not be read\n"
                            "again), so nothing was sent. Nothing was changed.\n", cmd);
            return 2;
        }
    }
    if (!(txt = malloc(32768))) return 2;
    bw_text(&l, txt, 32768, 100);
    printf("%s on %s (PCI %s):\n\n%s", what, g->name, g->pci, txt);
    free(txt);
    (void)n;
    for (i = 0; i < l.n; i++) {
        const bw_item *it = &l.it[i];
        const char *need = it->typed[0] ? it->typed : NULL;
        char tickv[24] = "";
        if (!need && it->tick[0]) {   /* a tick box in the window: here the value is typed */
            snprintf(tickv, sizeof tickv, "%d", w->vo_mv);
            need = tickv;
        }
        if (!need) continue;
        for (k = 0; k < nconfirm; k++) {   /* only a --confirm that names this item: power=, clock= or voltage= */
            size_t kl = strlen(it->key);
            bw_item t = *it;
            if (strncmp(confirm[k], it->key, kl) || confirm[k][kl] != '=') continue;
            snprintf(t.typed, sizeof t.typed, "%s", need);
            if (bw_typed_ok(&t, confirm[k] + kl + 1)) break;
        }
        if (k < nconfirm) continue;
        if (!isatty(0)) {
            fprintf(stderr, "\n%s: this needs --confirm %s=%s (the number the window makes you type for it). Nothing was sent.\n",
                    it->title, it->key, need);
            return 2;
        }
        if (it->typed_ask[0]) snprintf(why, sizeof why, "\n%s ", it->typed_ask);
        else snprintf(why, sizeof why, "\n%s. Type %s to confirm (anything else cancels): ", it->tick, need);
        {
            bw_item t = *it;
            snprintf(t.typed, sizeof t.typed, "%s", need);
            if (!burner_ask(why, line, sizeof line) || !bw_typed_ok(&t, line)) { puts("Cancelled. Nothing was sent."); return 2; }
        }
    }
    if (!yes) {
        if (!isatty(0)) { fprintf(stderr, "\nburner %s: not sent - run it in a terminal to be asked, or pass --yes. Nothing was changed.\n", cmd); return 2; }
        if (!burner_ask("\nSend this change to SRS's GPU service now? Type yes (anything else cancels): ", line, sizeof line) || strcmp(line, "yes")) {
            puts("Cancelled. Nothing was sent.");
            return 2;
        }
    }
    if (g_until_sess) {   /* --until-exit: a session of its own, so SRS's GPU service puts the start values back if this program dies */
        if (gtune_session_begin(st, idx, g_until_sess, 0, 0)) {
            printf("\nNot sent: SRS's GPU service did not open a tuning session: %s\n", g_until_sess->msg[0] ? g_until_sess->msg : "it gave no reason");
            return 1;
        }
    }
    /* one change, no session (a command is not there afterwards to keep one open) - except --until-exit's own */
    rc = gtune_send(st, idx, w, g_until_sess && g_until_sess->open ? g_until_sess->token : NULL, &r);
    if (rc == 0) {
        burner_values(r.after, vals, sizeof vals);
        printf("\nDone%s. The card reads: %s.\n", r.changed ? "" : " (nothing needed writing)", vals);
        if (r.note[0]) printf("The service notes: %s\n", r.note);
        if (r.changed && r.after[GTV_VO] != GTN_NONE && r.after[GTV_VO] < 0) printf("%s\n", bw_undervolt_readback());   /* (4.2.1) */
        printf("To undo: sysreport-search burner restore start (how it was) or restore stock (factory settings).\n");
        return 0;
    }
    printf("\n%s%s\n", r.unknown ? "NOT KNOWN whether the card changed: " : rc == 2 ? "Not sent: " : "The GPU service did not make the change: ",
           r.words[0] ? r.words : r.code);
    if (r.error[0]) printf("The service said: %s\n", r.error);
    if (r.partial) {   /* (3.0 phase 11 triple check) values and a lock: the values stayed, said plainly */
        size_t vl;
        burner_values(r.after, vals, sizeof vals);
        vl = strlen(vals);
        if (r.nv_after[0] != GTN_NONE && vl < sizeof vals) snprintf(vals + vl, sizeof vals - vl, ", memory clock offset %+d MHz", r.nv_after[0]);
        printf("The other values WERE changed and stay on the card: it reads %s. Only the clock lock was not set.\n", vals);
        printf("To undo: sysreport-search burner restore start (how it was) or restore stock (factory settings).\n");
    } else if (r.note[0]) printf("Also: %s.\n", r.note);
    return rc == 2 ? 2 : 1;
}

/* the options of apply / restore */
typedef struct { char pci[16]; int yes, override_lact, wake, nconfirm; char confirm[8][24]; } burner_opts;
static int burner_opt(int argc, char **argv, int *i, burner_opts *o, const char *cmd)
{
    const char *a = argv[*i];
    if (!strcmp(a, "--yes") || !strcmp(a, "-y")) o->yes = 1;
    else if (!strcmp(a, "--override-lact")) o->override_lact = 1;
    else if (!strcmp(a, "--wake")) {
        /* RTM review H1: a command that can send a change never takes --wake. Reading a sleeping card can wake it (on many
           kernels a read of its files resumes it), and the change would then go to a card that was asleep a moment ago:
           SRS never wakes a card to change it (as burner fan). The read-only commands keep it (status, plan, profile save,
           search forget-crash, which changes no card) */
        if (!strcmp(cmd, "apply") || !strcmp(cmd, "restore") || !strcmp(cmd, "profile apply")) {
            fprintf(stderr, "burner %s: --wake is not taken: SRS never wakes a card to change it. A card that is asleep (powered down to\n"
                            "save energy) is not changed; use it (or open GPU Top) so it wakes up, then try again. Nothing was sent.\n", cmd);
            return -1;
        }
        o->wake = 1;
    } else if (!strcmp(a, "--pci") || !strcmp(a, "--confirm")) {
        if (*i + 1 >= argc) { fprintf(stderr, "burner %s: %s needs a value\n", cmd, a); return -1; }
        if (!strcmp(a, "--pci")) {
            if (!pci_addr_ok(argv[++*i], o->pci, sizeof o->pci)) { fprintf(stderr, "burner %s: --pci needs a PCI address such as 0000:03:00.0\n", cmd); return -1; }
        } else {
            static const char *const whats[] = { "power", "clock", "voltage" };
            const char *v = argv[++*i], *eq = strchr(v, '=');
            size_t k, j;
            for (k = 0; eq && k < 3; k++) if ((size_t)(eq - v) == strlen(whats[k]) && !strncmp(v, whats[k], (size_t)(eq - v))) break;
            if (!eq || k == 3 || !eq[1] || strlen(v) >= sizeof o->confirm[0]) {
                fprintf(stderr, "burner %s: --confirm takes WHAT=VALUE for one item, as in --confirm power=350, --confirm clock=650 or\n"
                                "--confirm voltage=-120 (got '%s'); each number confirms only its own item\n", cmd, v);
                return -1;
            }
            for (j = 0; j < (size_t)o->nconfirm; j++)
                if (!strncmp(o->confirm[j], v, (size_t)(eq - v) + 1)) { fprintf(stderr, "burner %s: two --confirm for %.*s\n", cmd, (int)(eq - v), v); return -1; }
            if (o->nconfirm >= 8) { fprintf(stderr, "burner %s: too many --confirm\n", cmd); return -1; }
            snprintf(o->confirm[o->nconfirm++], sizeof o->confirm[0], "%s", v);
        }
    } else return 0;
    return 1;
}

static gtune_status *burner_card(const burner_opts *o, int *idx, const char *cmd)
{
    gtune_status *st = calloc(1, sizeof *st);
    if (!st) return NULL;
    gtune_read_pci(st, o->wake, o->pci);   /* --pci ADDR --wake wakes that card only */
    *idx = o->pci[0] ? gtune_find_pci(st, o->pci) : gtune_pick(st);
    if (*idx < 0) {
        fprintf(stderr, "burner %s: %s\n", cmd, o->pci[0] ? "no graphics card at that PCI address (see burner status --all)" :
                        st->testmode ? "test mode without a made-up /sys: nothing real is changed" : "no graphics card found");
        free(st);
        return NULL;
    }
    return st;
}

/* burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ] [--power-limit W] [--override-lact]
   [--confirm WHAT=VALUE]... [--yes] */
static int cmd_burner_apply(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner apply [--pci ADDR] [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ]\n"
        "                                     [--power-limit W] [--memory-offset MHZ] [--clock-lock MIN:MAX | --clock-unlock]\n"
        "                                     [--override-lact] [--confirm WHAT=VALUE]... [--yes]\n"
        "  --voltage-offset MV  the voltage offset (0 or less: an undervolt; never below the service's floor)\n"
        "  --sclk-offset MHZ    the core clock offset (RDNA 4)\n"
        "  --mclk MHZ           the highest memory clock\n"
        "  --power-limit W      the power limit in watts (never above the card's own maximum; on NVIDIA never above factory)\n"
        "  NVIDIA cards (UNTESTED - no NVIDIA card was ever used; please report what you see): --sclk-offset is the core\n"
        "  clock offset (above +150 MHz it asks for the typed number, never above +300 MHz), and\n"
        "  --memory-offset MHZ   the memory clock offset (never above +1000 MHz)\n"
        "  --clock-lock MIN:MAX  lock the core clock between MIN and MAX MHz (inside the clocks the card supports)\n"
        "  --clock-unlock        remove the core clock lock\n"
        "  --override-lact      while LACT runs: \"test anyway\" (only if the administrator allows it; LACT puts its own\n"
        "                       values back at its next apply)\n"
        "  --confirm WHAT=VALUE the typed confirmation past a rated limit, one per item: power=W when the new power\n"
        "                       limit is above the factory limit, clock=MHZ when the clock offset is above the suggested\n"
        "                       cap (+500 MHz), voltage=MV when the voltage offset is below your suggested floor. Each\n"
        "                       confirms only its own item. Without a terminal it is required; on a terminal SRS asks\n"
        "                       you to type it\n"
        "  --yes                do not ask the last question (\"send this change?\")\n"
        "  --pci ADDR           the card (default: the first card with tuning controls)\n"
        "It shows the same warning for every change as the window (what can be damaged, warranty, your responsibility,\n"
        "how to undo), checks the change the way SRS's GPU service will (a change it would refuse is not sent), asks,\n"
        "and then sends ONE request to srs-burnerd, which checks everything again and writes. SRS itself never writes\n"
        "to the card. Your one-time agreement comes first: on a terminal it is shown and you type I ACCEPT; without\n"
        "one, accept it before with: sysreport-search burner agree.\n"
        "Exit codes: 0 done (or nothing to change), 1 the service refused or the change failed (the reason in plain\n"
        "words), 2 nothing was sent (a wrong option, no agreement, no terminal, cancelled, no GPU service, or the\n"
        "service would refuse it: SRS checks first).";
    burner_opts o;
    bp_want w;
    gtune_status *st;
    int i, idx, rc, r;
    memset(&o, 0, sizeof o);
    memset(&w, 0, sizeof w);
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        if ((r = burner_opt(argc, argv, &i, &o, "apply")) < 0) return 2;
        if (r) continue;
        if ((r = nv_opt(argc, argv, &i, &w, "apply"))) { if (r < 0) return 2; continue; }
        if (i + 1 >= argc && (!strcmp(a, "--voltage-offset") || !strcmp(a, "--sclk-offset") || !strcmp(a, "--mclk") || !strcmp(a, "--power-limit"))) {
            fprintf(stderr, "burner apply: %s needs a value\n", a); return 2;
        } else if (!strcmp(a, "--voltage-offset")) { if (!plan_int(a, argv[++i], -2000, 2000, &w.vo_mv)) return 2; w.has_vo = 1; }
        else if (!strcmp(a, "--sclk-offset")) { if (!plan_int(a, argv[++i], -10000, 10000, &w.sclk_off_mhz)) return 2; w.has_sclk = 1; }
        else if (!strcmp(a, "--mclk")) { if (!plan_int(a, argv[++i], 1, 100000, &w.mclk_max_mhz)) return 2; w.has_mclk = 1; }
        else if (!strcmp(a, "--power-limit")) { if (!plan_int(a, argv[++i], 1, 100000, &w.power_w)) return 2; w.has_power = 1; }
        else { fprintf(stderr, "burner apply: unknown option '%s'\n%s\n", a, usage); return 2; }
    }
    if (!w.has_vo && !w.has_sclk && !w.has_mclk && !w.has_power && !NV_ANY(w)) { fprintf(stderr, "burner apply: name a value to change\n%s\n", usage); return 2; }
    if (w.has_lock && w.unlock) { fprintf(stderr, "burner apply: --clock-lock or --clock-unlock, not both\n"); return 2; }
    w.override_lact = o.override_lact;
    if (!(st = burner_card(&o, &idx, "apply"))) return 2;
    if (NV_ANY(w) && !gtune_is_nvidia(&st->gpu[idx])) {
        fprintf(stderr, "burner apply: --memory-offset, --clock-lock and --clock-unlock are NVIDIA settings; this card is not an NVIDIA card. Nothing was sent.\n");
        free(st);
        return 2;
    }
    rc = burner_change(st, idx, &w, o.yes, o.confirm, o.nconfirm, "apply", "Apply");
    free(st);
    return rc;
}

/* burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes] */
/* RTM review L33: restore start left a start value out (below SRS's floor, or an NVIDIA power limit above factory): the
   rest was put back, but the card is NOT on how it was - exit 1, said plainly, so a script does not read "done" */
static int restore_partly(void)
{
    printf("\nNot fully back: a start value SRS cannot write back was left out (see above), so the card is NOT on how it was.\n");
    return 1;
}

static int cmd_burner_restore(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner restore start|stock|lact [--pci ADDR] [--override-lact] [--confirm WHAT=VALUE]... [--yes]\n"
        "  start   Go back to how it was: the card's values right before SRS's first change since the PC started\n"
        "          (the same warnings and confirmations as apply; a value outside SRS's limits cannot be written back)\n"
        "  stock   Go back to factory settings (also: factory): the driver's own reset, then the factory power limit\n"
        "  lact    Go back to LACT's settings: runs LACT's own command as you (lact cli profile set -- NAME, NAME = the\n"
        "          profile LACT's file names as in force); only while LACT runs and names one (SRS never guesses a name).\n"
        "          SRS never edits LACT's file and never restarts its service\n"
        "  --override-lact, --confirm WHAT=VALUE, --yes, --pci ADDR: as for burner apply\n"
        "Exit codes: 0 done (or nothing to do), 1 refused or failed (also restore start: a start value SRS cannot write back\n"
        "was left out, so the card is NOT fully back on how it was), 2 nothing was sent (also: the service would refuse it).";
    burner_opts o;
    bp_want w;
    gtune_status *st;
    const char *mode;
    char line[80];
    int i, idx, rc, r;
    memset(&o, 0, sizeof o);
    memset(&w, 0, sizeof w);
    if (argc < 4 || !strcmp(argv[3], "--help") || !strcmp(argv[3], "-h")) { puts(usage); return argc < 4 ? 2 : 0; }
    mode = argv[3];
    if (strcmp(mode, "start") && strcmp(mode, "stock") && strcmp(mode, "factory") && strcmp(mode, "lact")) {
        fprintf(stderr, "burner restore: start, stock or lact, not '%s'\n%s\n", mode, usage);
        return 2;
    }
    for (i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        if ((r = burner_opt(argc, argv, &i, &o, "restore")) < 0) return 2;
        if (!r) { fprintf(stderr, "burner restore: unknown option '%s'\n%s\n", argv[i], usage); return 2; }
    }
    if (!(st = burner_card(&o, &idx, "restore"))) return 2;
    {   /* inside a sandbox: the sandbox reason first, for every mode (start, stock and lact; exit 2, nothing sent or run) */
        char why[400];
        if (srs_runenv_get()->sandbox && !gtune_can_write(st, idx, why, sizeof why)) {
            fprintf(stderr, "burner restore %s: nothing can be changed now: %s\nNothing was sent.\n", mode, why);
            free(st);
            return 2;
        }
    }
    w.override_lact = o.override_lact;
    if (!strcmp(mode, "lact")) {
        char out[2000];
        char why[400];
        if (!gtune_lact_can_reapply(st, why, sizeof why)) {
            fprintf(stderr, "burner restore lact: %s. Nothing was run.%s\n", why,
                    st->lact.running ? "" : " (restore stock goes back to factory settings.)");
            free(st);
            return 2;
        }
        printf("Go back to LACT's settings: SRS runs LACT's own command as you (lact cli profile set -- %s), so that LACT applies\n"
               "its profile \"%s\" again. SRS does not change LACT's file and does not restart LACT's service.\n", st->lact.profile, st->lact.profile);
        if (!o.yes && (!burner_ask("Type yes to go ahead (anything else cancels): ", line, sizeof line) || strcmp(line, "yes"))) {
            if (!isatty(0)) fprintf(stderr, "burner restore lact: not run - run it in a terminal to be asked, or pass --yes\n");
            else puts("Cancelled. Nothing was run.");
            free(st);
            return 2;
        }
        rc = gtune_lact_reapply(st, out, sizeof out);
        printf("%s%s\n", rc ? "LACT's command did not work: " : "Done: ", out);
        free(st);
        return rc ? 1 : 0;
    }
    if (!strcmp(mode, "start") && gtune_is_nvidia(&st->gpu[idx])) {   /* (3.0, NVIDIA) the values that differ, and SRS's clock lock */
        bp_want nw;
        char skipped[400];
        if (!gtune_nv_start_want(&st->gpu[idx], &nw, skipped, sizeof skipped)) {
            printf("SRS has not changed this card since the PC started, so there is no \"how it was\" to go back to.\n");
            free(st);
            return 0;
        }
        if (skipped[0]) printf("%s\n\n", skipped);
        if (!nw.has_sclk && !nw.has_nvmem && !nw.has_power && !nw.has_lock && !nw.unlock) {
            if (!skipped[0]) printf("The card is already as it was before SRS's first change since the PC started. Nothing to do.\n");
            free(st);
            return skipped[0] ? restore_partly() : 0;   /* (RTM review L33: not back, though nothing else needed writing) */
        }
        nw.override_lact = o.override_lact;
        rc = burner_change(st, idx, &nw, o.yes, o.confirm, o.nconfirm, "restore start", "Go back to how it was");
        free(st);
        return rc == 0 && skipped[0] ? restore_partly() : rc;
    }
    if (!strcmp(mode, "start")) {
        int v[GTV_N], skipped = 0;
        if (!gtune_start_get(&st->gpu[idx], v)) {
            printf("SRS has not changed this card since the PC started, so there is no \"how it was\" to go back to.\n");
            free(st);
            return 0;
        }
        {   /* a voltage below SRS's floor (another program's, such as LACT's -121 mV) cannot be written back: the rest is */
            const gtune_gpu *g = &st->gpu[idx];
            int floor = g->svc_floor_mv != GTN_NONE ? g->svc_floor_mv : BP_DEFAULT_FLOOR_MV;
            if (v[GTV_VO] != GTN_NONE && v[GTV_VO] < floor) {
                printf("The voltage offset was %+d mV, below SRS's floor (%+d mV): SRS cannot write it back. Use restore lact (if LACT set it)\n"
                       "or restore stock. The other values are put back.\n\n", v[GTV_VO], floor);
                skipped = 1;
            } else if (v[GTV_VO] != GTN_NONE) { w.has_vo = 1; w.vo_mv = v[GTV_VO]; }
        }
        if (v[GTV_SCLK] != GTN_NONE) { w.has_sclk = 1; w.sclk_off_mhz = v[GTV_SCLK]; }
        if (v[GTV_MCLK] != GTN_NONE) { w.has_mclk = 1; w.mclk_max_mhz = v[GTV_MCLK]; }
        if (v[GTV_POWER] != GTN_NONE) { w.has_power = 1; w.power_w = v[GTV_POWER]; }
        rc = burner_change(st, idx, &w, o.yes, o.confirm, o.nconfirm, "restore start", "Go back to how it was");
        if (rc == 0 && skipped) rc = restore_partly();
    } else {
        w.reset = 1;
        rc = burner_change(st, idx, &w, o.yes, o.confirm, o.nconfirm, "restore stock", "Go back to factory settings");
    }
    free(st);
    return rc;
}

/* burner curve [--pci ADDR] [--json]: an NVIDIA card's voltage / clock curve, as SRS's GPU service reads it (3.0; READ only,
   untested on real cards) */
static int cmd_burner_curve(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner curve [--pci ADDR] [--json]\n"
        "\n"
        "An NVIDIA card's voltage / clock curve (each point: a voltage and the clock the card runs at it), as SRS's GPU\n"
        "service (srs-burnerd) reads it through the NVIDIA driver's undocumented NVAPI calls. It only reads: SRS has no\n"
        "way to change the curve. UNTESTED on real cards - no NVIDIA card was ever used; please report what you see.\n"
        "  --pci ADDR   the card (default: the first NVIDIA card)\n"
        "  --json       the points as JSON\n"
        "Exit codes: 0 shown, 1 the curve could not be read, 2 a wrong option or no NVIDIA card.";
    gtune_status *st;
    char pci[16] = "", why[400];
    double mv[255], mhz[255];
    int i, json = 0, idx = -1, n, shaped;
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        else if (!strcmp(a, "--json") || !strcmp(a, "-J")) json = 1;
        else if (!strcmp(a, "--pci")) {
            if (i + 1 >= argc || !pci_addr_ok(argv[++i], pci, sizeof pci)) { fprintf(stderr, "burner curve: --pci needs a PCI address such as 0000:01:00.0\n"); return 2; }
        } else { fprintf(stderr, "burner curve: unknown option '%s'\n%s\n", a, usage); return 2; }
    }
    if (!(st = calloc(1, sizeof *st))) return 2;
    gtune_read(st, 0);
    if (pci[0]) idx = gtune_find_pci(st, pci);
    else for (i = 0; i < st->ngpu && idx < 0; i++) if (gtune_is_nvidia(&st->gpu[i])) idx = i;
    if (idx < 0 || !gtune_is_nvidia(&st->gpu[idx])) {
        fprintf(stderr, "burner curve: %s\n", idx < 0 && pci[0] ? "no graphics card at that PCI address" : "no NVIDIA card (the curve is an NVIDIA card's)");
        free(st);
        return 2;
    }
    n = gtune_nv_curve(st, idx, mv, mhz, 255, &shaped, why, sizeof why);
    if (n < 0) {
        if (json) printf("{\"pci\":\"%s\",\"points\":null,\"error\":", st->gpu[idx].pci), srs_json_str(stdout, why), printf("}\n");
        else printf("The voltage / clock curve of the card at PCI %s cannot be shown: %s\n", st->gpu[idx].pci, why);
        free(st);
        return 1;
    }
    if (json) {
        printf("{\"pci\":\"%s\",\"untested\":true,\"read_only\":true,\"shaped\":%s,\"points\":[", st->gpu[idx].pci, shaped == 1 ? "true" : shaped == 0 ? "false" : "null");
        for (i = 0; i < n; i++) printf("%s{\"voltage_mv\":%.1f,\"clock_mhz\":%.1f}", i ? "," : "", mv[i], mhz[i]);
        printf("]}\n");
    } else {
        printf("Voltage / clock curve of %s (PCI %s) - read only; NVIDIA support is UNTESTED on real cards\n\n", st->gpu[idx].name, st->gpu[idx].pci);
        printf("  %10s  %10s\n", "Voltage", "Clock");
        for (i = 0; i < n; i++) printf("  %7.1f mV  %6.0f MHz\n", mv[i], mhz[i]);
        if (shaped == 1) printf("\nAnother program shaped this curve (its points carry offsets of their own): SRS writes no clock offset while it is so.\n");
        printf("\nSRS has no way to change this curve in this version.\n");
    }
    free(st);
    return 0;
}

/* burner events [--pci ADDR] [--json]: the reset watch of SRS's GPU service (3.0 phase 5). Read-only */
static int cmd_burner_events(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner events [--pci ADDR] [--json]\n"
        "\n"
        "The GPU resets SRS's GPU service (srs-burnerd) has seen since it started: the kernel's device events for\n"
        "graphics cards (a card the amdgpu driver has reset and recovered, one that still needs recovery, a card that\n"
        "was removed). After a reset the service changes nothing on that card for 15 s, and a tuning session whose\n"
        "window stopped answering is put back only after that quiet wait. It only reads.\n"
        "  --pci ADDR   only this card (events that name no card are always shown)\n"
        "  --json       the service's own answer, as JSON\n"
        "Exit codes: 0 shown, 1 the service could not be asked, 2 a wrong option.";
    char pci[16] = "";
    int i, json = 0;
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        else if (!strcmp(a, "--json") || !strcmp(a, "-J")) json = 1;
        else if (!strcmp(a, "--pci")) {
            if (i + 1 >= argc || !pci_addr_ok(argv[++i], pci, sizeof pci)) { fprintf(stderr, "burner events: --pci needs a PCI address such as 0000:03:00.0\n"); return 2; }
        } else { fprintf(stderr, "burner events: unknown option '%s'\n%s\n", a, usage); return 2; }
    }
    return gtune_events(stdout, json, pci);
}

/* ---- 3.0 phase 6: burner search undervolt / stop / forget-crash, burner history. The search itself is gpu_tune_run.c:
   it changes the card only through srs-burnerd, inside one tuning session, step by step. ---- */
#include "gpu_tune_run.h"

static void burner_print_search_warning(FILE *f, int axis)
{
    const char *head, *t;
    char b[3000];
    int i;
    fprintf(f, "\nBefore you start - read this:\n\n");
    for (i = 0; (t = bs_warning_par(axis, i, &head)); i++) {
        bw_list l;
        memset(&l, 0, sizeof l);
        l.n = 1;
        snprintf(l.it[0].title, sizeof l.it[0].title, "%s", head);
        snprintf(l.it[0].body, sizeof l.it[0].body, "%s", t);
        bw_text(&l, b, sizeof b, 100);
        fputs(b, f);
    }
    fflush(f);
}

/* burner search undervolt [options] | stop | forget-crash [--pci ADDR] [--yes] */
static int cmd_burner_search(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner search undervolt [--pci ADDR] [--start MV] [--step MV] [--to MV] [--seconds N]\n"
        "                                     [--margin MV] [--final-check S] [--final-load S] [--final-pause S]\n"
        "                                     [--backend B [--allow-rocm-rdna4 | --skip-rocm-rdna4]] [--limit C [--accept-high-limit]]\n"
        "                                     [--override-lact] [--confirm to=MV] [--pulse ON:OFF]\n"
        "                                     [--without-service-watch] [--plan] [--yes] [--events]\n"
        "       sysreport-search burner search overclock [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ] [--drop PCT]\n"
        "                                     [--margin MHZ] [--seconds N] [the final-check and other options above]\n"
        "       sysreport-search burner search efficiency [--pci ADDR] [--start W [--confirm start=W]] [--step W] [--to W]\n"
        "                                     [--keep PCT] [--seconds N] [the final-check and other options above]\n"
        "       sysreport-search burner search vram [--pci ADDR] [--start MHZ] [--step MHZ] [--to MHZ] [--seconds N]\n"
        "                                     [the final-check and other options above; --backend vulkan only]\n"
        "       sysreport-search burner search continue --confirm to=MHZ | --no\n"
        "       sysreport-search burner search stop\n"
        "       sysreport-search burner search forget-crash [undervolt|overclock|efficiency|vram] [--pci ADDR] [--yes]\n"
        "\n"
        "Find a safe undervolt: SRS lowers the card's voltage offset step by step through SRS's GPU service\n"
        "(srs-burnerd, every step through all its checks) and loads the card with GPU Burnin at every step. The first\n"
        "failure ends the search (wrong results, a GPU reset, a hang, a crash of the test, the card disappearing).\n"
        "Then the card goes back to the last value that passed, the suggestion (that value plus the safety margin)\n"
        "gets a final check, and the card ends on the values it had when the search began.\n"
        "\n"
        "Find a safe overclock: the same search upward on the core clock offset, in 25 MHz steps (--step 10 to 100)\n"
        "from the offset the card has now (0 MHz if it has none; --start), up to SRS's GPU service's clock ceiling\n"
        "(--to). It changes ONLY the clock offset: never the power limit, never the voltage. It also ends when a\n"
        "step passes but is more than 2 % slower than the step before (--drop 1 to 10), or twice that below the\n"
        "fastest step: the card is past its useful point. The suggestion is the highest value that passed minus the\n"
        "margin (--margin 25 to 200, default 50 MHz). BEFORE THE FIRST VALUE ABOVE THE SUGGESTED CAP (+500 MHz) THE\n"
        "SEARCH PAUSES and goes on only when you then type its last value - on the terminal it runs in, or from\n"
        "another terminal with 'burner search continue --confirm to=MHZ' ('--no' ends it at the cap). Without an\n"
        "answer in 10 minutes it ends at the cap. Nothing given before the pause answers it: not --yes, not an option.\n"
        "\n"
        "Find best efficiency: a table, not a failure search. It ONLY LOWERS the power limit: a few values from the\n"
        "lower of the limit the card has now and its factory limit (--start, never higher) down to the card's lowest\n"
        "power limit (--to; --step 5 to 200 W, default a fifth of the way). Every row runs; SRS measures the speed and\n"
        "the power draw and suggests the row that did the most work per watt while keeping 90 % of the first row's\n"
        "speed (--keep 50 to 100). SRS never suggests more power. A failure in a row ends the search with no suggestion.\n"
        "When the card's limit NOW is above its factory limit (another program, LACT for example, raised it), the\n"
        "table may start above factory - at most at the limit the card has now, never above the card's own maximum -\n"
        "with --start W and the same number typed again: --confirm start=W. Above factory the card draws more power\n"
        "and runs hotter: this can overheat or damage the graphics card, its power cables and connectors, and the power\n"
        "supply; warranty may not cover it; it is your decision and your responsibility. The search still only goes\n"
        "down from its start, the first row is the reference for the speed, and only a row below factory is suggested.\n"
        "\n"
        "Find best VRAM speed: the same search upward on the highest memory clock, in 25 MHz steps (--step 5 to 100;\n"
        "on a card above 2500 MHz the default is 1 % of the start rounded up to 5 MHz, and a step below 1 % is refused)\n"
        "from the value the card has now up to the driver's highest (--to). It always starts at the card's memory clock\n"
        "now and never writes a lower one: --start, if given, must be that value; the first step measures the\n"
        "card as it is without a write. SRS cannot read the factory memory clock. Changing the memory clock while the\n"
        "screen is on can freeze the whole PC on some cards: save your work first. It changes ONLY the memory clock: never the power limit, the voltage or the core clock, and not the\n"
        "memory timings. Every step runs GPU Burnin's VRAM pattern load (most of the free video memory is filled with\n"
        "changing patterns and every value is read back and compared: one wrong value fails the step), then its\n"
        "bandwidth probe (several short checked copies, the median). Graphics memory re-sends data that arrived wrong\n"
        "without an error, so a step with no wrong values whose bandwidth is NOT HIGHER than the best step before it\n"
        "fails too: the memory stopped getting faster. The suggestion is one step below the step with the best\n"
        "bandwidth, never the start itself. It has no --margin (the step is its margin).\n"
        "\n"
        "Options (the units are the undervolt's; the other three searches take MHz and W as said above):\n"
        "  --start MV      the first value (default 0 mV)\n"
        "  --step MV       how far each step goes down, 5 to 25 (default 10 mV)\n"
        "  --to MV         the last value to test (default: SRS's GPU service's undervolt floor, -110 mV unless the\n"
        "                  administrator changed it, and never past the suggested floor -110 mV). Past -110 mV only\n"
        "                  when the floor allows it AND with --confirm to=MV (the same number typed)\n"
        "  --seconds N     the load per step, 1 to 3600 (default 60)\n"
        "  --margin MV     the suggestion is this much shallower than the deepest value that passed, 10 to 50\n"
        "                  (default 20 mV); a suggestion is never deeper than the suggested floor (-110 mV, or the\n"
        "                  floor when the administrator moved it deeper) and never above 0 mV\n"
        "  --final-check S the final check at the suggestion: S seconds of load (default 600; 0 = none, the result\n"
        "                  is then \"not checked\"), in --final-load S (default 60) / --final-pause S (default 15) cycles;\n"
        "                  at most 7200 s and at most 60 load cycles (make each load longer for more)\n"
        "  --pulse ON:OFF  undervolt only: a pulsed load - every load of the search (each step and each load of the\n"
        "                  final check) is ON seconds of full load, then OFF seconds idle, again and again (1 to 30\n"
        "                  each; the window uses 2:2). Some cards fail on a sudden change from idle to full load, not\n"
        "                  under a steady load. The step's time includes the idle parts; every watch (GPU resets, the\n"
        "                  service, the temperature) goes on in them, and a reset in an idle part fails that step\n"
        "  --backend B     GPU Burnin's back end: vulkan (default), hip, cuda or opencl\n"
        "  --limit C       stop at this GPU temperature, 50 to 100 (default 95 C; the hotspot / junction when the card\n"
        "                  has that sensor, else the edge; a temperature stop ends the search without a verdict).\n"
        "                  Above 100: up to the card's own critical temperature minus 5 C (at most 110), with\n"
        "  --accept-high-limit  (above 100 C the card is near its own throttle and critical point, and SRS only stops\n"
        "                  at the value you set). The VRAM search's memory sensor limit is capped the same way at the\n"
        "                  memory's own critical temperature minus 5 C; --plan shows the critical temperatures and the limits\n"
        "  --override-lact while LACT runs: test anyway (only when the administrator allows it)\n"
        "  --without-service-watch  search although SRS's GPU service's reset watch does not listen (LESS SAFE: the\n"
        "                  service cannot wait for quiet after a GPU reset; without it the search does not start)\n"
        "  --plan          show the values and limits, change nothing\n"
        "  --yes           start without the last question (the warning is still printed)\n"
        "  --events        one JSON line per event on standard output instead of text (the window's event stream)\n"
        "  stop            ask the running search to stop: it ends its step at once and its tuning session puts the\n"
        "                  card back on its start values (SRS's GPU service waits for quiet first after a GPU reset)\n"
        "  forget-crash    forget a step that never finished in an earlier search (the PC locked up or restarted, the\n"
        "                  search was killed, or it ended without the card confirmed back on its start values). Until\n"
        "                  then every later search of the same kind stops one step before it (above it for the\n"
        "                  undervolt and efficiency, below it for the overclock and the VRAM search); a value SRS\n"
        "                  cannot read blocks every search, and is asked about per search. Exit 2 when a step was kept\n"
        "One search at a time. Your one-time agreement must exist (burner agree). The search does not start on a card\n"
        "whose values SRS's GPU service could not put back by itself (burner status says why). A search changes ONE\n"
        "value: the undervolt the voltage offset, the overclock the core clock offset, efficiency the power limit\n"
        "(downward only), the VRAM search the highest memory clock. No search raises the power limit or the voltage,\n"
        "and none touches the fans.\n"
        "After Stop or the temperature limit the result may give a partial suggestion: PARTIAL, not checked by the\n"
        "final check (the search did not finish).\n"
        "Exit codes: 0 a suggestion was found (checked or not) and the card reads its start values again, 1 the\n"
        "search ended without one (or with only a partial one), or the card is not confirmed back on its start values,\n"
        "2 it did not start (nothing was changed: a wrong option, no agreement, cancelled, another search, no GPU\n"
        "service, ...).";
    gtr_opts o;
    char line[80], pci[16] = "", confirm[40] = "";
    int i, yes = 0, axis;
    if (argc < 4 || !strcmp(argv[3], "--help") || !strcmp(argv[3], "-h")) { puts(usage); return argc < 4 ? 2 : 0; }
    if (!strcmp(argv[3], "stop")) {
        int pid;
        char run[64];
        /* RTM review L31: "stop" takes nothing after it. --help prints the usage and stops nothing; any other word is a
           wrong option (exit 2) - before, "stop --help" asked the running search to stop */
        if (argc > 4) {
            if (!strcmp(argv[4], "--help") || !strcmp(argv[4], "-h")) { puts(usage); return 0; }
            fprintf(stderr, "burner search stop: unknown option '%s' (stop takes nothing after it). Nothing was stopped.\n", argv[4]);
            return 2;
        }
        if (!gtr_running(&pid, run, sizeof run)) { printf("No search is running.\n"); return 1; }
        if (gtr_stop()) { fprintf(stderr, "burner search stop: the search (process %d) could not be asked to stop\n", pid); return 1; }
        printf("Asked the search %s (process %d) to stop. It ends its step at once; its tuning session puts the card back on its start values.\n", run, pid);
        return 0;
    }
    if (!strcmp(argv[3], "forget-crash")) {
        gtune_status *st;
        burner_opts bo;
        int idx, v, r, ended, fax = -1;
        char when[40];
        memset(&bo, 0, sizeof bo);
        for (i = 4; i < argc; i++) {
            if (fax < 0 && bs_axis_find(argv[i]) >= 0) { fax = bs_axis_find(argv[i]); continue; }
            if ((r = burner_opt(argc, argv, &i, &bo, "search forget-crash")) < 0) return 2;
            if (!r) { fprintf(stderr, "burner search forget-crash: unknown option '%s'\n", argv[i]); return 2; }
        }
        if (!(st = burner_card(&bo, &idx, "search forget-crash"))) return 2;
        snprintf(pci, sizeof pci, "%s", st->gpu[idx].pci);
        free(st);
        {   /* 3.0 phase 8: every search keeps its own note; one is named, or each that has one is asked about */
            int ax, any = 0, rc = 0;
            for (ax = 0; ax < BS_AX_N; ax++) {
                const bs_axis *A = &bs_axes[ax];
                char vb[16];
                if (fax >= 0 && ax != fax) continue;
                if (!gtr_crash_get(pci, ax, &v, when, sizeof when, &ended)) continue;
                any = 1;
                if (ax != BS_AX_VOLTAGE) printf("%s:\n", A->title);
                if (v == BS_UNKNOWN)
                    printf("A step of an earlier search never finished on the card at PCI %s, at a value SRS cannot read (its note is damaged).\n"
                           "No search of that card starts until it is forgotten. The value was NOT proven safe: forgetting it lets the next search\n"
                           "test every value again, which can crash the PC again.\n", pci);
                else
                    printf("A step at %s %s never finished on the card at PCI %s (it began %s).\n%s\n"
                           "It was NOT proven safe: forgetting it lets the next search test it again, which can crash the PC again.\n", bs_val(ax, v, vb, sizeof vb),
                           A->unit, pci, when, gtr_ended_words(ended));
                if (!bo.yes && (!burner_ask("Type yes to forget it (anything else keeps it): ", line, sizeof line) || strcmp(line, "yes"))) {
                    if (!isatty(0)) fprintf(stderr, "burner search forget-crash: kept - run it in a terminal to be asked, or pass --yes\n");
                    else puts("Kept.");
                    rc = 2;
                    continue;
                }
                if ((r = gtr_crash_forget(pci, ax)) == -2) { fprintf(stderr, "burner search forget-crash: a search is running; nothing was removed (stop it first: burner search stop)\n"); return 1; }
                if (r) { fprintf(stderr, "burner search forget-crash: the note could not be removed\n"); return 1; }
                printf("Forgotten.\n");
            }
            if (!any) { printf("No unfinished step is noted for the card at PCI %s.\n", pci); return 0; }
            return rc;
        }
    }
    if (!strcmp(argv[3], "continue")) {   /* answer the pause of a running overclock search at the suggested cap */
        const char *typed = NULL;
        char why[300], run[64];
        int no = 0, next = 0, to = 0, cap = 0;
        for (i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--no")) no = 1;
            else if (!strcmp(argv[i], "--confirm") && i + 1 < argc && !strncmp(argv[i + 1], "to=", 3) && !typed) typed = argv[++i] + 3;
            else { fprintf(stderr, "burner search continue: --confirm to=MHZ (the search's last value, typed) or --no\n"); return 2; }
        }
        if (no == (typed != NULL)) { fprintf(stderr, "burner search continue: --confirm to=MHZ (the search's last value, typed) or --no\n"); return 2; }
        if (!gtr_pause_get(run, sizeof run, &next, &to, &cap)) {
            fprintf(stderr, "burner search continue: no search is waiting for an answer now (a search asks only while it is paused at the\nsuggested cap). Nothing was sent.\n");
            return 1;
        }
        {   /* 3.0 phase 8 triple check: "sent", then the search's OWN outcome (it decides: the first confirmation stands, a
               decline it has not read yet wins over a confirmation) - never a claim made before the search took it */
            int ar = gtr_answer_run(no ? NULL : typed, run, sizeof run, why, sizeof why), conf = 0;
            double wait_s = 3;
            char otext[1024];
            const char *tw = getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") ? getenv("SRS_TEST_CONTINUE_WAIT_S") : NULL;
            if (tw && *tw) wait_s = atof(tw);
            if (ar < 0) { fprintf(stderr, "burner search continue: %s.\n", why); return 1; }
            if (ar == 1) printf("An answer for the search %s was already sent (the first one stands); this one was not sent. Waiting for the "
                                "search's outcome...\n", run);
            else if (no) printf("Sent to the search %s: end at the suggested cap (%+d MHz). Waiting for the search's outcome...\n", run, cap);
            else printf("Sent to the search %s: %d typed, to go on past the suggested cap (%+d MHz), from %+d MHz up to %+d MHz at most.\n"
                        "Waiting for the search's outcome...\n", run, to, cap, next, to);
            fflush(stdout);
            if (!gtr_pause_outcome(run, wait_s, &conf, otext, sizeof otext)) {
                printf("The search has not answered yet (it reads answers four times a second). Its terminal or page, or burner history,\n"
                       "shows what it did.\n");
                return 1;
            }
            if (conf) printf("The search took the typed number: it goes on past the suggested cap (%+d MHz), up to %+d MHz at most.\n", cap, to);
            else printf("The search ends at the suggested cap (%+d MHz) and sends no value above it%s%s.\n", cap, otext[0] ? ": " : "", otext);
            return ar == 0 && conf == !no ? 0 : 1;
        }
    }
    if ((axis = bs_axis_find(argv[3])) < 0) { fprintf(stderr, "burner search: undervolt, overclock, efficiency, vram, continue, stop or forget-crash, not '%s'\n%s\n", argv[3], usage); return 2; }
    gtr_opts_default(&o, axis);
    for (i = 4; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--pci") || !strcmp(a, "--start") || !strcmp(a, "--step") || !strcmp(a, "--to") || !strcmp(a, "--seconds") ||
                   !strcmp(a, "--margin") || !strcmp(a, "--final-check") || !strcmp(a, "--final-load") || !strcmp(a, "--final-pause") ||
                   !strcmp(a, "--backend") || !strcmp(a, "--limit") || !strcmp(a, "--confirm") || !strcmp(a, "--run-id") || !strcmp(a, "--drop") ||
                   !strcmp(a, "--keep") || !strcmp(a, "--pulse");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        if (need && !v) { fprintf(stderr, "burner search: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--pci")) { if (!pci_addr_ok(v, o.pci, sizeof o.pci)) { fprintf(stderr, "burner search: --pci needs a PCI address such as 0000:03:00.0\n"); return 2; } }
        else if (!strcmp(a, "--start")) { if (!plan_int(a, v, axis == BS_AX_VOLTAGE ? -1000 : axis == BS_AX_CLOCK ? 0 : 1, axis == BS_AX_CLOCK || axis == BS_AX_VRAM ? 5000 : axis == BS_AX_POWER ? 2000 : 1000, &o.c.start)) return 2; }
        else if (!strcmp(a, "--step")) {
            if (!strcmp(v, "0")) { fprintf(stderr, "burner search: --step 0 is not a step; leave --step out for the search's default step\n"); return 2; }   /* (3.0 phase 10 triple check) */
            if (!plan_int(a, v, 1, 1000, &o.c.step)) return 2;
        }
        else if (!strcmp(a, "--to")) { if (!plan_int(a, v, axis == BS_AX_VOLTAGE ? -1000 : axis == BS_AX_CLOCK ? 0 : 1, axis == BS_AX_CLOCK || axis == BS_AX_VRAM ? 5000 : axis == BS_AX_POWER ? 2000 : 1000, &o.c.stop)) return 2; }
        else if (!strcmp(a, "--drop")) { if (axis != BS_AX_CLOCK) { fprintf(stderr, "burner search: --drop belongs to the overclock search\n"); return 2; } if (!plan_int(a, v, 1, 10, &o.c.drop_pct)) return 2; }
        else if (!strcmp(a, "--keep")) { if (axis != BS_AX_POWER) { fprintf(stderr, "burner search: --keep belongs to the efficiency search\n"); return 2; } if (!plan_int(a, v, 50, 100, &o.c.share_pct)) return 2; }
        else if (!strcmp(a, "--pulse")) {   /* 4.2.1: the pulsed load, every load of the undervolt search */
            if (axis != BS_AX_VOLTAGE) { fprintf(stderr, "burner search: --pulse belongs to the undervolt search\n"); return 2; }
            if (!bpl_parse(v, &o.c.pulse_on_s, &o.c.pulse_off_s)) {
                fprintf(stderr, "burner search: --pulse needs ON:OFF in whole seconds, %d..%d each (as in %d:%d, the window's pulsed load)\n",
                        BPL_MIN_S, BPL_MAX_S, BPL_DEF_ON_S, BPL_DEF_OFF_S);
                return 2;
            }
        }
        else if (!strcmp(a, "--seconds")) { if (!plan_int(a, v, 1, 3600, &o.c.seconds)) return 2; }
        else if (!strcmp(a, "--margin")) {
            if (axis == BS_AX_VRAM) { fprintf(stderr, "burner search vram: there is no --margin: the suggestion is one step below the step with the best bandwidth (set --step instead)\n"); return 2; }
            if (!plan_int(a, v, 0, 1000, &o.c.margin)) return 2;
        }
        else if (!strcmp(a, "--final-check")) { if (!plan_int(a, v, 0, 7200, &o.c.final_s)) return 2; }
        else if (!strcmp(a, "--final-load")) { if (!plan_int(a, v, 1, 3600, &o.c.final_on_s)) return 2; }
        else if (!strcmp(a, "--final-pause")) { if (!plan_int(a, v, 0, 600, &o.c.final_off_s)) return 2; }
        else if (!strcmp(a, "--limit")) { if (!plan_int(a, v, 50, 110, &o.limit_c)) return 2; }   /* 3.1: above 100 see gtr_search */
        else if (gb_rocm_flag(a) >= 0) o.rocm_choice = gb_rocm_flag(a);   /* 4.0: passed to every step test (gpu-burn); old and new names */
        else if (!strcmp(a, "--backend")) {
            if (strcmp(v, "vulkan") && strcmp(v, "hip") && strcmp(v, "cuda") && strcmp(v, "opencl")) { fprintf(stderr, "burner search: --backend vulkan, hip, cuda or opencl\n"); return 2; }
            snprintf(o.backend, sizeof o.backend, "%s", v);
        }
        else if (!strcmp(a, "--confirm") && axis == BS_AX_POWER) {
            /* 3.1.0: the start above the factory power limit, typed again (only start=W: the search only lowers) */
            if (strncmp(v, "start=", 6) || confirm[0]) {
                fprintf(stderr, "burner search efficiency: --confirm start=W (once), the --start value typed again - for a start above the factory\n"
                                "power limit (the search only lowers the power limit; nothing else is typed)\n");
                return 2;
            }
            snprintf(confirm, sizeof confirm, "%s", v + 6);
        }
        else if (!strcmp(a, "--confirm") && axis != BS_AX_VOLTAGE) {
            /* 3.0 phase 8: nothing given before the search answers the overclock's pause at the suggested cap */
            fprintf(stderr, axis == BS_AX_CLOCK ? "burner search overclock: --confirm is not taken here. The search pauses at the suggested cap (+500 MHz) and asks\n"
                            "then; answer it on its terminal, or with: sysreport-search burner search continue --confirm to=MHZ\n" :
                            "burner search vram: --confirm is not taken (the memory clock stays within the driver's range and asks for no typed number)\n");
            return 2;
        }
        else if (!strcmp(a, "--confirm")) { if (strncmp(v, "to=", 3) || confirm[0]) { fprintf(stderr, "burner search: --confirm to=MV (once), the last value typed again\n"); return 2; } snprintf(confirm, sizeof confirm, "%s", v + 3); }
        else if (!strcmp(a, "--run-id")) { snprintf(o.run_id, sizeof o.run_id, "%s", v); }
        else if (!strcmp(a, "--override-lact")) o.override_lact = 1;
        else if (!strcmp(a, "--accept-high-limit")) o.accept_high = 1;
        else if (!strcmp(a, "--without-service-watch")) o.without_watch = 1;
        else if (!strcmp(a, "--plan")) o.plan_only = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--events")) o.events = 1;
        else { fprintf(stderr, "burner search: unknown option '%s'\n%s\n", a, usage); return 2; }
    }
    if (confirm[0] && axis == BS_AX_POWER) {   /* 3.1.0: the typed start: only the --start value itself confirms it */
        char want[24];
        snprintf(want, sizeof want, "%d", o.c.start);
        if (o.c.start == BS_NONE || strcmp(confirm, want)) {
            fprintf(stderr, "burner search efficiency: --confirm start=%s does not match --start %s; nothing was changed\n", confirm,
                    o.c.start == BS_NONE ? "(none: give the start explicitly)" : want);
            return 2;
        }
        o.c.above_ok = 1;
    } else if (confirm[0]) {   /* the typed number: only the last value itself confirms it */
        char want[24];
        snprintf(want, sizeof want, "%d", o.c.stop);
        if (o.c.stop == BS_NONE || (strcmp(confirm, want) && !(confirm[0] == '+' && !strcmp(confirm + 1, want)))) {
            fprintf(stderr, "burner search: --confirm to=%s does not match --to %s; nothing was changed\n", confirm, o.c.stop == BS_NONE ? "(none)" : want);
            return 2;
        }
        o.deep_ok = 1;
    }
    if (axis == BS_AX_VOLTAGE && o.c.stop != BS_NONE && o.c.stop < BP_SUGGESTED_FLOOR_MV && !o.deep_ok && !o.plan_only) {
        fprintf(stderr, "burner search: --to %d is past the suggested floor (%d mV). A search that deep can find values that crash the PC\n"
                        "more often, and SRS's GPU service writes them only when the administrator moved its floor. Type the value\n"
                        "again to confirm it: --confirm to=%d. Nothing was changed.\n", o.c.stop, BP_SUGGESTED_FLOOR_MV, o.c.stop);
        return 2;
    }
    if (o.plan_only) return gtr_search(&o) == 0 ? 0 : 2;
    if (cc_running_anywhere()) {   /* 3.2: before the warning and the question (gtr_search checks again under its lock) */
        fprintf(stderr, "burner search: not started - the Core Cycler is running; wait for it or stop it in its window or terminal\n"
                        "Nothing was changed.\n");
        return 2;
    }
    {   /* 4.0 (Task 10): the cross-chain gate (a CO search, Memory Test, a CPU check); gtr_search checks again under its lock */
        char gw[300];
        if (lg_blocked(LG_BURNER_SEARCH, gw, sizeof gw)) {
            fprintf(stderr, "burner search: not started - %s\nNothing was changed.\n", gw);
            return 2;
        }
    }
    if (!o.events) {   /* the plan first, so the warning names the numbers; then the warning, then the question */
        gtr_opts p = o;
        char ppci[16] = "";
        unsigned long sig = 0;
        p.plan_only = 1;
        p.plan_pci = ppci;
        p.plan_sig = &sig;
        if (gtr_search(&p)) return 2;
        /* 3.0 Codex review run 3 F6: what was confirmed is what runs - the card the plan named (without --pci the search
           picked it, and would pick again after the question), and the same plan (the card's values unchanged) */
        if (!o.pci[0] && ppci[0]) snprintf(o.pci, sizeof o.pci, "%s", ppci);
        o.bind_sig = sig;
    }
    burner_print_search_warning(o.events ? stderr : stdout, axis);   /* always (with --events on standard error: standard output is the event stream) */
    if (!yes) {
        if (!isatty(0)) { fprintf(stderr, "\nburner search: not started - run it in a terminal to be asked, or pass --yes. Nothing was changed.\n"); return 2; }
        if (!burner_ask("\nSave your work first. Type yes to start the search (anything else cancels): ", line, sizeof line) || strcmp(line, "yes")) {
            puts("Cancelled. Nothing was changed.");
            return 2;
        }
    }
    return gtr_search(&o);
}

/* burner history [--json]: the searches that ran, newest first (their run records). Read-only */
static int cmd_burner_history(int argc, char **argv)
{
    int i, json = 0;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("usage: sysreport-search burner history [--json]\n"
                 "The searches that ran (Find a safe undervolt, Find a safe overclock, Find best efficiency, Find best VRAM\n"
                 "speed), newest first: when, which card, the range, the result.\n"
                 "Each run's record, event log and messages are in ~/.local/state/srs/burner-runs; a result that was found is\n"
                 "kept in ~/.local/share/srs/burner-results. It only reads.");
            return 0;
        }
        if (!strcmp(argv[i], "--json") || !strcmp(argv[i], "-J")) json = 1;
        else { fprintf(stderr, "burner history: unknown option '%s'\n", argv[i]); return 2; }
    }
    return gtr_history(stdout, json);
}

#include "burner_profile.h"
#include <sys/wait.h>
#include <ctype.h>
#include <poll.h>
#include <dirent.h>
#include <limits.h>

static void now_iso_cli(char *b, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, n, "%Y-%m-%d %H:%M", &tm);
}

/* ---- 3.0: SRS Burner's profiles (burner_profile.c). burner profile list / show / save / import-result / apply / rename /
   tier / delete / save-for-lact / import-tux-burner. Only "apply" changes the card, and only as burner apply does:
   the same warnings, typed confirmations and one request to srs-burnerd (burner_change). The others read or write
   the user's own files only. */

static void prof_card_line(const bpf_profile *p, char *b, size_t n)
{
    snprintf(b, n, "%s%s(PCI %s, ids %04x:%04x %04x:%04x)", p->card_name, p->card_name[0] ? " " : "", p->pci, p->vid, p->did, p->svid, p->sdid);
}

static void prof_print(const bpf_profile *p, const char *startup)
{
    char vals[300], card[220];
    bpf_values_text(p, vals, sizeof vals);
    prof_card_line(p, card, sizeof card);
    printf("Profile \"%s\"\n", p->name);
    printf("  Card        %s\n", card);
    printf("  Values      %s (a value the profile does not name stays as the card has it)\n", vals);
    printf("  Tier        %s\n", bpf_tier_label(p->tier));
    printf("  Checked     %s\n", p->checked ? p->checked_by : p->checked_by[0] ? p->checked_by : "not checked");
    if (p->source[0]) printf("  Made from   %s%s%s\n", !strcmp(p->source, "search") ? (p->v[BPV_SCLK] != BPF_NONE ? "a Find a safe overclock result" :
                             p->v[BPV_POWER] != BPF_NONE ? "a Find best efficiency result" : p->v[BPV_MCLK] != BPF_NONE ? "a Find best VRAM speed result" :
                             "a Find a safe undervolt result") : !strcmp(p->source, "card") ? "the card's values" :
                             !strcmp(p->source, "tux-burner") ? "a Tux Burner profile (imported)" : !strcmp(p->source, "typed") ? "values typed by hand" : p->source,
                             p->created[0] ? ", " : "", p->created);
    if (p->checked) {   /* 3.0 phase 8 triple check: what "checked" holds for */
        char wt[200];
        bpf_with_text(p, wt, sizeof wt);
        if (p->with_have) printf("  Checked with %s (the card's other values during its search; with a lower voltage offset, a\n"
                                 "              higher clock offset or memory clock, or another power limit on the card, it counts as NOT\n"
                                 "              checked when applied, and it cannot be a start-up profile)\n", wt);
        else printf("  Checked with not recorded (an earlier SRS made it): it counts as NOT checked when applied and cannot be a start-up\n"
                    "              profile\n");
    }
    if (p->note[0]) printf("  Note        %s\n", p->note);
    if (startup && startup[0]) printf("  Start-up    %s\n", startup);
    printf("  File        %s\n", p->file[0] ? p->file : "(not saved yet)");
}

/* the card's values in the profile's order (BPF_NONE = not readable) */
static void prof_card_values(const gtune_gpu *g, int v[BPV_N])
{
    v[BPV_VO] = g->vo_mv == GTN_NONE ? BPF_NONE : g->vo_mv;
    v[BPV_SCLK] = g->sclk_off_mhz == GTN_NONE ? BPF_NONE : g->sclk_off_mhz;
    v[BPV_MCLK] = g->mclk_max_mhz == GTN_NONE ? BPF_NONE : g->mclk_max_mhz;
    v[BPV_POWER] = g->cap_w == GTN_NONE ? BPF_NONE : g->cap_w;
}

/* a profile's values as a change (bp_want) */
static void prof_want(const bpf_profile *p, bp_want *w)
{
    memset(w, 0, sizeof *w);
    if (p->v[BPV_VO] != BPF_NONE) { w->has_vo = 1; w->vo_mv = p->v[BPV_VO]; }
    if (p->v[BPV_SCLK] != BPF_NONE) { w->has_sclk = 1; w->sclk_off_mhz = p->v[BPV_SCLK]; }
    if (p->v[BPV_MCLK] != BPF_NONE) { w->has_mclk = 1; w->mclk_max_mhz = p->v[BPV_MCLK]; }
    if (p->v[BPV_POWER] != BPF_NONE) { w->has_power = 1; w->power_w = p->v[BPV_POWER]; }
}

/* is the card at the profile's PCI address the profile's card (all four ids)? */
static int prof_same_card(const bpf_profile *p, const gtune_gpu *g)
{
    return !strcmp(p->pci, g->pci) && p->vid == g->vendor_id && p->did == g->device_id && p->svid == g->sub_vendor && p->sdid == g->sub_device;
}

static void prof_bind(bpf_profile *p, const gtune_gpu *g)
{
    snprintf(p->pci, sizeof p->pci, "%s", g->pci);
    p->vid = g->vendor_id; p->did = g->device_id; p->svid = g->sub_vendor; p->sdid = g->sub_device;
    snprintf(p->card_name, sizeof p->card_name, "%s", g->name);
}

static int prof_yes(int yes, const char *q, const char *cmd)
{
    char line[80];
    if (yes) return 1;
    if (!isatty(0)) { fprintf(stderr, "burner %s: not done - run it in a terminal to be asked, or pass --yes. Nothing was changed.\n", cmd); return 0; }
    if (!burner_ask(q, line, sizeof line) || strcmp(line, "yes")) { puts("Cancelled. Nothing was changed."); return 0; }
    return 1;
}

static void prof_json(FILE *f, const bpf_profile *p, const char *startup)
{
    int i;
    static const char *const k[BPV_N] = { "voltage_offset_mv", "sclk_offset_mhz", "mclk_max_mhz", "power_limit_w" };
    fputs("{\"name\":", f); gbj_str(f, p->name);
    fprintf(f, ",\"card\":{\"pci\":\"%s\",\"vendor_id\":\"0x%04x\",\"device_id\":\"0x%04x\",\"subsystem_vendor_id\":\"0x%04x\",\"subsystem_device_id\":\"0x%04x\",\"name\":",
            p->pci, p->vid, p->did, p->svid, p->sdid);
    gbj_str(f, p->card_name);
    fputs("},\"values\":{", f);
    for (i = 0; i < BPV_N; i++) { fprintf(f, "%s\"%s\":", i ? "," : "", k[i]); if (p->v[i] == BPF_NONE) fputs("null", f); else fprintf(f, "%d", p->v[i]); }
    fputs("},\"tier\":", f);
    if (p->tier == BPT_NONE) fputs("null", f); else gbj_str(f, bpf_tier_word(p->tier));
    fprintf(f, ",\"checked\":%s,\"checked_by\":", p->checked ? "true" : "false"); gbj_str(f, p->checked_by);
    fputs(",\"checked_with\":", f);   /* (3.0 phase 8 triple check: the other values during the search that checked it) */
    if (!p->with_have) fputs("null", f);
    else {
        int first = 1;
        fputc('{', f);
        for (i = 0; i < BPV_N; i++) {
            if (p->v[i] != BPF_NONE) continue;
            fprintf(f, "%s\"%s\":", first ? "" : ",", k[i]);
            if (p->with[i] == BPF_NONE) fputs("null", f); else fprintf(f, "%d", p->with[i]);
            first = 0;
        }
        fputc('}', f);
    }
    fputs(",\"source\":", f); gbj_str(f, p->source);
    fputs(",\"note\":", f); gbj_str(f, p->note);
    fputs(",\"file\":", f); gbj_str(f, p->file);
    fputs(",\"startup\":", f); if (startup && startup[0]) gbj_str(f, startup); else fputs("null", f);
    fputc('}', f);
}

static int prof_name_arg(const char *cmd, int argc, char **argv, int i, const char **name)
{
    char why[200];
    if (i >= argc || argv[i][0] == '-') { fprintf(stderr, "burner profile %s: name the profile (burner profile list shows them)\n", cmd); return 0; }
    if (!bpf_name_ok(argv[i], why, sizeof why)) { fprintf(stderr, "burner profile %s: '%s': %s\n", cmd, argv[i], why); return 0; }
    *name = argv[i];
    return 1;
}

static int startup_of(const bpf_profile *p, char *b, size_t n);   /* below: the start-up profile, as SRS's GPU service keeps it */
static int prof_startup_off_if(const char *name, const char *pci, const char *cmd);

/* the date as YYYYMMDD */
static void today8(char *b, size_t n)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    strftime(b, n, "%Y%m%d", &tm);
}

/* burner profile save NAME ... */
static int prof_save(int argc, char **argv, int yes)
{
    bpf_profile p;
    burner_opts o;
    gtune_status *st;
    const char *name;
    char why[300];
    int i, idx, typed = 0, from_card = 0, replace = 0, tier = BPT_NONE;
    memset(&p, 0, sizeof p);
    memset(&o, 0, sizeof o);
    for (i = 0; i < BPV_N; i++) p.v[i] = BPF_NONE;
    if (!prof_name_arg("save", argc, argv, 4, &name)) return 2;
    for (i = 5; i < argc; i++) {
        const char *a = argv[i];
        int r;
        if ((r = burner_opt(argc, argv, &i, &o, "profile save")) < 0) return 2;
        if (r) continue;
        if (!strcmp(a, "--from-card")) from_card = 1;
        else if (!strcmp(a, "--replace")) replace = 1;
        else if (i + 1 >= argc && (!strcmp(a, "--voltage-offset") || !strcmp(a, "--sclk-offset") || !strcmp(a, "--mclk") || !strcmp(a, "--power-limit") || !strcmp(a, "--tier"))) {
            fprintf(stderr, "burner profile save: %s needs a value\n", a); return 2;
        } else if (!strcmp(a, "--tier")) { if ((tier = bpf_tier_parse(argv[++i])) < 0) { fprintf(stderr, "burner profile save: --tier is efficiency, balanced, performance or none\n"); return 2; } }
        else if (!strcmp(a, "--voltage-offset")) { if (!plan_int(a, argv[++i], -2000, 0, &p.v[BPV_VO])) return 2; typed = 1; }
        else if (!strcmp(a, "--sclk-offset")) { if (!plan_int(a, argv[++i], -10000, 10000, &p.v[BPV_SCLK])) return 2; typed = 1; }
        else if (!strcmp(a, "--mclk")) { if (!plan_int(a, argv[++i], 1, 100000, &p.v[BPV_MCLK])) return 2; typed = 1; }
        else if (!strcmp(a, "--power-limit")) { if (!plan_int(a, argv[++i], 1, 100000, &p.v[BPV_POWER])) return 2; typed = 1; }
        else { fprintf(stderr, "burner profile save: unknown option '%s'\n", a); return 2; }
    }
    if (from_card == typed) { fprintf(stderr, "burner profile save: either --from-card (the card's values now) or the values (--voltage-offset ...), not both\n"); return 2; }
    if (!(st = burner_card(&o, &idx, "profile save"))) return 2;
    if (gtune_is_nvidia(&st->gpu[idx])) {   /* (3.0) profiles are for AMD cards in this version */
        fprintf(stderr, "burner profile save: profiles are for AMD cards in this version; SRS's NVIDIA support is untested on real cards (use burner apply)\n");
        free(st);
        return 2;
    }
    if (st->gpu[idx].od != 1) { fprintf(stderr, "burner profile save: SRS cannot change settings on this card (%s)\n", st->gpu[idx].name); free(st); return 2; }
    snprintf(p.name, sizeof p.name, "%s", name);
    prof_bind(&p, &st->gpu[idx]);
    p.tier = tier;
    if (from_card) {
        const gtune_gpu *g = &st->gpu[idx];
        if (g->vo_mv != GTN_NONE) p.v[BPV_VO] = g->vo_mv;
        if (g->sclk_off_mhz != GTN_NONE) p.v[BPV_SCLK] = g->sclk_off_mhz;
        if (g->mclk_max_mhz != GTN_NONE) p.v[BPV_MCLK] = g->mclk_max_mhz;
        if (g->cap_w != GTN_NONE) p.v[BPV_POWER] = g->cap_w;
        snprintf(p.source, sizeof p.source, "card");
        snprintf(p.checked_by, sizeof p.checked_by, "not checked (the card's values when it was saved)");
    } else {
        snprintf(p.source, sizeof p.source, "typed");
        snprintf(p.checked_by, sizeof p.checked_by, "not checked (typed by hand)");
    }
    free(st);
    prof_print(&p, NULL);
    if (!prof_yes(yes, "\nSave this profile? Type yes (anything else cancels): ", "profile save")) return 2;
    /* --replace over the start-up profile: the service keeps the OLD values under this name, so the start-up profile is
       turned off first (the new values are not checked) */
    if (replace && bpf_exists(p.name) && prof_startup_off_if(p.name, NULL, "save")) return 1;
    if (bpf_save(&p, replace, why, sizeof why)) { fprintf(stderr, "burner profile save: %s\n", why); return 1; }
    printf("Saved: %s\nThis changed nothing on the card. To use it: sysreport-search burner profile apply \"%s\"\n", p.file, p.name);
    return 0;
}

/* burner profile import-result FILE|RUN [--name NAME] [--yes] */
static int prof_import_result(int argc, char **argv, int yes)
{
    bpf_profile p;
    const char *src = NULL, *name = NULL;
    char path[700], d[400], why[300], *t;
    int i;
    for (i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--name")) { if (i + 1 >= argc) { fprintf(stderr, "burner profile import-result: --name needs a value\n"); return 2; } name = argv[++i]; }
        else if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) continue;
        else if (argv[i][0] == '-') { fprintf(stderr, "burner profile import-result: unknown option '%s'\n", argv[i]); return 2; }
        else if (src) { fprintf(stderr, "burner profile import-result: one result at a time\n"); return 2; }
        else src = argv[i];
    }
    if (!src) { fprintf(stderr, "burner profile import-result: name the result (its file, or its run name as burner history shows it)\n"); return 2; }
    if (name && !bpf_name_ok(name, why, sizeof why)) { fprintf(stderr, "burner profile import-result: '%s': %s\n", name, why); return 2; }
    if (strchr(src, '/')) snprintf(path, sizeof path, "%s", src);
    else {
        if (strspn(src, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != strlen(src) || src[0] == '.') {
            fprintf(stderr, "burner profile import-result: '%s' is not a run name\n", src); return 2;
        }
        snprintf(path, sizeof path, "%s/%s%s", gtr_results_dir(d, sizeof d), src, strstr(src, ".json") ? "" : ".json");
    }
    {   /* (owner) a Quick tune Test... or plan stress test is not a search: it has no suggestion to keep */
        const char *base = strrchr(path, '/');
        if (gtr_run_is_test(base ? base + 1 : path)) {
            fprintf(stderr, "burner profile import-result: %s is a Quick tune test, not a search: it has no suggestion. Save its value from Quick "
                            "tune (Save as profile...) instead.\n", src);
            return 2;
        }
    }
    if (!(t = bpf_slurp(path, BPF_MAX_FILE, NULL))) { fprintf(stderr, "burner profile import-result: %s cannot be read\n", path); return 2; }
    if (bpf_from_result(t, name, &p, why, sizeof why)) { free(t); fprintf(stderr, "burner profile import-result: %s: %s\n", path, why); return 2; }
    free(t);
    {   /* a power limit (Find best efficiency) is checked against the card's own factory limit too: never more power */
        int fw = p.v[BPV_POWER] != BPF_NONE ? gtune_factory_w(p.pci, p.vid, p.did, p.svid, p.sdid) : GTN_NONE;
        if (!bpf_result_power_ok(&p, fw == GTN_NONE ? BPF_NONE : fw, why, sizeof why)) { fprintf(stderr, "burner profile import-result: %s: %s\n", path, why); return 2; }
    }
    snprintf(p.origin, sizeof p.origin, "%s", path);
    printf("This search result becomes the profile below. It sets ONLY the value the search found; the other values\n"
           "the card had during the search are not part of it - they are kept as what it was \"checked with\": when the card\n"
           "has other values there, applying it counts as not checked.\n\n");
    prof_print(&p, NULL);
    if (!prof_yes(yes, "\nSave this profile? Type yes (anything else cancels): ", "profile import-result")) return 2;
    if (bpf_save(&p, 0, why, sizeof why)) { fprintf(stderr, "burner profile import-result: %s (--name gives it another name)\n", why); return 1; }
    printf("Saved: %s\nThis changed nothing on the card. To use it: sysreport-search burner profile apply \"%s\"\n", p.file, p.name);
    return 0;
}

static int prof_apply_one(const char *name, burner_opts *o);

/* 3.0: burner profile apply NAME --until-exit [--yes] -- COMMAND...: the launch-option helper's line (Steam: "...
   -- %command%"). The profile is applied in a tuning session of its own, the program runs, a heartbeat keeps the
   session open while it runs, and when it ends the session puts back what the driver's table showed before the apply.
   If this program dies meanwhile, SRS's GPU service puts it back by itself after its quiet wait. A profile that cannot be
   applied (no agreement, LACT runs, a value past a rated limit, no service, ...) does NOT keep the program from starting:
   it runs on the card's present values, and the reason goes to standard error (3.0 phase 10 triple check: everything
   this prints goes there, never into the program's standard output). A signal sent to this program alone (Steam
   stopping the game) is passed on to the program; one the terminal sent to both (Ctrl-C: si_code SI_KERNEL) is not sent a
   second time. Exit code: the program's own (128 + N when a signal N ended it; 127 when it could not be started) */
static volatile sig_atomic_t g_until_sig;
static void until_sig(int sig, siginfo_t *si, void *uc)
{
    (void)uc;
    if (si && si->si_code == SI_KERNEL) return;   /* the terminal's: the program got it too */
    g_until_sig = sig;
}
/* RTM review M4: the session's end with its start values back, and what it says (standard error). wait = 0 before the
   program starts (the program is not kept waiting for an outcome), 1 after it ended (a postponed return is waited for).
   The cases are kept apart: the service answered with an error (the return FAILED: it does not try again, the card may
   still run the profile - said with the service's words and the way back), the service returns by itself (postponed,
   or it has ended the session already), and no answer at all (then it puts the card back by itself if it runs again
   within 10 minutes). Returns 0 when the card is confirmed back */
static int until_end(gtune_status *st, gtune_session *s, int wait)
{
    int rc = gtune_session_end(st, s, 1);
    char m[1700] = "";
    if (!rc && !s->pending) { fprintf(stderr, "srs: the card is back on what it had before the profile.\n"); return 0; }
    if (!rc || (rc == 1 && (!strcmp(s->code, "no-session") || !strcmp(s->code, "session-returning")))) {
        /* the service puts the start values back by itself: after its quiet wait (pending), or it has ended the session
           already (it gave it up: its own return) */
        if (!wait) {
            if (!rc && s->pending_s > 0)
                fprintf(stderr, "srs: SRS's GPU service puts the card back by itself after its quiet wait (in about %d s); burner status shows the outcome.\n", s->pending_s);
            else fprintf(stderr, "srs: SRS's GPU service puts the card back by itself%s; burner status shows the outcome.\n",
                         !rc ? " after its quiet wait" : " (it has ended the tuning session already)");
            return 1;
        }
        if (gtune_session_outcome(st, s->pci, s->sid, (!rc ? s->pending_s : 0) + 60, m, sizeof m) == 1) {
            fprintf(stderr, "srs: the card is back on what it had before the profile.\n");
            return 0;
        }
        fprintf(stderr, "srs: putting the card back is not confirmed: %s\n", m[0] ? m : "no outcome in time (see burner status)");
        return 1;
    }
    if (rc == 1 && strcmp(s->code, "timeout")) {   /* answered with an error: the return was made and failed, or refused */
        fprintf(stderr, "srs: putting the card back FAILED (%s): %s\n"
                        "srs: the card may still run the profile, and SRS's GPU service does not try again. Put it back with:\n"
                        "srs:   sysreport-search burner restore start   (how it was)   or   burner restore stock   (factory settings)\n",
                s->code[0] ? s->code : "no code", s->msg[0] ? s->msg : "it gave no reason");
        return 1;
    }
    fprintf(stderr, "srs: the tuning session could not be ended now (SRS's GPU service did not answer): the card may still run the profile.\n"
                    "srs: if the service runs again within 10 minutes it puts the card back by itself after its quiet wait; later it\n"
                    "srs: does not. Check with: sysreport-search burner status (burner restore start puts back how it was).\n");
    return 1;
}

static int prof_until_exit(const char *name, burner_opts *o, char **cmd)
{
    gtune_session s;
    gtune_status *st = NULL;
    struct sigaction sa, old_int, old_term, old_hup;
    sigset_t old_mask;
    pid_t pid;
    int status = 0, rc, applied, ticks = 0;
    memset(&s, 0, sizeof s);
    g_until_sess = &s;
    {   /* what the apply prints goes to standard error: the program's own output stays its own */
        int keep = dup(1);
        fflush(stdout);
        if (keep >= 0) dup2(2, 1);
        rc = prof_apply_one(name, o);
        fflush(stdout);
        if (keep >= 0) { dup2(keep, 1); close(keep); }
    }
    g_until_sess = NULL;
    applied = rc == 0 && s.open;
    if (!applied && s.open) {   /* the session began, the change did not go through: end it at once, putting back what the card had */
        gtune_status *st2 = calloc(1, sizeof *st2);
        /* (RTM review M4: the outcome is said - the change may have reached the card, and its return can fail too) */
        if (st2) { gtune_read(st2, 0); until_end(st2, &s, 0); free(st2); }
        else fprintf(stderr, "srs: out of memory: the tuning session was not ended; SRS's GPU service puts the card back by itself after its quiet wait.\n");
    }
    if (!applied) fprintf(stderr, "srs: profile \"%s\" was NOT applied (see above); %s runs on the card's present values.\n", name, cmd[0]);
    else fprintf(stderr, "srs: profile \"%s\" is on the card while %s runs; when it ends SRS puts back what the card had before.\n", name, cmd[0]);
    fflush(NULL);
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = until_sig;
    sa.sa_flags = SA_SIGINFO;
    sigemptyset(&sa.sa_mask);
    {   /* (3.0 phase 10 triple check: blocked from before the fork until the child has its own handlers back, so a signal in
           between is neither lost nor caught by this program's handler in the child) */
        sigset_t blk;
        sigemptyset(&blk);
        sigaddset(&blk, SIGINT);
        sigaddset(&blk, SIGTERM);
        sigaddset(&blk, SIGHUP);
        sigprocmask(SIG_BLOCK, &blk, &old_mask);
    }
    sigaction(SIGINT, &sa, &old_int);
    sigaction(SIGTERM, &sa, &old_term);
    sigaction(SIGHUP, &sa, &old_hup);
    if ((pid = fork()) == 0) {
        sigaction(SIGINT, &old_int, NULL);
        sigaction(SIGTERM, &old_term, NULL);
        sigaction(SIGHUP, &old_hup, NULL);
        sigprocmask(SIG_SETMASK, &old_mask, NULL);
        execvp(cmd[0], cmd);
        fprintf(stderr, "srs: %s could not be started: %s\n", cmd[0], strerror(errno));
        _exit(127);
    }
    sigprocmask(SIG_SETMASK, &old_mask, NULL);
    if (pid < 0) { fprintf(stderr, "srs: the program could not be started: %s\n", strerror(errno)); status = 127 << 8; }
    else for (;;) {   /* wait for the program; a heartbeat every 5 s keeps the session open */
        struct timespec nap = { 0, 250 * 1000000L };
        pid_t w = waitpid(pid, &status, WNOHANG);
        if (w == pid) break;
        if (w < 0 && errno != EINTR) { status = 127 << 8; break; }
        if (g_until_sig) { kill(pid, g_until_sig); g_until_sig = 0; }   /* a signal for us is passed on; we wait for the program */
        nanosleep(&nap, NULL);
        if (applied && ++ticks >= 20) {
            ticks = 0;
            if (!st && !(st = calloc(1, sizeof *st))) continue;
            if (!st->ngpu) gtune_read(st, 0);
            if (gtune_session_heartbeat(st, &s) == 1) {
                fprintf(stderr, "srs: SRS's GPU service ended the tuning session while the program ran: %s\n", s.msg);
                applied = 0;
            }
        }
    }
    if (applied && s.open) {   /* the program ended: the session's start values back */
        if (!st && (st = calloc(1, sizeof *st))) gtune_read(st, 0);
        if (st) until_end(st, &s, 1);
        else fprintf(stderr, "srs: out of memory: the tuning session was not ended; SRS's GPU service puts the card back by itself after its quiet wait.\n");
    }
    free(st);
    sigaction(SIGINT, &old_int, NULL);
    sigaction(SIGTERM, &old_term, NULL);
    sigaction(SIGHUP, &old_hup, NULL);
    if (WIFEXITED(status)) return WEXITSTATUS(status);
    if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
    return 127;
}

/* burner profile apply NAME [burner apply's options] */
static int prof_apply(int argc, char **argv)
{
    burner_opts o;
    const char *name;
    int i, r;
    memset(&o, 0, sizeof o);
    int until = 0, cmd_i = 0;
    if (!prof_name_arg("apply", argc, argv, 4, &name)) return 2;
    for (i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--until-exit")) { until = 1; continue; }
        if (!strcmp(argv[i], "--")) { cmd_i = i + 1; break; }
        if ((r = burner_opt(argc, argv, &i, &o, "profile apply")) < 0) return 2;
        if (!r) { fprintf(stderr, "burner profile apply: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (o.pci[0]) { fprintf(stderr, "burner profile apply: a profile names its own card; --pci does not go with it\n"); return 2; }
    if (cmd_i && !until) { fprintf(stderr, "burner profile apply: a command after -- goes only with --until-exit\n"); return 2; }
    if (until) {
        if (!cmd_i || cmd_i >= argc) { fprintf(stderr, "burner profile apply --until-exit: name the program after --, as in: burner profile apply NAME --until-exit --yes -- %%command%%\n"); return 2; }
        if (o.nconfirm || o.override_lact) {
            fprintf(stderr, "burner profile apply --until-exit: --confirm and --override-lact are not taken here: a launch line is for a profile\n"
                            "inside the rated limits, with LACT not running. Nothing was sent; the program was not started.\n");
            return 2;
        }
        return prof_until_exit(name, &o, argv + cmd_i);
    }
    return prof_apply_one(name, &o);
}

static int prof_apply_one(const char *name, burner_opts *op)
{
    bpf_profile p;
    burner_opts o = *op;
    bp_want w;
    gtune_status *st;
    char why[300], what[120];
    int idx, rc;
    if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner profile apply: %s\n", why); return 2; }
    snprintf(o.pci, sizeof o.pci, "%s", p.pci);
    if (!(st = burner_card(&o, &idx, "profile apply"))) return 2;
    if (!prof_same_card(&p, &st->gpu[idx])) {
        fprintf(stderr, "burner profile apply: the card at PCI %s is not the card this profile is for (ids %04x:%04x %04x:%04x; this card:\n"
                        "%04x:%04x %04x:%04x). SRS never applies a profile to another card. Nothing was sent.\n",
                p.pci, p.vid, p.did, p.svid, p.sdid, st->gpu[idx].vendor_id, st->gpu[idx].device_id, st->gpu[idx].sub_vendor, st->gpu[idx].sub_device);
        free(st);
        return 2;
    }
    prof_print(&p, NULL);
    putchar('\n');
    prof_want(&p, &w);
    w.override_lact = o.override_lact;
    snprintf(what, sizeof what, "Apply profile \"%s\"", p.name);
    g_change_checked = p.checked ? p.checked_by : NULL;
    if (p.checked) {   /* 3.0 phase 8 triple check: "checked" holds only for the values the card had during its search */
        int cv[BPV_N];
        char cw[400];
        prof_card_values(&st->gpu[idx], cv);
        if (!bpf_checked_for(&p, cv, 0, cw, sizeof cw)) {
            printf("NOTE: this apply counts as NOT CHECKED: %s.\n\n", cw);
            snprintf(g_unchecked_why, sizeof g_unchecked_why, "%s", cw);
            g_change_checked = NULL;
        }
    }
    rc = burner_change(st, idx, &w, o.yes, o.confirm, o.nconfirm, "profile apply", what);
    g_change_checked = NULL;
    g_unchecked_why[0] = 0;
    free(st);
    return rc;
}

/* burner profile save-for-lact NAME [--lact-name X] [--yes] */
static int prof_lact(int argc, char **argv, int yes)
{
    bpf_profile p;
    gtune_status *st;
    const char *name, *lname = NULL;
    char why[300], lwhy[400], key[200], want[200], ln[80], d[400], path[600], when[40], day[16], fan[4000], *frag;
    int i, idx, other = 0, fr;
    if (!prof_name_arg("save-for-lact", argc, argv, 4, &name)) return 2;
    for (i = 5; i < argc; i++) {
        if (!strcmp(argv[i], "--lact-name")) { if (i + 1 >= argc) { fprintf(stderr, "burner profile save-for-lact: --lact-name needs a value\n"); return 2; } lname = argv[++i]; }
        else if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) continue;
        else { fprintf(stderr, "burner profile save-for-lact: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner profile save-for-lact: %s\n", why); return 2; }
    today8(day, sizeof day);
    if (lname) snprintf(ln, sizeof ln, "%s", lname); else bpf_lact_default_name(&p, day, ln, sizeof ln);
    if (!bpf_lact_name_ok(ln)) { fprintf(stderr, "burner profile save-for-lact: '%s' is not a LACT name SRS writes (1 to 64 of a-z A-Z 0-9 - _ ., not starting with - or .)\n", ln); return 2; }
    /* LACT's own file: read only, to refuse a name it has and to take its key for this card */
    bpf_lact_key(&p, want, sizeof want);
    if ((i = gtune_lact_name_taken(ln, want, key, sizeof key, &other, lwhy, sizeof lwhy)) < 0) {
        fprintf(stderr, "burner profile save-for-lact: %s. Nothing was written.\n", lwhy);
        return 1;
    }
    if (i) {
        fprintf(stderr, "burner profile save-for-lact: LACT already has a profile named \"%s\". SRS never writes over one of LACT's profiles:\n"
                        "choose another name with --lact-name. Nothing was written.\n", ln);
        return 1;
    }
    if (!key[0]) snprintf(key, sizeof key, "%s", want);
    /* the owner's decision of 2026-11-28: the fan block of LACT's main settings for this card, copied unchanged */
    if ((fr = gtune_lact_fan(key, fan, sizeof fan)) < 0) {
        fprintf(stderr, "burner profile save-for-lact: SRS cannot read the fan settings of this card in /etc/lact/config.yaml (not written the way LACT\n"
                        "writes it, or too long), so it cannot copy them. Nothing was written.\n");
        return 1;
    }
    /* SRS's own tests, as if LACT did not run and with no confirmation: a value SRS itself would not write, a power limit
       above factory and a clock offset above the suggested limit are not handed to LACT either */
    if (!(st = calloc(1, sizeof *st))) return 2;
    gtune_read(st, 0);
    if ((idx = gtune_find_pci(st, p.pci)) >= 0 && prof_same_card(&p, &st->gpu[idx])) {
        bp_want w;
        char code[32], msg[1200];
        prof_want(&p, &w);
        if (gtune_export_check(st, idx, &w, code, sizeof code, msg, sizeof msg)) {
            fprintf(stderr, "burner profile save-for-lact: SRS does not write these values into a LACT entry (%s): %s\nNothing was written.\n", code, msg);
            free(st);
            return 1;
        }
    } else {
        fprintf(stderr, "burner profile save-for-lact: the profile's card (PCI %s) is not in this PC, so SRS cannot check its values against the card's\n"
                        "ranges and SRS's limits. Nothing was written.\n", p.pci);
        free(st);
        return 2;
    }
    free(st);
    now_iso_cli(when, sizeof when);
    if (!(frag = malloc(8192))) return 2;
    if (bpf_lact_fragment(&p, ln, key, fr ? fan : NULL, when, frag, 8192)) { free(frag); fprintf(stderr, "burner profile save-for-lact: the entry cannot be made\n"); return 2; }
    snprintf(path, sizeof path, "%s/%s.yaml", bpf_lact_dir(d, sizeof d, 0), ln);
    printf("Save for LACT: SRS writes a NEW file of its own with a LACT profile named \"%s\":\n  %s\n"
           "SRS does not change LACT's settings file and does not restart LACT. The file holds:\n\n%s\n", ln, path, frag);
    printf("Fan: %s\n\n", fr ? "the fan settings of LACT's main settings for this card (fan_control_enabled, fan_control_settings, pmfw_options) are\n"
                               "copied unchanged, so choosing this profile in LACT keeps the fan as it is now" :
                               "LACT's main settings have none for this card, so the entry has none: while it is chosen LACT leaves the fan to\n"
                               "the card (its own automatic fan curve)");
    if (other)   /* (RTM review L74) */
        printf("Note: LACT's settings file also has an entry for ANOTHER card at PCI %s (other ids - an earlier card in that slot?). SRS does\n"
               "not use it: the entry above is for this card's own ids (%s).\n\n", p.pci, key);
    if (!prof_yes(yes, "Write this file? Type yes (anything else cancels): ", "profile save-for-lact")) { free(frag); return 2; }
    /* LACT's file once more, now (it may have got that name while the question was open) */
    if ((i = gtune_lact_name_taken(ln, want, NULL, 0, NULL, lwhy, sizeof lwhy))) {
        if (i < 0) fprintf(stderr, "burner profile save-for-lact: %s. Nothing was written.\n", lwhy);
        else fprintf(stderr, "burner profile save-for-lact: LACT has a profile named \"%s\" now. Nothing was written.\n", ln);
        free(frag);
        return 1;
    }
    if (gtune_lact_backup())   /* a copy of LACT's file as it is now (the LACT fingerprint), as before every change */
        fprintf(stderr, "Note: SRS could not keep its own copy of LACT's settings file (the entry is written all the same: SRS changes nothing of LACT's).\n");
    bpf_lact_dir(d, sizeof d, 1);
    if (bpf_write_file(path, frag, 1)) {
        fprintf(stderr, "burner profile save-for-lact: %s %s (%s). Nothing was written.\n", path, errno == EEXIST ? "exists already" : "cannot be written",
                errno == EEXIST ? "choose another name with --lact-name" : strerror(errno));
        free(frag);
        return 1;
    }
    free(frag);
    printf("Written: %s\nTo use it in LACT: keep a copy of /etc/lact/config.yaml, then add the lines under \"profiles:\" of this file to\n"
           "LACT's file as the administrator and choose the profile \"%s\" in LACT. SRS changed nothing of LACT's.\n"
           "This has not been tried with a real LACT yet: if LACT does not start or does not show the profile, put your copy back.\n", path, ln);
    return 0;
}

/* the start-up profile, as SRS's GPU service keeps it, against this profile. 0 = this profile is not it (b ""); 1 = it
   is, on; 2 = it is, turned off; 3 = the service keeps a start-up profile of this name for this card, but with OTHER
   values (the file was changed after it was chosen: the service applies what was chosen then, not this file).
   "It" = yours, the same name (the same file), the same card and the same four values */
static const gtune_status *g_prof_st;   /* read once per command (burner profile list / show) */
static int startup_same_name(const gtune_svc *sv, const char *name, const char *pci)
{
    return sv->boot_have && sv->boot_yours && bpf_same_file(sv->boot_name, name) && (!pci || !strcmp(sv->boot_pci, pci));
}
static int startup_of(const bpf_profile *p, char *b, size_t n)
{
    const gtune_svc *sv = g_prof_st ? &g_prof_st->svc : NULL;
    int i, same = 1;
    b[0] = 0;
    if (!sv || !startup_same_name(sv, p->name, p->pci)) return 0;
    for (i = 0; i < BPV_N; i++) if ((p->v[i] == BPF_NONE ? GTN_NONE : p->v[i]) != sv->boot_v[i]) same = 0;
    if (!same) {
        bpf_profile q;
        char vals[300];
        memset(&q, 0, sizeof q);
        for (i = 0; i < BPV_N; i++) q.v[i] = sv->boot_v[i] == GTN_NONE ? BPF_NONE : sv->boot_v[i];
        bpf_values_text(&q, vals, sizeof vals);
        snprintf(b, n, "no - but SRS's GPU service keeps a start-up profile of this name with OTHER values (%s%s): this file was changed after it "
                       "was chosen. Turn it off (burner startup off) or choose it again", vals, sv->boot_on ? "" : "; turned off");
        return 3;
    }
    if (sv->boot_on) { snprintf(b, n, "yes - applied after each start of the PC (once SRS asks from your desktop; skipped while LACT runs or is set to start)"); return 1; }
    snprintf(b, n, "chosen, but TURNED OFF: %s", sv->boot_why[0] ? sv->boot_why : "(no reason given)");
    return 2;
}


static gtune_status *prof_status(void)   /* the card(s) and the service, for the start-up column (read only) */
{
    gtune_status *st = calloc(1, sizeof *st);
    if (st) gtune_read(st, 0);
    return st;
}

static int prof_list(int argc, char **argv)
{
    bpf_profile *v = NULL;
    gtune_status *st;
    char why[300], vals[300], su[700];
    int n = 0, broken = 0, i, json = 0, m;
    for (i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--json") || !strcmp(argv[i], "-J")) json = 1;
        else { fprintf(stderr, "burner profile list: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (bpf_list(&v, &n, &broken, why, sizeof why)) { fprintf(stderr, "burner profile list: %s\n", why); return 1; }
    st = prof_status();
    g_prof_st = st;
    if (json) {
        fputs("{\"profiles\":[", stdout);
        for (i = 0; i < n; i++) { if (i) fputc(',', stdout); startup_of(&v[i], su, sizeof su); prof_json(stdout, &v[i], su); }
        printf("],\"unreadable_files\":%d,\"folder\":", broken);
        bpf_dir(why, sizeof why, 0);
        gbj_str(stdout, why);
        fputs("}\n", stdout);
    } else if (!n) {
        printf("No SRS Burner profiles yet (folder %s).\nMake one with: burner profile save NAME --from-card, or burner profile import-result RUN\n", bpf_dir(why, sizeof why, 0));
    } else {
        printf("%-24s %-14s %-11s %s\n", "Profile", "Card (PCI)", "Tier", "Values / checked by");
        for (i = 0; i < n; i++) {
            bpf_values_text(&v[i], vals, sizeof vals);
            m = startup_of(&v[i], su, sizeof su);
            printf("%-24s %-14s %-11s %s\n%-51s %s%s%s\n", v[i].name, v[i].pci, bpf_tier_label(v[i].tier), vals, "", v[i].checked ? "checked: " : "",
                   v[i].checked_by, m == 1 ? "  [START-UP]" : m == 2 ? "  [START-UP, OFF]" : m == 3 ? "  [the START-UP profile of this name has OTHER values]" : "");
        }
    }
    if (broken) fprintf(stderr, "(%d file%s in %s could not be read as a profile and %s left out)\n", broken, broken == 1 ? "" : "s", bpf_dir(why, sizeof why, 0), broken == 1 ? "is" : "are");
    if (bpf_list_more()) fprintf(stderr, "(%d more profile file%s in that folder %s not read: SRS lists at most %d profiles)\n", bpf_list_more(),
                                 bpf_list_more() == 1 ? "" : "s", bpf_list_more() == 1 ? "was" : "were", BPF_MAX);
    g_prof_st = NULL;
    free(st);
    free(v);
    return 0;
}

static int prof_show(int argc, char **argv)
{
    bpf_profile p;
    gtune_status *st;
    const char *name;
    char why[300], su[700];
    int json = argc > 5 && (!strcmp(argv[5], "--json") || !strcmp(argv[5], "-J"));
    if (!prof_name_arg("show", argc, argv, 4, &name)) return 2;
    if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner profile show: %s\n", why); return 2; }
    st = prof_status();
    g_prof_st = st;
    startup_of(&p, su, sizeof su);
    if (json) { prof_json(stdout, &p, su); fputc('\n', stdout); }
    else prof_print(&p, su);
    g_prof_st = NULL;
    free(st);
    return 0;
}

/* deleting, renaming or replacing the start-up profile turns the start-up profile off first (the service keeps it by
   name, with the values it had when it was chosen). Matched by the name (the file), the card when it is known and
   "yours" - NOT by the values, so a file edited by hand does not leave the service with a record for a profile that
   is gone. 0 = done, or it was not the start-up profile; -1 = it is and could not be turned off (said) */
static int prof_startup_off_if(const char *name, const char *pci, const char *cmd)
{
    gtune_status *st = prof_status();
    gtune_boot_answer a;
    int rc = 0;
    if (st && startup_same_name(&st->svc, name, pci)) {
        if (gtune_boot_clear(st, &a)) {
            fprintf(stderr, "burner profile %s: \"%s\" is your start-up profile, and SRS's GPU service could not turn it off (%s). Nothing was changed.\n"
                            "Turn it off first: sysreport-search burner startup off\n", cmd, name, a.msg);
            rc = -1;
        } else {
            bpf_autostart_remove();
            printf("\"%s\" was your start-up profile: it is turned off now (nothing on the card was changed).\n", name);
        }
    }
    free(st);
    return rc;
}

static int prof_rename(int argc, char **argv)
{
    bpf_profile p;
    const char *old, *nw;
    char why[300];
    if (!prof_name_arg("rename", argc, argv, 4, &old) || !prof_name_arg("rename", argc, argv, 5, &nw)) return 2;
    if (argc > 6) { fprintf(stderr, "burner profile rename: OLD NEW, nothing more\n"); return 2; }
    if (bpf_load(old, &p, why, sizeof why)) { fprintf(stderr, "burner profile rename: %s\n", why); return 2; }
    /* the new name first: the start-up profile is not turned off for a rename that cannot be done */
    if (!bpf_same_file(old, nw) && bpf_exists(nw)) {
        fprintf(stderr, "burner profile rename: a profile named \"%s\" exists already (choose another name, or delete that one first). Nothing was changed.\n", nw);
        return 1;
    }
    if (prof_startup_off_if(p.name, p.pci, "rename")) return 1;
    if (bpf_rename(old, nw, why, sizeof why)) { fprintf(stderr, "burner profile rename: %s\n", why); return 1; }
    printf("Renamed \"%s\" to \"%s\".\n", old, nw);
    return 0;
}

static int prof_tier(int argc, char **argv)
{
    bpf_profile p;
    const char *name;
    char why[300];
    int t;
    if (!prof_name_arg("tier", argc, argv, 4, &name)) return 2;
    if (argc != 6 || (t = bpf_tier_parse(argv[5])) < 0) { fprintf(stderr, "burner profile tier NAME efficiency|balanced|performance|none\n"); return 2; }
    if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner profile tier: %s\n", why); return 2; }
    p.tier = t;
    if (bpf_save(&p, 1, why, sizeof why)) { fprintf(stderr, "burner profile tier: %s\n", why); return 1; }
    printf("The tier of \"%s\" is now %s (a label only: it changes nothing on the card).\n", p.name, bpf_tier_label(t));
    return 0;
}

static int prof_delete(int argc, char **argv, int yes)
{
    bpf_profile p;
    const char *name;
    char why[300];
    if (!prof_name_arg("delete", argc, argv, 4, &name)) return 2;
    if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner profile delete: %s\n", why); return 2; }
    prof_print(&p, NULL);
    if (!prof_yes(yes, "\nDelete this profile (only the file; the card is not changed)? Type yes (anything else cancels): ", "profile delete")) return 2;
    if (prof_startup_off_if(p.name, p.pci, "delete")) return 1;
    if (bpf_delete(name, why, sizeof why)) { fprintf(stderr, "burner profile delete: %s\n", why); return 1; }
    printf("Deleted \"%s\". Nothing on the card was changed.\n", p.name);
    return 0;
}

/* burner profile import-tux-burner [--dir DIR] [--yes]: Tux Burner's saved AMD profiles, read only */
static int prof_tux(int argc, char **argv, int yes)
{
    const char *dir_opt = NULL;
    char dirs[2][600], why[300], vals[300];
    bpf_profile *in = NULL;
    gtune_status *st;
    int ni = 0, nd = 0, i, k, done = 0, failed = 0;
    for (i = 4; i < argc; i++) {
        if (!strcmp(argv[i], "--dir")) { if (i + 1 >= argc) { fprintf(stderr, "burner profile import-tux-burner: --dir needs a folder\n"); return 2; } dir_opt = argv[++i]; }
        else if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) continue;
        else { fprintf(stderr, "burner profile import-tux-burner: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (dir_opt) { snprintf(dirs[0], sizeof dirs[0], "%s", dir_opt); nd = 1; }
    else for (nd = 0; nd < 2; nd++) bpf_tux_dir(nd, dirs[nd], sizeof dirs[nd]);
    if (!(in = calloc(BPF_MAX, sizeof *in)) || !(st = prof_status())) { free(in); return 2; }
    printf("Import from Tux Burner: SRS reads Tux Burner's saved profiles (it changes nothing in Tux Burner's folder) and\n"
           "makes an SRS profile of each AMD one. An imported profile is NOT \"checked\" (SRS did not check it), so it can be\n"
           "applied with every warning but cannot be a start-up profile; its power limit is not taken over. A profile made for\n"
           "another card model than the one at its PCI address now, or with a raised voltage, is skipped.\n\n");
    for (k = 0; k < nd; k++) {
        bpf_tux_item *it = calloc(BPF_MAX, sizeof *it);
        int m, q;
        if (!it) break;
        if ((m = bpf_tux_scan(dirs[k], it, BPF_MAX)) < 0) {
            if (dir_opt || k == 0) printf("  %s: %s\n", dirs[k], errno == ENOENT ? "no such folder" : strerror(errno));
            free(it);
            continue;
        }
        printf("  Folder %s:\n", dirs[k]);
        for (q = 0; q < m && ni < BPF_MAX; q++) {
            bpf_profile p = it[q].p;
            char had[BPF_NAME_MAX + 1];
            int g, u;
            if (!it[q].ok) { printf("    %s: %s - skipped\n", it[q].file, it[q].why); continue; }
            if (!p.pci[0] || (g = gtune_find_pci(st, p.pci)) < 0 || st->gpu[g].od != 1) {
                printf("    %s: its card (PCI %s) is not in this PC as a card SRS can tune - skipped\n", it[q].file, p.pci[0] ? p.pci : "not named");
                continue;
            }
            if (!bpf_tux_model_ok(&p, st->gpu[g].vendor_id, st->gpu[g].device_id, why, sizeof why)) {   /* never bound to another card model */
                printf("    %s: %s - skipped\n", it[q].file, why);
                continue;
            }
            prof_bind(&p, &st->gpu[g]);
            if ((u = bpf_unique_name(&p, in, ni, had, sizeof had)) == 1) { printf("    %s: imported before (as \"%s\") - skipped\n", it[q].file, had); continue; }
            if (u < 0) { printf("    %s: no free name - skipped\n", it[q].file); continue; }
            bpf_values_text(&p, vals, sizeof vals);
            printf("    %s -> profile \"%s\": %s; tier %s; card %s%s%s\n", it[q].file, p.name, vals, bpf_tier_label(p.tier), p.pci, p.note[0] ? "\n      " : "", p.note);
            if (p.v[BPV_VO] != BPF_NONE && st->gpu[g].svc_floor_mv != GTN_NONE && p.v[BPV_VO] < st->gpu[g].svc_floor_mv)
                printf("      Note: %+d mV is below SRS's undervolt floor (%+d mV): SRS's GPU service will refuse to apply it.\n", p.v[BPV_VO], st->gpu[g].svc_floor_mv);
            in[ni++] = p;
        }
        if (bpf_tux_more())   /* (RTM review L76) */
            printf("    %d more .json file%s in this folder %s not read: SRS reads at most %d (the first by name).\n", bpf_tux_more(),
                   bpf_tux_more() == 1 ? "" : "s", bpf_tux_more() == 1 ? "was" : "were", BPF_MAX);
        free(it);
    }
    {   /* Tux Burner's own limits are not taken over: shown only */
        char *f;
        static const char *const lim[] = { "/etc/tux-burner/amd-vddgfx-floor-mv", "/etc/tux-burner/amd-sclk-ceiling-mhz", NULL };
        for (i = 0; lim[i]; i++)
            if ((f = gtune_sys_file(lim[i], 256, NULL, NULL))) {
                f[strcspn(f, "\r\n")] = 0;
                printf("\n  Tux Burner's limit %s is \"%.40s\". SRS does not take it over: SRS's own limits are in burner status, and the\n"
                       "  administrator moves them with: pkexec /usr/lib/srs/srs-burnerd --set-limit ... (see man 8 srs-burnerd)\n", lim[i], f);
                free(f);
            }
    }
    free(st);
    if (!ni) { printf("\nNothing to import.\n"); free(in); return 0; }
    printf("\n%d profile%s would be imported.\n", ni, ni == 1 ? "" : "s");
    if (!prof_yes(yes, "Import them? Type yes (anything else cancels): ", "profile import-tux-burner")) { free(in); return 2; }
    for (i = 0; i < ni; i++) {
        if (bpf_save(&in[i], 0, why, sizeof why)) { fprintf(stderr, "  \"%s\": %s\n", in[i].name, why); failed++; }
        else done++;
    }
    printf("Imported %d profile%s%s. Nothing in Tux Burner's folder and nothing on the card was changed.\n", done, done == 1 ? "" : "s",
           failed ? " (some could not be written, see above)" : "");
    free(in);
    return failed ? 1 : 0;
}

static int cmd_burner_profile(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner profile list [--json]\n"
        "       sysreport-search burner profile show NAME [--json]\n"
        "       sysreport-search burner profile save NAME --from-card | [--voltage-offset MV] [--sclk-offset MHZ] [--mclk MHZ]\n"
        "                                         [--power-limit W]  [--tier T] [--pci ADDR] [--replace] [--yes]\n"
        "       sysreport-search burner profile import-result RUN|FILE [--name NAME] [--yes]\n"
        "       sysreport-search burner profile apply NAME [--override-lact] [--confirm WHAT=VALUE]... [--yes]\n"
        "       sysreport-search burner profile rename OLD NEW\n"
        "       sysreport-search burner profile tier NAME efficiency|balanced|performance|none\n"
        "       sysreport-search burner profile delete NAME [--yes]\n"
        "       sysreport-search burner profile save-for-lact NAME [--lact-name LACTNAME] [--yes]\n"
        "       sysreport-search burner profile import-tux-burner [--dir FOLDER] [--yes]\n"
        "A profile is a named set of values for one card (any of voltage offset, core clock offset, highest memory clock,\n"
        "power limit), with a tier label and how it was checked; one file each in ~/.config/srs/gpu-profiles.\n"
        "  list / show        the profiles (read only); [START-UP] marks the start-up profile (burner startup)\n"
        "  save               a new profile from the card's values now (--from-card) or from typed values; not \"checked\"\n"
        "  import-result      a search result (burner history names the runs) becomes a profile: ONLY the value the\n"
        "                     search found, \"checked\" when its final check passed - checked WITH the other values the card\n"
        "                     had during the search (when the card has others, applying it counts as not checked, and it\n"
        "                     cannot be a start-up profile). It shows the profile and asks\n"
        "  apply              change the card to the profile's values: the same warnings, typed confirmations and the one\n"
        "                     request to SRS's GPU service as burner apply (its options are the same; --pci is the profile's\n"
        "                     own card, a profile is never applied to another card)\n"
        "  rename, tier       the name, the tier label (Efficiency / Balanced / Performance: a label only)\n"
        "  delete             removes the profile's file (the card is not changed); the start-up profile is turned off first\n"
        "  save-for-lact      writes a NEW file ~/.local/share/srs/lact-export/LACTNAME.yaml with a LACT profile of these\n"
        "                     values (default name srs-<profile>-<date>); a name LACT's settings file already has is refused.\n"
        "                     SRS never writes LACT's own file and never restarts LACT: you add the entry yourself\n"
        "  import-tux-burner  reads Tux Burner's saved AMD profiles (~/.config/TuxBurner/auto-uv-profiles, the older\n"
        "                     PenguinBurner folder, or --dir), shows what it would import and asks; nothing in Tux Burner's\n"
        "                     folder changes. Imported profiles are not \"checked\"; NVIDIA curve profiles cannot be imported yet\n"
        "  --yes              do not ask (scripts); without a terminal and without it nothing is written\n"
        "Only apply changes the card, and only through SRS's GPU service (srs-burnerd) after its warnings.\n"
        "Exit codes: 0 done, 1 the service refused or it failed (also: a file that cannot be written, a name that exists),\n"
        "2 SRS did not ask or write (a wrong option, cancelled, not found, no terminal, the card not in this PC).";
    const char *sub;
    int i, yes = 0;
    if (argc < 4 || !strcmp(argv[3], "--help") || !strcmp(argv[3], "-h")) { puts(usage); return argc < 4 ? 2 : 0; }
    sub = argv[3];
    for (i = 4; i < argc; i++) {
        /* RTM review M3: what follows "--" is the program of apply --until-exit and its own arguments (a game's "-h 1080"
           or "--help"): never read as SRS's options, so it can never keep the program from starting */
        if (!strcmp(argv[i], "--")) break;
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) yes = 1;
    }
    if (!strcmp(sub, "list")) return prof_list(argc, argv);
    if (!strcmp(sub, "show")) return prof_show(argc, argv);
    if (!strcmp(sub, "save")) return prof_save(argc, argv, yes);
    if (!strcmp(sub, "import-result")) return prof_import_result(argc, argv, yes);
    if (!strcmp(sub, "apply")) return prof_apply(argc, argv);
    if (!strcmp(sub, "rename")) return prof_rename(argc, argv);
    if (!strcmp(sub, "tier")) return prof_tier(argc, argv);
    if (!strcmp(sub, "delete")) return prof_delete(argc, argv, yes);
    if (!strcmp(sub, "save-for-lact")) return prof_lact(argc, argv, yes);
    if (!strcmp(sub, "import-tux-burner")) return prof_tux(argc, argv, yes);
    fprintf(stderr, "burner profile: unknown command '%s'\n%s\n", sub, usage);
    return 2;
}

/* ---- 3.0: burner startup on NAME / off / status / run: the start-up profile, kept and guarded by srs-burnerd
   (burnerd_boot.c); SRS's part is the choice (with its warning), the autostart entry, and asking after login */
/* LACT runs, or is set to start with the system: the start-up profile is skipped every time while that is so. 1 = so */
static int startup_lact_note(char *b, size_t n)
{
    int k = gtune_lact_startup(), run = k & 1, en = k & 2;
    b[0] = 0;
    if (!run && !en) return 0;
    snprintf(b, n, "LACT %s on this PC: SRS's GPU service SKIPS the start-up profile every time while that is so (LACT controls the card). "
                   "To use these values with LACT, give them to LACT instead: sysreport-search burner profile save-for-lact NAME",
             run && en ? "is running and set to start" : run ? "is running" : "is set to start with the system");
    return 1;
}

static int startup_status(void)
{
    gtune_status *st = prof_status();
    const gtune_svc *sv;
    char vals[300], lnote[500];
    bpf_profile p;
    int i;
    if (!st) return 2;
    sv = &st->svc;
    if (srs_runenv_get()->sandbox) { printf("Start-up profile: not available inside the %s sandbox (SRS does not use its GPU service from in here).\n", srs_runenv_get()->sb_name); free(st); return 0; }
    if (sv->state != GSD_RUNNING) { printf("Start-up profile: SRS's GPU service cannot be asked (%s).\n", sv->msg[0] ? sv->msg : "not running"); free(st); return 1; }
    if (!sv->boot_have) printf("Start-up profile: none. (Choose one with: sysreport-search burner startup on NAME)\n");
    else {
        memset(&p, 0, sizeof p);
        for (i = 0; i < BPV_N; i++) p.v[i] = sv->boot_v[i];
        bpf_values_text(&p, vals, sizeof vals);
        printf("Start-up profile: \"%s\" for the card at PCI %s: %s\n", sv->boot_name, sv->boot_pci, vals);
        printf("  State      %s\n", sv->boot_on ? "ON: applied once after each start, after login (skipped while LACT runs or is set to start)" : "TURNED OFF");
        if (!sv->boot_on && sv->boot_why[0]) printf("  Why off    %s\n             Turn it on again only when you know why: sysreport-search burner startup on \"%s\"\n", sv->boot_why, sv->boot_name);
        printf("  This boot  %s\n", sv->boot_skipped ? "SKIPPED once: the last time SRS had changed the card, the PC went down without shutting down;\n"
                                                      "             it stays on and is applied again after the next start that follows a clean shutdown" :
                                   sv->boot_done ? "done (applied, or chosen in this boot)" : "not applied yet");
        if (sv->boot_last[0]) printf("  Last       %s\n", sv->boot_last);
        if (!sv->boot_yours) printf("  (It is another user's start-up profile.)\n");
        printf("  Autostart  %s\n", bpf_autostart_exists() ? "your desktop asks for it after login (~/.config/autostart/srs-burner-startup.desktop)"
                                                           : "no autostart entry: your desktop does not ask for it (burner startup on writes it)");
    }
    if (sv->boot_have && sv->boot_on && startup_lact_note(lnote, sizeof lnote)) printf("  Note       %s\n", lnote);
    if (sv->unclean) printf("Note: when SRS's GPU service started, it found that the PC went down without shutting down after SRS had changed\n"
                            "the graphics card (a hard reset, a freeze or a power cut). A start-up profile that is on is skipped once, in this\n"
                            "start of the PC, and stays on.\n");
    free(st);
    return 0;
}

static int startup_run_unchecked(const gtune_status *st, char *why, size_t n);
static int cmd_burner_startup(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner startup status\n"
        "       sysreport-search burner startup on NAME [--yes]\n"
        "       sysreport-search burner startup off\n"
        "       sysreport-search burner startup run [--delay S]\n"
        "The start-up profile: ONE checked profile that SRS's GPU service applies again after each start of the PC - once,\n"
        "after you have logged in (your desktop's autostart asks for it), never while the PC starts. Off by default.\n"
        "  status   what is chosen, whether it is on, what happened last\n"
        "  on NAME  choose a profile: only a checked one (it passed SRS's final check), none past a rated limit. It shows\n"
        "           the warning, asks (type yes; --yes for scripts), then the service keeps it and SRS writes the\n"
        "           autostart entry ~/.config/autostart/srs-burner-startup.desktop. It is first applied after the next start\n"
        "  off      the service forgets it and the autostart entry is removed. Nothing on the card changes: to get the\n"
        "           card back at once use burner restore stock, or restart the PC\n"
        "  run      what the autostart entry runs: wait S seconds (default 30), then ask the service to apply it; if\n"
        "           the service cannot be asked yet or is busy, it asks again for about 30 s\n"
        "The service skips it while LACT runs or is set to start (on such a PC it is never applied: use burner profile\n"
        "save-for-lact). After a PC that went down without shutting down (a freeze, a hard reset, a power cut) while SRS\n"
        "had changed the card, it is SKIPPED once, in the next start, and stays on: the start after that applies it again\n"
        "when the one before shut down cleanly. It turns itself off after a GPU reset the kernel reports after it was\n"
        "applied, an apply that never finished, or an apply that failed or was refused. After a NORMAL shutdown or\n"
        "restart it stays on. If it misbehaves (a PC that freezes after every apply would freeze every second start),\n"
        "turn it off before you log in to the desktop (a text console: Ctrl+Alt+F3, log in, sysreport-search burner\n"
        "startup off).\n"
        "Exit codes: 0 done (run: also skipped, off, nothing kept, or not asked because your agreement is missing),\n"
        "1 the service refused or it failed (run: also when the service could not be asked for about 30 s), 2 SRS did\n"
        "not ask (a wrong option, cancelled, not found, not checked, past a rated limit, no agreement, no terminal,\n"
        "inside a sandbox).";
    const char *sub;
    if (argc < 4 || !strcmp(argv[3], "--help") || !strcmp(argv[3], "-h")) { puts(usage); return argc < 4 ? 2 : 0; }
    sub = argv[3];
    if (!strcmp(sub, "status")) return startup_status();
    if (!strcmp(sub, "off")) {
        gtune_status *st;
        gtune_boot_answer a;
        int rc = 0;
        if (argc > 4) { fprintf(stderr, "burner startup off takes nothing more\n"); return 2; }
        if (srs_runenv_get()->sandbox) {
            fprintf(stderr, "burner startup off: SRS runs inside the %s sandbox and does not use its GPU service from in here. Nothing was sent.\n", srs_runenv_get()->sb_name);
            return 2;
        }
        if (!(st = prof_status())) return 2;
        if (gtune_boot_clear(st, &a)) { fprintf(stderr, "burner startup off: SRS's GPU service could not be asked (%s)\n", a.msg); rc = 1; }
        else printf("SRS's GPU service: %s.\n", a.msg);
        if (bpf_autostart_remove()) { fprintf(stderr, "burner startup off: the autostart entry could not be removed: %s\n", strerror(errno)); rc = 1; }
        else printf("The autostart entry is removed (or was not there). Nothing on the card was changed.\n");
        free(st);
        return rc;
    }
    if (!strcmp(sub, "run")) {
        gtune_status *st;
        gtune_boot_answer a;
        int delay = 30, i, rc = 0;
        for (i = 4; i < argc; i++) {
            if (!strcmp(argv[i], "--delay") && i + 1 < argc) { if (!plan_int("--delay", argv[++i], 0, 600, &delay)) return 2; }
            else { fprintf(stderr, "burner startup run: unknown option '%s'\n", argv[i]); return 2; }
        }
        if (srs_runenv_get()->sandbox) { printf("burner startup run: inside the %s sandbox nothing is asked.\n", srs_runenv_get()->sb_name); return 0; }
        if (delay) sleep((unsigned)delay);   /* the desktop first */
        {   /* this request is what starts the service after login (socket activation): a slow start, a service still busy
               or an answer that did not come in time is asked again for about 30 s, not given up after one read. Asking
               twice is safe: the service applies at most once per boot */
            int wait_s = 30, pause_ms = 2000;
            time_t until;
            const char *tw = getenv("SRS_TESTING") ? getenv("SRS_TEST_STARTUP_WAIT_S") : NULL;
            if (tw && *tw) { wait_s = atoi(tw); if (wait_s < 0 || wait_s > 30) wait_s = 30; pause_ms = 300; }
            until = time(NULL) + wait_s;
            for (;;) {
                int again = 0;
                char why[900] = "";
                if (!(st = prof_status())) return 2;
                if (st->svc.state != GSD_RUNNING) { again = 1; snprintf(why, sizeof why, "SRS's GPU service cannot be asked (%s)", st->svc.msg[0] ? st->svc.msg : "not running"); }
                else if (!st->svc.boot_have) { printf("burner startup run: no start-up profile is kept; nothing to do (burner startup off removes this autostart entry).\n"); free(st); return 0; }
                else if (st->svc.boot_on && startup_run_unchecked(st, why, sizeof why)) {
                    /* 3.0 phase 8 triple check: "checked" must hold for the card as it is now; SRS does not ask then */
                    printf("burner startup run: skipped: %s. Nothing was sent (the start-up profile stays on; it is asked again at the next login).\n", why);
                    free(st);
                    return 0;
                }
                else {
                    rc = gtune_boot_apply(st, &a);
                    if (rc == 2 && strcmp(a.code, "no-service")) { free(st); printf("burner startup run: not asked: %s\n", a.msg); return 0; }
                    if (rc && (!strcmp(a.code, "no-service") || !strcmp(a.code, "timeout") || !strcmp(a.code, "busy"))) { again = 1; snprintf(why, sizeof why, "%s", a.msg); }
                    else if (rc) { free(st); printf("burner startup run: SRS's GPU service refused: %s\n", a.msg); return 1; }
                }
                free(st);
                if (!again) break;
                if (time(NULL) >= until) { printf("burner startup run: %s, also after asking again for about %d s; the start-up profile was not applied.\n", why, wait_s); return 1; }
                poll(NULL, 0, pause_ms);
            }
        }
        printf("burner startup run: %s: %s\n", a.outcome, a.msg);
        /* exit 1: a failed apply, and (RTM review M23) one this run turned off (outcome "off" with a code: refused, another
           card); a start-up profile that was off already says so and exits 0 */
        return !strcmp(a.outcome, "failed") || (!strcmp(a.outcome, "off") && a.code[0]) ? 1 : 0;
    }
    if (!strcmp(sub, "on")) {
        bpf_profile p;
        gtune_status *st;
        gtune_boot_answer a;
        const char *name;
        char why[400], line[80], vals[300], lnote[500], *exe;
        int i, idx, yes = 0, v[GTV_N];
        if (!prof_name_arg("startup on", argc, argv, 4, &name)) return 2;
        for (i = 5; i < argc; i++) {
            if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) yes = 1;
            else { fprintf(stderr, "burner startup on: unknown option '%s'\n", argv[i]); return 2; }
        }
        if (bpf_load(name, &p, why, sizeof why)) { fprintf(stderr, "burner startup on: %s\n", why); return 2; }
        if (!(st = prof_status())) return 2;
        idx = gtune_find_pci(st, p.pci);
        if (srs_runenv_get()->sandbox) {   /* first: nothing is asked for what cannot work */
            gtune_can_write(st, idx >= 0 ? idx : 0, why, sizeof why);
            fprintf(stderr, "burner startup on: nothing can be changed now: %s\nNothing was sent.\n", why);
            free(st);
            return 2;
        }
        if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) {
            fprintf(stderr, "burner startup on: you have not accepted the GPU tuning agreement yet. Read it and accept it first (on a terminal):\n"
                            "  sysreport-search burner agree\nNothing was sent.\n");
            free(st);
            return 2;
        }
        if (!p.checked) {
            fprintf(stderr, "burner startup on: \"%s\" is not checked (%s). Only a profile that passed SRS's final check (a search\n"
                            "result whose final check passed) can be a start-up profile. Nothing was sent.\n", p.name, p.checked_by);
            free(st);
            return 2;
        }
        if (idx < 0 || !prof_same_card(&p, &st->gpu[idx])) {
            fprintf(stderr, "burner startup on: the profile's card (PCI %s) is not in this PC, or another card is at that address. Nothing was sent.\n", p.pci);
            free(st);
            return 2;
        }
        if (!gtune_can_write(st, idx, why, sizeof why)) { fprintf(stderr, "burner startup on: nothing can be changed now: %s\nNothing was sent.\n", why); free(st); return 2; }
        {   /* none past a rated limit: no typed confirmation is ever implied at start-up */
            bp_want w;
            bw_list l;
            const gtune_gpu *g = &st->gpu[idx];
            prof_want(&p, &w);
            bw_build(g, &w, 0, &l);
            for (i = 0; i < l.n; i++)
                if (bw_startup_blocks(g, &w, &l.it[i])) {
                    fprintf(stderr, "burner startup on: %s - a value past a rated limit (it needs a typed confirmation) cannot be a start-up value.\n"
                                    "Nothing was sent.\n", l.it[i].title);
                    free(st);
                    return 2;
                }
            if (p.v[BPV_VO] != BPF_NONE && p.v[BPV_VO] < bw_startup_floor(g)) {   /* (3.0: the service's suggested floor; it checks again) */
                fprintf(stderr, "burner startup on: a start-up profile's voltage offset is never deeper than %d mV (SRS's suggested floor). Nothing was sent.\n",
                        bw_startup_floor(g));
                free(st);
                return 2;
            }
        }
        {   /* 3.0 phase 8 triple check: at start-up the values the profile does not name are the factory ones (voltage
               offset 0 mV, clock offset 0 MHz, the factory power limit; SRS does not know the factory memory clock, so
               it is not compared here). "Checked" must hold for them */
            int fv[BPV_N] = { 0, 0, BPF_NONE, BPF_NONE };
            char cw[400];
            fv[BPV_POWER] = st->gpu[idx].cap_default_w == GTN_NONE ? BPF_NONE : st->gpu[idx].cap_default_w;
            if (!bpf_checked_for(&p, fv, 1u << BPV_MCLK, cw, sizeof cw)) {
                fprintf(stderr, "burner startup on: \"%s\" cannot be a start-up profile: at start-up %s. Its \"checked\" does not hold for\n"
                                "the card's factory values, so it is not used at start-up. Nothing was sent.\n", p.name, cw);
                free(st);
                return 2;
            }
        }
        bpf_values_text(&p, vals, sizeof vals);
        {   /* the same text as the window's (burner_profile.c), wrapped for the terminal */
            const char *w = bpf_startup_warning();
            int col = 0, first = 1;
            for (; *w; w++) {
                if (*w == '\n') { putchar('\n'); col = 0; if (first) first = 0; continue; }
                if (*w == ' ' && col > 100) { putchar('\n'); col = 0; continue; }
                putchar(first ? (char)toupper((unsigned char)*w) : *w);
                col++;
            }
            putchar('\n');
        }
        printf("\nProfile \"%s\" for %s (PCI %s): %s\nChecked: %s\n", p.name, st->gpu[idx].name, p.pci, vals, p.checked_by);
        if (st->svc.boot_have && !st->svc.boot_on)   /* the reason first: it was turned off for one */
            printf("\nNOTE: SRS's GPU service TURNED the start-up profile \"%s\" OFF: %s.\nTurn a start-up profile on again only when you know "
                   "why that happened.\n", st->svc.boot_name, st->svc.boot_why[0] ? st->svc.boot_why : "(no reason given)");
        if (startup_lact_note(lnote, sizeof lnote)) printf("\nNOTE: %s\n", lnote);
        if (!yes) {
            if (!isatty(0)) { fprintf(stderr, "\nburner startup on: not done - run it in a terminal to be asked, or pass --yes. Nothing was sent.\n"); free(st); return 2; }
            if (!burner_ask("\nUse this profile at every start of the PC? Type yes (anything else cancels): ", line, sizeof line) || strcmp(line, "yes")) {
                puts("Cancelled. Nothing was sent.");
                free(st);
                return 2;
            }
        }
        for (i = 0; i < GTV_N; i++) v[i] = p.v[i] == BPF_NONE ? GTN_NONE : p.v[i];
        if ((i = gtune_boot_set(st, idx, p.name, v, &a))) {
            fprintf(stderr, "burner startup on: %s%s\n", i == 2 ? "not sent: " : "SRS's GPU service refused: ", a.msg);
            free(st);
            return i == 2 ? 2 : 1;
        }
        exe = realpath("/proc/self/exe", NULL);
        if (bpf_autostart_write(exe, 30, why, sizeof why)) {
            gtune_boot_answer b;
            free(exe);
            gtune_boot_clear(st, &b);
            fprintf(stderr, "burner startup on: the autostart entry could not be written (%s), so the service was told to forget the start-up\n"
                            "profile again. Nothing is applied at start-up.\n", why);
            free(st);
            return 1;
        }
        free(exe);
        free(st);
        printf("\nDone: \"%s\" is your start-up profile. SRS's GPU service applies it after the next start, once you have logged in\n"
               "(nothing was changed on the card now). To stop: sysreport-search burner startup off\n", p.name);
        if (startup_lact_note(lnote, sizeof lnote)) printf("BUT: %s\n", lnote);
        return 0;
    }
    fprintf(stderr, "burner startup: unknown command '%s'\n%s\n", sub, usage);
    return 2;
}

/* at login: does the start-up profile's "checked" hold for the card as it is now? 0 = it does (or SRS cannot tell which
   card: the service's own gates answer then); 1 = it does not (why): the profile file is gone or has other values than the
   service keeps, or the card has values beside it that its search did not have (3.0 phase 8 triple check) */
static int startup_run_unchecked(const gtune_status *st, char *why, size_t n)
{
    bpf_profile p;
    char w[300];
    int idx, cv[BPV_N], i;
    if (bpf_load(st->svc.boot_name, &p, w, sizeof w)) {
        snprintf(why, n, "the start-up profile \"%s\" is not among your profiles any more (%s), so SRS cannot check what it was checked with",
                 st->svc.boot_name, w);
        return 1;
    }
    for (i = 0; i < BPV_N; i++)
        if ((p.v[i] == BPF_NONE ? GTN_NONE : p.v[i]) != st->svc.boot_v[i]) {
            snprintf(why, n, "the profile \"%s\" has other values now than SRS's GPU service keeps for the start-up", p.name);
            return 1;
        }
    if (st->svc.boot_done) return 0;   /* applied (or tried) in this boot already: the service says so itself */
    if ((idx = gtune_find_pci(st, st->svc.boot_pci)) < 0) return 0;
    {   /* a change the service's own gates refuse (a value another program left in the table, ...): its refusal comes
           first - it may turn the start-up profile off, which is the stronger answer */
        bp_want w;
        char c[32], m[300];
        prof_want(&p, &w);
        if (gtune_plan_check(st, idx, &w, c, sizeof c, m, sizeof m) == 1 && strcmp(c, "lact-running")) return 0;
    }
    prof_card_values(&st->gpu[idx], cv);
    if (!bpf_checked_for(&p, cv, 0, w, sizeof w)) { snprintf(why, n, "\"%s\" counts as not checked now: %s", p.name, w); return 1; }
    return 0;
}

/* ---- 3.0: the fan (burner fan ...), the live values (burner live), the CSV of a run (burner csv) and the launch-option
   helper (burner launch-options). Only "burner fan curve / zero-rpm / auto" change anything, and only through srs-burnerd
   (gtune_fan_send), after the warning and - for a curve - the typed temperature where it reaches full speed. The others
   only read and write the user's own files. */
#include "burner_fan.h"
#include "burner_live.h"

static void fan_warn_print(int kind)
{
    const char *head, *t;
    char b[3000];
    int i;
    for (i = 0; (t = bw_fan_par(kind, i, &head)); i++) {
        bw_list l;
        memset(&l, 0, sizeof l);
        l.n = 1;
        snprintf(l.it[0].title, sizeof l.it[0].title, "%s", head);
        snprintf(l.it[0].body, sizeof l.it[0].body, "%s", t);
        bw_text(&l, b, sizeof b, 100);
        fputs(b, stdout);
    }
}

/* burner fan [status [--json]] | curve POINTS [--confirm fan=C] [--yes] | curve --suggest | zero-rpm on|off [--stop C] [--yes]
   | auto [--yes]   (--pci ADDR on every one) */
static int cmd_burner_fan(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner fan [status] [--json] [--pci ADDR]\n"
        "       sysreport-search burner fan curve T:S,T:S,... [--confirm fan=C] [--yes] [--pci ADDR]\n"
        "       sysreport-search burner fan curve --suggest [--pci ADDR]\n"
        "       sysreport-search burner fan zero-rpm on|off [--stop C] [--yes] [--pci ADDR]\n"
        "       sysreport-search burner fan auto [--yes] [--pci ADDR]\n"
        "  status       the card's fan curve (hotspot temperature : fan speed), zero RPM, the fan now, and whether SRS may\n"
        "               change it (read only)\n"
        "  curve        set the card's OverDrive fan curve: every point of it, temperature C : speed %, rising from left\n"
        "               to right, as in 35:30,47:34,60:58,72:81,85:100. SRS's rules: every point at least 15 %, on or\n"
        "               above a line that rises from 15 % at 40 C to 100 % at 85 C, never slower when hotter, the first\n"
        "               point at 40 C or lower (or the driver's lowest), the last point 100 % at 85 C or lower (the curve\n"
        "               asks for full speed from there up), inside the driver's range; no curve while zero RPM is on\n"
        "               with a stop temperature above 50 C, or while a fan program holds the fan (pwm1_enable)\n"
        "  --confirm fan=C  the typed confirmation: C = the temperature where the curve reaches 100 %. Without a terminal\n"
        "               it is required; on a terminal SRS asks you to type it\n"
        "  --suggest    print a curve that keeps SRS's rules for this card (changes nothing)\n"
        "  zero-rpm     fans may stop when the card is cool (on) or always spin (off); --stop C the temperature below\n"
        "               which they may stop (50 C or lower, inside the driver's range). Without --stop the card's own\n"
        "               must be known and 50 C or lower\n"
        "  auto         the card's own fan curve and zero-RPM setting back (its automatic fan control)\n"
        "  --yes        do not ask the last question (\"send this change?\")\n"
        "Every change goes through SRS's GPU service (srs-burnerd), which checks it again. SRS NEVER changes the fan\n"
        "while LACT runs or is set to start (LACT owns the fan then; there is no \"test anyway\" for the fan), nor\n"
        "while CoolerControl runs or is set to start (its service or its window). It never writes hwmon pwm1 /\n"
        "pwm1_enable. Tested on a made-up card only: SRS has never changed a real card's fan.\n"
        "Exit codes: 0 shown or done, 1 the service refused or it failed, 2 nothing was sent (a wrong option, a curve\n"
        "outside SRS's rules, no agreement, no terminal, cancelled, LACT or CoolerControl, no GPU service).";
    burner_opts o;
    gtune_status *st;
    gtune_fan f;
    gtune_result r;
    const char *sub = argc > 3 && argv[3][0] != '-' ? argv[3] : "status";
    const char *arg = NULL, *stop_s = NULL, *conf = NULL;
    int i, idx, json = 0, suggest = 0, rc, kind, zero_on = 0, zero_stop = BF_NONE, np = 0, full = BF_NONE, first = argc > 3 && argv[3][0] != '-' ? 4 : 3;
    bf_pt pts[BF_MAX_PTS];
    char why[600], line[80], w[400];
    memset(&o, 0, sizeof o);
    for (i = first; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        if (!strcmp(a, "--json")) { json = 1; continue; }
        if (!strcmp(a, "--suggest")) { suggest = 1; continue; }
        if (!strcmp(a, "--stop")) { if (i + 1 >= argc) { fprintf(stderr, "burner fan: --stop needs a temperature\n"); return 2; } stop_s = argv[++i]; continue; }
        if (!strcmp(a, "--confirm")) {
            if (i + 1 >= argc || strncmp(argv[i + 1], "fan=", 4) || !argv[i + 1][4]) { fprintf(stderr, "burner fan: --confirm takes fan=C (the temperature where the curve reaches 100 %%)\n"); return 2; }
            conf = argv[++i] + 4;
            continue;
        }
        if (!strcmp(a, "--yes") || !strcmp(a, "-y") || !strcmp(a, "--pci") || !strcmp(a, "--wake")) {
            if (!strcmp(a, "--wake")) { fprintf(stderr, "burner fan: --wake is not taken: SRS never wakes a card to change its fan\n"); return 2; }
            if (burner_opt(argc, argv, &i, &o, "fan") < 0) return 2;
            continue;
        }
        if (a[0] != '-' && !arg && strcmp(sub, "status") && strcmp(sub, "auto")) { arg = a; continue; }
        fprintf(stderr, "burner fan: unknown option '%s' (burner fan --help)\n", a);
        return 2;
    }
    kind = !strcmp(sub, "curve") ? GTF_CURVE : !strcmp(sub, "zero-rpm") ? GTF_ZERO : !strcmp(sub, "auto") ? GTF_AUTO : -1;
    if (kind < 0 && strcmp(sub, "status")) { fprintf(stderr, "burner fan: '%s' is not a fan command (status, curve, zero-rpm, auto)\n", sub); return 2; }
    if (kind != GTF_CURVE && (conf || suggest)) { fprintf(stderr, "burner fan: --confirm and --suggest go with curve only\n"); return 2; }
    if (kind != GTF_ZERO && stop_s) { fprintf(stderr, "burner fan: --stop goes with zero-rpm only\n"); return 2; }
    if (kind == GTF_CURVE && !suggest && (!arg || bf_parse_points(arg, pts, BF_MAX_PTS, &np, why, sizeof why))) {
        fprintf(stderr, "burner fan curve: %s\n", arg ? why : "give the curve: T:S,T:S,... (burner fan curve --suggest prints one)"); return 2;
    }
    if (kind == GTF_ZERO) {
        if (!arg || (strcmp(arg, "on") && strcmp(arg, "off"))) { fprintf(stderr, "burner fan zero-rpm: on or off\n"); return 2; }
        zero_on = !strcmp(arg, "on");
        if (stop_s && !plan_int("--stop", stop_s, 0, 255, &zero_stop)) return 2;
    }
    if (!(st = burner_card(&o, &idx, "fan"))) return 2;
    gtune_fan_read(st, idx, &f);
    if (kind < 0) {   /* status: read only */
        int can = gtune_fan_can(st, idx, &f, why, sizeof why);
        gtune_fan_words(&f, w, sizeof w);
        if (json) {
            char t[BF_POINTS_TEXT], q[700];
            printf("{\"pci\":\"%s\",\"fan_curve\":", st->gpu[idx].pci);
            if (f.curve_state == 1 && f.curve.t_lo != BF_NONE && f.curve.s_lo != BF_NONE)
                printf("\"%s\",\"range\":{\"temp_c\":[%d,%d],\"speed_pct\":[%d,%d]}", bf_points_text(f.curve.p, f.curve.n, t, sizeof t),
                       f.curve.t_lo, f.curve.t_hi, f.curve.s_lo, f.curve.s_hi);
            else if (f.curve_state == 1) printf("\"%s\",\"range\":null", bf_points_text(f.curve.p, f.curve.n, t, sizeof t));
            else printf("null");
            printf(",\"asleep\":%s", f.asleep ? "true" : "false");
            printf(",\"zero_rpm\":%s", f.zero_state == 1 ? (f.zero.v ? "true" : "false") : "null");
            if (f.stop_state == 1 && f.stop.lo != BF_NONE) printf(",\"zero_rpm_stop_c\":%d,\"zero_rpm_stop_range\":[%d,%d]", f.stop.v, f.stop.lo, f.stop.hi);
            else if (f.stop_state == 1) printf(",\"zero_rpm_stop_c\":%d,\"zero_rpm_stop_range\":null", f.stop.v);
            else printf(",\"zero_rpm_stop_c\":null");
            if (f.pwm_mode >= 0) printf(",\"pwm1_enable\":%d", f.pwm_mode); else printf(",\"pwm1_enable\":null");
            if (f.rpm >= 0) printf(",\"fan_rpm\":%.0f", f.rpm); else printf(",\"fan_rpm\":null");
            if (f.pwm >= 0) printf(",\"fan_percent\":%d", f.pwm * 100 / (f.pwm_max > 0 ? f.pwm_max : 255)); else printf(",\"fan_percent\":null");
            printf(",\"lact_running\":%s,\"lact_enabled\":%s,\"coolercontrol_running\":%s,\"coolercontrol_enabled\":%s",
                   f.lact_running ? "true" : "false", f.lact_enabled ? "true" : "false", f.cc_running ? "true" : "false", f.cc_enabled ? "true" : "false");
            bl_csv_text(can ? "" : why, q, sizeof q);
            printf(",\"srs_may_change\":%s,\"why_not\":\"", can ? "true" : "false");
            for (i = 0; why[i] && !can; i++) { if (why[i] == '"' || why[i] == '\\') putchar('\\'); putchar(why[i]); }
            printf("\",\"rules\":{\"min_percent\":%d,\"floor_from_c\":%d,\"full_by_c\":%d,\"zero_rpm_stop_max_c\":%d}}\n", BF_MIN_PCT, BF_FLOOR_FROM_C, BF_FULL_C, BF_ZERO_STOP_MAX_C);
        } else {
            printf("Fan of %s (PCI %s)\n  %s\n", st->gpu[idx].name, st->gpu[idx].pci, w);
            if (f.curve_state == 1 && f.curve.t_lo != BF_NONE && f.curve.t_hi != BF_NONE && f.curve.s_lo != BF_NONE && f.curve.s_hi != BF_NONE)
                printf("  the driver's range: %d to %d C, %d to %d %%\n", f.curve.t_lo, f.curve.t_hi, f.curve.s_lo, f.curve.s_hi);
            else if (f.curve_state == 1) printf("  the driver shows no range for its fan curve (SRS sets no curve then)\n");
            printf("  SRS's fan rules: every point at least %d %%, on or above a line from %d %% at %d C to 100 %% at %d C, the first point\n"
                   "  at %d C or lower (or the driver's lowest), the last point 100 %% at %d C or lower; a zero-RPM stop temperature of %d C or\n"
                   "  lower (also the card's own when zero RPM is turned on); no curve while zero RPM is on above %d C\n",
                   BF_MIN_PCT, BF_MIN_PCT, BF_FLOOR_FROM_C, BF_FULL_C, BF_FLOOR_FROM_C, BF_FULL_C, BF_ZERO_STOP_MAX_C, BF_ZERO_STOP_MAX_C);
            if (!f.asleep) printf("  The driver shows this curve; it does not say whether the card's firmware runs it now or its own automatic control.\n");
            printf("  SRS may change it now: %s%s\n", can ? "yes" : "no - ", can ? "" : why);
        }
        free(st);
        return 0;
    }
    if (kind == GTF_CURVE && suggest) {
        char t[BF_POINTS_TEXT], ww[300];
        bf_suggest(&f.curve, pts, &np);
        if (f.curve_state != 1 || !np) { fprintf(stderr, "burner fan curve --suggest: %s\n", f.curve_state != 1 ? "this card shows no fan curve SRS can set" : "no curve keeps SRS's rules inside this card's range"); free(st); return 2; }
        printf("%s\n  (%s; from %d C up the curve asks for full speed - not checked on a real card). Nothing was changed. To set it: burner fan curve %s\n", bf_points_text(pts, np, t, sizeof t),
               bf_points_words(pts, np, ww, sizeof ww), bf_full_c(pts, np), t);
        free(st);
        return 0;
    }
    if (srs_runenv_get()->sandbox && !gtune_can_write(st, idx, why, sizeof why)) {   /* first, as burner apply: no agreement asked for what cannot work */
        fprintf(stderr, "burner fan: nothing can be changed now: %s\nNothing was sent.\n", why);
        free(st);
        return 2;
    }
    if (gtune_agreement_get(NULL, 0) != BURNER_AGREEMENT_VERSION) {
        fprintf(stderr, "burner fan: you have not accepted the GPU tuning agreement yet: sysreport-search burner agree\nNothing was sent.\n");
        free(st);
        return 2;
    }
    if (!gtune_fan_can(st, idx, &f, why, sizeof why)) { fprintf(stderr, "burner fan: SRS does not change the fan now: %s.\nNothing was sent.\n", why); free(st); return 2; }
    if (!strcmp(st->gpu[idx].svc_session, "yours")) {
        fprintf(stderr, "burner fan: an SRS window (or a search) of yours holds a tuning session on this card: change it there. Nothing was sent.\n");
        free(st);
        return 2;
    }
    if (kind == GTF_CURVE) {
        char ww[300];
        if (bf_check_curve(&f.curve, pts, np, why, sizeof why)) { fprintf(stderr, "burner fan curve: SRS does not set this curve: %s.\nNothing was sent.\n", why); free(st); return 2; }
        if (!gtune_fan_curve_ok(&f, why, sizeof why)) { fprintf(stderr, "burner fan curve: SRS does not set a curve now: %s.\nNothing was sent.\n", why); free(st); return 2; }
        full = bf_full_c(pts, np);
        printf("Set the fan curve of %s (PCI %s) to: %s\nFrom %d C (hotspot) up the curve asks for full speed (not checked on a real card).\n\n", st->gpu[idx].name, st->gpu[idx].pci, bf_points_words(pts, np, ww, sizeof ww), full);
    } else if (kind == GTF_ZERO) {
        if (f.zero_state != 1 || bf_check_zero(&f.zero, f.stop_state == 1 ? &f.stop : NULL, zero_on, zero_stop, why, sizeof why)) {
            fprintf(stderr, "burner fan zero-rpm: %s.\nNothing was sent.\n", f.zero_state != 1 ? "this card's driver offers no zero-RPM setting" : why);
            free(st);
            return 2;
        }
        printf("Zero RPM on %s (PCI %s): %s", st->gpu[idx].name, st->gpu[idx].pci, zero_on ? "on - fans may stop when the card is cool" : "off - the fans always spin");
        if (zero_stop != BF_NONE) printf(", stop temperature %d C", zero_stop);
        printf(".\n\n");
    } else printf("Fans of %s (PCI %s) back to automatic.\n\n", st->gpu[idx].name, st->gpu[idx].pci);
    fan_warn_print(kind == GTF_CURVE ? BW_FAN_CURVE : kind == GTF_ZERO ? BW_FAN_ZERO : BW_FAN_AUTO);
    if (kind == GTF_CURVE) {
        char want[16];
        snprintf(want, sizeof want, "%d", full);
        if (conf) {
            if (strcmp(conf, want)) { fprintf(stderr, "\nburner fan curve: --confirm fan=%s does not match this curve (it reaches full speed at %s C). Nothing was sent.\n", conf, want); free(st); return 2; }
        } else {
            if (!isatty(0)) { fprintf(stderr, "\nburner fan curve: this needs --confirm fan=%s (the temperature where the curve reaches full speed). Nothing was sent.\n", want); free(st); return 2; }
            snprintf(line, sizeof line, "\nType %s (the temperature from which the curve asks for full speed) to confirm: ", want);
            {
                char typed[40];
                if (!burner_ask(line, typed, sizeof typed) || strcmp(typed, want)) { puts("Cancelled. Nothing was sent."); free(st); return 2; }
            }
        }
    }
    if (!o.yes) {
        if (!isatty(0)) { fprintf(stderr, "\nburner fan: not sent - run it in a terminal to be asked, or pass --yes. Nothing was changed.\n"); free(st); return 2; }
        if (!burner_ask("\nSend this change to SRS's GPU service now? Type yes (anything else cancels): ", line, sizeof line) || strcmp(line, "yes")) {
            puts("Cancelled. Nothing was sent."); free(st); return 2;
        }
    }
    rc = gtune_fan_send(st, idx, kind, pts, np, full, zero_on, zero_stop, NULL, &r);
    if (rc == 0) {
        gtune_fan_read(st, idx, &f);
        gtune_fan_words(&f, w, sizeof w);
        printf("\nDone. The card's fan: %s.\n", w);
        if (r.note[0]) printf("The service notes: %s\n", r.note);
        printf("To undo: sysreport-search burner fan auto (the card's own fan settings), or burner restore stock.\n");
        free(st);
        return 0;
    }
    printf("\n%s%s\n", r.unknown ? "NOT KNOWN whether the fan changed: " : rc == 2 ? "Not sent: " : "The GPU service did not make the change: ", r.words[0] ? r.words : r.code);
    if (r.error[0]) printf("The service said: %s\n", r.error);
    free(st);
    return rc == 2 ? 2 : 1;
}

/* burner live [--pci ADDR] [--seconds N] [--interval-ms MS] [--csv FILE|-]: the live strip's values (read only) */
static int cmd_burner_live(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner live [--pci ADDR] [--seconds N] [--interval-ms MS] [--csv FILE|-]\n"
        "  the card's live values once a second (the SRS Burner tab's live strip): clock, voltage, hotspot / edge /\n"
        "  memory temperature, power, fan, and what the card's firmware says holds it back now (\"limited by\": power,\n"
        "  current, temperature, other, nothing - or not reported)\n"
        "  --seconds N      how long (1 .. 86400, default 1: one line)\n"
        "  --interval-ms MS between samples (100 .. 60000, default 1000)\n"
        "  --csv FILE       write the samples as CSV into a NEW file (an existing file is never written over); - = to\n"
        "                   standard output\n"
        "Read only: it never changes the card, never asks SRS's GPU service to change anything, and never wakes a card\n"
        "that is asleep. Each sample reads only that card's sensors (no other card, no OverDrive table); a card that may sleep\n"
        "(no screen on it, power control \"auto\") is read only every few seconds, so that it can.\n"
        "Exit codes: 0 done, 1 no such card, 2 a wrong option, or the file or standard output could not be written.";
    burner_opts o;
    gtune_status *st;
    const char *csv = NULL;
    int i, idx, secs = 1, ms = 1000, n, k;
    FILE *out = NULL;
    struct timespec t0, now;
    memset(&o, 0, sizeof o);
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        if (!strcmp(a, "--pci")) { if (burner_opt(argc, argv, &i, &o, "live") < 0) return 2; continue; }
        if ((!strcmp(a, "--seconds") || !strcmp(a, "--interval-ms") || !strcmp(a, "--csv")) && i + 1 >= argc) { fprintf(stderr, "burner live: %s needs a value\n", a); return 2; }
        if (!strcmp(a, "--seconds")) { if (!plan_int(a, argv[++i], 1, 86400, &secs)) return 2; }
        else if (!strcmp(a, "--interval-ms")) { if (!plan_int(a, argv[++i], 100, 60000, &ms)) return 2; }
        else if (!strcmp(a, "--csv")) csv = argv[++i];
        else { fprintf(stderr, "burner live: unknown option '%s'\n", a); return 2; }
    }
    if (!(st = burner_card(&o, &idx, "live"))) return 1;
    if (csv && !strcmp(csv, "-")) out = stdout;
    else if (csv && !(out = bl_create(csv))) { fprintf(stderr, "burner live: %s cannot be made (%s; an existing file is never written over)\n", csv, strerror(errno)); free(st); return 2; }
    if (out) bl_csv_header(out);
    n = (int)(((long)secs * 1000 + ms - 1) / ms);
    if (n < 1) n = 1;
    {   /* 3.0 phase 10 triple check: a card that may sleep (power control auto, no screen on it) is read only every
           autosuspend delay + 1 s, so it can fall asleep between two readings (and is not read once it does) */
        int gap = bl_sleep_gap_ms(gtune_test_root(), st->gpu[idx].pci);
        if (gap > ms && n > 1) {
            fprintf(stderr, "burner live: this card may sleep (no screen on it, power control \"auto\"): paused so the card can sleep - one reading every %.1f s instead of every %.1f s\n",
                    gap / 1000.0, ms / 1000.0);
            n = (int)(((long)secs * 1000 + gap - 1) / gap);
            if (n < 1) n = 1;
            ms = gap;
        }
    }
    clock_gettime(CLOCK_MONOTONIC, &t0);
    for (k = 0; k < n; k++) {
        bl_sample s;
        clock_gettime(CLOCK_MONOTONIC, &now);
        s.t_s = (double)(now.tv_sec - t0.tv_sec) + (now.tv_nsec - t0.tv_nsec) / 1e9;
        if (bl_read(gtune_test_root(), st->gpu[idx].pci, &s)) { fprintf(stderr, "burner live: the card at PCI %s is gone\n", st->gpu[idx].pci); break; }
        if (out) {
            bl_csv_row(out, &s);
            if (fflush(out) || ferror(out)) { fprintf(stderr, "burner live: the samples could not be written (%s)\n", strerror(errno)); if (out != stdout) fclose(out); free(st); return 2; }
        }
        if (out != stdout) {
            if (s.asleep) printf("%5.1f s  the card is asleep (not read, not woken)\n", s.t_s);
            else {
                printf("%5.1f s ", s.t_s);
                if (s.clock_mhz >= 0) printf(" %.0f MHz", s.clock_mhz);
                if (s.vddgfx_mv >= 0) printf("  %.0f mV", s.vddgfx_mv);
                if (s.junction_c >= 0) printf("  %.0f C hotspot", s.junction_c); else if (s.edge_c >= 0) printf("  %.0f C edge", s.edge_c);
                if (s.mem_c >= 0) printf("  %.0f C memory", s.mem_c);
                if (s.power_w >= 0) printf("  %.0f W", s.power_w);
                if (s.fan_rpm >= 0) printf("  %.0f RPM", s.fan_rpm);
                if (s.fan_pct >= 0) printf("  fan %d %%", s.fan_pct);
                printf("  limited by: %s%s%s%s\n", s.limited, s.reasons[0] ? " (" : "", s.reasons, s.reasons[0] ? ")" : "");
            }
            if (fflush(stdout) || ferror(stdout)) { fprintf(stderr, "burner live: standard output could not be written (%s)\n", strerror(errno)); if (out) fclose(out); free(st); return 2; }
        }
        if (k + 1 < n) { struct timespec nap = { ms / 1000, (long)(ms % 1000) * 1000000L }; nanosleep(&nap, NULL); }
    }
    if (out && out != stdout && fclose(out)) { fprintf(stderr, "burner live: %s could not be written whole\n", csv); free(st); return 2; }
    if (out && out != stdout) printf("Written: %s\n", csv);
    free(st);
    return 0;
}

/* burner csv RUN|FILE [--out FILE|-]: a search's run record as CSV (read only) */
static int cmd_burner_csv(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner csv RUN|FILE [--out FILE|-]\n"
        "  a search's steps as CSV (one line per step and per load of the final check: the value, the verdict, the\n"
        "  failure, the seconds, the speed, the errors, the hottest temperature, the power, the clock, the bandwidth):\n"
        "  RUN is a run's name as burner history lists it (~/.local/state/srs/burner-runs/RUN.json), or a run record's path\n"
        "  --out FILE   into a NEW file (an existing file is never written over); default and - = standard output\n"
        "Read only. Exit codes: 0 written, 1 not found, not a plain file or not a whole run record (nothing is written then),\n"
        "2 a wrong option, or the file or standard output could not be written.";
    const char *run = NULL, *outp = NULL;
    char path[700], dir[500], why[300], *text;
    FILE *out = stdout, *in;
    size_t len = 0, cap = 0;
    int i, rc;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        if (!strcmp(argv[i], "--out")) { if (i + 1 >= argc) { fprintf(stderr, "burner csv: --out needs a file\n"); return 2; } outp = argv[++i]; }
        else if (argv[i][0] != '-' && !run) run = argv[i];
        else { fprintf(stderr, "burner csv: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (!run) { fprintf(stderr, "burner csv: name the run (burner history lists them)\n"); return 2; }
    if (strchr(run, '/')) snprintf(path, sizeof path, "%s", run);
    else if (strspn(run, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.") != strlen(run) || run[0] == '.') { fprintf(stderr, "burner csv: '%s' is not a run's name\n", run); return 2; }
    else snprintf(path, sizeof path, "%s/%s.json", gtr_runs_dir(dir, sizeof dir), run);
    if (!(in = bl_open_read(path, why, sizeof why))) { fprintf(stderr, "burner csv: %s\n", why); return 1; }   /* (a plain file only: 3.0 phase 10 triple check) */
    text = NULL;
    for (;;) {
        if (len + 4096 + 1 > cap) { char *nt = realloc(text, cap = cap ? cap * 2 : 65536); if (!nt || cap > 64u * 1024 * 1024) { free(nt ? nt : text); fclose(in); fprintf(stderr, "burner csv: the record is too large\n"); return 1; } text = nt; }
        size_t r = fread(text + len, 1, 4096, in);
        len += r;
        if (r < 4096) break;
    }
    fclose(in);
    text[len] = 0;
    if (outp && strcmp(outp, "-") && !(out = bl_create(outp))) { fprintf(stderr, "burner csv: %s cannot be made (%s; an existing file is never written over)\n", outp, strerror(errno)); free(text); return 2; }
    rc = bl_csv_run(text, out, why, sizeof why);
    free(text);
    if (out != stdout) {
        int werr = ferror(out);
        if (fclose(out) || werr || rc) { fprintf(stderr, "burner csv: %s\n", rc ? why : "the file could not be written whole"); unlink(outp); return rc ? 1 : 2; }
        printf("Written: %s\n", outp);
    } else if (rc) { fprintf(stderr, "burner csv: %s\n", why); return 1; }
    else if (fflush(stdout) || ferror(stdout)) { fprintf(stderr, "burner csv: standard output could not be written (%s)\n", strerror(errno)); return 2; }
    return 0;
}

/* burner launch-options NAME: the launch-option helper's text (read only; it never edits a launcher's files) */
static int cmd_burner_launch(int argc, char **argv)
{
    char steam[400], wrap[400], why[300], exe[300];
    if (argc < 4 || !strcmp(argv[3], "--help") || !strcmp(argv[3], "-h")) {
        puts("usage: sysreport-search burner launch-options NAME\n"
             "  the text to copy into a game's launch options so that profile NAME is applied while the game runs and the\n"
             "  card goes back to what it had when the game ends (burner profile apply NAME --until-exit --yes -- ...).\n"
             "  It only PRINTS the text: it never edits Steam's or any launcher's files. A profile with a value past a\n"
             "  rated limit cannot be used this way (it needs the typed number); while LACT runs nothing is applied and\n"
             "  the game runs on the card's present values.");
        return argc < 4 ? 2 : 0;
    }
    if (argc > 4) { fprintf(stderr, "burner launch-options: one profile name (quote it when it has spaces)\n"); return 2; }
    {
        bpf_profile p;
        if (bpf_load(argv[3], &p, why, sizeof why)) { fprintf(stderr, "burner launch-options: %s\n", why); return 2; }
    }
    if (bl_launch_text(bl_launch_exe(exe, sizeof exe), argv[3], steam, sizeof steam, wrap, sizeof wrap, why, sizeof why)) {
        fprintf(stderr, "burner launch-options: %s\n", why);
        return 2;
    }
    printf("Steam (Properties > Launch options):\n  %s\n\nOther launchers (a wrapper or command prefix before the game's command):\n  %s\n\n"
           "While the game runs SRS keeps a tuning session open; when the game ends the card goes back to what it had\n"
           "before. If SRS stops unexpectedly, SRS's GPU service puts that back by itself. Nothing was changed: this only\n"
           "prints the text (SRS never edits Steam's or a launcher's files).\n", steam, wrap);
    return 0;
}

/* burner status / gpu-tune status [--json] [--pci ADDR | --all] [--wake]: what a graphics card is set to, the limits, SRS's
   GPU service (srs-burnerd), LACT. Read-only. "burner plan" shows what the service would write; "burner apply / restore"
   change a setting, through srs-burnerd only, after the warnings (3.0 phase 4). */
static int cmd_gpu_tune(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search burner status [--json] [--pci ADDR | --all] [--wake]     (gpu-tune is the same command)\n"
        "       sysreport-search burner plan ...     (what SRS's GPU service would write, changes nothing; plan --help)\n"
        "       sysreport-search burner agree        (the one-time GPU tuning agreement; agree --help)\n"
        "       sysreport-search burner apply ...    (try a setting, through SRS's GPU service; apply --help)\n"
        "       sysreport-search burner restore start|stock|lact   (go back; restore --help)\n"
        "       sysreport-search burner events       (the GPU resets SRS's GPU service has seen; events --help)\n"
        "       sysreport-search burner curve        (an NVIDIA card's voltage / clock curve, read only; untested; curve --help)\n"
        "       sysreport-search burner search undervolt ...   (Find a safe undervolt, step by step; search --help)\n"
        "       sysreport-search burner history      (the searches that ran; history --help)\n"
        "       sysreport-search burner profile ...  (profiles: list, save, import a result, apply, Save for LACT, import from\n"
        "                                            Tux Burner; profile --help)\n"
        "       sysreport-search burner startup ...  (the start-up profile: status, on NAME, off; startup --help)\n"
        "       sysreport-search burner fan ...      (the fan curve and zero RPM, never while LACT or CoolerControl runs;\n"
        "                                            fan --help)\n"
        "       sysreport-search burner live ...     (the live values and what limits the card, read only; live --help)\n"
        "       sysreport-search burner csv RUN      (a search's steps as CSV, read only; csv --help)\n"
        "       sysreport-search burner launch-options NAME   (the text for a game's launch options; it only prints it)\n"
        "       sysreport-search burner expert ...   (the expert GPU pages, read only: status, on, off, clock-limits,\n"
        "                                            power-details; expert --help)\n"
        "       sysreport-search burner vrm          (Power stages (VRM), detection only; it prints a large warning first)\n"
        "  status        what the graphics card is set to right now (voltage offset, clock offset, memory clock,\n"
        "                power limit), the limits, and the state of SRS's GPU service (srs-burnerd) and LACT\n"
        "  --json        the same as one JSON object (with --all: a list of them)\n"
        "  --pci ADDR    the card at this PCI address (as in 0000:03:00.0); default: the first card with tuning controls\n"
        "  --all         every graphics card\n"
        "  --wake        also read a card that is asleep (powered down to save energy); reading wakes it\n"
        "burner status only reads: the kernel's files under /sys, two read requests to SRS's GPU service\n"
        "srs-burnerd (status and gpu_capabilities) and LACT's settings file. It never changes a clock, a voltage,\n"
        "a power limit or a fan, and it never changes LACT's settings. Changes are made with burner apply / restore\n"
        "(or the SRS Burner tab), which ask first and go through srs-burnerd only (see man 8 srs-burnerd).\n"
        "Exit codes: 0 shown, 1 no graphics card found, 2 a wrong option.";
    static const char *const later[] = { "auto-uv", "auto-oc", "efficiency", "export-lact", NULL };   /* auto-oc: burner search overclock; efficiency: burner search efficiency */   /* auto-uv: now burner search undervolt; export-lact: burner profile save-for-lact */
    gtune_status *st;
    srs_out o;
    char pci[16] = "";
    int i, json = 0, all = 0, wake = 0, idx;
    if (argc < 3 || !strcmp(argv[2], "--help") || !strcmp(argv[2], "-h")) { puts(usage); return argc < 3 ? 2 : 0; }
    for (i = 0; later[i]; i++)
        if (!strcmp(argv[2], later[i])) {
            fprintf(stderr, "burner: '%s' is not a command of SRS. 'burner status', 'plan', 'agree', 'apply', 'restore', 'events', 'curve',\n"
                            "        'search undervolt | overclock | efficiency | vram', 'history', 'fan', 'live', 'csv', 'launch-options',\n"
                            "        'profile', 'startup', 'expert' and 'vrm' are%s (burner --help lists them).\n", argv[2],
                            !strcmp(argv[2], "export-lact") ? " (for LACT: burner profile save-for-lact NAME)" : !strcmp(argv[2], "auto-oc") ?
                            " (the overclock search: burner search overclock)" : !strcmp(argv[2], "efficiency") ? " (burner search efficiency)" :
                            !strcmp(argv[2], "auto-uv") ? " (burner search undervolt)" : "");
            return 2;
        }
    if (!strcmp(argv[2], "plan")) return cmd_burner_plan(argc, argv);
    if (!strcmp(argv[2], "vrm")) return cmd_burner_expert(argc, argv, 3, "vrm");   /* 3.0: the warning first, every time */
    if (!strcmp(argv[2], "expert")) return cmd_burner_expert(argc, argv, 3, NULL);
    if (!strcmp(argv[2], "agree")) return cmd_burner_agree(argc, argv);
    if (!strcmp(argv[2], "apply")) return cmd_burner_apply(argc, argv);
    if (!strcmp(argv[2], "restore")) return cmd_burner_restore(argc, argv);
    if (!strcmp(argv[2], "curve")) return cmd_burner_curve(argc, argv);
    if (!strcmp(argv[2], "events")) return cmd_burner_events(argc, argv);
    if (!strcmp(argv[2], "fan")) return cmd_burner_fan(argc, argv);
    if (!strcmp(argv[2], "live")) return cmd_burner_live(argc, argv);
    if (!strcmp(argv[2], "csv")) return cmd_burner_csv(argc, argv);
    if (!strcmp(argv[2], "launch-options")) return cmd_burner_launch(argc, argv);
    if (!strcmp(argv[2], "search")) return cmd_burner_search(argc, argv);
    if (!strcmp(argv[2], "history")) return cmd_burner_history(argc, argv);
    if (!strcmp(argv[2], "profile") || !strcmp(argv[2], "profiles")) {
        if (argc == 3 && !strcmp(argv[2], "profiles")) { char *a2[] = { argv[0], argv[1], argv[2], "list", NULL }; return cmd_burner_profile(4, a2); }
        return cmd_burner_profile(argc, argv);
    }
    if (!strcmp(argv[2], "startup")) return cmd_burner_startup(argc, argv);
    if (!strcmp(argv[2], "import-tux-burner")) {   /* the design's name: the same as burner profile import-tux-burner */
        char *a2[24];
        int i2, n2 = 0;
        a2[n2++] = argv[0]; a2[n2++] = argv[1]; a2[n2++] = "profile"; a2[n2++] = "import-tux-burner";
        for (i2 = 3; i2 < argc && n2 < 23; i2++) a2[n2++] = argv[i2];
        a2[n2] = NULL;
        return cmd_burner_profile(n2, a2);
    }
    if (strcmp(argv[2], "status")) { fprintf(stderr, "burner: unknown command '%s'\n%s\n", argv[2], usage); return 2; }
    for (i = 3; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        else if (!strcmp(a, "--json") || !strcmp(a, "-J")) json = 1;
        else if (!strcmp(a, "--all")) all = 1;
        else if (!strcmp(a, "--wake")) wake = 1;
        else if (!strcmp(a, "--pci")) {
            if (i + 1 >= argc) { fprintf(stderr, "gpu-tune: --pci needs a value\n"); return 2; }
            if (!pci_addr_ok(argv[++i], pci, sizeof pci)) { fprintf(stderr, "gpu-tune: --pci needs a PCI address such as 0000:03:00.0 (got '%s')\n", argv[i]); return 2; }
        } else { fprintf(stderr, "gpu-tune: unknown option '%s'\n", a); return 2; }
    }
    if (all && pci[0]) return usage_error("gpu-tune: --all and --pci do not go together");
    if (!(st = calloc(1, sizeof *st))) return 2;
    gtune_read_pci(st, wake, pci);   /* --pci ADDR --wake wakes that card only; --wake alone (or --all) every sleeping card */
    if (!st->ngpu) {
        fprintf(stderr, "gpu-tune: %s\n", st->testmode ? "test mode without a made-up /sys - the real graphics card, SRS's GPU service and LACT are not read"
                                                         : "no graphics card found (nothing under /sys/class/drm with a PCI device)");
        free(st);
        return 1;
    }
    idx = all ? -1 : pci[0] ? gtune_find_pci(st, pci) : gtune_pick(st);
    if (pci[0] && idx < 0) { fprintf(stderr, "gpu-tune: no graphics card at PCI %s (see gpu-tune status --all)\n", pci); free(st); return 2; }
    if (json) gtune_json(stdout, st, idx);
    else { so_text_init(&o, stdout); gtune_render(&o, st, idx); }
    free(st);
    return 0;
}

/* ---- cpu (SRS 4.0 "see everything", chain C): `cpu status | monitor | checks | mce`. Reads only, except that `checks` runs
   user-started CPU loads (cpu_checks.c) after asking. status: what can be read on this PC and why not; monitor: the CPU
   Monitor's sample (cpu_mon.c), once or every second; checks: the four CPU checks; mce: the machine-check monitor
   (mce_monitor.c). Exit codes (C's own row of the CLI reference): 0 done, nothing found; 1 a check found something (stretching,
   a wrong result, a machine-check error) or mce saw errors; 2 usage; 3 not possible here, or refused by the load gate, or a
   result that is not complete (never cleaner than what was read); 130 a check was interrupted. ---- */
#include "mce_monitor.h"
#include "cpu_checks.h"
#include "cpu_hwread.h"
#include "cpu_mon.h"
#include "cpu_pm.h"
#include "load_gate.h"
#include "run_record.h"
#include "tjson.h"
#include <sys/stat.h>

static const char *const cpu_usage =
    "usage: sysreport-search cpu status [--json]\n"
    "       sysreport-search cpu monitor [--once | --count N] [--interval S] [--json | --csv] [--pm-index LIST]\n"
    "       sysreport-search cpu checks boost|stretch|vf|efficiency [--cores LIST] [--secs N] [--yes]\n"
    "       sysreport-search cpu mce [--follow]\n"
    "  status   what can be read on this PC and why not: the ryzen_smu driver, the PM table version and which of its fields\n"
    "           are read, the Curve Optimizer read, SRS's GPU service and its four CPU abilities, the MSR CPUs it was handed,\n"
    "           ec_sys and the machine-check log. Reads nothing from the hardware itself (no PM table read, no MSR, no EC).\n"
    "  monitor  the CPU Monitor's sample (what holds the CPU back, per-core clocks, voltage, temperature), every second until\n"
    "           Ctrl+C, or --once / --count N. --interval S is clamped to 1 s or more: the PM table is read at most once a\n"
    "           second. --json is one object per line, --csv one row per core. --pm-index 2,3,61-63 adds the PM table's raw\n"
    "           floats at those indices, labelled \"raw, not interpreted\" (the table is readable by every user; it never makes a\n"
    "           field that waits for the author's check appear).\n"
    "  checks   boost (Boost by core count), stretch (Clock stretch & frequency), vf (V/F picture), efficiency: CPU loads that\n"
    "           watch what the CPU does under them. It asks first (\"Start? [y/N]\"), or --yes. --secs N is the seconds per step,\n"
    "           --cores LIST only those cores (\"Core N\"). Another SRS load running refuses it (exit 3); another program's\n"
    "           benchmark asks \"Start anyway?\" (no terminal: exit 3, unless --yes). The table is printed and saved to\n"
    "           ~/.cache/srs/cpu-check-*.txt. Ctrl+C stops it.\n"
    "  mce      machine-check reports in the kernel log since boot: counted per core, per bank (unit) and per kind,\n"
    "           each in plain words. A wrapped kernel log is completed from the systemd journal (journalctl -k -b 0, 4.0.1).\n"
    "           A log this user cannot read, lost lines and a wrapped log the journal cannot fill are said, never shown as\n"
    "           \"no errors\". --follow keeps reading and prints every new report as it arrives (Ctrl+C ends it)\n"
    "  Read only (/dev/kmsg and the journal as this user). Exit status: 0 done, nothing found; 1 a check found something (stretching, a wrong\n"
    "  result, a machine-check error) or mce saw errors; 2 usage; 3 not possible here, refused by the load gate, or not read\n"
    "  completely (never cleaner than the result); 130 a check was interrupted.";

static volatile sig_atomic_t cpu_stop;
static void cpu_on_sig(int sig) { (void)sig; cpu_stop = 1; }

/* a quit signal the command was started with ignored (nohup's SIGHUP, SIGINT in a background job) stays ignored, as in cycle */
static void cpu_signals(void)
{
    static const int qs[3] = { SIGINT, SIGTERM, SIGHUP };
    int i;
    cpu_stop = 0;
    for (i = 0; i < 3; i++) {
        struct sigaction old, sa;
        if (sigaction(qs[i], NULL, &old) == 0 && old.sa_handler == SIG_IGN) continue;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = cpu_on_sig;
        sigaction(qs[i], &sa, NULL);
    }
}

static void cpu_nap(double s)   /* sleeps s seconds in short slices; ends early on a stop signal */
{
    while (s > 0 && !cpu_stop) {
        double d = s > 0.1 ? 0.1 : s;
        struct timespec ts;
        ts.tv_sec = 0;
        ts.tv_nsec = (long)(d * 1e9);
        nanosleep(&ts, NULL);
        s -= d;
    }
}

static double cpu_mono(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + ts.tv_nsec / 1e9;
}

static int cpu_is_test(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* the made-up /sys of a test (cpu_topo.c's rule: SRS_TESTING=1 and an absolute SRS_TEST_SYSFS_ROOT), else "" */
static const char *cpu_sysroot(void)
{
    const char *r = getenv("SRS_TEST_SYSFS_ROOT");
    if (!cpu_is_test() || !r || r[0] != '/' || !r[1] || strlen(r) >= 200) return "";
    return r;
}

/* JSON out (stdout) */
static void cj_str(const char *s)
{
    putchar('"');
    for (; s && *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { putchar('\\'); putchar(c); }
        else if (c < 0x20) printf("\\u%04x", c);
        else putchar(c);
    }
    putchar('"');
}
static void cj_bool(int b) { fputs(b ? "true" : "false", stdout); }

/* a decimal list "2,3,61-63" -> ascending-as-given indices (at most cap). 0 = ok; -1 = a bad list (a number, a range backwards,
   an empty item, a negative one, more than cap) */
static int cpu_parse_list(const char *s, int *out, int cap, int *n, int max_value)
{
    *n = 0;
    if (!s || !*s) return -1;
    for (;;) {
        char *e;
        long a, b;
        if (*s < '0' || *s > '9') return -1;
        a = strtol(s, &e, 10);
        b = a;
        if (*e == '-') {
            s = e + 1;
            if (*s < '0' || *s > '9') return -1;
            b = strtol(s, &e, 10);
        }
        if (a > max_value || b > max_value || b < a) return -1;
        for (; a <= b; a++) { if (*n >= cap) return -1; out[(*n)++] = (int)a; }
        if (!*e) return 0;
        if (*e != ',') return -1;
        s = e + 1;
    }
}

/* ---- mce ---- */

/* the exit status of what the log said: 1 = errors seen; 3 = the log was not read completely (or at all) and none were seen;
   0 = read completely, none */
static int cpu_mce_exit(const mcm_counts *k)
{
    const mcm_n *t = &k->total, *s = &k->shared;
    int errs = t->corrected + t->uncorr_or_deferred + t->uncorrected + t->deferred + t->undecoded +
               s->corrected + s->uncorr_or_deferred + s->uncorrected + s->deferred + s->undecoded;
    if (errs > 0) return 1;
    if (!k->checked || k->lost || k->wrapped || k->trimmed) return 3;
    return 0;
}

static int cmd_cpu_mce(int argc, char **argv)
{
    int i, follow = 0, rc;
    ct_core c[CT_MAX_CORES];
    static mcm_counts k;
    mcm *m;
    srs_out o;
    int n;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--follow")) follow = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { puts(cpu_usage); return 0; }
        else { fprintf(stderr, "cpu mce: unknown option '%s'\n%s\n", argv[i], cpu_usage); return 2; }
    }
    n = ct_cores(c, CT_MAX_CORES);
    m = mcm_open_opts(c, n > 0 ? n : 0, &k, MCM_OPEN_JOURNAL);   /* (n4) a wrapped log: the journal's older lines too */
    memset(&o, 0, sizeof o);
    so_text_init(&o, stdout);
    mcm_render(&o, &k);
    fflush(stdout);
    if (!m) return 3;   /* not checked: the reason is on the page above */
    if (follow) {
        struct sigaction sa;
        int lost = k.lost;
        static mcm_counts prev;
        prev = k;
        memset(&sa, 0, sizeof sa);
        sa.sa_handler = cpu_on_sig;
        sigaction(SIGINT, &sa, NULL);
        sigaction(SIGTERM, &sa, NULL);
        printf("\nFollowing the kernel log for new machine-check reports (Ctrl+C ends it)...\n");
        fflush(stdout);
        while (!cpu_stop) {
            int more;
            struct timespec ts = { 0, 250 * 1000000L };
            nanosleep(&ts, NULL);
            more = mcm_poll(m, &k);
            {   /* which reports are new: the newest-first list is not in time order (a header no block matched always comes last),
                   so compare it with the previous list report by report */
                int j, q, used[MCM_LAST] = { 0 }, isnew[MCM_LAST] = { 0 }, nnew = 0;
                for (j = 0; j < k.nlast; j++) {
                    int hit = 0;
                    for (q = 0; q < prev.nlast && !hit; q++)
                        if (!used[q] && prev.last[q].kind == k.last[j].kind && prev.last[q].ev.cpu == k.last[j].ev.cpu &&
                            prev.last[q].ev.bank == k.last[j].ev.bank && prev.last[q].ev.t_us == k.last[j].ev.t_us &&
                            !strcmp(prev.last[q].ev.what, k.last[j].ev.what)) { used[q] = 1; hit = 1; }
                    if (!hit) { isnew[j] = 1; nnew++; }
                }
                if (more > 0 || nnew > 0) {
                    char b[600], tm[16];
                    time_t now = time(NULL);
                    struct tm lt;
                    if (localtime_r(&now, &lt)) strftime(tm, sizeof tm, "%H:%M:%S", &lt); else snprintf(tm, sizeof tm, "--:--:--");
                    for (j = k.nlast - 1; j >= 0; j--)   /* oldest of the new ones first */
                        if (isnew[j]) { mcm_line(&k.last[j], b, sizeof b); printf("%s  %s\n", tm, b); }
                    if (more > nnew) printf("%s  (%d more not listed: see the totals)\n", tm, more - nnew);
                    printf("%s  totals now: %d corrected, %d uncorrected or deferred, %d logged but not decoded\n", tm,
                           k.total.corrected, k.total.uncorr_or_deferred + k.total.uncorrected + k.total.deferred, k.total.undecoded);
                    fflush(stdout);
                }
                prev = k;
            }
            if (k.lost > lost) {
                printf("Some kernel lines were lost: errors may have been missed.\n");
                fflush(stdout);
                lost = k.lost;
            }
        }
    }
    mcm_close(m);
    rc = cpu_mce_exit(&k);
    if (rc == 3) fprintf(stderr, "cpu mce: exit 3: the kernel log was not read completely, so \"no errors\" cannot be said (see above)\n");
    return rc;
}

/* ---- status ---- */

static const char *const cpu_c_caps[4] = { "cpu-pm-read-v1", "msr-read-v1", "umc-read-v1", "ec-read-v1" };

#define CPU_NOT_READ "not read (waits for a check on a real CPU)"
static const char *cpu_field_word(int state, int checked)
{
    if (state == CPM_OK) return checked ? "read" : "read (not checked on a real CPU yet)";
    if (state == CPM_NOT_READ) return CPU_NOT_READ;
    if (state == CPM_OUT_OF_RANGE) return "out of range";
    return "not mapped";
}

static int cmd_cpu_status(int argc, char **argv)
{
    int i, json = 0, drv = 0, readable = -1, gate_core = -1, gate_fab = -1, ncore, svc_caps[4] = { 0, 0, 0, 0 }, co_cap = 0, msr_cpus = -1;
    int ec_loaded = 0, ec_wp = -1, ec_srs, pre, running = 0, older = 0, mce_ok = 0, mce_errs = 0;
    unsigned ver = 0;
    int cn = -1;
    char dirwhy[200] = "", hwhy[200] = "", gcw[200] = "", gfw[200] = "", cdn[100] = "", pmp[420], svc_state[16] = "", svc_msg[500] = "",
         svc_ver[40] = "", line[300] = "", ecp[300], wpb[16] = "", mwhy[200] = "";
    const char *dir;
    ct_core cores[CT_MAX_CORES];
    gtune_status *gs;
    cs_read *co;
    mcm_counts *mk;
    mcm *mm;
    int proto_major = -1, proto_minor = -1;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--json")) json = 1;
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { puts(cpu_usage); return 0; }
        else { fprintf(stderr, "cpu status: unknown option '%s'\n%s\n", argv[i], cpu_usage); return 2; }
    }
    ncore = ct_cores(cores, CT_MAX_CORES);
    /* the driver and its PM table's header: stat only, pm_table is never opened */
    dir = cpm_report_dir(dirwhy, sizeof dirwhy);
    if (dir) {
        if (cpm_read_header(dir, &ver, &cn, hwhy, sizeof hwhy) == 0) {
            drv = 1;
            if (cn >= 0) { char num[16]; snprintf(num, sizeof num, "%d", cn); cpm_codename_text(num, cdn, sizeof cdn); }
            snprintf(pmp, sizeof pmp, "%s/pm_table", dir);
            readable = access(pmp, R_OK) == 0;
            if (ver) {
                gate_core = cpm_gate(ver, ncore > 0 ? ncore : 0, gcw, sizeof gcw) == 0;
                gate_fab = cpm_gate_fabric(ver, cn, gfw, sizeof gfw) == 0;
            }
        }
    } else snprintf(hwhy, sizeof hwhy, "%s", dirwhy);
    /* the Curve Optimizer read: the checks that need no root */
    co = calloc(1, sizeof *co);
    pre = co ? cs_precheck(cpu_sysroot(), co) : 0;
    if (co) cs_line(co, line, sizeof line);
    /* SRS's GPU service */
    gs = calloc(1, sizeof *gs);
    if (gs) {
        gtune_read(gs, 0);
        switch (gs->svc.state) {
        case GSD_ABSENT: snprintf(svc_state, sizeof svc_state, "not-set-up");
            snprintf(svc_msg, sizeof svc_msg, "not set up: SRS's GPU service is not installed or not running (SRS Burner page, Setup)"); break;
        case GSD_DOWN: snprintf(svc_state, sizeof svc_state, "not-running");
            snprintf(svc_msg, sizeof svc_msg, "not running: the socket is there, but nobody answers"); break;
        case GSD_DENIED: snprintf(svc_state, sizeof svc_state, "denied");
            snprintf(svc_msg, sizeof svc_msg, "does not serve this user: %s", gs->svc.msg); break;
        case GSD_BAD: snprintf(svc_state, sizeof svc_state, "no-answer"); snprintf(svc_msg, sizeof svc_msg, "%s", gs->svc.msg); break;
        case GSD_OLD: snprintf(svc_state, sizeof svc_state, "older"); older = 1;
            snprintf(svc_msg, sizeof svc_msg, "older: %s", gs->svc.msg); break;
        case GSD_UNCHECKED: snprintf(svc_state, sizeof svc_state, "not-asked");
            snprintf(svc_msg, sizeof svc_msg, "not asked: test mode, no test socket named"); break;
        default: snprintf(svc_state, sizeof svc_state, "running"); running = 1; break;
        }
        if (running) {   /* its status answer: the capability words and what systemd handed it */
            char *reply = NULL;
            snprintf(svc_ver, sizeof svc_ver, "%s", gs->svc.version);
            if (gtune_bd_send(gs->svc.socket, "{\"method\":\"status\"}\n", 3200, &reply) == 0 && reply) {
                const char *res = tj_key(reply, "result"), *caps = res ? tj_key(res, "capabilities") : NULL, *hw = res ? tj_key(res, "hw_read") : NULL;
                int v = 0;
                for (i = 0; i < 4; i++) svc_caps[i] = caps && tj_has(caps, cpu_c_caps[i]);
                co_cap = caps && tj_has(caps, "cpu-co-read-v1");
                if (hw && tj_num(tj_key(hw, "msr_cpus"), &v)) msr_cpus = v;
                if (res && tj_num(tj_key(res, "protocol_major"), &v)) proto_major = v;
                if (res && tj_num(tj_key(res, "protocol_minor"), &v)) proto_minor = v;
            }
            free(reply);
            for (i = 0; i < 4; i++) if (!svc_caps[i]) older = 1;
            if (older) {
                snprintf(svc_state, sizeof svc_state, "older");
                snprintf(svc_msg, sizeof svc_msg, "older: the SRS GPU service running (version %s, protocol %d.%d) cannot make every CPU read this SRS can ask for; "
                         "it is replaced at its next start", svc_ver, proto_major, proto_minor < 0 ? 0 : proto_minor);
            } else snprintf(svc_msg, sizeof svc_msg, "running (version %s, protocol %d.%d)", svc_ver, proto_major, proto_minor);
        }
    }
    /* ec_sys: the module and whose it is (srs-root's marker names the instance it loaded) */
    {
        char mp[300], pp[340], b[16];
        struct stat st;
        snprintf(mp, sizeof mp, "%s/sys/module/ec_sys", cpu_sysroot());
        ec_loaded = !stat(mp, &st) && S_ISDIR(st.st_mode);
        if (ec_loaded) {
            snprintf(pp, sizeof pp, "%s/parameters/write_support", mp);
            if (rd_str(pp, b, sizeof b)) { snprintf(wpb, sizeof wpb, "%s", b); ec_wp = (b[0] == 'Y' || b[0] == 'y' || b[0] == '1') ? 1 : (b[0] == 'N' || b[0] == 'n' || b[0] == '0') ? 0 : -1; }
        }
        ec_srs = chr_ec_loaded_by_srs(ecp, sizeof ecp);
    }
    /* the machine-check log: readable or not (the counts are `cpu mce`'s) */
    mk = calloc(1, sizeof *mk);
    mm = mk ? mcm_open_opts(cores, ncore > 0 ? ncore : 0, mk, MCM_OPEN_JOURNAL) : NULL;
    if (mk) {
        mce_ok = mm != NULL && mk->checked;
        snprintf(mwhy, sizeof mwhy, "%s", mk->why);
        mce_errs = mk->total.corrected + mk->total.uncorr_or_deferred + mk->total.uncorrected + mk->total.deferred + mk->total.undecoded;
    }
    if (mm) mcm_close(mm);

    if (json) {
        int nf = 0, nc = 0;
        const cpm_field *f = drv && ver ? cpm_fields(ver, &nf) : NULL;
        const cpm_cfield *cf = drv && ver ? cpm_cfields(ver, &nc) : NULL;
        printf("{\"driver\":{\"state\":\"%s\",\"dir\":", drv ? "found" : dir ? "missing" : "not-asked");
        cj_str(dir ? dir : "");
        printf(",\"why\":"); cj_str(drv ? "" : hwhy);
        printf(",\"codename\":"); if (cn >= 0) printf("%d", cn); else fputs("null", stdout);
        printf(",\"codename_text\":"); cj_str(cdn);
        printf(",\"pm_table_version\":"); if (drv && ver) printf("\"0x%06X\"", ver); else fputs("null", stdout);
        printf(",\"pm_table_readable\":"); if (readable < 0) fputs("null", stdout); else cj_bool(readable);
        printf(",\"core_fields\":"); if (gate_core < 0) fputs("null", stdout); else { printf("{\"ok\":"); cj_bool(gate_core); printf(",\"why\":"); cj_str(gcw); putchar('}'); }
        printf(",\"fabric_fields\":"); if (gate_fab < 0) fputs("null", stdout); else { printf("{\"ok\":"); cj_bool(gate_fab); printf(",\"why\":"); cj_str(gfw); putchar('}'); }
        printf(",\"fields\":[");
        for (i = 0; f && i < nf; i++) {
            printf("%s{\"key\":", i ? "," : ""); cj_str(f[i].key);
            printf(",\"label\":"); cj_str(f[i].label);
            printf(",\"state\":"); cj_str(cpu_field_word(cpm_field_state(ver, f[i].id), f[i].checked));
            putchar('}');
        }
        printf("],\"core_columns\":[");
        for (i = 0; cf && i < nc; i++) {
            printf("%s{\"key\":", i ? "," : ""); cj_str(cf[i].key);
            printf(",\"label\":"); cj_str(cf[i].label);
            printf(",\"state\":"); cj_str(cpu_field_word(cf[i].prov ? CPM_NOT_READ : CPM_OK, cf[i].checked));
            putchar('}');
        }
        printf("]},\"co\":{\"readable_here\":"); cj_bool(pre == 1);
        printf(",\"line\":"); cj_str(line);
        printf(",\"why\":"); cj_str(co ? co->why : "");
        printf("},\"service\":{\"state\":\"%s\",\"message\":", svc_state[0] ? svc_state : "unknown");
        cj_str(svc_msg);
        printf(",\"version\":"); cj_str(svc_ver);
        printf(",\"protocol\":"); if (proto_major >= 0) printf("\"%d.%d\"", proto_major, proto_minor < 0 ? 0 : proto_minor); else fputs("null", stdout);
        printf(",\"capabilities\":{");
        for (i = 0; i < 4; i++) { printf("%s\"%s\":", i ? "," : "", cpu_c_caps[i]); cj_bool(svc_caps[i]); }
        printf(",\"cpu-co-read-v1\":"); cj_bool(co_cap);
        printf("},\"msr_cpus\":"); if (msr_cpus >= 0) printf("%d", msr_cpus); else fputs("null", stdout);
        printf("},\"ec_sys\":{\"loaded\":"); cj_bool(ec_loaded);
        printf(",\"write_support\":"); if (ec_loaded && wpb[0]) cj_str(wpb); else fputs("null", stdout);
        printf(",\"loaded_by_srs\":"); cj_bool(ec_srs);
        printf(",\"unload\":"); if (ec_srs) cj_str("pkexec srs-root --ec-sys unload"); else fputs("null", stdout);
        printf("},\"machine_checks\":{\"readable\":"); cj_bool(mce_ok);
        printf(",\"why\":"); cj_str(mce_ok ? "" : mwhy);
        printf(",\"errors_since_boot\":"); if (mce_ok) printf("%d", mce_errs); else fputs("null", stdout);
        printf(",\"lost\":%d,\"wrapped\":", mk ? mk->lost : 0); cj_bool(mk && mk->wrapped);
        printf(",\"journal\":"); cj_bool(mk && mk->journal);   /* (n4) the kernel log had wrapped and the systemd journal filled the gap */
        puts("}}");
    } else {
        int nf = 0, nc = 0;
        const cpm_field *f = drv && ver ? cpm_fields(ver, &nf) : NULL;
        const cpm_cfield *cf = drv && ver ? cpm_cfields(ver, &nc) : NULL;
        puts("What SRS can read on this PC. Nothing is changed and nothing is sent anywhere.\n");
        puts("ryzen_smu driver (the PM table and the Curve Optimizer)");
        if (!dir) printf("  not asked: %s\n", dirwhy);
        else if (!drv) printf("  not available: %s\n", hwhy);
        else {
            printf("  found: %s\n", dir);
            if (cdn[0]) printf("  CPU family (driver codename): %s\n", cdn);
            if (ver) printf("  PM table version: 0x%06X\n", ver); else puts("  PM table version: not known");
            printf("  pm_table readable as you: %s\n", readable ? "yes" : "no (SRS then asks its GPU service)");
            if (gate_core >= 0) printf("  per-core fields: %s\n", gate_core ? "can be decoded for this PC" : gcw);
            if (gate_fab >= 0) printf("  fabric clocks (FCLK / UCLK / MCLK): %s\n", gate_fab ? "can be decoded for this PC" : gfw);
            if (f) {
                puts("  PM table fields:");
                for (i = 0; i < nf; i++) printf("    %-34s %s\n", f[i].label, cpu_field_word(cpm_field_state(ver, f[i].id), f[i].checked));
                for (i = 0; cf && i < nc; i++) printf("    %-34s %s\n", cf[i].label, cpu_field_word(cf[i].prov ? CPM_NOT_READ : CPM_OK, cf[i].checked));
                puts("  Not mapped: SoC power and current, VDDIO_MEM, per-core power and C0, tjmax, fmax.");
            } else if (ver) puts("  PM table fields: none are known for this version");
        }
        puts("\nCurve Optimizer (CO) read");
        if (pre == 1) printf("  can be asked for: %s (read through SRS's GPU service, read only)\n", co && co->family[0] ? co->family : "this CPU family");
        else printf("  %s\n", line[0] ? line : "not known");
        puts("\nSRS's GPU service (the reads that need root)");
        printf("  %s\n", svc_msg[0] ? svc_msg : "state not known");
        if (running || older) {
            puts("  CPU abilities:");
            for (i = 0; i < 4; i++) printf("    %-16s %s\n", cpu_c_caps[i], svc_caps[i] ? "yes" : "no");
            printf("    %-16s %s\n", "cpu-co-read-v1", co_cap ? "yes" : "no");
            if (older) puts("  Restart the service to take the newer one: pkexec systemctl restart srs-burnerd (or SRS Burner page, Setup).");
        }
        if (running && msr_cpus >= 0) {
            printf("\nMSR CPUs passed: %d%s\n", msr_cpus, msr_cpus ? " (systemd handed the service these /dev/cpu/N/msr devices, read only)"
                   : " (none: systemd 253 or newer and the msr driver are needed)");
        } else puts("\nMSR CPUs passed: not known (the service is not running, or is an older one)");
        puts("\nec_sys (the embedded controller's reader)");
        if (!ec_loaded) puts("  not loaded. To read the EC (EC Registers (live)): pkexec srs-root --ec-sys load");
        else {
            printf("  loaded, %s\n", ec_wp == 0 ? "read-only (write_support off)" : ec_wp == 1 ? "writing allowed by another program or setting; SRS still only reads" : "write_support not known");
            puts(ec_srs ? "  SRS loaded it." : "  Not loaded by SRS: left alone.");
        }
        puts("\nMachine checks (the kernel log)");
        if (mce_ok) {
            printf("  readable: %d machine-check report%s since boot%s (sysreport-search cpu mce shows them)\n", mce_errs, mce_errs == 1 ? "" : "s",
                   mk && mk->wrapped ? " (since the oldest kernel line still kept)" : mk && mk->journal ? " (the kernel log and the systemd journal)" : "");
            if (mk && mk->lost) puts("  Some kernel lines were lost: errors may have been missed.");
        } else printf("  not checked: %s\n", mwhy[0] ? mwhy : "the kernel log could not be read");
        if (ec_srs) printf("\n%s\n", CHR_EC_UNLOAD_LINE);
    }
    free(co);
    free(gs);
    free(mk);
    /* exit status (the CLI reference): 0 = what this command asks first was read: the ryzen_smu driver's folder and the kernel log. 3 =
       one of them could not be (the report is still printed). The GPU service and ec_sys are optional parts, reported either way;
       machine-check reports counted are a count, not an error here (`cpu mce` has the verdict) */
    return drv && mce_ok ? 0 : 3;
}

/* ---- monitor ---- */

/* the PM table's raw floats right after a sample: from the limiter's cache (the sample read it less than a second ago), else
   through the GPU service. 0 = t[0..*n-1]; -1 = why */
static int cpu_raw_table(float *t, int max, int *n, int *age_ms, char *why, size_t wn)
{
    const char *dir = cpm_report_dir(why, wn);
    double age = -1;
    int eacces = 0;
    *n = 0;
    *age_ms = -1;
    if (!dir) return -1;
    if (cpm_read_table_aged(dir, t, max, n, &eacces, why, wn, &age) == 0) { *age_ms = age > 0 ? (int)(age * 1000.0) : 0; return 0; }
    if (eacces) {
        chr_status st;
        unsigned ver;
        if (chr_pm_read(&ver, t, max, n, &st) == 0) { *age_ms = st.age_ms > 0 ? st.age_ms : 0; return 0; }
        snprintf(why, wn, "pm_table not readable as this user; %s", st.why);
    }
    return -1;
}

static unsigned cpu_fbits(float v) { unsigned u; memcpy(&u, &v, 4); return u; }

#define CPU_RAW_CAP 1024
#define CPU_RAW_FLOATS 16384

static int cmd_cpu_monitor(int argc, char **argv)
{
    int i, once = 0, count = 0, json = 0, csv = 0, nidx = 0, n = 0, pm_missing = 0, nothing = 0, raw_failed = 0, rc_bad = 0;
    double interval = 1.0, next = 0;
    int idx[CPU_RAW_CAP];
    static cpm_sample s;
    srs_out o;
    cs_read *co;
    float *raw = NULL;
    for (i = 3; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(cpu_usage); return 0; }
        else if (!strcmp(a, "--once")) once = 1;
        else if (!strcmp(a, "--json")) json = 1;
        else if (!strcmp(a, "--csv")) csv = 1;
        else if (!strcmp(a, "--count") || !strcmp(a, "--interval") || !strcmp(a, "--pm-index")) {
            char *e;
            if (!v) { fprintf(stderr, "cpu monitor: %s needs a value\n", a); return 2; }
            i++;
            if (!strcmp(a, "--count")) {
                long c = strtol(v, &e, 10);
                if (!*v || *e || c < 1 || c > 1000000) { fprintf(stderr, "cpu monitor: --count needs a whole number, 1 or more (got '%s')\n", v); return 2; }
                count = (int)c;
            } else if (!strcmp(a, "--interval")) {
                interval = strtod(v, &e);
                if (!*v || *e || !isfinite(interval) || interval <= 0 || interval > 3600) {
                    fprintf(stderr, "cpu monitor: --interval needs seconds above 0 and up to 3600 (got '%s')\n", v);
                    return 2;
                }
            } else if (cpu_parse_list(v, idx, CPU_RAW_CAP, &nidx, CPU_RAW_FLOATS - 1) != 0) {
                fprintf(stderr, "cpu monitor: --pm-index needs a list such as 2,3,61-63 (indices 0 to %d, at most %d of them; got '%s')\n",
                        CPU_RAW_FLOATS - 1, CPU_RAW_CAP, v);
                return 2;
            }
        } else { fprintf(stderr, "cpu monitor: unknown option '%s'\n%s\n", a, cpu_usage); return 2; }
    }
    if (json && csv) return usage_error("cpu monitor: --json and --csv do not go together");
    if (once && count) return usage_error("cpu monitor: --once and --count do not go together");
    if (once) count = 1;
    if (interval < CPM_READ_MIN_S) {   /* PLATYPUS: the PM table is read at most once a second */
        if (!once)
            fprintf(stderr, "cpu monitor: --interval %g s is shorter than 1 s: the PM table is read at most once a second (a protection\n"
                            "against power side-channel reads), so the samples are 1 s apart.\n", interval);
        interval = CPM_READ_MIN_S;
    }
    if (nidx) {   /* an index beyond the table is refused before any read: pm_table's size is known without opening it */
        char w[200], p[420];
        const char *dir = cpm_report_dir(w, sizeof w);
        struct stat st;
        if (dir) {
            snprintf(p, sizeof p, "%s/pm_table", dir);
            if (!stat(p, &st) && st.st_size >= 4) {
                long nf = (long)(st.st_size / 4);
                for (i = 0; i < nidx; i++)
                    if (idx[i] >= nf) { fprintf(stderr, "cpu monitor: --pm-index %d is outside the PM table (it has %ld values, 0 to %ld)\n", idx[i], nf, nf - 1); return 2; }
            }
        }
        raw = malloc(CPU_RAW_FLOATS * sizeof *raw);
        if (!raw) { fputs("cpu monitor: out of memory\n", stderr); return 3; }
    }
    cpu_signals();
    co = calloc(1, sizeof *co);
    if (co && !nidx) gtune_cpu_co(co);   /* the Curve Optimizer, once (read only, through SRS's GPU service): each sample shows it. Not with --pm-index: the C-1 tool sends no SMU message beyond the PM table read */
    memset(&o, 0, sizeof o);
    so_text_init(&o, stdout);
    for (n = 0; !cpu_stop && (!count || n < count); n++) {
        double w;
        int rc, got = 0, rn = 0, age_ms = -1;
        char rwhy[300] = "";
        if (n) { double now = cpu_mono(); if (next > now) cpu_nap(next - now); }
        if (cpu_stop) break;
        if ((w = cpm_read_wait_s(NULL)) > 0) cpu_nap(w + 0.01);   /* the limiter allows a real read only after its wait */
        if (cpu_stop) break;
        rc = cpm_sample_read(NULL, cpu_sysroot(), &s);
        next = s.t_s + interval;
        if (rc < 0) nothing = 1;
        if (!s.pm_ok) pm_missing = 1;
        if (nidx) {
            got = cpu_raw_table(raw, CPU_RAW_FLOATS, &rn, &age_ms, rwhy, sizeof rwhy) == 0;
            if (got) {
                for (i = 0; i < nidx; i++)
                    if (idx[i] >= rn) { fprintf(stderr, "cpu monitor: --pm-index %d is outside the PM table (it has %d values, 0 to %d)\n", idx[i], rn, rn - 1); rc_bad = 1; break; }
                if (rc_bad) break;
            } else raw_failed = 1;
        }
        if (json) {
            char *js = cpm_sample_json(&s, co);
            size_t l;
            if (!js) { fputs("cpu monitor: out of memory\n", stderr); free(raw); free(co); return 3; }
            l = strlen(js);
            if (nidx && l > 0 && js[l - 1] == '}') {
                printf("%.*s,\"raw\":{\"label\":\"raw, not interpreted\",", (int)(l - 1), js);
                if (got) {
                    printf("\"n\":%d,\"age_ms\":%d,\"values\":[", rn, age_ms);
                    for (i = 0; i < nidx; i++) {
                        printf("%s{\"index\":%d,\"value\":", i ? "," : "", idx[i]);
                        if (isfinite(raw[idx[i]])) printf("%.9g", (double)raw[idx[i]]); else fputs("null", stdout);
                        printf(",\"bits\":\"0x%08X\"}", cpu_fbits(raw[idx[i]]));
                    }
                    puts("]}}");
                } else { printf("\"why\":"); cj_str(rwhy); puts("}}"); }
            } else puts(js);
            free(js);
        } else if (csv) {
            if (n == 0) puts("t_s,pm_ok,limiter,ppt_use,tdc_use,edc_use,thm_use,tctl,core,cpu,mhz,cur_mhz,volt,temp,rank,co");
            for (i = 0; i < s.ncore; i++) {
                int k, coval = 0;
                double mhz = cpm_core_mhz(&s, CPMC_CLK_EFF, i);
                { char lw[64]; printf("%.3f,%d,%s", s.t_s, s.pm_ok, s.limiter >= CPM_LIM_PPT ? cpm_limiter_word(s.limiter) : cpm_limiter_state(&s, lw, sizeof lw)); }
                for (k = 0; k < 4; k++) { if (s.use[k] >= 0) printf(",%.1f", s.use[k]); else putchar(','); }
                if (s.tctl >= 0) printf(",%.1f", s.tctl); else putchar(',');
                printf(",%d,%d", s.core[i], s.cpu0[i]);
                if (mhz >= 0) printf(",%.0f", mhz); else putchar(',');
                if (s.cur_mhz[i] >= 0) printf(",%d", s.cur_mhz[i]); else putchar(',');
                if (s.pm_ok && s.pm.chave[CPMC_VOLT][i] == CPM_OK) printf(",%.3f", s.pm.c[CPMC_VOLT][i]); else putchar(',');
                if (s.pm_ok && s.pm.chave[CPMC_TEMP][i] == CPM_OK) printf(",%.1f", s.pm.c[CPMC_TEMP][i]); else putchar(',');
                if (s.rank[i] >= 0) printf(",%d", s.rank[i]); else putchar(',');
                if (co && co->state == COS_OK && cs_co_of(co, s.core[i], &coval)) printf(",%d", coval); else putchar(',');
                putchar('\n');
            }
            if (!s.ncore || !s.pm_ok) printf("# not read: %s\n", s.pm_why[0] ? s.pm_why : "no core could be read");
            if (nidx) {
                if (got) {
                    printf("# raw, not interpreted (PM table values at the asked indices):");
                    for (i = 0; i < nidx; i++) {
                        if (isfinite(raw[idx[i]])) printf(" [%d]=%.9g", idx[i], (double)raw[idx[i]]); else printf(" [%d]=not-a-number(0x%08X)", idx[i], cpu_fbits(raw[idx[i]]));
                    }
                    putchar('\n');
                } else printf("# raw, not interpreted: not read: %s\n", rwhy);
            }
        } else {
            if (n) puts("");
            printf("--- sample %d (t = %.1f s) ---\n", n + 1, s.t_s);
            cpm_render_monitor(&o, &s, co);
            fflush(stdout);
            if (nidx) {
                if (got) {
                    printf("\nRaw PM table values (raw, not interpreted; %s):\n", age_ms > 0 ? "from the PM table read a moment ago" : "read now");
                    for (i = 0; i < nidx; i++) {
                        if (isfinite(raw[idx[i]])) printf("  [%d]  %.9g\n", idx[i], (double)raw[idx[i]]);
                        else printf("  [%d]  not a number (0x%08X)\n", idx[i], cpu_fbits(raw[idx[i]]));
                    }
                } else printf("\nRaw PM table values (raw, not interpreted): not read: %s\n", rwhy);
            }
        }
        fflush(stdout);
        if (rc < 0 && s.pm_why[0]) fprintf(stderr, "cpu monitor: nothing could be read: %s\n", s.pm_why);
        else if (!s.pm_ok && s.pm_why[0] && !json && !csv) fprintf(stderr, "cpu monitor: the PM table was not read: %s\n", s.pm_why);
    }
    free(raw);
    free(co);
    if (rc_bad) return 2;
    return nothing || pm_missing || raw_failed ? 3 : 0;
}

/* ---- checks ---- */

/* ask a yes / no question on the terminal; 1 = yes */
static int cpu_ask(const char *q)
{
    char ans[16];
    fputs(q, stderr);
    fflush(stderr);
    return fgets(ans, sizeof ans, stdin) && (ans[0] == 'y' || ans[0] == 'Y');
}

/* "0,2,3-5" into core numbers; 0 = ok. Every number must be a core of this PC (those given are never silently dropped) */
static int cpu_parse_cores(const char *s, int *out, int *n, const ct_core *all, int nall, char *err, size_t en)
{
    int i, j;
    if (cpu_parse_list(s, out, CT_MAX_CORES, n, 1023) != 0) {
        snprintf(err, en, "cpu checks: --cores needs a list of core numbers such as 0,2,3-5 (got '%s')", s);
        return -1;
    }
    for (i = 0; i < *n; i++) {
        for (j = 0; j < nall && all[j].index != out[i]; j++) ;
        if (j == nall) { snprintf(err, en, "cpu checks: Core %d does not exist on this PC (see sysreport-search cpu monitor)", out[i]); return -1; }
    }
    return 0;
}

static int cmd_cpu_checks(int argc, char **argv)
{
    cpk_cfg c;
    cpk_status st;
    ct_core all[CT_MAX_CORES];
    char why[300], err[300], ask_why[300] = "", path[600], last[200] = "", lastw[sizeof st.warn] = "", res[1500];
    int i, nall, yes = 0, tty, rc, nsel, steps = 0, secs, minutes, stopping = 0, kind = -1, saved;
    const char *kinds[4] = { "boost", "stretch", "vf", "efficiency" }, *list = NULL;
    char *report;
    long sv = 0;
    memset(&c, 0, sizeof c);
    for (i = 3; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(cpu_usage); return 0; }
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--cores") || !strcmp(a, "--secs")) {
            char *e;
            if (!v) { fprintf(stderr, "cpu checks: %s needs a value\n", a); return 2; }
            i++;
            if (!strcmp(a, "--cores")) list = v;
            else {
                sv = strtol(v, &e, 10);
                if (!*v || *e || sv < 1 || sv > CPK_MAX_SECS) {
                    fprintf(stderr, "cpu checks: --secs needs a whole number of seconds per step, 1 to %d (got '%s')\n", CPK_MAX_SECS, v);
                    return 2;
                }
                c.secs = (int)sv;
            }
        } else if (a[0] == '-') { fprintf(stderr, "cpu checks: unknown option '%s'\n%s\n", a, cpu_usage); return 2; }
        else if (kind >= 0) { fprintf(stderr, "cpu checks: one check at a time (got '%s' after %s)\n", a, kinds[kind]); return 2; }
        else if (!strcmp(a, "boost")) kind = CPK_BOOST;
        else if (!strcmp(a, "stretch")) kind = CPK_STRETCH;
        else if (!strcmp(a, "vf")) kind = CPK_VF;
        else if (!strcmp(a, "efficiency") || !strcmp(a, "eff")) kind = CPK_EFF;
        else { fprintf(stderr, "cpu checks: unknown check '%s' (boost, stretch, vf or efficiency)\n", a); return 2; }
    }
    if (kind < 0) { fprintf(stderr, "cpu checks: which check? boost, stretch, vf or efficiency\n%s\n", cpu_usage); return 2; }
    c.kind = kind;
    nall = ct_cores(all, CT_MAX_CORES);
    if (list) {
        if (cpu_parse_cores(list, c.cores, &c.ncores, all, nall > 0 ? nall : 0, err, sizeof err)) { fprintf(stderr, "%s\n", err); return 2; }
    }
    nsel = c.ncores > 0 ? c.ncores : nall > 0 ? nall : 1;
    /* how long: the steps (cpk_start builds the same list) x the seconds per step */
    secs = c.secs > 0 ? c.secs : kind == CPK_STRETCH ? CPK_STRETCH_SECS : kind == CPK_VF ? CPK_VF_SECS : kind == CPK_EFF ? CPK_EFF_SECS : CPK_BOOST_SECS;
    steps = kind == CPK_EFF ? 1 : kind == CPK_VF ? 2 + nsel + (cl_available(CL_AVX2) ? nsel : 0) + (cl_available(CL_AVX512) ? 1 : 0) : nsel;
    minutes = (steps * secs + 59) / 60;
    if (minutes < 1) minutes = 1;
    tty = isatty(0);
    /* the gate, looked at before anything is asked (cpk_start is the real gate and runs it again): another SRS load refuses at
       once (exit 3); another program's benchmark is a question */
    if (lg_blocked(LG_CPU_CHECK, why, sizeof why)) { fprintf(stderr, "cpu checks: not started: %s\n", why); return 3; }
    if (rr_lock_busy("cpu-check.lock")) { fprintf(stderr, "cpu checks: not started: a CPU check is already running (in another SRS window?)\n"); return 3; }
    lg_ask(LG_CPU_CHECK, ask_why, sizeof ask_why);
    if (!yes && !tty) {
        if (ask_why[0]) { fprintf(stderr, "cpu checks: not started: %s\n  Run it in a terminal to be asked, or pass --yes to start anyway.\n", ask_why); return 3; }
        fprintf(stderr, "cpu checks: needs --yes when not run in a terminal (it runs a CPU load for about %d minute%s)\n", minutes, minutes == 1 ? "" : "s");
        return 2;
    }
    if (!yes) {
        char q[300];
        snprintf(q, sizeof q, "This runs a CPU load for about %d minute%s. Save your work first. Start? [y/N] ", minutes, minutes == 1 ? "" : "s");
        if (!cpu_ask(q)) { fprintf(stderr, "cpu checks: not started\n"); return 2; }
        if (ask_why[0]) {
            snprintf(q, sizeof q, "%s Start anyway? [y/N] ", ask_why);
            if (!cpu_ask(q)) { fprintf(stderr, "cpu checks: not started\n"); return 2; }
        }
    } else if (ask_why[0]) printf("Note: %s Starting anyway because of --yes.\n", ask_why);
    c.asked = ask_why[0] != 0;
    if (kind == CPK_EFF) {   /* Efficiency's history keeps the Curve Optimizer line (read only, once) */
        cs_read *co = calloc(1, sizeof *co);
        if (co) { gtune_cpu_co(co); cs_line(co, c.co_line, sizeof c.co_line); free(co); }
    }
    cpu_signals();
    for (;;) {
        rc = cpk_start(&c, why, sizeof why);
        if (rc == CPK_ASK) {   /* another program started a benchmark after the first look: ask now */
            char q[400];
            if (!yes && !tty) { fprintf(stderr, "cpu checks: not started: %s\n  Run it in a terminal to be asked, or pass --yes to start anyway.\n", why); return 3; }
            if (!yes) {
                snprintf(q, sizeof q, "%s Start anyway? [y/N] ", why);
                if (!cpu_ask(q)) { fprintf(stderr, "cpu checks: not started\n"); return 2; }
            } else printf("Note: %s Starting anyway because of --yes.\n", why);
            c.asked = 1;
            continue;
        }
        break;
    }
    if (rc != 0) { fprintf(stderr, "cpu checks: not started: %s\n", why); return 3; }
    /* run: print each step as it starts and each warning once; Ctrl+C asks the check to stop and waits for it to end */
    for (;;) {
        int running = cpk_tick(&st);
        if (cpu_stop && !stopping) { cpk_stop(); stopping = 1; fprintf(stderr, "\nStopping (Ctrl+C)...\n"); }
        if (running && st.status[0] && strcmp(st.status, last)) { printf("%s\n", st.status); fflush(stdout); snprintf(last, sizeof last, "%s", st.status); }
        if (running && st.warn[0] && strcmp(st.warn, lastw)) { printf("Warning: %s\n", st.warn); fflush(stdout); snprintf(lastw, sizeof lastw, "%s", st.warn); }
        if (!running) break;
        { struct timespec ts = { 0, 100 * 1000000L }; nanosleep(&ts, NULL); }
    }
    report = cpk_report_text(&st);
    printf("\n%s", report ? report : "(the table could not be made: out of memory)\n");
    free(report);
    saved = cpk_save(&st, path, sizeof path);
    if (saved == 0) printf("\nSaved to %s\n", path);
    else fprintf(stderr, "\ncpu checks: the table could not be saved to ~/.cache/srs (%s)\n", strerror(errno));
    rc = cpk_result(&st, res, sizeof res, "\n", NULL);
    if (st.stopped) printf("\nStopped: the rows so far are above.\n");
    if (res[0]) printf("\nResult: %s%s", rc == 0 ? "" : rc == 1 ? "found something:\n" : rc == 3 ? "not complete:\n" : "", res);
    else if (rc == 0) printf("\nResult: done, nothing found.\n");
    if (rc == 0 && saved != 0) rc = 3;
    fflush(stdout);
    return rc;
}

static int cmd_cpu(int argc, char **argv)
{
    if (argc >= 3 && (!strcmp(argv[2], "-h") || !strcmp(argv[2], "--help"))) { puts(cpu_usage); return 0; }
    if (argc >= 3 && !strcmp(argv[2], "mce")) return cmd_cpu_mce(argc, argv);
    if (argc >= 3 && !strcmp(argv[2], "status")) return cmd_cpu_status(argc, argv);
    if (argc >= 3 && !strcmp(argv[2], "monitor")) return cmd_cpu_monitor(argc, argv);
    if (argc >= 3 && !strcmp(argv[2], "checks")) return cmd_cpu_checks(argc, argv);
    fprintf(stderr, "cpu: %s\n%s\n", argc >= 3 ? "unknown subcommand" : "a subcommand is needed", cpu_usage);
    return 2;
}

#include "bench_gpucompare.h"

/* gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes] */
/* ---- cpu-tune (4.0 chain D, Task 10): the live CPU settings on the command line - CO (set-co), boost / EPP / highest clock (set-boost), profiles,
   status and the check-write helpers - through ctune_* (cpu_tune.h) and cpw_prof_* (cpu_profile.h). A live change exists only while a session holds it,
   so every command that changes something HOLDS in the foreground (heartbeat from this loop, never a helper thread) until Ctrl+C, SIGTERM, --for or the
   24 h cap, then ends the session, releases cpu-write.lock and prints every value again. Nothing here writes the SMU or /sys (srs-burnerd does).
   Exit codes (precedence 3 > 1): 0 held (or helper done), start values back; 1 refused / a load is running / a program or value refused;
   2 not started or usage; 3 a safety stop (start values back) or the start values are NOT confirmed back (restart the PC): one code, as co-search's. ---- */
#include "cpu_profile.h"

#define CT_HOLD_MAX_MIN 1440

typedef struct {
    int yes, ignore_smu, ignore_pstate, ack_crash, accept, accept_boost, no_mce, for_min, json, show, withdraw;
    int boost, max_mhz, core;
    char epp[CPW_EPP_MAX], from[12];
    const char *pos[8];
    int npos;
    int ignore_cooler, accept_lim, lim[CS_LIM_N];   /* (Task 12) --ignore-cooler, --accept-current-limits, --ppt / --tdc / --edc / --tctl (-1 = leave) */
    int allow_raise;                                 /* (release ruling 2026-12-10) --allow-raise: answers "a limit above its start value" */
} ct_flags;
enum { CTO_COMMON = 1, CTO_BOOST = 2, CTO_CORE = 4, CTO_FROM = 8, CTO_JSON = 16, CTO_SHOW = 32, CTO_FOR = 64, CTO_LIM = 128 };

static const ct_flags *ct_fl;      /* the running command's flags (the questions' answers) */
static int ct_ended_early;         /* the service ended the hold (not the user): exit 3, with its reason */
static char ct_carried[300];       /* "ZenTune, power-profiles-daemon": the programs the user chose to carry on with, said in the report */

static int ct_usage(const char *msg)
{
    char b[400];
    snprintf(b, sizeof b, "cpu-tune: %s", msg);
    return usage_error(b);
}

static int ct_help(void)
{
    puts("usage: sysreport-search cpu-tune status [--json]\n"
         "       sysreport-search cpu-tune agree [--show | --withdraw]\n"
         "       sysreport-search cpu-tune set-co CORE=VALUE[,CORE=VALUE...] | all=VALUE [--for MINUTES] [COMMON]\n"
         "       sysreport-search cpu-tune set-boost [--boost on|off] [--epp WORD] [--max-mhz N [--core C]] [--for MINUTES] [COMMON]\n"
         "       sysreport-search cpu-tune set-limits [--ppt W] [--tdc A] [--edc A] [--tctl C] [--for MINUTES] [COMMON]\n"
         "       sysreport-search cpu-tune profile list | show NAME | compare NAME | save NAME [--from now|start] | apply NAME [--for MINUTES] [COMMON] | rename OLD NEW | delete NAME\n"
         "       sysreport-search cpu-tune check-write co CORE [COMMON]\n"
         "       sysreport-search cpu-tune check-write boost [--core C] [COMMON]\n"
         "       sysreport-search cpu-tune check-write limits [COMMON]\n"
         "  COMMON = [--ignore-smu-tool] [--ignore-pstate-tool] [--ignore-cooler] [--allow-raise] [--ack-crash] [--accept-current-co] [--accept-current-boost]\n"
         "           [--accept-current-limits] [--no-mce-watch-ok] [--yes]\n"
         "  Changes the CPU while this command runs: Curve Optimizer (CO), the PBO limits (PPT, TDC, EDC, Tctl), boost, the energy performance preference (EPP)\n"
         "  and a core's highest clock. SRS's service\n"
         "  (srs-burnerd) writes every value; this command only asks. A change lives only while a session holds it, so a changing command HOLDS in the foreground:\n"
         "  it prints what is set and the read-back, then \"Holding these values. Ctrl+C (or --for) puts the start values back.\", sends the service's heartbeat from\n"
         "  its own loop, and at the end puts the start values back, releases the lock and prints every value again. A stopped or hung command stops heartbeating:\n"
         "  the service then puts the start values back by itself. Without --for the hold ends at the latest after 1440 minutes (24 h).\n"
         "  status        only reads: your agreement, the service, what may be written (CO / boost / limits) and why not, boost, EPP, highest clocks (kernel MHz and real\n"
         "                MHz), CO, the limits (now, the session's start, highest and lowest), the session, the last return, an earlier boot's session, programs found.\n"
         "                Fmax and the PBO scalar are not read (this CPU's PM table has no field SRS reads for them), nor is a fused Tjmax: Tctl only goes lower\n"
         "  agree         the one CPU agreement (the same as co-search agree): type " CPU_AGREEMENT_WORDS " in a terminal. --show only shows it, --withdraw takes it back\n"
         "  set-co        each core's CO, toward 0 first. A CO above 0 is never set; the lowest allowed is the service's floor\n"
         "  set-boost     --boost on|off, --epp performance|balance_performance|balance_power|power (not under the performance governor),\n"
         "                --max-mhz N (kernel MHz, 100 MHz base) for every core or for --core C\n"
         "  set-limits    --ppt W, --tdc A, --edc A, --tctl C in one request (the service writes them in that order, each read back on all four). Each stays within its\n"
         "                lowest and highest value (status shows them; PPT, TDC, EDC: up to the maximum or the start value, whichever is higher); Tctl only lower\n"
         "                than its start value (no fused maximum is read on this CPU)\n"
         "  profile       .srscpu files of CO, limits, boost, EPP and highest clocks; one is applied only when you ask (never at start, never on another CPU); safe steps first\n"
         "  check-write   small checks that go only in the safe direction, read everything, idle 2 s and end: co CORE = one step toward 0 and back; boost = boost off and\n"
         "                on, then the core's highest clock minus 100 MHz and back, then one EPP change and back (only when EPP is not locked);\n"
         "                check-write limits = each limit one small step DOWN, one at a time (PPT -10 W, TDC -5 A, EDC -5 A, Tctl -1 C; one that would go below its\n"
         "                lowest value is skipped), all four read back after each step, 2 s idle, then all back. It never raises a limit\n"
         "  --for MINUTES  hold that long (1 to 1440); the default hold is 1440 minutes\n"
         "  --ignore-smu-tool / --ignore-pstate-tool  carry on although another program that sends SMU commands / changes the kernel's power settings runs (your\n"
         "                choice, written in the report). In a terminal you are asked instead: type CARRY ON. --yes never answers these. A LIMIT change beside an SMU\n"
         "                program asks again before every change (\"a limit change while it runs can restart the PC at once\"); --ignore-smu-tool answers each of them\n"
         "  --allow-raise  set PPT, TDC or EDC ABOVE its start value (the BIOS value when the session began) without the question. Lowering never asks.\n"
         "                Without it a raise is warned about first, naming the start value and the new one; in a terminal you type CARRY ON. --yes never answers it\n"
         "  --ignore-cooler  raise a limit above its start value although CoolerControl runs or is enabled (it controls your CPU fans: check that its CPU fan\n"
         "                curve follows the CPU temperature). In a terminal you are asked instead: type CARRY ON. Lowering a limit needs nothing\n"
         "  --ack-crash   acknowledge the text about an earlier boot's session that was not ended (in a terminal: type CONTINUE)\n"
         "  --accept-current-co  answers only the CO question this very run is asked: the CPU still holds the last session's test values (or its record was damaged)\n"
         "  --accept-current-boost  answers only the boost question: the CPU's power settings still read the last session's test values. The service clears\n"
         "                the CO and boost records with one answer, so when both are pending both texts are shown and both answers are needed\n"
         "  --accept-current-limits  answers only the limits question: a limit still reads the last session's test value (the PC did not reset it, as after a kexec).\n"
         "                It is the limits' own answer (the service's accept_current_limits): the CO and boost answers never accept the limits, and this one never\n"
         "                answers theirs. Questions asked inside a session keep its heartbeat going while you think\n"
         "  --no-mce-watch-ok  answers only \"the machine-check watch cannot be read here\" (for example kernel.dmesg_restrict=1) when no terminal can be asked\n"
         "  --yes         start without the YES question (it also answers \"another benchmark runs\"). It never accepts the agreement, passes a program warning or\n"
         "                answers a machine-check warning (that is --no-mce-watch-ok)\n"
         "  A machine-check error in the kernel log makes SRS wait 15 s before any change; if the log cannot be watched that is said and you decide (type CARRY ON, or pass --no-mce-watch-ok).\n"
         "  Exit codes: 0 held (or the helper ran), start values back; 1 refused (the service's words), a load is running (change CPU settings between tests), another\n"
         "  command holds a live CPU session, or a value was refused; 2 not started or a usage error (no agreement, a question needs a terminal, read-only CPU,\n"
         "  limits not available in the session);\n"
         "  3 a safety stop, or the start values are NOT confirmed back (the words say which; if not confirmed back, restart the PC) - one code, as co-search uses it.\n"
         "  Precedence 3 > 1. Ctrl+C and SIGTERM are the normal end of a hold (exit 0), not 130.");
    return 0;
}

static double ct_now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}
static void ct_nap(double s)
{
    struct timespec t;
    t.tv_sec = (time_t)s;
    t.tv_nsec = (long)((s - (double)t.tv_sec) * 1e9);
    nanosleep(&t, NULL);   /* returns early on a signal */
}
static int ct_test_env(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }
static double ct_minute_s(void)
{
    const char *e = ct_test_env() ? getenv("SRS_TEST_CPUTUNE_MINUTE_S") : NULL;
    double v = e ? atof(e) : 0;
    return v > 0 ? v : 60.0;
}
static double ct_hb_s(void)
{
    const char *e = ct_test_env() ? getenv("SRS_TEST_CPUTUNE_HB_MS") : NULL;
    double v = e ? atof(e) : 0;
    return v > 0 ? v / 1000.0 : 5.0;
}

/* exit-code precedence 4 > 3 > 1 > 2 > 0 inside the engine; ct_engine reports 4 as 3 (final review R-1: co-search has one code for both) */
static int ct_rank(int c) { return c == 4 ? 5 : c == 3 ? 4 : c == 1 ? 3 : c == 2 ? 2 : 0; }
static int ct_worse(int a, int b) { return ct_rank(b) > ct_rank(a) ? b : a; }

static void ct_add_carried(const char *what)
{
    if (!what || !*what || strstr(ct_carried, what)) return;
    snprintf(ct_carried + strlen(ct_carried), sizeof ct_carried - strlen(ct_carried), "%s%s", ct_carried[0] ? ", " : "", what);
}

static int ct_agreed(void) { return ctune_agreement_get(NULL, 0) == CPU_AGREEMENT_VERSION; }
static int ct_need_agreement(const char *what)
{
    if (ct_agreed()) return 0;
    fprintf(stderr, "cpu-tune %s: not started - you have not accepted the CPU agreement (once per user). Run\n"
                    "  sysreport-search cpu-tune agree\nin a terminal, where you type " CPU_AGREEMENT_WORDS ". --yes does not accept it.\n", what);
    return 2;
}

static int cmd_cpu_tune_agree(int argc, char **argv)
{
    char date[40], line[80];
    int show = 0, withdraw = 0, i, v;
    for (i = 3; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("usage: sysreport-search cpu-tune agree [--show | --withdraw]\n  the same agreement as co-search agree (one CPU agreement per user): type " CPU_AGREEMENT_WORDS " in a terminal.\n"
                 "Exit codes: 0 accepted (or shown), 1 not accepted (other words typed), 2 no terminal or a wrong option.");
            return 0;
        } else if (!strcmp(argv[i], "--show")) show = 1;
        else if (!strcmp(argv[i], "--withdraw")) withdraw = 1;
        else { fprintf(stderr, "cpu-tune agree: unknown option '%s'\n", argv[i]); return 2; }
    }
    if (show && withdraw) return ct_usage("agree: --show and --withdraw do not go together");
    date[0] = 0;
    v = ctune_agreement_get(date, sizeof date);
    if (withdraw) {
        if (ctune_agreement_withdraw()) { fprintf(stderr, "cpu-tune agree: SRSDEF.ini could not be written\n"); return 2; }
        puts("Your acceptance of the CPU agreement is withdrawn: no CPU setting changes until you accept it again.");
        return 0;
    }
    co_print_agreement();
    if (show) {
        printf("You %s this agreement%s%s.\n", v == CPU_AGREEMENT_VERSION ? "have accepted" : "have NOT accepted", v == CPU_AGREEMENT_VERSION && date[0] ? " on " : "",
               v == CPU_AGREEMENT_VERSION ? date : "");
        return 0;
    }
    if (v == CPU_AGREEMENT_VERSION) { printf("You accepted this agreement%s%s. Nothing to do (--withdraw takes it back).\n", date[0] ? " on " : "", date); return 0; }
    if (!isatty(0)) {
        fprintf(stderr, "cpu-tune agree: not accepted - this needs a terminal, where you type " CPU_AGREEMENT_WORDS ". Run\n  sysreport-search cpu-tune agree\nin a terminal.\n");
        return 2;
    }
    if (!burner_ask("\nType " CPU_AGREEMENT_WORDS " to accept (anything else: not accepted): ", line, sizeof line) || strcmp(line, CPU_AGREEMENT_WORDS)) {
        puts("Not accepted. Nothing was changed.");
        return 1;
    }
    if (ctune_agreement_set()) { fprintf(stderr, "cpu-tune agree: SRSDEF.ini could not be written; not accepted\n"); return 2; }
    puts("Accepted. CPU settings may now be changed (each command still shows its warnings and asks).");
    return 0;
}

/* ---- reading and printing values ---- */
static void ct_print_values(const char *title, const ctune_values *v)
{
    int i, any = 0;
    printf("%s\n", title);
    for (i = 0; i < CT_MAX_CORES; i++)
        if (v->co[i] != CS_CO_NONE) { printf("%s", any ? ", " : "  CO: "); printf("Core %d %d", i, v->co[i]); any = 1; }
    printf("%s", any ? "\n" : "  CO: not read\n");
    printf("  Boost: %s", v->boost < 0 ? "not read" : v->boost ? "on" : "off");
    printf("   EPP: %s\n", v->epp[0] ? v->epp : "not read (or different on different cores)");
    any = 0;
    for (i = 0; i < CT_MAX_CORES; i++)
        if (v->max_mhz[i] > 0) { printf("%s", any ? ", " : "  Highest clock: "); printf("Core %d %d MHz (real %.0f)", i, v->max_mhz[i], ctune_real_mhz(v->max_mhz[i])); any = 1; }
    printf("%s", any ? "\n" : "  Highest clock: not read\n");
    for (i = 0, any = 0; i < CS_LIM_N; i++) any |= v->lim[i] >= 0;
    if (any) {   /* (Task 12) only when the limits were read (ctune_read_now does not read them) */
        printf("  Limits: ");
        for (i = 0; i < CS_LIM_N; i++) {
            if (v->lim[i] >= 0) printf("%s%s %d %s", i ? ", " : "", ctune_lim_name(i), v->lim[i], ctune_lim_unit(i));
            else printf("%s%s not read", i ? ", " : "", ctune_lim_name(i));
        }
        printf("\n");
    }
}

static void ct_json_str(const char *s)
{
    putchar('"');
    for (; s && *s; s++) {
        if (*s == '"' || *s == '\\') { putchar('\\'); putchar(*s); }
        else if ((unsigned char)*s < 32) printf("\\u%04x", (unsigned)*s);
        else putchar(*s);
    }
    putchar('"');
}

/* (Task 12) "name":{"ppt":N|null,...} (null for the whole object when obj = 0 and nothing is known, or when force is 0 and all four are -1) */
static void ct_json_lim(const char *name, const int a[CS_LIM_N], int force, int comma)
{
    int i, any = 0;
    for (i = 0; i < CS_LIM_N; i++) any |= a[i] >= 0;
    printf("%s\"%s\":", comma ? "," : "", name);
    if (!force && !any) { printf("null"); return; }
    printf("{");
    for (i = 0; i < CS_LIM_N; i++) { printf("%s\"%s\":", i ? "," : "", ctune_lim_key(i)); if (a[i] < 0) printf("null"); else printf("%d", a[i]); }
    printf("}");
}
/* (fix round 1, M6) "1000 W", or "not known" */
static const char *ct_lim_v(char *b, size_t n, int v, int i)
{
    if (v < 0) snprintf(b, n, "not known");
    else snprintf(b, n, "%d %s", v, ctune_lim_unit(i));
    return b;
}

static int cmd_ct_status(const ct_flags *fl)
{
    static ctune_svc sv;
    static ctune_values v;
    static cpw_ps_state ps;
    char date[40] = "", why[400], run[160] = "", boot[300] = "", pst[300] = "", cool[200] = "", live[500], lwhy[300] = "", lt[200];
    int i, uv, sr, rr, rc = 0, lnow[CS_LIM_N], lr;
    memset(&sv, 0, sizeof sv);
    date[0] = 0;
    uv = ctune_agreement_get(date, sizeof date);
    ctune_values_clear(&sv.live);
    sr = ctune_status_d(&sv);
    rr = ctune_read_now(&v, &ps, why, sizeof why);
    lr = ctune_read_limits(lnow, 0, lwhy, sizeof lwhy);   /* (Task 12) the user's own read of the PM table (at most once a second) */
    ctune_tools(run, sizeof run, boot, sizeof boot);
    ctune_programs(pst, sizeof pst, cool, sizeof cool);
    snprintf(live, sizeof live, "%s", ctune_live_note());
    if (sr) rc = 1;
    if (fl->json) {
        printf("{\"agreement\":{\"user\":%d,\"accepted\":%s,\"service\":%s,\"needed\":%d},", uv, uv == CPU_AGREEMENT_VERSION ? "true" : "false",
               !sr && sv.agreement ? "true" : "false", sv.agreement_needed);
        printf("\"service\":{\"ok\":%s,\"protocol_minor\":%d,\"msg\":", sr ? "false" : "true", sv.proto_minor);
        ct_json_str(sv.msg);
        printf("},\"write\":{\"co\":{\"ok\":%s,\"why\":", !sr && sv.write_ok ? "true" : "false"); ct_json_str(sv.write_why);
        printf("},\"boost\":{\"ok\":%s,\"why\":", !sr && sv.boost_write_ok ? "true" : "false"); ct_json_str(sv.boost_why);
        printf("},\"limits\":{\"ok\":%s,\"why\":", !sr && sv.lim_write_ok ? "true" : "false"); ct_json_str(sv.lim_why);
        printf("}},\"floor\":%d,\"fmax_pbo\":\"not read (no PM field)\",", sv.floor);
        printf("\"cpu\":{\"read\":%d,\"boost\":", rr);
        if (v.boost < 0) printf("null"); else printf("%d", v.boost);
        printf(",\"epp\":"); ct_json_str(v.epp);
        printf(",\"epp_locked\":%s,\"epp_why\":", ps.epp_locked ? "true" : "false"); ct_json_str(ps.epp_why);
        printf(",\"max\":[");
        for (i = 0, uv = 0; i < CT_MAX_CORES; i++) if (v.max_mhz[i] > 0) printf("%s{\"core\":%d,\"kernel_mhz\":%d,\"real_mhz\":%.0f}", uv++ ? "," : "", i, v.max_mhz[i], ctune_real_mhz(v.max_mhz[i]));
        printf("],\"co\":[");
        for (i = 0, uv = 0; i < CT_MAX_CORES; i++) if (v.co[i] != CS_CO_NONE) printf("%s{\"core\":%d,\"co\":%d}", uv++ ? "," : "", i, v.co[i]);
        printf("],\"limits\":{");   /* (Task 12) */
        ct_json_lim("now", lnow, lr >= 0, 0);
        printf(",\"now_why\":"); ct_json_str(lwhy);
        ct_json_lim("start", sv.lim_start, 0, 1); ct_json_lim("cur", sv.lim_cur, 0, 1); ct_json_lim("max", sv.lim_max, 0, 1); ct_json_lim("floor", sv.lim_floor, 0, 1);
        printf(",\"tjmax\":null,\"tjmax_source\":"); ct_json_str(sv.tjmax_source);
        printf(",\"tctl_rule\":\"only lower than its start value\",\"service_has_limits\":%s}", sv.have_lim ? "true" : "false");
        printf("},\"session\":{\"open\":%s,\"mine\":%s,\"returning\":%s},", sv.sess_open ? "true" : "false", sv.sess_mine ? "true" : "false", sv.sess_returning ? "true" : "false");
        printf("\"last_return\":{\"known\":%s,\"ok\":%s,\"why\":", sv.last_have ? "true" : "false", sv.last_ok ? "true" : "false"); ct_json_str(sv.last_why);
        printf(",\"kinds\":"); ct_json_str(sv.prev_kinds);
        printf("},\"earlier_boot\":{\"present\":%s,\"core\":%d,\"co\":%d,\"phase\":", sv.prev ? "true" : "false", sv.prev_core, sv.prev_co); ct_json_str(sv.prev_phase);
        printf("},\"live\":"); ct_json_str(live);
        printf(",\"programs\":{\"smu_running\":"); ct_json_str(run);
        printf(",\"smu_boot\":"); ct_json_str(boot);
        printf(",\"pstate\":"); ct_json_str(pst);
        printf(",\"cooler\":"); ct_json_str(cool);
        printf("}}\n");
        return rc;
    }
    printf("Your agreement: %s%s%s\n", uv == CPU_AGREEMENT_VERSION ? "accepted" : "not accepted (sysreport-search cpu-tune agree)", uv == CPU_AGREEMENT_VERSION && date[0] ? " on " : "", uv == CPU_AGREEMENT_VERSION ? date : "");
    if (sr) { printf("SRS's service: cannot be used for the CPU - %s\n", sv.msg[0] ? sv.msg : "no answer"); }
    else {
        printf("SRS's service: running (protocol 1.%d)\n", sv.proto_minor);
        printf("Agreement in the service (the administrator's): %s\n", sv.agreement ? "accepted" : "not accepted (pkexec /usr/lib/srs/srs-burnerd --setup " CPU_ACCEPT_OPT ")");
        printf("What may be changed:\n  CO: %s%s%s (lowest allowed %d)\n  boost, EPP, highest clock: %s%s%s\n  limits: %s%s%s\n", sv.write_ok ? "allowed" : "read only", sv.write_why[0] ? " - " : "", sv.write_why,
               sv.floor, sv.boost_write_ok ? "allowed" : "read only", sv.boost_why[0] ? " - " : "", sv.boost_why, sv.lim_write_ok ? "allowed" : "read only", sv.lim_why[0] ? " - " : "", sv.lim_why);
    }
    printf("Fmax, PBO scalar: not read (this CPU's PM table has no field SRS reads for them)\n");
    ct_print_values("Now:", &v);
    /* (Task 12) the PBO limits: now (the user's own read of the PM table), the open session's start, the service's highest and lowest values */
    if (lr < 0) printf("  Limits now: not read - %s\n", lwhy);
    else { ctune_lim_text(lt, sizeof lt, lnow, 1); printf("  Limits now: %s%s%s%s\n", lt, lr > 0 ? " (" : "", lr > 0 ? lwhy : "", lr > 0 ? ")" : ""); }
    if (!sr && sv.have_lim) {
        char x[7][32];
        printf("  The service allows: highest PPT %s, TDC %s, EDC %s; lowest PPT %s, TDC %s, EDC %s, Tctl %s\n", ct_lim_v(x[0], 32, sv.lim_max[0], 0),
               ct_lim_v(x[1], 32, sv.lim_max[1], 1), ct_lim_v(x[2], 32, sv.lim_max[2], 2), ct_lim_v(x[3], 32, sv.lim_floor[0], 0), ct_lim_v(x[4], 32, sv.lim_floor[1], 1),
               ct_lim_v(x[5], 32, sv.lim_floor[2], 2), ct_lim_v(x[6], 32, sv.lim_floor[3], 3));
        if (sv.lim_start[0] >= 0) { ctune_lim_text(lt, sizeof lt, sv.lim_start, 1); printf("  The open session's start values: %s\n", lt); }
    }
    printf("  PPT, TDC, EDC: also up to a session's start value when that is higher (lowering from the start is always allowed)\n");
    printf("  Tctl: only lower than its start value (SRS reads no fused maximum, Tjmax, on this CPU)\n");
    if (rr > 0 && why[0]) printf("  (part not read: %s)\n", why);
    if (rr < 0) printf("  not read - %s\n", why);
    if (v.epp[0] || ps.epp_locked) printf("  EPP can%s be changed now%s%s\n", ps.epp_locked ? "not" : "", ps.epp_locked ? ": " : "", ps.epp_locked ? ps.epp_why : "");
    if (!sr) {
        if (sv.sess_open) printf("A CPU session is open (%s)%s\n", sv.sess_mine ? "yours" : "another program's", sv.sess_returning ? ", being put back" : "");
        else printf("No CPU session is open.\n");
        if (sv.last_have) printf("The last session's values %s%s%s%s\n", sv.last_ok ? "were confirmed back" : "were NOT confirmed back", sv.prev_kinds[0] ? " (" : "", sv.prev_kinds, sv.prev_kinds[0] ? ")" : "");
        if (sv.last_have && sv.last_why[0]) printf("  %s\n", sv.last_why);
        if (sv.prev) {   /* (final review M-1) the words name what was set (CO, limits, boost), never "Core -1" */
        char cs[700];
        ctune_crash_sentence(sv.prev_raw[0] ? sv.prev_raw : NULL, cs, sizeof cs);
        printf("An earlier boot's session was not ended before the PC went down (phase %s). %s\n", sv.prev_phase, cs);
    }
    }
    printf("Drift (another program changing what SRS set): only checked while a session is held\n");
    printf("%s\n", live[0] ? live : "No live CPU settings in effect.");
    printf("SMU programs running now: %s\nSMU programs enabled at boot: %s\nKernel-power programs: %s\nCoolerControl: %s\n", run[0] ? run : "none found", boot[0] ? boot : "none found",
           pst[0] ? pst : "none found", cool[0] ? cool : "none found");
    return rc;
}

/* ---- the session engine: every changing command (set-co, set-boost, profile apply, check-write, profile save --from start) goes through it ---- */
typedef struct { int changes; } ct_job;
static char ct_ans_smu[400], ct_ans_ps[400];   /* the programs the user already answered for in this session (", "-separated); a program not in them always shows its warning */

static void ct_step_pause(void)
{
    const char *e = ct_test_env() ? getenv("SRS_TEST_CPUTUNE_STEP_MS") : NULL;   /* a test gives a program time to appear between two steps */
    if (e && atof(e) > 0) ct_nap(atof(e) / 1000.0);
}
typedef int (*ct_body)(ctune_session *s, ct_job *j, void *arg);   /* 0 done, 1 refused, 2 nothing sent, 3 a safety stop / the session was lost */

/* (fix round 1, I-4) a question asked while a session is open: typed in a terminal (as co_typed), but the heartbeat goes on from here while the
   user thinks, so a slow answer never loses the session. 1 = the word was typed; 0 = anything else, no terminal, Ctrl+C, or the session ended
   meanwhile (s->open = 0: the caller says so) */
static int ct_typed_hb(ctune_session *s, const char *prompt, const char *word)
{
    char line[80];
    double next;
    if (!isatty(0)) return 0;
    if (!s || !s->open) return co_typed(prompt, word);
    fputs(prompt, stdout);
    fflush(stdout);
    next = ct_now() + ct_hb_s();
    for (;;) {
        struct pollfd p;
        int r;
        p.fd = 0; p.events = POLLIN; p.revents = 0;
        r = poll(&p, 1, 100);
        if (r > 0) break;
        if (r < 0 && errno != EINTR) return 0;
        if (g_int) return 0;
        if (ct_now() >= next) {
            int hb = ctune_heartbeat(s);
            next = ct_now() + ct_hb_s();
            if (hb == CTUNE_HB_OVER) { fprintf(stderr, "\ncpu-tune: the session ended while waiting for the answer: %s\n", s->msg[0] ? s->msg : "the service ended it"); return 0; }
        }
    }
    if (!fgets(line, sizeof line, stdin)) return 0;
    line[strcspn(line, "\r\n")] = 0;
    return !strcmp(line, word);
}

/* one CO set; 0 ok, else the exit code (the session may be over: s->open says) */
static int ct_do_co(ctune_session *s, ct_job *j, int core, int val)
{
    static cs_read rb;
    int rc, v, ignore = 0, asked = 0;
    if (g_int) return 0;   /* Ctrl+C: no further step; the end puts the start values back */
    ct_step_pause();
    for (;;) {
        rc = ctune_set(s, core, val, ignore, &rb);   /* ignore is 0 on every request unless THIS refusal's warning was shown and answered */
        if (rc == CTUNE_REFUSED && s->ask == CTUNE_ASK_SMU_TOOL && !asked && !ignore) {
            char run[160] = "", boot[300] = "";
            asked = 1;
            ctune_tools(run, sizeof run, boot, sizeof boot);
            if (run[0] && ctune_names_covered(run, ct_ans_smu)) { ignore = 1; continue; }   /* only programs the user already answered for */
            fprintf(stderr, "WARNING: %s\n", s->msg);
            if (ct_fl->ignore_smu || ct_typed_hb(s, "Type CARRY ON to go on with it running (your choice, written in the report; anything else: stop): ", "CARRY ON")) {
                ignore = 1;
                ctune_names_add(ct_ans_smu, sizeof ct_ans_smu, run[0] ? run : "another SMU program");
                ct_add_carried(run[0] ? run : "another SMU program");
                continue;
            }
        }
        break;
    }
    (void)j;
    if (rc == CTUNE_OK) {
        ctune_cur_co(s, core, &rb);
        j->changes = 1;
        if (cs_co_of(&rb, core, &v)) printf("Core %d: CO set to %d; read back %d%s\n", core, val, v, s->unconfirmed && core == 0 ? " (Core 0's read-back cannot be confirmed on this PC)" : "");
        else printf("Core %d: CO set to %d; read back: not read\n", core, val);
        fflush(stdout);
        return 0;
    }
    fprintf(stderr, "cpu-tune: Core %d CO %d was %s: %s\n", core, val, rc == CTUNE_REFUSED ? "refused" : rc == CTUNE_STOPPED ? "stopped by the service (a safety stop)" :
            rc == CTUNE_LOST ? "lost (the service has no such session)" : rc == CTUNE_NOT_SENT ? "not sent" : "not confirmed", s->msg);
    if (rc == CTUNE_STOPPED || rc == CTUNE_LOST) return 3;
    return 1;
}

/* boost / EPP / one highest clock in one call; 0 ok, else the exit code */
static int ct_do_boost(ctune_session *s, ct_job *j, int boost, const char *epp, int max_mhz, int core)
{
    static ctune_values rb;
    int rc, ignore = 0, asked = 0, i;
    char what[300] = "";
    if (g_int) return 0;   /* Ctrl+C: no further step */
    ct_step_pause();
    for (;;) {
        rc = ctune_boost_set(s, boost, epp, max_mhz, core, ignore, &rb);   /* ignore is 0 unless THIS refusal's warning was shown and answered (or names only programs already answered) */
        if (rc == CTUNE_REFUSED && s->ask == CTUNE_ASK_PSTATE_TOOL && !asked) {
            char pst2[300] = "", cool2[200] = "";
            asked = 1;
            ctune_programs(pst2, sizeof pst2, cool2, sizeof cool2);
            if (pst2[0] && ctune_names_covered(pst2, ct_ans_ps)) { ignore = 1; continue; }
            fprintf(stderr, "WARNING: %s\n", s->msg);
            if (ct_fl->ignore_pstate || ct_typed_hb(s, "Type CARRY ON to go on with it running (your choice, written in the report; anything else: stop): ", "CARRY ON")) {
                ignore = 1;
                ctune_names_add(ct_ans_ps, sizeof ct_ans_ps, pst2[0] ? pst2 : "a kernel-power program");
                ct_add_carried(pst2[0] ? pst2 : "a kernel-power program");
                continue;
            }
        }
        break;
    }
    if (boost >= 0) snprintf(what + strlen(what), sizeof what - strlen(what), "boost %s", boost ? "on" : "off");
    if (epp && *epp) snprintf(what + strlen(what), sizeof what - strlen(what), "%sEPP %s", what[0] ? ", " : "", epp);
    if (max_mhz > 0) snprintf(what + strlen(what), sizeof what - strlen(what), "%s%s highest clock %d MHz (real %.0f MHz)", what[0] ? ", " : "", core >= 0 ? "Core" : "every core's", max_mhz, ctune_real_mhz(max_mhz));
    if (rc == CTUNE_OK) {
        j->changes = 1;
        printf("Set %s; read back: boost %s, EPP %s", what, rb.boost < 0 ? "not read" : rb.boost ? "on" : "off", rb.epp[0] ? rb.epp : "not read");
        if (max_mhz > 0) {
            if (core >= 0) printf(", Core %d highest clock %d MHz", core, rb.max_mhz[core]);
            else for (i = 0; i < CT_MAX_CORES; i++) if (rb.max_mhz[i] > 0) { printf("%sCore %d %d MHz", i ? ", " : ", highest clocks: ", i, rb.max_mhz[i]); break; }
        }
        printf("\n");
        fflush(stdout);
        return 0;
    }
    fprintf(stderr, "cpu-tune: %s was %s: %s\n", what, rc == CTUNE_REFUSED ? "refused" : rc == CTUNE_STOPPED ? "stopped by the service (a safety stop)" :
            rc == CTUNE_LOST ? "lost (the service has no such session)" : rc == CTUNE_NOT_SENT ? "not sent" : "not confirmed", s->msg);
    if (s->applied[0]) { fprintf(stderr, "cpu-tune: applied before it stopped: %s\n", s->applied); j->changes = 1; }
    if (rc == CTUNE_STOPPED || rc == CTUNE_LOST) return 3;
    return 1;
}

/* (Task 12) the limits of one request (lim[i] < 0 = leave) in ONE cpu_limits_set; 0 ok, else the exit code. Before it: the CoolerControl question when a limit
   is RAISED above its start value (R-11; lowering needs nothing). The SMU-program question is asked before EVERY limit change (M13): the request goes
   without ignore_smu_tool first, and only the answer to THIS warning sends it again with it - never a standing answer */
static int ct_lim_sent;   /* (fix round 1, M2) 1 = the last ct_do_lim was sent and applied (0 after a Ctrl+C that sent nothing) */
/* (release ruling 2026-12-10, owner-approved) a request that sets PPT, TDC or EDC ABOVE the session's start value (the BIOS value) is allowed - the user
   decides - but warned about first, naming the start value and the new one (up: ctune_lim_raised's text). --allow-raise answers it; else a terminal
   is asked (CARRY ON); without a terminal nothing is sent. Lowering never asks. ct_raise_answered: a profile apply asks once for all its raising steps.
   0 = go on */
static int ct_raise_answered;
static int ct_raise_ask(ctune_session *s, const char *up)
{
    fprintf(stderr, "WARNING: this raises a limit ABOVE its start value (the value the CPU had when the session began, normally the BIOS value): %s. "
                    "A higher limit lets the CPU draw more power and make more heat. It is put back at the end of the session.\n", up);
    if (ct_fl->allow_raise || ct_typed_hb(s, "Type CARRY ON to raise it (your choice; anything else: not sent): ", "CARRY ON")) {
        ct_raise_answered = 1;
        return 0;
    }
    return 1;
}
static int ct_do_lim(ctune_session *s, ct_job *j, const int lim[CS_LIM_N])
{
    static ctune_values rb;
    int rc, ignore = 0, asked = 0, i, raise = 0, cool_ok = 0;
    char what[160], got[200];
    ct_lim_sent = 0;
    if (g_int) return 0;   /* Ctrl+C: no further step */
    ct_step_pause();
    ctune_lim_text(what, sizeof what, lim, 0);
    if (!ct_raise_answered) {   /* (release ruling 2026-12-10) PPT / TDC / EDC above the session's start value: allowed, but warned about first */
        char up[300];
        if (ctune_lim_raised(up, sizeof up, lim, s->v_start.lim) && (rc = ct_raise_ask(s, up)) != 0) {
            fprintf(stderr, "cpu-tune: %s was not sent - a limit above its start value needs your answer. Pass --allow-raise (a terminal asks CARRY ON).\n", what);
            return s->open ? 2 : 3;
        }
    }
    for (i = 0; i < CS_LIM_N; i++) if (lim[i] >= 0 && (s->v_start.lim[i] < 0 || lim[i] > s->v_start.lim[i])) raise = 1;   /* a start not known counts as raised */
    if (raise) {
        char pst[300] = "", cool[200] = "";
        ctune_programs(pst, sizeof pst, cool, sizeof cool);
        if (cool[0]) {   /* running, enabled at boot, or SRS could not check (never read as "none") */
            if (!strncmp(cool, "unknown", 7))
                fprintf(stderr, "WARNING: SRS could not check whether CoolerControl runs (%s). If it does: CoolerControl controls your CPU fans. Higher limits make more heat; "
                                "check that its CPU fan curve follows the CPU temperature.\n", cool);
            else fprintf(stderr, "WARNING: %s: CoolerControl controls your CPU fans. Higher limits make more heat; check that its CPU fan curve follows the CPU temperature.\n", cool);
            if (!ct_fl->ignore_cooler && !ct_typed_hb(s, "Type CARRY ON to raise the limit with CoolerControl in charge of the fans (your choice, written in the report; anything else: not sent): ", "CARRY ON")) {
                fprintf(stderr, "cpu-tune: %s was not sent - a limit raised above its start value while CoolerControl controls the fans. Check its CPU fan curve, then pass "
                                "--ignore-cooler (a terminal asks CARRY ON).\n", what);
                return s->open ? 2 : 3;
            }
            cool_ok = 1;   /* (M4) said in the report only once the change was really sent */
        }
    }
    for (;;) {
        rc = ctune_limits_set(s, lim, ignore, &rb);
        if (rc == CTUNE_REFUSED && s->ask == CTUNE_ASK_SMU_TOOL && !asked) {
            char run[160] = "", boot[300] = "";
            asked = 1;
            ctune_tools(run, sizeof run, boot, sizeof boot);
            fprintf(stderr, "WARNING: Another SMU program is running (%s). A limit change while it runs can restart the PC at once. Stop it first, or carry on?\n",
                    run[0] ? run : "another SMU program");
            if (ct_fl->ignore_smu || ct_typed_hb(s, "Type CARRY ON to make this limit change with it running (your choice, written in the report; anything else: not sent): ", "CARRY ON")) {
                ignore = 1;
                ct_add_carried(run[0] ? run : "another SMU program");
                continue;
            }
            fprintf(stderr, "cpu-tune: %s was not sent - %s is running. Close it, or pass --ignore-smu-tool (a terminal asks CARRY ON).\n", what, run[0] ? run : "another SMU program");
            return s->open ? 2 : 3;
        }
        break;
    }
    if (cool_ok && (rc == CTUNE_OK || rc == CTUNE_STOPPED || rc == CTUNE_UNKNOWN || s->lim_applied_have)) ct_add_carried("CoolerControl (a limit raised)");
    if (rc == CTUNE_OK) {
        ct_lim_sent = 1;
        j->changes = 1;
        ctune_lim_text(got, sizeof got, rb.lim, 1);
        printf("Set %s.\nRead back (all four): %s\n", what, got);
        fflush(stdout);
        return 0;
    }
    fprintf(stderr, "cpu-tune: %s was %s: %s\n", what, rc == CTUNE_REFUSED ? "refused" : rc == CTUNE_STOPPED ? "stopped by the service (a safety stop)" :
            rc == CTUNE_LOST ? "lost (the service has no such session)" : rc == CTUNE_NOT_SENT ? "not sent" : "not confirmed", s->msg);
    if (s->lim_applied_have && s->applied[0]) { fprintf(stderr, "cpu-tune: Applied before it stopped (it goes back with the session's return): %s\n", s->applied); j->changes = 1; }
    for (i = 0; i < s->lim_differs_n; i++) {
        if (s->lim_differs_got[i] < 0) fprintf(stderr, "  %s: want %d, could not be read\n", s->lim_differs_what[i], s->lim_differs_want[i]);
        else fprintf(stderr, "  %s: want %d, reads %d\n", s->lim_differs_what[i], s->lim_differs_want[i], s->lim_differs_got[i]);
    }
    if (rc == CTUNE_STOPPED || rc == CTUNE_LOST) return 3;
    if (rc == CTUNE_REFUSED && !s->lim_ok) return 2;   /* no limits part (never sent): decision 3 */
    return 1;
}

/* (Task 12) the end with D's wait (A's own wait when no limit was sent: ctune_return_wait_ms) */
static int ct_end(ctune_session *s) { return ctune_end_wait(s, ctune_return_wait_ms(s)); }

/* (Task 12) how long to keep asking the service's status for a return: A's 20 s, or the limits' return (ctune_return_wait_ms) when a limit was sent */
static double ct_return_budget_s(const ctune_session *s) { return s->dinit && s->lim_touched ? ctune_return_wait_ms(s) / 1000.0 : 20.0; }

/* end the session and confirm the start values are back (bounded). 1 = confirmed */
static int ct_finish(ctune_session *s)
{
    int er, back;
    double t_end;
    if (s->open) {
        int cr = CTUNE_CHECK_NOT;
        fprintf(stderr, "cpu-tune: putting the start values back (the service may take a while%s)...\n", s->dinit && s->lim_touched ? "; with the limits about 10 s, at worst a minute and a half" : "");
        er = ct_end(s);   /* (Task 12) its wait scales with the limits' return */
        if (er && !s->open && !s->returned) cr = ctune_return_check(s);   /* what the status says now (unread = keep asking within the budget, when limits were sent) */
        t_end = ct_now() + ct_return_budget_s(s);
        while (er && cr != CTUNE_CHECK_BACK && cr != CTUNE_CHECK_HELD && (s->returning || (cr == CTUNE_CHECK_UNREAD && s->dinit && s->lim_touched)) && ct_now() < t_end) {
            usleep(500000);
            cr = ctune_return_check(s);
        }
        if (cr == CTUNE_CHECK_BACK) er = 0;
        if (er && s->open) er = ct_end(s);
        (void)er;
    } else if (s->pub[0] && !s->returned) {
        t_end = ct_now() + ct_return_budget_s(s);
        while (!s->returned && ct_now() < t_end) {
            int cr = ctune_return_check(s);
            if (cr == CTUNE_CHECK_BACK) break;
            if (cr == CTUNE_CHECK_HELD) ct_end(s);
            if (!s->returning && cr != CTUNE_CHECK_HELD && cr != CTUNE_CHECK_UNREAD) break;
            usleep(500000);
        }
    }
    back = s->returned;
    if (!back) fprintf(stderr, "WARNING: the start values are NOT confirmed back: %s. Check every value (restart the PC if they differ).\n", s->msg[0] ? s->msg : "no confirmation");
    else printf("The service confirmed the start values are back.\n");
    if (s->unsaved) printf("(The service could not save its state file: %s)\n", s->saved_why);
    return back;
}

/* the hold: the heartbeat is sent from THIS loop (a stopped or hung command stops heartbeating and the service returns the values). *ret gets 4 when
   the service ended the session and the start values are not confirmed back */
static void ct_hold(ctune_session *s, const ct_flags *fl, int *ret)
{
    double t0 = ct_now(), total = (double)(fl->for_min ? fl->for_min : CT_HOLD_MAX_MIN) * ct_minute_s(), hb = ct_hb_s(), next = t0 + hb, nd = t0 + 30;
    char last[400] = "", b[400];
    int rc;
    printf("Holding these values. Ctrl+C (or --for) puts the start values back.\n");
    fflush(stdout);
    for (;;) {
        double t = ct_now();
        if (t >= next) {   /* first: after a long stop (SIGSTOP) the overdue heartbeat tells what happened */
            rc = ctune_heartbeat(s);
            next = ct_now() + hb;
            if (rc == CTUNE_HB_OVER) {
                double t_end = ct_now() + ct_return_budget_s(s);   /* (Task 12) the limits' return takes longer */
                while (!s->returned && ct_now() < t_end) {
                    int cr = ctune_return_check(s);
                    if (cr == CTUNE_CHECK_BACK || (!s->returning && cr != CTUNE_CHECK_HELD && cr != CTUNE_CHECK_UNREAD)) break;
                    if (cr == CTUNE_CHECK_HELD) ct_end(s);
                    usleep(500000);
                }
                ct_ended_early = 1;
                if (s->returned) {
                    printf("The hold ended early: %s; the service put the start values back (your start values are back).\n", s->msg[0] ? s->msg : "no heartbeat reached it in time");
                    *ret = ct_worse(*ret, 3);
                } else { fprintf(stderr, "WARNING: the hold ended early but the start values are NOT confirmed back: %s\n", s->msg); *ret = ct_worse(*ret, 4); }
                return;
            }
        }
        if (g_int) { fprintf(stderr, "cpu-tune: stopping - the start values go back...\n"); return; }
        if (t >= t0 + total) { printf("The hold time is over.\n"); return; }
        if (t >= nd) {
            nd = t + 30;
            if (ctune_drift(s, b, sizeof b) != 0 && strcmp(b, last)) { printf("Note: %s\n", b); snprintf(last, sizeof last, "%s", b); fflush(stdout); }
        }
        ct_nap(0.1);
    }
}

static int ct_yes_or_say(const char *what, int yes)
{
    if (yes) return 1;
    if (co_typed("Type YES to go on (anything else: not started): ", "YES")) return 1;
    fprintf(stderr, "cpu-tune %s: not started - %s\n", what, isatty(0) ? "YES was not typed." :
            "nothing is asked without a terminal: type YES in a terminal, or pass --yes (it does not accept the agreement, pass a program warning or answer a machine-check warning).");
    return 0;
}

/* (Task 12) the limits' own question (cpu-limits-not-reset), answered by --accept-current-limits or CONTINUE typed. Since fix round 1 (I-3) the service
   takes the limits only from begin's accept_current_limits, never from accept_current: each record has its own answer. 1 = answered */
static int ct_accept_ask(ctune_session *s, const char *text, int flag, const char *prompt)
{
    fprintf(stderr, "WARNING: %s\n", text);
    return flag || ct_typed_hb(s, prompt, "CONTINUE");   /* (fix round 1, I-4) asked after a begin: the session's heartbeat goes on meanwhile */
}

/* one changing command, start to finish. need_co / need_boost: which write gates apply; need_lim (Task 12): 0 none, 1 the command changes limits (its gates
   apply; no limits part = not started, exit 2), 2 a profile that may (the not-reset question is asked; the body refuses a limit step without a limits part);
   hold: 1 = hold after the body. plan: one sentence of what will happen */
static int ct_engine(const char *cmd, const ct_flags *fl, int need_co, int need_boost, int need_lim, int hold, const char *plan, ct_body body, void *arg)
{
    static ctune_session s;
    static ctune_svc sv;
    static ctune_values vend;
    ct_job job;
    char why[500], what[300], run[160] = "", boot[300] = "", pst[300] = "", cool[200] = "";
    int r, ret = 0, locked = 0, began = 0, asked_smu = 0, asked_cur = 0, asked_b = 0, asked_l = 0, accept_cur = 0, accept_lim = 0, accept_bst = 0, smu_ok = 0, rebegun = 0, rc, i;
    memset(&s, 0, sizeof s);
    memset(&job, 0, sizeof job);
    ct_carried[0] = 0;
    ct_ended_early = 0;
    ct_ans_smu[0] = ct_ans_ps[0] = 0;
    ct_fl = fl;
    g_int = 0;
    if ((r = ct_need_agreement(cmd))) return r;
    if (hold && !fl->for_min) printf("cpu-tune %s: without --for this hold ends at Ctrl+C, SIGTERM, or after 1440 minutes (24 h) at the latest.\n", cmd);
    ctune_quiet_open();   /* the kept-log scan sees a machine check from before this command */
    if (ctune_write_lock(why, sizeof why)) { fprintf(stderr, "cpu-tune %s: not started - %s.\n", cmd, why); ctune_quiet_close(); return 1; }
    locked = 1;
    if (ctune_write_blocked(why, sizeof why)) {
        fprintf(stderr, "cpu-tune %s: not started - change CPU settings between tests: %s\n", cmd, why);
        ret = 1; goto out;
    }
    memset(&sv, 0, sizeof sv);
    if (ctune_status_d(&sv)) { fprintf(stderr, "cpu-tune %s: not started - SRS's service cannot be used for the CPU: %s\n", cmd, sv.msg[0] ? sv.msg : "no answer"); ret = 2; goto out; }
    if (need_co) {
        static cs_read co;
        memset(&co, 0, sizeof co);
        gtune_cpu_co(&co);
        if (co.state != COS_OK) { fprintf(stderr, "cpu-tune %s: not started - the CO cannot be read%s%s.\n", cmd, co.why[0] ? ": " : "", co.why); ret = 2; goto out; }
        if (!co.layout_ok) { fprintf(stderr, "cpu-tune %s: not started - this CPU is read-only for SRS: core numbering not verified on this CPU's layout.\n", cmd); ret = 2; goto out; }
        if (!sv.write_ok) { fprintf(stderr, "cpu-tune %s: not started - CO writes are read only on this CPU%s%s\n", cmd, sv.write_why[0] ? ": " : ".", sv.write_why); ret = 2; goto out; }
    }
    if (need_boost && !sv.boost_write_ok) { fprintf(stderr, "cpu-tune %s: not started - boost, EPP and highest clocks cannot be changed%s%s\n", cmd, sv.boost_why[0] ? ": " : ".", sv.boost_why); ret = 1; goto out; }
    if (need_lim == 1 && (!sv.have_lim || !sv.lim_write_ok)) {   /* (Task 12) gated on the capability word (the minor stays 9); nothing is sent */
        fprintf(stderr, "cpu-tune %s: not started - limits are not available: %s\n", cmd, sv.lim_why[0] ? sv.lim_why : "the service does not say why");
        ret = 2; goto out;
    }
    printf("%s\nBounds: CO from %d to 0 (the service's floor; never above 0); a highest clock 100 to 10000 kernel MHz (100 MHz base), within what the kernel allows%s.\n"
           "Tested on one PC. Changing these is at your own risk, as in the agreement you accepted: a bad value can crash or restart the PC and unsaved work can be lost.\n", plan, sv.floor,
           need_lim ? "; each PBO limit between its lowest and highest value (shown when the session begins), Tctl only lower than its start value" : "");
    if (sv.prev) {   /* an earlier boot's session that was not ended: its text must be acknowledged */
        char cs[700];   /* (final review M-1) what was set, in words: CO, limits and boost, never "Core -1" */
        ctune_crash_sentence(sv.prev_raw[0] ? sv.prev_raw : NULL, cs, sizeof cs);
        printf("WARNING: an earlier session (before the last restart) was not ended before the PC went down (phase %s)%s%s. %s Its values may still be set.\n",
               sv.prev_phase, sv.prev_time[0] ? ", " : "", sv.prev_time, cs);
        if (!fl->ack_crash && !co_typed("Type CONTINUE to go on (anything else: not started): ", "CONTINUE")) {
            fprintf(stderr, "cpu-tune %s: not started - acknowledge the earlier session: pass --ack-crash (a terminal asks CONTINUE).\n", cmd);
            ret = 2; goto out;
        }
    }
    if (ctune_tools(run, sizeof run, boot, sizeof boot) == 1 && run[0]) {
        printf("WARNING: another program that sends SMU commands is running: %s. It and SRS share the driver's command buffer (smu_args), which has no lock between programs,\n"
               "so two commands can mix and change the wrong core's value. Close it first.%s\n", run,
               need_lim ? " A limit change while it runs can restart the PC at once: you are asked again before every limit change." : "");
    } else run[0] = 0;
    if (need_boost) {
        int pr = ctune_programs(pst, sizeof pst, cool, sizeof cool);
        if (pr == 1 && pst[0]) printf("WARNING: another program changes the kernel's power settings: %s. It may undo or fight the boost, EPP and highest clock SRS sets.\n", pst);
        else if (pr < 0) printf("WARNING: SRS could not check for programs that change the kernel's power settings (%s).\n", pst[0] ? pst : "unknown");
        else pst[0] = 0;
    }
    if (ctune_write_ask(what, sizeof what)) printf("WARNING: %s\n", what);
    if (!ct_yes_or_say(cmd, fl->yes)) { ret = 2; goto out; }
    if (run[0]) {
        if (fl->ignore_smu || co_typed("Type CARRY ON to go on with it running (your choice, written in the report; anything else: not started): ", "CARRY ON")) { smu_ok = 1; ct_add_carried(run); ctune_names_add(ct_ans_smu, sizeof ct_ans_smu, run); }
        else { fprintf(stderr, "cpu-tune %s: not started - %s is running%s. Close it, or pass --ignore-smu-tool (a terminal asks CARRY ON).\n", cmd, run,
                       need_lim ? " (a limit change while it runs can restart the PC at once)" : ""); ret = 2; goto out; }
    }
    if (pst[0]) {
        if (fl->ignore_pstate || co_typed("Type CARRY ON to go on with it running (your choice, written in the report; anything else: not started): ", "CARRY ON")) { ct_add_carried(pst); ctune_names_add(ct_ans_ps, sizeof ct_ans_ps, pst); }
        else { fprintf(stderr, "cpu-tune %s: not started - %s is running. Close it, or pass --ignore-pstate-tool (a terminal asks CARRY ON).\n", cmd, pst); ret = 2; goto out; }
    }
    cycle_signals();   /* before the session exists; a signal the command was started with ignored stays ignored */
    /* the machine-check quiet gate (checked from the command's start) */
    for (;;) {
        int left = ctune_quiet_left();
        if (g_int) { fprintf(stderr, "cpu-tune %s: not started - stopped by a signal before it began.\n", cmd); ret = 2; goto out; }
        if (left == 0) break;
        if (left < 0) {
            printf("WARNING: %s\n", ctune_quiet_why());
            if (!fl->no_mce && !co_typed("Type CARRY ON to change CPU settings although SRS cannot tell whether machine-check errors are happening (anything else: not started): ", "CARRY ON")) {
                fprintf(stderr, "cpu-tune %s: not started - the machine-check watch is unknown; the choice is yours: type CARRY ON in a terminal, or pass --no-mce-watch-ok (--yes does not answer it).\n", cmd);
                ret = 2; goto out;
            }
            ct_add_carried("an unwatched kernel log");
            break;
        }
        printf("%s SRS waits %d s before changing anything.\n", ctune_quiet_why(), left);
        fflush(stdout);
        ct_nap(left > 1 ? 1.0 : (double)left);
    }
    for (;;) {   /* begin, with the questions the service may ask (each at most once) */
        rc = ctune_begin_accept_all(&s, smu_ok ? ct_ans_smu : NULL, 0, accept_cur, accept_lim, accept_bst);   /* (SYNC) A now takes the exact program names the user answered for;
                                                                                                  (Task 12 fix round 1, I-3) accept_lim = the limits' own answer */
        if (rc == CTUNE_REFUSED && s.ask == CTUNE_ASK_SMU_TOOL && !asked_smu) {
            char r2[160] = "", b2[300] = "";
            asked_smu = 1;
            fprintf(stderr, "WARNING: %s\n", s.msg);
            if (!fl->ignore_smu && !co_typed("Type CARRY ON to go on with it running (anything else: not started): ", "CARRY ON")) { asked_smu = 2; break; }
            ctune_tools(r2, sizeof r2, b2, sizeof b2);
            smu_ok = 1; ct_add_carried(r2[0] ? r2 : "another SMU program"); ctune_names_add(ct_ans_smu, sizeof ct_ans_smu, r2);
            continue;
        }
        if (rc == CTUNE_REFUSED && s.ask == CTUNE_ASK_CURRENT && !asked_cur) {
            int yes_co;
            asked_cur = 1;
            fprintf(stderr, "WARNING: %s\n", s.msg);
            yes_co = fl->accept || co_typed("Type CONTINUE to keep the CPU's present values as the start values (anything else: not started): ", "CONTINUE");
            if (yes_co && sv.prev_set.boost >= 0) {   /* one accept_current also clears the service's boost record: its text is shown and it needs its own answer */
                fprintf(stderr, "WARNING: the same answer also clears the record of the last session's boost values (boost was %s then), so the PC's present boost, EPP and highest clocks "
                                "become the start values too.\n", sv.prev_set.boost ? "on" : "off");
                yes_co = fl->accept_boost || co_typed("Type CONTINUE to keep the present boost values as start values too (anything else: not started): ", "CONTINUE");
                if (yes_co) accept_bst = 1;
            }
            if (yes_co) { accept_cur = 1; continue; }
            asked_cur = 2;
        }
        if (rc == CTUNE_OK && need_boost && !s.boost_ok && s.boost_ask && !accept_bst && !asked_b) {   /* (final review M-3) a boost record that cannot be read has only this question; the CO answer never covers it */   /* the boost part was left out: the CPU still holds the last session's boost values */
            int yes_b;
            asked_b = 1;
            fprintf(stderr, "WARNING: %s\n", s.boost_why);
            yes_b = fl->accept_boost || ct_typed_hb(&s, "Type CONTINUE to keep the present boost values as the start values (anything else: not started): ", "CONTINUE");
            if (yes_b) {
                if (ctune_end(&s) != 0) {   /* the session must be confirmed ended before a new one begins; never release the lock while the service may hold it */
                    began = 1;
                    ret = 1;
                    goto finish;
                }
                accept_cur = 1;
                accept_bst = 1;
                rebegun = 1;
                continue;
            }
        }
        if (rc == CTUNE_OK && need_lim && !s.lim_ok && s.lim_ask && !accept_lim && !asked_l) {   /* (Task 12) the limits part was left out: a limit still reads
                                                                                                 the last session's test value (cpu-limits-not-reset) */
            asked_l = 1;
            if (ct_accept_ask(&s, s.lim_why, fl->accept_lim, "Type CONTINUE to keep the present limits as the start values (anything else: not started): ")) {
                if (ct_end(&s) != 0) { began = 1; ret = 1; goto finish; }   /* confirmed ended before a new begin (never release the lock while it may be held) */
                accept_lim = 1;   /* only accept_current_limits: the CO and boost records are not answered by it (I-3) */
                rebegun = 1;
                continue;
            }
        }
        break;
    }
    if (rc != CTUNE_OK && rebegun && (s.open || !strcmp(s.code, "session-held") || !strcmp(s.code, "session-open"))) { began = 1; ret = 1; goto finish; }
    if (rc != CTUNE_OK) {
        fprintf(stderr, "cpu-tune %s: not started - %s%s\n", cmd, s.msg[0] ? s.msg : "the service did not begin a session",
                s.ask == CTUNE_ASK_SMU_TOOL ? " Close that program, or pass --ignore-smu-tool to go on with it running." :
                s.ask == CTUNE_ASK_CURRENT ? " Pass --accept-current-co (a terminal asks CONTINUE) to keep the CPU's present values as the start values." : "");
        ret = rc == CTUNE_UNKNOWN ? 4 : rc == CTUNE_NOT_SENT ? 2 : (asked_smu == 2 || asked_cur == 2) ? 2 : 1;
        if (rc == CTUNE_UNKNOWN) fprintf(stderr, "cpu-tune: the service gave no readable answer to the begin. If it began a session it puts the start values back about 20 s after the last heartbeat; check every value (restart the PC if they differ).\n");
        goto out;
    }
    began = 1;
    if (need_boost && !s.boost_ok) {
        fprintf(stderr, "cpu-tune %s: not started - this session has no boost part: %s%s\n", cmd, s.boost_why[0] ? s.boost_why : "the service did not say why",
                s.boost_ask ? " Pass --accept-current-boost (a terminal asks CONTINUE) to keep the present boost values as the start values." : "");
        ret = s.boost_ask ? 2 : 1;
        goto finish;
    }
    if (need_lim == 1 && !s.lim_ok) {   /* (Task 12) decision 3: never a send */
        fprintf(stderr, "cpu-tune %s: not started - limits are not available in this session: %s%s\n", cmd, s.lim_why[0] ? s.lim_why : "the service did not say why",
                s.lim_ask ? " Pass --accept-current-limits (a terminal asks CONTINUE) to keep the present limits as the start values." : "");
        ret = 2;
        goto finish;
    }
    if (need_lim && s.lim_ok) {   /* the bounds that apply to the limits, from the begin answer */
        char st[200];
        ctune_lim_text(st, sizeof st, s.v_start.lim, 1);
        printf("Limits at the start: %s. Each may go from its lowest to its highest value: PPT %d to %d W, TDC %d to %d A, EDC %d to %d A, Tctl %d to %d C\n"
               "(Tctl only lower than its start value: SRS reads no fused maximum on this CPU).\n", st, s.lim_floor[0], s.lim_max[0], s.lim_floor[1], s.lim_max[1],
               s.lim_floor[2], s.lim_max[2], s.lim_floor[3], s.v_start.lim[3] >= 0 && (s.lim_max[3] < 0 || s.lim_max[3] > s.v_start.lim[3]) ? s.v_start.lim[3] : s.lim_max[3]);
        for (i = 0; i < CS_LIM_N; i++) if (s.lim_ro & (1u << i)) printf("%s is read only in this session.\n", ctune_lim_name(i));
    }
    printf("Session begun (the start values are noted).\n");
    fflush(stdout);
    r = body(&s, &job, arg);
    ret = ct_worse(ret, r);
    if (!ret && job.changes && hold && s.open && !g_int) ct_hold(&s, fl, &ret);
finish:
    if (began) {
        int back = ct_finish(&s);
        if (!back) ret = ct_worse(ret, 4);
    }
out:
    if (began) {   /* every value again, and the start values compared */
        static cpw_ps_state ps;
        char rw[300];
        int rr = ctune_read_now(&vend, &ps, rw, sizeof rw);
        if (s.dinit && (s.lim_ok || s.lim_touched)) {   /* (Task 12) the limits too: only a PM table read after the end counts (never the limiter's older copy) */
            char lw[300];
            if (ctune_read_limits(vend.lim, 1, lw, sizeof lw) < 0) printf("(the limits could not be read again: %s)\n", lw);
        }
        ct_print_values("Every value now:", &vend);
        if (rr >= 0) {
            for (i = 0; i < s.n; i++) if (vend.co[s.core[i]] != CS_CO_NONE && vend.co[s.core[i]] != s.start[i]) { printf("MISMATCH: Core %d reads CO %d, its start value was %d.\n", s.core[i], vend.co[s.core[i]], s.start[i]); ret = ct_worse(ret, 4); }
            if (s.dinit && s.boost_ok) {
                if (vend.epp[0] && s.v_start.epp[0] && strcmp(vend.epp, s.v_start.epp)) { printf("MISMATCH: EPP reads %s, its start value was %s.\n", vend.epp, s.v_start.epp); ret = ct_worse(ret, 4); }
                if (vend.boost >= 0 && s.v_start.boost >= 0 && vend.boost != s.v_start.boost) { printf("MISMATCH: boost reads %d, its start value was %d.\n", vend.boost, s.v_start.boost); ret = ct_worse(ret, 4); }
                for (i = 0; i < CT_MAX_CORES; i++)
                    if (s.v_start.max_mhz[i] > 0 && vend.max_mhz[i] > 0 && abs(vend.max_mhz[i] - s.v_start.max_mhz[i]) > 1) {
                        printf("MISMATCH: Core %d's highest clock reads %d MHz, its start value was %d MHz.\n", i, vend.max_mhz[i], s.v_start.max_mhz[i]); ret = ct_worse(ret, 4);
                    }
            }
            if (s.dinit && s.lim_ok && s.lim_touched)   /* (Task 12) a limit SRS changed: compared with its start value (a table read after the end) */
                for (i = 0; i < CS_LIM_N; i++)
                    if (s.v_start.lim[i] >= 0 && vend.lim[i] >= 0 && vend.lim[i] != s.v_start.lim[i]) {
                        printf("MISMATCH: %s reads %d %s, its start value was %d %s.\n", ctune_lim_name(i), vend.lim[i], ctune_lim_unit(i), s.v_start.lim[i], ctune_lim_unit(i)); ret = ct_worse(ret, 4);
                    }
        } else printf("(the values could not be read again: %s; only the service says they are back)\n", rw);
        if (ct_carried[0]) printf("Report: carried on with %s running (your choice).\n", ct_carried);
        if (accept_cur) printf("Report: kept the CPU's present values as the start values (your choice).\n");
        if (accept_lim) printf("Report: kept the CPU's present PBO limits as the start values (your choice).\n");
        if (ret == 4) printf("WARNING: the start values are NOT confirmed back: restart the PC (a full restart brings back the BIOS values).\n");
        else if (ret == 3 && ct_ended_early) printf("The hold ended early (the service ended it); your start values are back.\n");
        else if (ret == 3) printf("The service stopped the change for safety; the start values are back.\n");
        else if (ret == 0 && rr >= 0) printf("Done: the start values are back.\n");
        else if (ret == 0) printf("Done as far as the service says: it confirmed the start values are back (SRS could not read them again).\n");
    }
    if (locked) ctune_write_unlock();   /* after the session ended, on every path */
    ctune_quiet_close();
    return ret == 4 ? 3 : ret;   /* (final review R-1) as co-search's exit code: ONE code 3 for a safety stop and for start values not confirmed back; the words above say which */
}

/* ---- parsing ---- */
static int ct_parse(const char *cmd, int argc, char **argv, int from, unsigned allow, ct_flags *fl)
{
    int i;
    memset(fl, 0, sizeof *fl);
    fl->boost = -1; fl->max_mhz = -1; fl->core = -1;
    for (i = 0; i < CS_LIM_N; i++) fl->lim[i] = -1;
    for (i = from; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        char b[200];
        if (!strcmp(a, "--yes") || !strcmp(a, "-y")) fl->yes = 1;
        else if (!strcmp(a, "--ignore-smu-tool")) fl->ignore_smu = 1;
        else if (!strcmp(a, "--ignore-pstate-tool")) fl->ignore_pstate = 1;
        else if (!strcmp(a, "--ack-crash")) fl->ack_crash = 1;
        else if (!strcmp(a, "--accept-current-co")) fl->accept = 1;
        else if (!strcmp(a, "--accept-current-boost")) fl->accept_boost = 1;
        else if (!strcmp(a, "--no-mce-watch-ok")) fl->no_mce = 1;
        else if (!strcmp(a, "--ignore-cooler")) fl->ignore_cooler = 1;            /* (Task 12) */
        else if (!strcmp(a, "--allow-raise")) fl->allow_raise = 1;                /* (release ruling 2026-12-10) */
        else if (!strcmp(a, "--accept-current-limits")) fl->accept_lim = 1;
        else if ((allow & CTO_LIM) && (!strcmp(a, "--ppt") || !strcmp(a, "--tdc") || !strcmp(a, "--edc") || !strcmp(a, "--tctl"))) {
            char *e;
            long n;
            int k, lo = 0, hi = 0;
            for (k = 0; k < CS_LIM_N && strcmp(a + 2, ctune_lim_key(k)); k++) ;   /* "--ppt" -> ppt */
            ctune_lim_range(k, &lo, &hi);   /* the protocol's ranges (one table, cpu_tune.c); the service's own bounds are narrower */
            n = v ? strtol(v, &e, 10) : 0;
            if (!v || *e || n < lo || n > hi) { snprintf(b, sizeof b, "%s: %s %s (%d to %d)", cmd, a, ctune_lim_unit(k), lo, hi); return usage_error(b); }
            fl->lim[k] = (int)n; i++;
        }
        else if ((allow & CTO_FOR) && !strcmp(a, "--for")) {
            char *e;
            long n;
            if (!v) { snprintf(b, sizeof b, "%s: --for needs MINUTES (1 to 1440)", cmd); return usage_error(b); }
            n = strtol(v, &e, 10);
            if (*e || n < 1 || n > CT_HOLD_MAX_MIN) { snprintf(b, sizeof b, "%s: --for must be 1 to 1440 (minutes)", cmd); return usage_error(b); }
            fl->for_min = (int)n; i++;
        } else if ((allow & CTO_BOOST) && !strcmp(a, "--boost")) {
            if (!v || (strcmp(v, "on") && strcmp(v, "off"))) { snprintf(b, sizeof b, "%s: --boost on|off", cmd); return usage_error(b); }
            fl->boost = !strcmp(v, "on"); i++;
        } else if ((allow & CTO_BOOST) && !strcmp(a, "--epp")) {
            if (!v || !cpw_ps_epp_word_ok(v)) { snprintf(b, sizeof b, "%s: --epp WORD (performance, balance_performance, balance_power or power)", cmd); return usage_error(b); }
            snprintf(fl->epp, sizeof fl->epp, "%s", v); i++;
        } else if ((allow & CTO_BOOST) && !strcmp(a, "--max-mhz")) {
            char *e;
            long n = v ? strtol(v, &e, 10) : 0;
            if (!v || *e || n < 100 || n > 10000) { snprintf(b, sizeof b, "%s: --max-mhz N (100 to 10000, the kernel's MHz)", cmd); return usage_error(b); }
            fl->max_mhz = (int)n; i++;
        } else if ((allow & (CTO_BOOST | CTO_CORE)) && !strcmp(a, "--core")) {
            char *e;
            long n = v ? strtol(v, &e, 10) : -1;
            if (!v || *e || n < 0 || n >= CT_MAX_CORES) { snprintf(b, sizeof b, "%s: --core C (a core number)", cmd); return usage_error(b); }
            fl->core = (int)n; i++;
        } else if ((allow & CTO_FROM) && !strcmp(a, "--from")) {
            if (!v || (strcmp(v, "now") && strcmp(v, "start"))) { snprintf(b, sizeof b, "%s: --from now|start", cmd); return usage_error(b); }
            snprintf(fl->from, sizeof fl->from, "%s", v); i++;
        } else if ((allow & CTO_JSON) && !strcmp(a, "--json")) fl->json = 1;
        else if (a[0] == '-' && a[1]) { snprintf(b, sizeof b, "%s: unknown option '%s'", cmd, a); return usage_error(b); }
        else if (fl->npos < 8) fl->pos[fl->npos++] = a;
        else { snprintf(b, sizeof b, "%s: too many arguments", cmd); return usage_error(b); }
    }
    return 0;
}

/* ---- set-co ---- */
typedef struct { int n, core[CT_MAX_CORES], val[CT_MAX_CORES], all, allval; } ct_coarg;

static int ct_body_co(ctune_session *s, ct_job *j, void *arg)
{
    ct_coarg *a = arg;
    int core[CT_MAX_CORES], val[CT_MAX_CORES], cur[CT_MAX_CORES], n = 0, i, k, ret = 0;
    if (a->all) for (i = 0; i < s->n; i++) { core[n] = s->core[i]; val[n] = a->allval; n++; }
    else for (i = 0; i < a->n; i++) { core[n] = a->core[i]; val[n] = a->val[i]; n++; }
    for (i = 0; i < n; i++) {
        int idx = -1;
        for (k = 0; k < s->n; k++) if (s->core[k] == core[i]) idx = k;
        if (idx < 0) { fprintf(stderr, "cpu-tune set-co: Core %d does not exist on this CPU.\n", core[i]); return 1; }
        cur[i] = s->start[idx];
        if (val[i] < s->floor) { fprintf(stderr, "cpu-tune set-co: Core %d CO %d is below the lowest value allowed (%d).\n", core[i], val[i], s->floor); return 1; }
    }
    for (k = 0; k < 2; k++)   /* toward 0 first (pass 0), then away from 0 */
        for (i = 0; i < n; i++) {
            int toward = val[i] >= cur[i];
            if (toward != (k == 0)) continue;
            if (val[i] == cur[i]) { if (k == 0) printf("Core %d is already at CO %d.\n", core[i], val[i]); continue; }
            ret = ct_do_co(s, j, core[i], val[i]);
            if (ret || !s->open) return ret;
        }
    return 0;
}

static int cmd_ct_set_co(int argc, char **argv)
{
    ct_flags fl;
    ct_coarg a;
    char list[600], plan[700], *tok, *save;
    int r, i;
    if ((r = ct_parse("set-co", argc, argv, 3, CTO_COMMON | CTO_FOR, &fl))) return r;
    if (fl.npos != 1) return ct_usage("set-co CORE=VALUE[,CORE=VALUE...] | all=VALUE");
    if ((r = ct_need_agreement("set-co"))) return r;
    memset(&a, 0, sizeof a);
    snprintf(list, sizeof list, "%s", fl.pos[0]);
    for (tok = strtok_r(list, ",", &save); tok; tok = strtok_r(NULL, ",", &save)) {
        char *eq = strchr(tok, '='), *e;
        long c = -1, v;
        if (!eq || eq == tok || !eq[1]) return ct_usage("set-co: each item is CORE=VALUE (or all=VALUE)");
        *eq = 0;
        v = strtol(eq + 1, &e, 10);
        if (*e) return ct_usage("set-co: the value is a whole number");
        if (!strcmp(tok, "all")) { a.all = 1; a.allval = (int)v; if (a.n) return ct_usage("set-co: all=VALUE stands alone"); }
        else {
            char *ce;
            c = strtol(tok, &ce, 10);
            if (*ce || c < 0 || c >= CT_MAX_CORES || a.all) return ct_usage("set-co: the core is a number (or all)");
            for (i = 0; i < a.n; i++) if (a.core[i] == c) return ct_usage("set-co: a core is named once");
            if (a.n >= CT_MAX_CORES) return ct_usage("set-co: too many cores");
            a.core[a.n] = (int)c; a.val[a.n++] = (int)v;
        }
        if (v > 0) { fprintf(stderr, "cpu-tune set-co: refused - SRS never sets a CO above 0 (%ld).\n", v); return 1; }
        if (v < -50) { fprintf(stderr, "cpu-tune set-co: refused - %ld is below -50, the widest CO range.\n", v); return 1; }
    }
    snprintf(plan, sizeof plan, "set-co: sets the Curve Optimizer (CO) of %s, toward 0 first, then holds until Ctrl+C%s.", a.all ? "every core" : "the named cores", fl.for_min ? " or --for" : ", SIGTERM or the 24 h cap");
    return ct_engine("set-co", &fl, 1, 0, 0, 1, plan, ct_body_co, &a);
}

/* ---- set-boost ---- */
typedef struct { int boost, max_mhz, core; char epp[CPW_EPP_MAX]; } ct_bst;

static int ct_epp_lock_check(const ctune_session *s, const char *epp)
{
    if (epp && *epp && s->epp_locked) { fprintf(stderr, "cpu-tune: EPP cannot be changed now: %s\n", s->epp_why[0] ? s->epp_why : "it is locked by the governor"); return 1; }
    return 0;
}

static int ct_body_boost(ctune_session *s, ct_job *j, void *arg)
{
    ct_bst *b = arg;
    if (ct_epp_lock_check(s, b->epp)) return 1;
    return ct_do_boost(s, j, b->boost, b->epp, b->max_mhz, b->core);
}

static int cmd_ct_set_boost(int argc, char **argv)
{
    static cpw_ps_state ps;
    static ctune_values v;
    ct_flags fl;
    ct_bst b;
    char plan[400], why[300];
    int r;
    if ((r = ct_parse("set-boost", argc, argv, 3, CTO_COMMON | CTO_FOR | CTO_BOOST, &fl))) return r;
    if (fl.npos) return ct_usage("set-boost [--boost on|off] [--epp WORD] [--max-mhz N [--core C]]");
    if (fl.boost < 0 && !fl.epp[0] && fl.max_mhz < 0) return ct_usage("set-boost: nothing to change - give --boost, --epp or --max-mhz");
    if (fl.core >= 0 && fl.max_mhz < 0) return ct_usage("set-boost: --core goes with --max-mhz");
    if ((r = ct_need_agreement("set-boost"))) return r;
    b.boost = fl.boost; b.max_mhz = fl.max_mhz; b.core = fl.core;
    snprintf(b.epp, sizeof b.epp, "%s", fl.epp);
    if (fl.epp[0] && ctune_read_now(&v, &ps, why, sizeof why) >= 0 && ps.epp_locked) {
        fprintf(stderr, "cpu-tune set-boost: refused - EPP cannot be changed now: %s\n", ps.epp_why[0] ? ps.epp_why : "it is locked by the governor");
        return 1;
    }
    snprintf(plan, sizeof plan, "set-boost: changes boost / EPP / highest clock (kernel MHz; real MHz = kernel MHz x the base clock ratio), then holds until Ctrl+C%s.", fl.for_min ? " or --for" : ", SIGTERM or the 24 h cap");
    return ct_engine("set-boost", &fl, 0, 1, 0, 1, plan, ct_body_boost, &b);
}

/* ---- set-limits (Task 12) ---- */
typedef struct { int lim[CS_LIM_N]; } ct_limarg;

static int ct_body_lim(ctune_session *s, ct_job *j, void *arg)
{
    ct_limarg *a = arg;
    return ct_do_lim(s, j, a->lim);
}

static int cmd_ct_set_limits(int argc, char **argv)
{
    ct_flags fl;
    ct_limarg a;
    char plan[400], what[160];
    int r, i, n = 0;
    if ((r = ct_parse("set-limits", argc, argv, 3, CTO_COMMON | CTO_FOR | CTO_LIM, &fl))) return r;
    if (fl.npos) return ct_usage("set-limits [--ppt W] [--tdc A] [--edc A] [--tctl C]");
    for (i = 0; i < CS_LIM_N; i++) { a.lim[i] = fl.lim[i]; if (fl.lim[i] >= 0) n++; }
    if (!n) return ct_usage("set-limits: nothing to change - give --ppt, --tdc, --edc or --tctl");
    if ((r = ct_need_agreement("set-limits"))) return r;
    ctune_lim_text(what, sizeof what, a.lim, 0);
    snprintf(plan, sizeof plan, "set-limits: sets %s in one request (the service writes PPT, TDC, EDC, Tctl in that order, each read back on all four), then holds until Ctrl+C%s.",
             what, fl.for_min ? " or --for" : ", SIGTERM or the 24 h cap");
    return ct_engine("set-limits", &fl, 0, 0, 1, 1, plan, ct_body_lim, &a);
}

/* ---- profiles ---- */
static int ct_profile_cpu(char *model, size_t mn, int *codename, int *ncores)
{
    return ctune_cpu_id(model, mn, codename, ncores);
}

static int ct_load_fit(const char *name, cpw_profile *p, const char *cmd)
{
    char why[300], model[96];
    int cn, nc;
    if (cpw_prof_load(name, p, why, sizeof why)) { fprintf(stderr, "cpu-tune profile %s: %s\n", cmd, why); return 2; }
    if (ct_profile_cpu(model, sizeof model, &cn, &nc)) { fprintf(stderr, "cpu-tune profile %s: refused - this CPU cannot be identified, so the profile cannot be checked against it.\n", cmd); return 1; }
    if (!cpw_prof_fits(p, model, cn, nc, why, sizeof why)) { fprintf(stderr, "cpu-tune profile %s: refused - %s.\n", cmd, why); return 1; }
    return 0;
}

typedef struct { cpw_profile *p; } ct_applyarg;

static int ct_body_apply(ctune_session *s, ct_job *j, void *arg)
{
    ct_applyarg *a = arg;
    static ctune_values now;
    static cpw_ps_state ps;
    cpw_step st[CPW_STEP_MAX * CT_MAX_CORES + 16];
    char why[300];
    int n, i, ret;
    ctune_read_now(&now, &ps, why, sizeof why);   /* a value that is not known counts as "away" / "raised" in the plan (the careful side) */
    if (s->dinit && s->lim_ok) for (i = 0; i < CS_LIM_N; i++) now.lim[i] = s->v_start.lim[i];   /* (Task 12) the limits now = the session's start (just begun) */
    n = cpw_prof_plan(a->p, &now, st, (int)(sizeof st / sizeof st[0]), why, sizeof why);
    if (n < 0) { fprintf(stderr, "cpu-tune profile apply: refused - %s\n", why); return 1; }
    if (n == 0) { printf("Nothing to change: every value of the profile is already set.\n"); return 0; }
    printf("The plan (safe steps first): %d step%s.\n", n, n == 1 ? "" : "s");
    if (n > 1) printf("Note: the machine-check quiet gate was checked once, before the first step; the steps that follow do not re-check it.\n");
    for (i = 0; i < n; i++)   /* (Task 12) a limit step without a limits part: refused before the first step (never a send) */
        if (st[i].kind == CPW_STEP_LIM && !(s->dinit && s->lim_ok)) {
            fprintf(stderr, "cpu-tune profile apply: refused - the plan changes %s, but limits are not available in this session: %s%s\n", ctune_lim_name(st[i].idx),
                    s->dinit && s->lim_why[0] ? s->lim_why : "the service did not say why", s->dinit && s->lim_ask ? " Pass --accept-current-limits (a terminal asks CONTINUE) to keep the present limits as the start values." : "");
            return 2;
        }
    for (i = 0; i < n; i++)   /* a locked EPP matters only when an EPP step is actually planned */
        if (st[i].kind == CPW_STEP_EPP && s->epp_locked) {
            fprintf(stderr, "cpu-tune profile apply: refused - the plan changes EPP to %s, but EPP cannot be changed now: %s\n", st[i].epp, s->epp_why[0] ? s->epp_why : "it is locked by the governor");
            return 1;
        }
    {   /* (release ruling 2026-12-10) a profile that raises PPT / TDC / EDC above the start value: one warning naming each, before ANY step */
        int up[CS_LIM_N] = { -1, -1, -1, -1 };
        char t[300];
        for (i = 0; i < n; i++) if (st[i].kind == CPW_STEP_LIM && st[i].idx >= 0 && st[i].idx < CS_LIM_N) up[st[i].idx] = st[i].value;
        ct_raise_answered = 0;
        if (ctune_lim_raised(t, sizeof t, up, s->v_start.lim) && ct_raise_ask(s, t)) {
            fprintf(stderr, "cpu-tune profile apply: not applied - the profile raises a limit above its start value and that needs your answer. Pass --allow-raise "
                            "(a terminal asks CARRY ON). Nothing was sent.\n");
            return 2;
        }
    }
    for (i = 0; i < n; i++) {
        switch (st[i].kind) {
        case CPW_STEP_CO: ret = ct_do_co(s, j, st[i].idx, st[i].value); break;
        case CPW_STEP_BOOST: ret = ct_do_boost(s, j, st[i].value, NULL, -1, -1); break;
        case CPW_STEP_EPP: ret = ct_do_boost(s, j, -1, st[i].epp, -1, -1); break;
        case CPW_STEP_MAX: ret = ct_do_boost(s, j, -1, NULL, st[i].value, st[i].idx); break;
        case CPW_STEP_LIM: {   /* (Task 12) one limit per step, in the plan's place (lowered after CO toward 0, raised last of the CO / limit passes) */
            int one[CS_LIM_N] = { -1, -1, -1, -1 };
            if (st[i].idx < 0 || st[i].idx >= CS_LIM_N) { fprintf(stderr, "cpu-tune profile apply: refused - the plan names a limit this build does not know.\n"); return 1; }
            one[st[i].idx] = st[i].value;
            ret = ct_do_lim(s, j, one);
            break;
        }
        default: fprintf(stderr, "cpu-tune profile apply: refused - the plan has a step this build does not know.\n"); return 1;
        }
        if (ret || !s->open) return ret;
    }
    return 0;
}

typedef struct { cpw_profile *p; ctune_values got; int ok; } ct_startarg;
static int ct_body_start(ctune_session *s, ct_job *j, void *arg)
{
    ct_startarg *a = arg;
    int i;
    (void)j;
    ctune_values_clear(&a->got);
    for (i = 0; i < s->n; i++) if (s->core[i] >= 0 && s->core[i] < CT_MAX_CORES) { a->got.co[s->core[i]] = s->start[i]; a->got.core[i] = s->core[i]; }
    if (s->dinit && s->lim_ok) for (i = 0; i < CS_LIM_N; i++) a->got.lim[i] = s->v_start.lim[i];   /* (fix round 1) the limits' start values too */
    a->got.n = s->n;
    if (s->dinit && s->boost_ok) { a->got.boost = s->v_start.boost; snprintf(a->got.epp, sizeof a->got.epp, "%s", s->v_start.epp); for (i = 0; i < CT_MAX_CORES; i++) a->got.max_mhz[i] = s->v_start.max_mhz[i]; }
    a->ok = 1;
    return 0;
}

static int cmd_ct_profile(int argc, char **argv)
{
    static cpw_profile p;
    ct_flags fl;
    char why[400], note[400], model[96], b[8000];
    const char *sub = argc >= 4 ? argv[3] : NULL;
    int r, cn, nc, i;
    if (!sub) return ct_usage("profile list | show NAME | compare NAME | save NAME [--from now|start] | apply NAME | rename OLD NEW | delete NAME");
    if (!strcmp(sub, "list")) {
        cpw_profile *l = NULL;
        int n = 0, broken = 0, have = ct_profile_cpu(model, sizeof model, &cn, &nc) == 0;
        if ((r = ct_parse("profile list", argc, argv, 4, 0, &fl)) || fl.npos) return r ? r : ct_usage("profile list");
        if (cpw_prof_list(&l, &n, &broken, why, sizeof why)) { fprintf(stderr, "cpu-tune profile list: %s\n", why); return 2; }
        if (!n) printf("No CPU profiles yet (cpu-tune profile save NAME).\n");
        for (i = 0; i < n; i++) {
            char w2[200] = "";
            int fits = have && cpw_prof_fits(&l[i], model, cn, nc, w2, sizeof w2);
            printf("%-24s %s%s%s%s\n", l[i].name, fits ? "fits this CPU" : have ? "NOT for this CPU: " : "this CPU is not identified", fits || !have ? "" : w2, l[i].saved[0] ? "  saved " : "", l[i].saved);
        }
        if (broken) printf("%d file%s in the folder cannot be used.\n", broken, broken == 1 ? "" : "s");
        free(l);
        return 0;
    }
    if (!strcmp(sub, "show") || !strcmp(sub, "compare") || !strcmp(sub, "delete") || !strcmp(sub, "apply") || !strcmp(sub, "save") || !strcmp(sub, "rename")) {
        unsigned allow = !strcmp(sub, "apply") ? CTO_COMMON | CTO_FOR : !strcmp(sub, "save") ? CTO_COMMON | CTO_FROM : 0;
        int want = !strcmp(sub, "rename") ? 2 : 1;
        char cmdn[40];
        snprintf(cmdn, sizeof cmdn, "profile %s", sub);
        if ((r = ct_parse(cmdn, argc, argv, 4, allow, &fl))) return r;
        if (fl.npos != want) { snprintf(why, sizeof why, "profile %s %s", sub, want == 2 ? "OLD NEW" : "NAME"); return ct_usage(why); }
        if (!strcmp(sub, "show")) {
            if (cpw_prof_load(fl.pos[0], &p, why, sizeof why)) { fprintf(stderr, "cpu-tune profile show: %s\n", why); return 2; }
            if (cpw_prof_format(&p, b, sizeof b)) { fprintf(stderr, "cpu-tune profile show: the profile cannot be shown\n"); return 2; }
            fputs(b, stdout);
            return 0;
        }
        if (!strcmp(sub, "delete")) {
            if (cpw_prof_delete(fl.pos[0], why, sizeof why)) { fprintf(stderr, "cpu-tune profile delete: %s\n", why); return 2; }
            printf("Profile %s deleted.\n", fl.pos[0]);
            return 0;
        }
        if (!strcmp(sub, "rename")) {
            if (cpw_prof_rename(fl.pos[0], fl.pos[1], why, sizeof why)) { fprintf(stderr, "cpu-tune profile rename: %s\n", why); return 2; }
            printf("Profile %s is now called %s.\n", fl.pos[0], fl.pos[1]);
            return 0;
        }
        if (!strcmp(sub, "compare")) {
            static ctune_values now;
            if (cpw_prof_load(fl.pos[0], &p, why, sizeof why)) { fprintf(stderr, "cpu-tune profile compare: %s\n", why); return 2; }
            r = ct_load_fit(fl.pos[0], &p, "compare");
            if (r == 1) printf("(This profile does not fit this CPU: it would not be applied.)\n");
            static ctune_svc sv;
            static ctune_values st;
            int have_st = 0;
            ctune_read_now(&now, NULL, why, sizeof why);
            ctune_read_limits(now.lim, 0, why, sizeof why);   /* (fix round 1) the limits now */
            ctune_values_clear(&st);
            memset(&sv, 0, sizeof sv);
            if (!ctune_status_d(&sv) && sv.lim_start[0] >= 0) { for (i = 0; i < CS_LIM_N; i++) st.lim[i] = sv.lim_start[i]; have_st = 1; }   /* an open session's start limits */
            cpw_prof_compare_text(&p, have_st ? &st : NULL, &now, b, sizeof b);
            fputs(b, stdout);
            printf("(BIOS = the start values of a session: the limits show an open session's start values, everything else - when no session of this command is open. "
                   "Nothing was changed.)\n");
            return 0;
        }
        if (!strcmp(sub, "save")) {
            static ct_startarg sa;
            ctune_values *vals;
            if (ct_profile_cpu(model, sizeof model, &cn, &nc)) { fprintf(stderr, "cpu-tune profile save: refused - this CPU cannot be identified (the model, codename and core count are saved with a profile).\n"); return 1; }
            memset(&p, 0, sizeof p);
            snprintf(p.name, sizeof p.name, "%s", fl.pos[0]);
            snprintf(p.cpu, sizeof p.cpu, "%s", model);
            p.codename = cn; p.ncores = nc;
            if (!strcmp(fl.from, "start")) {
                sa.p = &p;   /* the same flags and questions as every command that begins a session (nothing is changed, so no hold) */
                r = ct_engine("profile save", &fl, 0, 0, 0, 0, "profile save --from start: begins a session only to read the start values (nothing is changed).", ct_body_start, &sa);
                if (r) return r;
                if (!sa.ok) return 1;
                vals = &sa.got;
            } else {
                static ctune_values nv;
                if (ctune_read_now(&nv, NULL, why, sizeof why) < 0) { fprintf(stderr, "cpu-tune profile save: the values cannot be read - %s\n", why); return 2; }
                if (ctune_read_limits(nv.lim, 0, why, sizeof why) < 0) printf("Note: the PBO limits are not saved: %s\n", why);   /* (fix round 1) the limits now too */
                vals = &nv;
            }
            note[0] = 0;
            cpw_prof_from_values(vals, &p, note, sizeof note);
            if (cpw_prof_save(&p, 0, why, sizeof why)) { fprintf(stderr, "cpu-tune profile save: %s\n", why); return 2; }
            printf("Profile %s saved.%s%s\n", p.name, note[0] ? " Note: " : "", note);
            return 0;
        }
        /* apply */
        {
            ct_applyarg aa;
            int has_co = 0, has_b = 0, has_l = 0;
            char plan[300];
            if ((r = ct_need_agreement("profile apply"))) return r;
            if ((r = ct_load_fit(fl.pos[0], &p, "apply"))) return r;
            for (i = 0; i < CS_LIM_N; i++) if (p.v.lim[i] != -1) has_l = 1;   /* (Task 12) */
            for (i = 0; i < CT_MAX_CORES; i++) { if (p.v.co[i] != CS_CO_NONE) has_co = 1; if (p.v.max_mhz[i] != -1) has_b = 1; }
            if (p.v.boost != -1 || p.v.epp[0]) has_b = 1;
            aa.p = &p;
            snprintf(plan, sizeof plan, "profile apply %s: applies the profile's values (safe steps first), then holds until Ctrl+C%s.", p.name, fl.for_min ? " or --for" : ", SIGTERM or the 24 h cap");
            return ct_engine("profile apply", &fl, has_co, has_b, has_l ? 2 : 0, 1, plan, ct_body_apply, &aa);
        }
    }
    return ct_usage("profile list | show NAME | compare NAME | save NAME [--from now|start] | apply NAME | rename OLD NEW | delete NAME");
}

/* ---- check-write ---- */
typedef struct { int core; } ct_cwarg;

static void ct_idle(const char *what, double s)
{
    double t0 = ct_now();
    printf("Waiting %.0f s with %s ...\n", s, what);
    fflush(stdout);
    while (ct_now() - t0 < s && !g_int) ct_nap(0.1);
}

static int ct_body_cw_co(ctune_session *s, ct_job *j, void *arg)
{
    ct_cwarg *a = arg;
    static cs_read after;
    char line[400], raw[4400];
    int idx = -1, i, start, want, ret, v;
    for (i = 0; i < s->n; i++) if (s->core[i] == a->core) idx = i;
    if (idx < 0) { fprintf(stderr, "cpu-tune check-write: core %d does not exist on this CPU.\n", a->core); return 1; }
    start = s->start[idx];
    if (start >= 0) { fprintf(stderr, "cpu-tune check-write: Core %d is at CO %d: no step toward 0.\n", a->core, start); return 1; }
    want = start + 1;
    printf("check-write: Core %d CO %d -> %d (one step toward 0).\n", a->core, start, want);
    if ((ret = ct_do_co(s, j, a->core, want)) != 0) return ret;
    memset(&after, 0, sizeof after);
    gtune_cpu_co(&after);
    cs_line(&after, line, sizeof line);
    printf("After the write: %s\n", line);
    raw[0] = 0;
    cs_raw_text(&after, raw, sizeof raw);
    printf("Raw answers (each core's first 32-bit word, 0xFFFFFFF6 = -10): %s\n", raw[0] ? raw : "none");
    if (after.state != COS_OK || !cs_co_of(&after, a->core, &v) || v != want) { fprintf(stderr, "cpu-tune check-write: MISMATCH - Core %d does not read %d.\n", a->core, want); ret = 1; }
    ct_idle("nothing running", 2.0);
    return ret;
}

static void ct_read_line(const char *title, int core)
{
    static ctune_values v;
    char why[300];
    if (ctune_read_now(&v, NULL, why, sizeof why) < 0) { printf("  %s: not read - %s\n", title, why); return; }
    printf("  %s: boost %s, EPP %s, Core %d highest clock %d MHz (real %.0f)\n", title, v.boost < 0 ? "?" : v.boost ? "on" : "off", v.epp[0] ? v.epp : "?", core, v.max_mhz[core], ctune_real_mhz(v.max_mhz[core]));
}

/* check-write boost goes only in the safe direction: boost is never turned ON (and a core's highest clock is not changed when boost starts off: the
   service refuses that), and EPP only toward power, never toward performance */
static int ct_body_cw_boost(ctune_session *s, ct_job *j, void *arg)
{
    ct_cwarg *a = arg;
    static const char *const words[] = { "performance", "balance_performance", "balance_power", "power" };
    int core = a->core < 0 ? 0 : a->core, start, ret, i, k = -1;
    int sb = s->v_start.boost;
    start = s->v_start.max_mhz[core];
    if (sb != 0 && sb != 1) { fprintf(stderr, "cpu-tune check-write: boost cannot be read at the start.\n"); return 1; }
    if (sb == 0) printf("Boost is off at the start: the boost step is skipped (turning boost on is not the safe direction), and so is the highest-clock step (it needs boost on).\n");
    else {
        printf("check-write boost: boost off and back ...\n");
        if ((ret = ct_do_boost(s, j, 0, NULL, -1, -1))) return ret;
        ct_read_line("after the change", core);
        ct_idle("nothing running", 2.0);
        if ((ret = ct_do_boost(s, j, 1, NULL, -1, -1))) return ret;
        ct_read_line("after the way back", core);
        if (start < 200) printf("The highest clock of Core %d is not known: that step is skipped.\n", core);
        else {
            printf("check-write: Core %d's highest clock %d MHz (kernel) -> %d and back ...\n", core, start, start - 100);
            if ((ret = ct_do_boost(s, j, -1, NULL, start - 100, core))) return ret;
            ct_read_line("after the change", core);
            if ((ret = ct_do_boost(s, j, -1, NULL, start, core))) return ret;
            ct_read_line("after the way back", core);
        }
    }
    if (s->epp_locked) printf("EPP is not tried: it cannot be changed now (%s).\n", s->epp_why[0] ? s->epp_why : "locked by the governor");
    else {
        const char *cur = s->v_start.epp;
        for (i = 0; i < 4; i++) if (!strcmp(cur, words[i])) k = i;
        if (k < 0) printf("EPP is not tried: its start word \"%s\" is not one SRS can put back.\n", cur);
        else if (k == 3) printf("EPP is not tried: it is already \"power\", and a step toward performance is not the safe direction.\n");
        else {
            const char *to = words[k + 1];
            printf("check-write: EPP %s -> %s and back ...\n", cur, to);
            if ((ret = ct_do_boost(s, j, -1, to, -1, -1))) return ret;
            ct_read_line("after the change", core);
            if ((ret = ct_do_boost(s, j, -1, cur, -1, -1))) return ret;
            ct_read_line("after the way back", core);
        }
    }
    return 0;
}

/* (Task 12; contract §9 D-3, AM-4, M12) check-write limits only LOWERS: each limit one small step down from its start value, one at a time (PPT -10 W, TDC -5 A,
   EDC -5 A, Tctl -1 C), all four read back after each step, 2 s idle, then all back to their start values in one request. A limit whose step would go
   below its lowest value, that is read only, or whose start is not known is skipped with the reason. The session's end puts everything back in any case */
/* (fix round 1, I-5) the raw words of D-3: the four limits as the PM table holds them (fresh, NOT rounded, with each float's 32-bit word) and the
   service's whole answer to the last request */
static void ct_lim_raw(void)
{
    double v[CS_LIM_N];
    char why[300], *a;
    int i;
    if (ctune_read_limits_f(v, 1, why, sizeof why) < 0) printf("Raw PM table limits: not read - %s\n", why);
    else {
        printf("Raw PM table limits (not rounded; the float's 32-bit word):");
        for (i = 0; i < CS_LIM_N; i++) {
            if (v[i] < 0) { printf("%s %s not read", i ? "," : "", ctune_lim_name(i)); continue; }
            {
                float f = (float)v[i];
                unsigned w = 0;
                memcpy(&w, &f, sizeof w < sizeof f ? sizeof w : sizeof f);
                printf("%s %s %.3f %s (0x%08X)", i ? "," : "", ctune_lim_name(i), v[i], ctune_lim_unit(i), w);
            }
        }
        printf("\n");
    }
    a = ctune_lim_answer_dup();
    printf("Raw answer: %s\n", a ? a : "(no answer)");
    free(a);
    fflush(stdout);
}

static int ct_body_cw_lim(ctune_session *s, ct_job *j, void *arg)
{
    static const int step[CS_LIM_N] = { 10, 5, 5, 1 };
    int back[CS_LIM_N] = { -1, -1, -1, -1 }, i, ret, any = 0;
    (void)arg;
    for (i = 0; i < CS_LIM_N && !g_int; i++) {
        int st = s->v_start.lim[i], want = st - step[i], one[CS_LIM_N] = { -1, -1, -1, -1 };
        if (st < 0) { printf("%s is not tried: its start value could not be read.\n", ctune_lim_name(i)); continue; }
        if (s->lim_ro & (1u << i)) { printf("%s is not tried: it is read only in this session.\n", ctune_lim_name(i)); continue; }
        if (s->lim_floor[i] < 0 || want < s->lim_floor[i]) {
            printf("%s is not tried: %d %s would be below its lowest value (%d %s).\n", ctune_lim_name(i), want, ctune_lim_unit(i), s->lim_floor[i], ctune_lim_unit(i));
            continue;
        }
        printf("check-write: %s %d %s -> %d %s (one small step down) ...\n", ctune_lim_name(i), st, ctune_lim_unit(i), want, ctune_lim_unit(i));
        one[i] = want;
        if ((ret = ct_do_lim(s, j, one))) { ct_lim_raw(); return ret; }   /* (I-5) the raw words after a failure too */
        if (!ct_lim_sent) break;   /* (M2) Ctrl+C before it was sent: nothing of this step to show */
        ct_lim_raw();
        back[i] = st;
        any = 1;
    }
    if (!any) {
        if (g_int) return 0;
        fprintf(stderr, "cpu-tune check-write limits: nothing was checked - every limit was skipped (see above). This is not a pass.\n");   /* (M1) */
        return 2;
    }
    if (g_int) return 0;   /* Ctrl+C: the end puts every limit back */
    ct_idle("the lowered limits", 2.0);
    if (g_int) return 0;
    printf("check-write: every limit back to its start value ...\n");
    if ((ret = ct_do_lim(s, j, back))) { ct_lim_raw(); return ret; }
    if (ct_lim_sent) ct_lim_raw();
    return 0;
}

static int cmd_ct_check_write(int argc, char **argv)
{
    static ctune_values v;
    static cpw_ps_state ps;
    ct_flags fl;
    ct_cwarg a;
    char why[300];
    int r;
    if (argc < 4 || (strcmp(argv[3], "co") && strcmp(argv[3], "boost") && strcmp(argv[3], "limits"))) return ct_usage("check-write co CORE | check-write boost [--core C] | check-write limits");
    if (!strcmp(argv[3], "limits")) {   /* (Task 12) */
        if ((r = ct_parse("check-write limits", argc, argv, 4, CTO_COMMON, &fl))) return r;
        if (fl.npos) return ct_usage("check-write limits");
        if ((r = ct_need_agreement("check-write"))) return r;
        return ct_engine("check-write", &fl, 0, 0, 1, 0, "check-write limits: each PBO limit one small step DOWN, one at a time (PPT -10 W, TDC -5 A, EDC -5 A, Tctl -1 C), all four read back "
                         "after each step, 2 s idle, then all back; ends the session and reads everything again. It never raises a limit.", ct_body_cw_lim, NULL);
    }
    if (!strcmp(argv[3], "co")) {
        char *e;
        long c;
        if ((r = ct_parse("check-write co", argc, argv, 4, CTO_COMMON, &fl))) return r;
        if (fl.npos != 1) return ct_usage("check-write co CORE");
        c = strtol(fl.pos[0], &e, 10);
        if (*e || c < 0 || c >= CT_MAX_CORES) return ct_usage("check-write co CORE (a core number)");
        a.core = (int)c;
        if ((r = ct_need_agreement("check-write"))) return r;
        if (ctune_read_now(&v, &ps, why, sizeof why) >= 0 && v.co[c] != CS_CO_NONE && v.co[c] >= 0) {
            fprintf(stderr, "cpu-tune check-write: not started - Core %ld is at CO %d. check-write moves a core one step toward 0 (the safe direction) and a core at 0 or above has no step that way.\n", c, v.co[c]);
            return 2;
        }
        return ct_engine("check-write", &fl, 1, 0, 0, 0, "check-write co: moves one core one step toward 0, reads everything, waits 2 s, ends the session and reads everything again.", ct_body_cw_co, &a);
    }
    if ((r = ct_parse("check-write boost", argc, argv, 4, CTO_COMMON | CTO_CORE, &fl))) return r;
    if (fl.npos) return ct_usage("check-write boost [--core C]");
    a.core = fl.core;
    return ct_engine("check-write", &fl, 0, 1, 0, 0, "check-write boost: boost off and on, then one core's highest clock minus 100 MHz and back, then one EPP change and back (if EPP is not locked); every step is read back.", ct_body_cw_boost, &a);
}

static int cmd_cpu_tune(int argc, char **argv)
{
    const char *sub = argc >= 3 ? argv[2] : NULL;
    ct_flags fl;
    int r;
    if (!sub) return ct_usage("status | agree | set-co | set-boost | set-limits | profile | check-write (--help lists them)");
    if (!strcmp(sub, "--help") || !strcmp(sub, "-h")) return ct_help();
    if (!strcmp(sub, "agree")) return cmd_cpu_tune_agree(argc, argv);
    if (!strcmp(sub, "status")) {
        if ((r = ct_parse("status", argc, argv, 3, CTO_JSON, &fl)) || fl.npos) return r ? r : ct_usage("status [--json]");
        return cmd_ct_status(&fl);
    }
    if (!strcmp(sub, "set-co")) { if (argc >= 4 && (!strcmp(argv[3], "--help") || !strcmp(argv[3], "-h"))) return ct_help(); return cmd_ct_set_co(argc, argv); }
    if (!strcmp(sub, "set-boost")) { if (argc >= 4 && (!strcmp(argv[3], "--help") || !strcmp(argv[3], "-h"))) return ct_help(); return cmd_ct_set_boost(argc, argv); }
    if (!strcmp(sub, "set-limits")) { if (argc >= 4 && (!strcmp(argv[3], "--help") || !strcmp(argv[3], "-h"))) return ct_help(); return cmd_ct_set_limits(argc, argv); }
    if (!strcmp(sub, "profile")) { if (argc >= 4 && (!strcmp(argv[3], "--help") || !strcmp(argv[3], "-h"))) return ct_help(); return cmd_ct_profile(argc, argv); }
    if (!strcmp(sub, "check-write")) { if (argc >= 4 && (!strcmp(argv[3], "--help") || !strcmp(argv[3], "-h"))) return ct_help(); return cmd_ct_check_write(argc, argv); }
    {
        char b[200];
        snprintf(b, sizeof b, "unknown subcommand '%s' (status, agree, set-co, set-boost, set-limits, profile, check-write)", sub);
        return ct_usage(b);
    }
}

static int cmd_gpu_compare(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search gpu-compare [--backends vulkan,hip,cuda,opencl] [--seconds S] [--device N] [--yes]\n"
        "                                    [--matrix-large off|4096|8192|auto] [--allow-rocm-rdna4 | --skip-rocm-rdna4]\n"
        "  --backends L  the back ends to compare (comma-separated; default: every installed one);\n"
        "                --backend B is the same for one\n"
        "  --seconds S   GPU time per test, 0.1..60 (default 1)\n"
        "  --device N    the Vulkan device that names the GPU (see gpu --list); the other back ends\n"
        "                use the same GPU, found by its PCI address (default: the first discrete GPU)\n"
        "  --yes         start without asking\n"
        "  FP16 on the matrix units: two rows (vendor library: hipBLASLt / cuBLASLt; on Vulkan SRS's own kernel,\n"
        "                through cooperative matrices); a back end without such a row says why\n"
        "  --matrix-large off|4096|8192|auto  also run the FP32 / FP16 matrix multiply rows at 4096 x 4096 or\n"
        "                8192 x 8192, after the 1024 rows (default off, so results stay comparable with earlier ones). auto:\n"
        "                8192 on a graphics card of its own with 8 GB or more, 4096 with 3 GB or more, else none. A size is\n"
        "                tried only when a multiply at the size before was quick enough (each piece of GPU work stays under\n"
        "                half a second) and the memory is there; the report says why one was not run\n"
        "  --allow-rocm-rdna4  carry on with ROCm (HIP and OpenCL) on a PC with an RDNA4 card: it has hung the GPU on the\n"
        "                author's PC before (a full GPU reset: the screen goes black for a moment, video memory is lost). Without\n"
        "                this flag (or the next one) the run is refused with exit 2 as soon as ROCm would run on this PC, and\n"
        "                nothing is opened on it (HIP is not even started: the card is told from /sys)\n"
        "  --skip-rocm-rdna4   leave ROCm's HIP and OpenCL columns out for that card (Vulkan and any other OpenCL platform still\n"
        "                run; the saved report says so). The earlier names --allow-rocm-opencl-rdna4 /\n"
        "                --skip-rocm-opencl-rdna4 still work";
    srs_out o;
    gpucmp_cfg c;
    char why[1000], what[1400], list[200] = "", hint[300], dev[300] = "the default GPU";
    int i, yes = 0, rc, nb = 0;
    gpucmp_cfg_default(&c);
    so_text_init(&o, stdout);
    for (i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int need = !strcmp(a, "--backends") || !strcmp(a, "--backend") || !strcmp(a, "--seconds") || !strcmp(a, "--device") || !strcmp(a, "--matrix-large");
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); help_risk(); return 0; }
        if (need && !v) { fprintf(stderr, "gpu-compare: %s needs a value\n", a); return 2; }
        if (need) i++;
        if (!strcmp(a, "--seconds")) c.seconds = opt_num(v);
        else if (!strcmp(a, "--device")) { if (!gpu_parse_device("gpu-compare", v, &c.device)) return 2; }
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else if (!strcmp(a, "--matrix-large")) {   /* 4.1 */
            if ((c.large_n = gpucmp_large_parse(v)) == -2) { fprintf(stderr, "gpu-compare: --matrix-large is off, 4096, 8192 or auto\n"); return 2; }
        }
        else if (gb_rocm_flag(a) >= 0) gb_rocm_choice_set(gb_rocm_flag(a));   /* 4.0: --allow- / --skip-rocm-rdna4 (and the pre-release -opencl- names) */
        else if (!strcmp(a, "--backends") || !strcmp(a, "--backend")) {
            char buf[256], *t, *sp;
            snprintf(buf, sizeof buf, "%s", v);
            for (t = strtok_r(buf, ",", &sp); t; t = strtok_r(NULL, ",", &sp)) {
                int k;
                if (!strcmp(t, "auto") || !strcmp(t, "all")) { c.backends = 0; continue; }
                for (k = 0; k < GB_N && strcmp(t, gb_id[k]); k++) ;
                if (k == GB_N) { fprintf(stderr, "gpu-compare: unknown back end '%s' (valid: vulkan, hip, cuda, opencl)\n", t); return 2; }
                c.backends |= 1u << k;
            }
        } else { fprintf(stderr, "gpu-compare: unknown option '%s'\n", a); return 2; }
    }
    if (c.seconds < 0.1 || c.seconds > 60) return usage_error("gpu-compare: --seconds must be 0.1..60");
    gpu_quiet_layers();
    if (getenv("SRS_GPU_SOFTWARE_ONLY") && !strcmp(getenv("SRS_GPU_SOFTWARE_ONLY"), "1")) c.software_only = 1;
    if (getenv("SRS_TESTING") && !strcmp(getenv("SRS_TESTING"), "1") && getenv("SRS_TEST_GPUCMP_TINY")) c.tiny = 1;   /* 4.1 tests: tiny sizes (large = 128) */
    for (i = 0; i < GB_N; i++) {   /* dlopen only: which back ends are installed */
        if (c.backends && !(c.backends >> i & 1)) continue;
        if (!gb_table[i]->available(hint, sizeof hint)) continue;
        snprintf(list + strlen(list), sizeof list - strlen(list), "%s%s", nb ? ", " : "", gb_name[i]);
        nb++;
    }
    if (!nb) { fprintf(stderr, "gpu-compare: not started - none of the chosen back ends is installed\n"); return 2; }
    {
        gpu_dev d[GPU_MAXDEV];
        int n = gpu_list(d, GPU_MAXDEV, why, sizeof why);
        if (n > 0) {
            int k = c.device >= 0 && c.device < n ? c.device : gpu_default_device(d, n);
            snprintf(dev, sizeof dev, "%.250s", d[k].name);
        }
    }
    snprintf(what, sizeof what,
             "GPU Compute comparison: runs the same tests (matrix multiply FP32 / FP16 / FP64 with the own kernel and the\n"
             "vendor library, FP16 on the matrix units (vendor library; on Vulkan SRS's own kernel), multiply-add, memory copy, upload,\n"
             "download, launch time) through %s on %s,\n"
             "about %.1f s of GPU time per test and back end%s - up to about %.0f s in all, at full GPU load.\n"
             "HIP, CUDA and OpenCL start their own runtimes. An unstable GPU overclock or undervolt can crash the PC under this load.",
             list, dev, c.seconds, c.large_n == 4096 ? ", plus the large rows at 4096 x 4096" : c.large_n == 8192 ? ", plus the large rows at 8192 x 8192" :
             c.large_n ? ", plus large rows at the size the video memory allows" : "", gpucmp_estimate_s(nb, c.seconds, c.large_n));
    if (!yes && !ask_start("gpu-compare", what)) return 2;
    signal(SIGINT, on_int_gpu);
    g_gpu_cancel = 0;
    why[0] = 0;
    rc = bench_gpucompare(&c, NULL, &o, &g_gpu_cancel, why, sizeof why);
    if (rc == -3 && rocm_cli_ask("gpu-compare")) { why[0] = 0; rc = bench_gpucompare(&c, NULL, &o, &g_gpu_cancel, why, sizeof why); }   /* 4.0: asked, then again with the answer */
    signal(SIGINT, SIG_DFL);
    if (rc < 0 && why[0]) fprintf(stderr, "gpu-compare: %s%s\n", rc == -1 ? "not started - " : "", why);
    if (strstr(list, gb_name[GB_CUDA])) cuda_toolkit_hint();
    return rc == 0 ? 0 : rc == -1 || rc == -3 ? 2 : 1;
}

/* pi | crypto | prime - explicit runs only; asks first unless --yes */
static int cmd_bench2(int argc, char **argv)
{
    srs_out o;
    bench_ask q;
    int i, threads = 0, yes = 0;
    memset(&q, 0, sizeof q);
    so_text_init(&o, stdout);
    if (!strcmp(argv[1], "pi")) {
        double digits = 1e6;
        int method = PI_CHUDNOVSKY, rc;
        const char *save = NULL;
        char *d = NULL;
        threads = 1;
        for (i = 2; i < argc; i++) {
            const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
            if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts("usage: sysreport-search pi [--digits 128k|1m|..|32m|16ki|..|1mi|..|32mi|N] [--threads N] [--method chudnovsky|agm] [--save-digits FILE] [--yes]"); help_risk(); return 0; }
            if (!strcmp(a, "--yes") || !strcmp(a, "-y")) { yes = 1; continue; }
            if (!v) return usage_error("pi: option needs a value");
            if (!strcmp(a, "--digits")) digits = parse_count(v);
            else if (!strcmp(a, "--threads")) threads = atoi(v);
            else if (!strcmp(a, "--method")) {
                if (!strcmp(v, "agm") || !strcmp(v, "gauss-legendre")) method = PI_AGM;
                else if (!strcmp(v, "chudnovsky")) method = PI_CHUDNOVSKY;
                else return usage_error("pi: --method is chudnovsky or agm");
            } else if (!strcmp(a, "--save-digits")) save = v;
            else return usage_error("pi: unknown option");
            i++;
        }
        if (digits < 100 || digits > PI_MAXDIGITS) return usage_error("pi: --digits must be 100..32mi");
        q.kind = BA_PI; q.digits = digits; q.threads = threads; q.algo = method;
        if (!yes && !ask_bench("pi", &q)) return 2;
        rc = bench_pi((size_t)digits, threads, method, &o, NULL, save ? &d : NULL);
        if (rc == -3) fprintf(stderr, "pi: out of memory\n");
        if (d && save) {
            FILE *f = fopen(save, "w");
            if (f) { fputs(d, f); fclose(f); } else fprintf(stderr, "pi: cannot write %s\n", save);
        }
        free(d);
        return rc == 0 ? 0 : 1;
    }
    if (!strcmp(argv[1], "crypto")) {
        double secs = 1;
        int all_only = 0;
        for (i = 2; i < argc; i++) {
            const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
            if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
                puts("usage: sysreport-search crypto [--threads N] [--seconds S] [--all-threads-only] [--yes]\n"
                     "  --all-threads-only  skip the 1-thread pass (the GUI's All Cores): only the N-threads column, about half the time");
                help_risk();
                return 0;
            }
            if (!strcmp(a, "--yes") || !strcmp(a, "-y")) { yes = 1; continue; }
            if (!strcmp(a, "--all-threads-only")) { all_only = 1; continue; }
            if (!v) return usage_error("crypto: option needs a value");
            if (!strcmp(a, "--threads")) threads = atoi(v);
            else if (!strcmp(a, "--seconds")) secs = opt_num(v);
            else return usage_error("crypto: unknown option");
            i++;
        }
        if (secs < 0.1 || secs > 60) return usage_error("--seconds must be 0.1..60");
        q.kind = BA_CRYPTO; q.threads = threads; q.secs = secs; q.all_only = all_only;
        if (!yes && !ask_bench("crypto", &q)) return 2;
        return bench_crypto(threads, secs, all_only, &o) ? 1 : 0;
    }
    {
        double lim = 1e9;
        int rc;
        for (i = 2; i < argc; i++) {
            const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
            if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts("usage: sysreport-search prime [--limit 1e8|1e9|1e10|1e11|N] [--threads N] [--yes]\n"
                                                                    "  --limit N  count the primes up to N: any number from 100 to 1e11 (e.g. 5e9 or 1g; default 1e9)"); help_risk(); return 0; }
            if (!strcmp(a, "--yes") || !strcmp(a, "-y")) { yes = 1; continue; }
            if (!v) return usage_error("prime: option needs a value");
            if (!strcmp(a, "--limit")) lim = parse_count(v);
            else if (!strcmp(a, "--threads")) threads = atoi(v);
            else return usage_error("prime: unknown option");
            i++;
        }
        if (lim < 100 || lim > 1e11) return usage_error("prime: --limit must be 100..1e11");
        q.kind = BA_PRIME; q.limit = (double)(uint64_t)(lim + 0.5); q.threads = threads;
        if (!yes && !ask_bench("prime", &q)) return 2;
        rc = bench_prime((uint64_t)(lim + 0.5), threads, &o, NULL);
        return rc == 0 ? 0 : 1;
    }
}

#include "cuda_toolkit.h"
#include <sys/wait.h>
#include <errno.h>

/* after a run that used CUDA: when the NVIDIA runtime compiler is missing and could matter, say once how to get it.
   The CLI never installs anything without the cuda-toolkit command and a typed yes. */
static void cuda_toolkit_hint(void)
{
    ctk_state st;
    ctk_plan pl;
    if (!ctk_ask_get()) return;   /* "Don't ask again" (GUI or cuda-toolkit --never-ask) also silences this note */
    ctk_detect(&st, 0);
    if (!st.relevant) return;
    ctk_plan_install(&pl);
    fprintf(stderr, "note: the NVIDIA CUDA runtime compiler (NVRTC) is not installed. SRS used its built-in CUDA tests, so it is "
                    "optional%s.\n      %s\n", st.cu.zluda ? " (and NOT recommended with ZLUDA: it can break ZLUDA)" : "", ctk_later_hint());
    if (!pl.manual) fprintf(stderr, "      Command: %s %s\n", ctk_root_tool() ? ctk_root_tool() : "sudo", pl.cmd);
}

static int yes_typed(const char *prompt)
{
    char ans[32];
    fprintf(stderr, "%s", prompt);
    fflush(stderr);
    if (!fgets(ans, sizeof ans, stdin)) return 0;
    ans[strcspn(ans, "\r\n")] = 0;
    return !strcmp(ans, "yes") || !strcmp(ans, "YES") || !strcmp(ans, "Yes");
}

/* update-lists [--list] [--yes] (2.4) */
static int cmd_update_lists(int argc, char **argv)
{
    int i, yes = 0, list = 0, n;
    char rep[2000];
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--yes") || !strcmp(argv[i], "-y")) yes = 1;
        else if (!strcmp(argv[i], "--list")) list = 1;
        else if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            puts("usage: sysreport-search update-lists [--list] [--yes]\n"
                 "  downloads pci.ids, usb.ids and pnp.ids from their official sources into ~/.local/share/srs/lists;\n"
                 "  SRS uses the newer of these and the system's (hwdata) copies. --list: the copies in use");
            return 0;
        } else { fprintf(stderr, "update-lists: unknown option '%s'\n", argv[i]); return 2; }
    }
    for (i = 0; i < SRS_NLISTS; i++) {
        char p[1200], v[32] = "";
        const char *src = "";
        int have = srs_ids_path(srs_lists[i].file, p, sizeof p, &src) != NULL;
        if (have) { srs_ids_version(p, v, sizeof v); if (!*v) snprintf(v, sizeof v, "%ld entries", srs_ids_entries(p)); }
        printf("%-9s %-13s %s  [%s]\n", srs_lists[i].file, have ? v : "missing", have ? p : "", src);
    }
    if (list) return 0;
    if (!yes) {
        char a[16] = "";
        printf("\nDownload fresh copies from:\n");
        for (i = 0; i < SRS_NLISTS; i++) printf("  %s\n", srs_lists[i].url);
        printf("Go on? [y/N] ");
        fflush(stdout);
        if (!isatty(0) || !fgets(a, sizeof a, stdin) || (a[0] != 'y' && a[0] != 'Y')) { puts("not downloaded"); return 1; }
    }
    n = srs_lists_update(-1, rep, sizeof rep);
    fputs(rep, stdout);
    return n > 0 ? 0 : 1;
}

/* cuda-toolkit [--check|--install|--ask-again|--never-ask] */
static int cmd_cuda_toolkit(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search cuda-toolkit [--check|--install|--ask-again|--never-ask]\n"
        "  --check       (default) what the toolkit is for, whether it is installed, the install command\n"
        "  --install     run the install command after you type yes (in a terminal only; asks twice with ZLUDA)\n"
        "  --ask-again   let the GUI ask about it again (the first time a CUDA test starts)\n"
        "  --never-ask   the GUI never asks (the same as its \"Don't ask again\" button)\n"
        "Nothing is installed without --install and a typed yes. SRS_CTK_DRY_RUN=1 shows the command and runs nothing.";
    const char *mode = "--check";
    ctk_state st;
    ctk_plan pl;
    char b[2000], why[600], ini[1100];
    int i, status = -1;
    for (i = 2; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) { puts(usage); return 0; }
        if (!strcmp(argv[i], "--check") || !strcmp(argv[i], "--install") || !strcmp(argv[i], "--ask-again") || !strcmp(argv[i], "--never-ask")) mode = argv[i];
        else { fprintf(stderr, "cuda-toolkit: unknown option '%s'\n%s\n", argv[i], usage); return 2; }
    }
    if (!strcmp(mode, "--ask-again") || !strcmp(mode, "--never-ask")) {
        int on = !strcmp(mode, "--ask-again");
        if (ctk_ask_set(on)) { fprintf(stderr, "cuda-toolkit: could not write %s\n", ctk_ini_path(ini, sizeof ini)); return 1; }
        printf("The GUI %s about the NVIDIA CUDA toolkit (%s).\n", on ? "will ask again" : "will not ask", ctk_ini_path(ini, sizeof ini));
        return 0;
    }
    ctk_detect(&st, 0);
    ctk_plan_install(&pl);
    ctk_status_text(&st, &pl, b, sizeof b);
    printf("NVIDIA CUDA toolkit (optional)\n\n%s\n\n%s", ctk_explain(), b);
    if (pl.manual) printf("How to install: %s\n", pl.manual_text);
    else if (pl.manual_text[0]) printf("Note: %s\n", pl.manual_text);
    if (st.cu.zluda && !ctk_not_offered(&st)) printf("\nWARNING: %s\n", ctk_zluda_warning());
    printf("The GUI %s about it the first time a CUDA test starts.\n", ctk_ask_get() ? "asks" : "does not ask (\"Don't ask again\"; --ask-again turns it back on)");
    if (strcmp(mode, "--install")) {
        if (!st.cu.nvrtc && !ctk_not_offered(&st)) printf("%s\n", ctk_later_hint());
        return 0;
    }
    if (st.cu.nvrtc) { printf("\nThe runtime compiler is already installed: nothing to do.\n"); return 0; }
    if (ctk_not_offered(&st)) { fprintf(stderr, "\ncuda-toolkit: not started - %s\n", ctk_not_offered(&st)); return 1; }
    if (pl.manual) { fprintf(stderr, "\ncuda-toolkit: SRS has no install command for %s; follow the steps above.\n", pl.distro); return 1; }
    if (ctk_precheck(&pl, 1, why, sizeof why)) { fprintf(stderr, "\ncuda-toolkit: not started - %s\n", why); return 1; }
    if (!isatty(0) || !isatty(2)) {
        fprintf(stderr, "\ncuda-toolkit: not started - --install asks for a typed yes and runs only in a terminal.\n"
                        "              Or run it yourself: %s %s\n", ctk_root_tool() ? ctk_root_tool() : "sudo", pl.cmd);
        return 2;
    }
    /* (ctk_precheck refused when there is no sudo / pkexec in a system folder, so ctk_root_path() is set from here on) */
    fprintf(stderr, "\nThis runs, as administrator: %s %s\n(%s)\nPrograms used: %s and %s\n", ctk_root_tool(), pl.cmd, pl.size, ctk_root_path(), pl.exe);
    if (!yes_typed("Type yes to install it, anything else to cancel: ")) { fprintf(stderr, "cuda-toolkit: cancelled, nothing installed. %s\n", ctk_later_hint()); return 2; }
    if (st.cu.zluda && !yes_typed("ZLUDA is in use and may stop working or be removed. Type yes AGAIN to install anyway: ")) {
        fprintf(stderr, "cuda-toolkit: cancelled, nothing installed (recommended with ZLUDA).\n");
        return 2;
    }
    if (ctk_dry_run()) { printf("dry run (SRS_CTK_DRY_RUN): would run: %s %s (as: %s %s", ctk_root_tool(), pl.cmd, ctk_root_path(), pl.exe);
                         for (i = 1; i < pl.argc; i++) printf(" %s", pl.argv[i]);
                         printf(")\n");
                         return 0; }
    {
        const char *av[12];
        int n = 0, k;
        pid_t p;
        av[n++] = ctk_root_path();   /* full paths in a system folder: never a sudo or package manager found in PATH */
        av[n++] = pl.exe;
        for (k = 1; k < pl.argc && n < 11; k++) av[n++] = pl.argv[k];
        av[n] = NULL;
        fflush(stdout);
        if ((p = fork()) == 0) { execv(av[0], (char *const *)av); _exit(127); }
        if (p > 0) {
            int ws = 0;
            while (waitpid(p, &ws, 0) < 0 && errno == EINTR) {}
            status = WIFEXITED(ws) ? WEXITSTATUS(ws) : 128 + (WIFSIGNALED(ws) ? WTERMSIG(ws) : 0);
        }
    }
    ctk_detect(&st, 1);
    ctk_result_text(&pl, status, &st, b, sizeof b);
    printf("\n%s\n", b);
    return status == 0 && st.cu.nvrtc ? 0 : 1;
}
#endif

#if defined(SRS_HAVE_SECTIONS) && defined(__linux__)
/* ------------------------------------------------------------------ ir: the IR Blaster (ELK Smart / OCRUSTAR
   USB infrared dongles; protocol from elksmart-comm by Přemysl Eric Janouch, 0BSD). Codes live in IR Remote's
   remotes.json. --send and --learn use the dongle and ask first unless --yes; the rest only read. */
#include "ir.h"

static int ir_ask(const char *what)
{
    char a[16] = "";
    if (!isatty(0)) { fprintf(stderr, "ir: not started - run it from a terminal to be asked, or pass --yes\n"); return 0; }
    fprintf(stderr, "%s [y/N] ", what);
    fflush(stderr);
    return fgets(a, sizeof a, stdin) && (a[0] == 'y' || a[0] == 'Y');
}

static int ir_ready_or_say(void)
{
    ir_dongle d;
    char s[700];
    if (ir_detect(&d) == IR_READY) return 1;
    ir_status_text(&d, s, sizeof s);
    fprintf(stderr, "ir: %s\n", s);
    if (d.state == IR_NOPERM) fprintf(stderr, "    The rule is one line:\n    %s\n", IR_UDEV_LINE);
    return 0;
}

static int cmd_ir(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search ir [--status | --list | --send REMOTE BUTTON [--repeat N] | --send-code HEX [--nec]\n"
        "                            [--frequency HZ] [--repeat N] | --learn [--save REMOTE BUTTON] [--timeout S] [--frequency HZ] |\n"
        "                            --probe | --reset | --export FILE | --import FILE [--replace]] [--dry-run] [--huffman] [--yes]\n"
        "  IR Blaster: ELK Smart / OCRUSTAR USB infrared dongles (" IR_SUPPORTED_IDS ").\n"
        "  The codes are IR Remote's (~/.config/irremote/remotes.json), shared with that app.\n"
        "  --status     (default) is a dongle plugged in, may it be used (read-only: sysfs)\n"
        "  --list       the remotes and their codes\n"
        "  --send       press a saved button (REMOTE and BUTTON as listed; case does not matter)\n"
        "  --send-code  send a hex code (--nec: NEC address+command pairs, 4 hex digits per press)\n"
        "  --learn      wait for one button of a remote (hold it within 1 cm of the dongle) and print its code;\n"
        "               --save REMOTE BUTTON also stores it (a new remote / button is made when needed)\n"
        "  --probe      ask the dongle to identify itself (sends no infrared)\n"
        "  --reset      USB reset, for a dongle that stopped answering (left in learn mode)\n"
        "  --export / --import   copy the codes to / from a file (import merges; --replace replaces them all)\n"
        "  --dry-run    with --send / --send-code: only print the USB packets, nothing is sent (--huffman: for a\n"
        "               dongle that uses the compressed protocol)\n"
        "  --send and --learn ask first; --yes starts at once.";
    enum { M_STATUS, M_LIST, M_SEND, M_SENDCODE, M_LEARN, M_PROBE, M_RESET, M_EXPORT, M_IMPORT } mode = M_STATUS;
    const char *a1 = NULL, *a2 = NULL, *save_r = NULL, *save_b = NULL;
    unsigned long freq = 0;
    int i, repeat = 1, yes = 0, dry = 0, nec = 0, huff = 0, replace = 0, nmodes = 0;
    double timeout = 20;
    char msg[1200], err[400];
    for (i = 2; i < argc; i++) {
        const char *a = argv[i];
        int more = argc - i - 1;
#define IR_NEED(n) do { if (more < (n)) { fprintf(stderr, "ir: %s needs %s\n%s\n", a, (n) == 2 ? "two values" : "a value", usage); return 2; } } while (0)
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { puts(usage); return 0; }
        else if (!strcmp(a, "--status")) { mode = M_STATUS; nmodes++; }
        else if (!strcmp(a, "--list")) { mode = M_LIST; nmodes++; }
        else if (!strcmp(a, "--send")) { IR_NEED(2); mode = M_SEND; a1 = argv[++i]; a2 = argv[++i]; nmodes++; }
        else if (!strcmp(a, "--send-code")) { IR_NEED(1); mode = M_SENDCODE; a1 = argv[++i]; nmodes++; }
        else if (!strcmp(a, "--learn")) { mode = M_LEARN; nmodes++; }
        else if (!strcmp(a, "--probe")) { mode = M_PROBE; nmodes++; }
        else if (!strcmp(a, "--reset")) { mode = M_RESET; nmodes++; }
        else if (!strcmp(a, "--export")) { IR_NEED(1); mode = M_EXPORT; a1 = argv[++i]; nmodes++; }
        else if (!strcmp(a, "--import")) { IR_NEED(1); mode = M_IMPORT; a1 = argv[++i]; nmodes++; }
        else if (!strcmp(a, "--save")) { IR_NEED(2); save_r = argv[++i]; save_b = argv[++i]; }
        else if (!strcmp(a, "--repeat") || !strcmp(a, "-r")) { IR_NEED(1); repeat = atoi(argv[++i]); if (repeat < 1 || repeat > 100) { fprintf(stderr, "ir: --repeat needs 1..100\n"); return 2; } }
        else if (!strcmp(a, "--frequency") || !strcmp(a, "-f")) { IR_NEED(1); freq = strtoul(argv[++i], NULL, 10); if (freq < 10000 || freq > 100000) { fprintf(stderr, "ir: --frequency needs 10000..100000 (Hz)\n"); return 2; } }
        else if (!strcmp(a, "--timeout") || !strcmp(a, "-t")) { IR_NEED(1); timeout = opt_num(argv[++i]); if (timeout < 1 || timeout > 600) { fprintf(stderr, "ir: --timeout needs 1..600 (s)\n"); return 2; } }
        else if (!strcmp(a, "--nec") || !strcmp(a, "-n")) nec = 1;
        else if (!strcmp(a, "--dry-run")) dry = 1;
        else if (!strcmp(a, "--huffman")) huff = 1;
        else if (!strcmp(a, "--replace")) replace = 1;
        else if (!strcmp(a, "--yes") || !strcmp(a, "-y")) yes = 1;
        else { fprintf(stderr, "ir: unknown option '%s'\n%s\n", a, usage); return 2; }
#undef IR_NEED
    }
    if (nmodes > 1) { fprintf(stderr, "ir: choose one of --status, --list, --send, --send-code, --learn, --probe, --reset, --export, --import\n"); return 2; }
    if (save_r && mode != M_LEARN) { fprintf(stderr, "ir: --save goes with --learn\n"); return 2; }
    if (dry && mode != M_SEND && mode != M_SENDCODE) { fprintf(stderr, "ir: --dry-run goes with --send or --send-code\n"); return 2; }
    if (mode == M_STATUS) {
        ir_dongle d;
        ir_detect(&d);
        ir_status_text(&d, msg, sizeof msg);
        printf("%s\n", msg);
        if (d.state != IR_ABSENT) printf("Device   %s\nSysfs    %s\n", d.node, d.sysdir);
        {
            char rule[600];
            const char *have = ir_udev_rule_found(rule, sizeof rule);
            printf("Rule     %s\n", have ? have : "not installed (" IR_UDEV_RULE " from elksmart-comm-git or IR Remote, or a copy in /etc/udev/rules.d)");
            if (d.state == IR_NOPERM && !have && !d.nonode) printf("         %s\n", IR_UDEV_LINE);
        }
        printf("Codes    %s\n", ir_codes_path());
        return d.state == IR_READY ? 0 : 1;
    }
    if (mode == M_PROBE) { int ok = ir_probe(msg, sizeof msg); fprintf(ok ? stdout : stderr, "%s\n", msg); return !ok; }
    if (mode == M_RESET) { int ok = ir_reset(msg, sizeof msg); fprintf(ok ? stdout : stderr, "%s\n", msg); return !ok; }
    if (mode == M_SENDCODE) {
        if (dry) {
            char *out = ir_dry_run(a1, nec, freq, huff, msg, sizeof msg);
            if (!out) { fprintf(stderr, "ir: %s\n", msg); return 1; }
            fputs(out, stdout);
            printf("%s\n", msg);
            free(out);
            return 0;
        }
        if (ir_code_problem(a1, nec)) { fprintf(stderr, "ir: %s\n", ir_code_problem(a1, nec)); return 1; }
        if (!ir_ready_or_say()) return 1;
        snprintf(msg, sizeof msg, "Send this %s code (%zu hex digits, %lu Hz)%s through the IR blaster now?", nec ? "NEC" : "learned",
                 strlen(a1), freq ? freq : IR_DEFAULT_FREQ, repeat > 1 ? " several times" : "");
        if (!yes && !ir_ask(msg)) { fprintf(stderr, "not sent\n"); return 1; }
        if (!ir_send(a1, nec, freq, repeat, NULL, msg, sizeof msg)) { fprintf(stderr, "ir: %s\n", msg); return 1; }
        printf("%s\n", msg);
        return 0;
    }
    {
        int exists = 0, r, b;
        const char *path = ir_codes_path();
        ir_doc *doc = ir_doc_load(path, &exists, err, sizeof err);
        if (!doc) { fprintf(stderr, "ir: %s\n", err); return 1; }
        if (mode == M_LIST) {
            if (!exists) printf("No codes yet (%s does not exist). Learn one: sysreport-search ir --learn --save REMOTE BUTTON\n", path);
            for (r = 0; r < ir_nremotes(doc); r++) {
                printf("%s\n", ir_remote_name(doc, r));
                for (b = 0; b < ir_nbuttons(doc, r); b++) {
                    ir_button bt;
                    ir_button_at(doc, r, b, &bt);
                    printf("  %-24s %-11s %5zu bytes  %6lu Hz%s%s\n", bt.name, *bt.code ? bt.type : "not learned", strlen(bt.code) / 2, bt.freq,
                           *bt.shortcut ? "  " : "", bt.shortcut);
                }
            }
            ir_doc_free(doc);
            return 0;
        }
        if (mode == M_EXPORT) {
            int ok = ir_doc_export(doc, a1, err, sizeof err);
            if (ok) printf("Exported %d remote%s to %s\n", ir_nremotes(doc), ir_nremotes(doc) == 1 ? "" : "s", a1);
            else fprintf(stderr, "ir: %s\n", err);
            ir_doc_free(doc);
            return !ok;
        }
        if (mode == M_IMPORT) {
            int ex2 = 0, ok;
            ir_doc *in = ir_doc_load(a1, &ex2, err, sizeof err);
            if (!in || !ex2) { fprintf(stderr, "ir: can't import %s: %s\n", a1, in ? "no such file" : err); ir_doc_free(in); ir_doc_free(doc); return 1; }
            if (replace) { ir_doc_free(doc); doc = in; in = NULL; ok = 1; }
            else ok = ir_doc_merge(doc, in);
            ok = ok && ir_doc_save(doc, path, err, sizeof err);
            if (ok) printf("Imported %d remote%s%s into %s\n", ir_nremotes(in ? in : doc), ir_nremotes(in ? in : doc) == 1 ? "" : "s",
                           replace ? " (replacing all)" : " (merged)", path);
            else fprintf(stderr, "ir: %s\n", *err ? err : "out of memory");
            ir_doc_free(in);
            ir_doc_free(doc);
            return !ok;
        }
        if (mode == M_SEND) {
            ir_button bt;
            int ok;
            if ((r = ir_find_remote(doc, a1)) < 0) {
                fprintf(stderr, "ir: no remote called \"%s\" (have:", a1);
                for (b = 0; b < ir_nremotes(doc); b++) fprintf(stderr, "%s \"%s\"", b ? "," : "", ir_remote_name(doc, b));
                fprintf(stderr, "%s)\n", ir_nremotes(doc) ? "" : " none");
                ir_doc_free(doc);
                return 1;
            }
            if ((b = ir_find_button(doc, r, a2)) < 0) {
                fprintf(stderr, "ir: \"%s\" has no button \"%s\" (have:", ir_remote_name(doc, r), a2);
                for (i = 0; i < ir_nbuttons(doc, r); i++) { ir_button_at(doc, r, i, &bt); fprintf(stderr, "%s \"%s\"", i ? "," : "", bt.name); }
                fprintf(stderr, "%s)\n", ir_nbuttons(doc, r) ? "" : " none");
                ir_doc_free(doc);
                return 1;
            }
            ir_button_at(doc, r, b, &bt);
            if (!*bt.code) { fprintf(stderr, "ir: %s / %s isn't learned yet - learn it first\n", ir_remote_name(doc, r), bt.name); ir_doc_free(doc); return 1; }
            if (dry) {
                char *out = ir_dry_run(bt.code, !strcmp(bt.type, "nec"), bt.freq, huff, msg, sizeof msg);
                ok = out != NULL;
                if (out) { printf("Would send %s / %s (%s code, %zu bytes, %lu Hz) x%d\n", ir_remote_name(doc, r), bt.name, bt.type, strlen(bt.code) / 2, bt.freq, repeat);
                           fputs(out, stdout); printf("%s\n", msg); free(out); }
                else fprintf(stderr, "ir: %s\n", msg);
                ir_doc_free(doc);
                return !ok;
            }
            if (!ir_ready_or_say()) { ir_doc_free(doc); return 1; }
            snprintf(msg, sizeof msg, "Send %s / %s%s through the IR blaster now?", ir_remote_name(doc, r), bt.name, repeat > 1 ? " several times" : "");
            if (!yes && !ir_ask(msg)) { fprintf(stderr, "not sent\n"); ir_doc_free(doc); return 1; }
            ok = ir_send(bt.code, !strcmp(bt.type, "nec"), bt.freq, repeat, NULL, msg, sizeof msg);
            if (ok) printf("%s %s / %s\n", msg, ir_remote_name(doc, r), bt.name);
            else fprintf(stderr, "ir: %s\n", msg);
            ir_doc_free(doc);
            return !ok;
        }
        /* M_LEARN */
        ir_doc_free(doc);
        if (!ir_ready_or_say()) return 1;
        if (!yes && !ir_ask("Put the IR blaster in learn mode now (it waits for one remote button)?")) { fprintf(stderr, "not started\n"); return 1; }
        {
            char code[8192], hint[256];
            int ok;
            fprintf(stderr, "Hold the remote within 1 cm of the dongle and press the button (waiting up to %.0f s)...\n", timeout);
            ok = ir_learn(timeout, NULL, code, sizeof code, hint, sizeof hint, msg, sizeof msg);
            if (!ok) { fprintf(stderr, "ir: %s\n", msg); return 1; }
            printf("%s\n", code);
            if (*hint) fprintf(stderr, "Attempted pulse decode: %s\n", hint);
            if (save_r) {
                if (!(doc = ir_doc_load(path, &exists, err, sizeof err))) { fprintf(stderr, "ir: not saved: %s\n", err); return 1; }   /* fresh: IR Remote may have changed it */
                r = ir_remote_add(doc, save_r);
                b = r >= 0 ? ir_button_set(doc, r, save_b, code, 0, freq) : -1;
                ok = b >= 0 && ir_doc_save(doc, path, err, sizeof err);
                if (ok) fprintf(stderr, "Saved as %s / %s\n", ir_remote_name(doc, r), save_b);
                else fprintf(stderr, "ir: not saved: %s\n", b < 0 ? "a remote and a button need a name" : err);
                ir_doc_free(doc);
                return !ok;
            }
        }
        return 0;
    }
}
#endif

#if defined(SRS_HAVE_SECTIONS) && defined(__linux__)
/* ------------------------------------------------------------------ gpu-top (a C reimplementation of
   amdgpu_top by Umio Yasuno, MIT; NVIDIA through NVML). Read-only: it never changes a clock, a fan or a limit. */
#include "gpu_top.h"
#include <termios.h>
#include <poll.h>
#include <time.h>

static volatile sig_atomic_t gt_stop;
static void gt_on_sig(int s) { (void)s; gt_stop = 1; }

static void gt_print_sections(const gt_info *in)
{
    for (int i = 0; i < in->nsect; i++) {
        const gt_section *s = &in->sect[i];
        int w = 0, list = s->n && !s->kv[0].label[0];
        for (int k = 0; k < s->n; k++) if ((int)strlen(s->kv[k].label) > w) w = (int)strlen(s->kv[k].label);
        if (!strcmp(s->title, "Power Profiles") || !strcmp(s->title, "pp_feature_mask")) {
            if (!s->n) continue;
            printf("\n%s: [", !strcmp(s->title, "Power Profiles") ? "Supported Power Profiles" : "pp_feature_mask");
            for (int k = 0; k < s->n; k++) printf("%s\"%s\"", k ? ", " : "", s->kv[k].value);
            printf("]\n");
            continue;
        }
        if (!strcmp(s->title, "Hardware IP") || !strcmp(s->title, "IP Discovery") || !strcmp(s->title, "Firmware") ||
            !strcmp(s->title, "Video Caps") || !strcmp(s->title, "VBIOS")) {
            printf("\n%s:\n", !strcmp(s->title, "Hardware IP") ? "Hardware IP info" : !strcmp(s->title, "IP Discovery") ? "IP Discovery table" :
                   !strcmp(s->title, "Firmware") ? "Firmware info" : !strcmp(s->title, "Video Caps") ? "Video caps (WIDTHxHEIGHT)" : "VBIOS info");
            if (!strcmp(s->title, "IP Discovery")) printf("    die_id: %2d\n", 0);
            for (int k = 0; k < s->n; k++) {
                if (!strcmp(s->title, "IP Discovery")) printf("        %-10s %s\n", s->kv[k].label, s->kv[k].value);
                else if (!strcmp(s->title, "VBIOS")) printf("    %-7s: %s\n", s->kv[k].label, s->kv[k].value);
                else if (!strcmp(s->title, "Video Caps")) printf("    %-10s: %s\n", s->kv[k].label, s->kv[k].value);
                else printf("    %-8s %s\n", s->kv[k].label, s->kv[k].value);
            }
            continue;
        }
        printf("\n");
        for (int k = 0; k < s->n; k++) {
            if (list) printf("    %s\n", s->kv[k].value);
            else printf("%-*s: %s\n", w, s->kv[k].label, s->kv[k].value);
        }
    }
}

static int gt_parse_int(const char *opt, const char *v, int lo, int hi, int *out)
{
    char *e;
    long x = v ? strtol(v, &e, 10) : 0;
    if (!v || !*v || *e || x < lo || x > hi) {
        fprintf(stderr, "gpu-top: %s needs a number %d..%d\n", opt, lo, hi);
        return -1;
    }
    *out = (int)x;
    return 0;
}

/* "used/total" in MiB, "____/____" when the card did not say (no driver data: not 0 of -1) */
static const char *gt_mib2(char *b, size_t n, long long used, long long total, int w)
{
    if (used == GT_NA || total == GT_NA || total <= 0) snprintf(b, n, "%*s/%*s", w, "____", w, "____");
    else snprintf(b, n, "%*lld/%*lld", w, used >> 20, w, total >> 20);
    return b;
}

static void gt_smi_header(void)
{
    printf("GPU %-25s %10s|%-16s|%18s|\n", "Name", "", " PCI Bus", "    VRAM Usage    ");
    printf("SCLK    MCLK    VDDGFX  Power           | GFX%% UMC%%Media%%| GTT (RAM) Usage  |\n");
    printf("GPU/MEM_T  %-7s %-57s|\n", "Fan", "Throttle_Status");
    printf("-----------------------------------------------------------------------------------\n");
}

static void gt_smi_line(int i, const gt_info *in, const gt_stat *s)
{
    char thr[128] = "";
    double pw = s->power_avg >= 0 ? s->power_avg : s->power_input;
    char vm[32], gm[32];
    printf("#%-2d [%-25.25s](%7s)| %s   |%s MiB |\n", i, in->dev.name, in->gfx_target, in->dev.pci, gt_mib2(vm, sizeof vm, s->vram_used, s->vram_total, 6));
    if (s->sclk != GT_NA) printf("%4dMHz ", s->sclk); else printf("____MHz ");
    if (s->mclk != GT_NA) printf("%4dMHz ", s->mclk); else printf("____MHz ");
    if (s->vddgfx != GT_NA) printf("%4dmV ", s->vddgfx); else printf("____mV ");
    if (pw >= 0 && s->power_cap != GT_NA) printf(" %3.0f/%3dW ", pw, s->power_cap);
    else if (pw >= 0) printf(" %3.0f/___W ", pw);
    else printf(" ___/___W ");
    printf("       |");
    for (int k = 0; k < 3; k++) {
        int u = k == 0 ? s->gfx : k == 1 ? s->umc : s->media;
        if (u != GT_NA) printf(" %3d%%", u); else printf(" ___%%");
    }
    printf(" |%s MiB |\n", gt_mib2(gm, sizeof gm, s->gtt_used, s->gtt_total, 6));
    {
        int t = s->junction != GT_NA ? s->junction : s->edge;
        if (t != GT_NA && s->memtemp != GT_NA) printf("%3dC/%3dC", t, s->memtemp);
        else if (t != GT_NA) printf("%3dC/___C", t);
        else printf("___C/___C");
    }
    if (s->fan_rpm != GT_NA) printf("  %4dRPM ", s->fan_rpm); else printf("  ____RPM ");
    if ((s->metrics.present && s->metrics.v[GT_M_INDEP_THROTTLE_STATUS] != GT_NA) || s->nthr) {
        snprintf(thr, sizeof thr, "[");
        for (int k = 0; k < s->nthr; k++) { strncat(thr, k ? ", " : "", sizeof thr - strlen(thr) - 1); strncat(thr, s->thr[k], sizeof thr - strlen(thr) - 1); }
        strncat(thr, "]", sizeof thr - strlen(thr) - 1);
    } else if (s->idle_d3 && s->pci_power_state[0]) snprintf(thr, sizeof thr, "N/A (%s)", s->pci_power_state);
    else snprintf(thr, sizeof thr, "N/A");
    printf("%-57.57s|\n", thr);
}

static void gt_bar(const char *label, int pct, int width)
{
    int n = pct < 0 ? 0 : pct > 100 ? width : pct * width / 100;
    printf(" %-34.34s [", label);
    for (int i = 0; i < width; i++) putchar(i < n ? '|' : ' ');
    if (pct == GT_NA) printf("]  n/a\n"); else printf("] %3d%%\n", pct);
}

static void gt_tui_draw(int ndev, gt_dev **dv, gt_stat *st, int no_pc, int interval)
{
    printf("\033[H\033[2J");
    printf("SRS GPU Top - %d GPU%s, every %d ms (q or Ctrl+C quits)%s\n", ndev, ndev == 1 ? "" : "s", interval,
           no_pc ? ", no GRBM counters" : "");
    for (int i = 0; i < ndev; i++) {
        const gt_info *in = gt_info_of(dv[i]);
        const gt_stat *s = &st[i];
        double pw = s->power_avg >= 0 ? s->power_avg : s->power_input;
        printf("\n#%d %s (%s) %s%s\n", i, in->dev.name, in->dev.pci, in->gfx_target, s->idle_d3 ? "  [idle - not woken]" : "");
        gt_bar("GFX", s->gfx, 40);
        gt_bar("Memory", s->umc, 40);
        gt_bar("Media", s->media, 40);
        if (s->pc_ok && !no_pc) {
            printf(" GRBM\n");
            for (int k = 0; k < s->ngrbm; k++) gt_bar(s->grbm[k].name, s->grbm[k].pct, 30);
            printf(" GRBM2\n");
            for (int k = 0; k < s->ngrbm2; k++) gt_bar(s->grbm2[k].name, s->grbm2[k].pct, 30);
        } else if (!no_pc) printf(" GRBM / GRBM2: not available on this card\n");
        {
            char a[32], b[32], c[32];
            printf(" VRAM %s MiB   CPU-Visible %s MiB   GTT %s MiB\n", gt_mib2(a, sizeof a, s->vram_used, s->vram_total, 6),
                   gt_mib2(b, sizeof b, s->vis_vram_used, s->vis_vram_total, 6), gt_mib2(c, sizeof c, s->gtt_used, s->gtt_total, 6));
        }
        {
            char t[8][16];
            int v[8] = { s->sclk, s->mclk, s->fclk, s->vddgfx, s->edge, s->junction, s->memtemp, s->fan_rpm };
            for (int k = 0; k < 8; k++) { if (v[k] == GT_NA) snprintf(t[k], sizeof t[k], "____"); else snprintf(t[k], sizeof t[k], "%4d", v[k]); }
            printf(" SCLK %s MHz  MCLK %s MHz  FCLK %s MHz  VDDGFX %s mV  Power ", t[0], t[1], t[2], t[3]);
            if (pw >= 0) printf("%3.0f", pw); else printf("___");
            if (s->power_cap != GT_NA) printf("/%3d W\n", s->power_cap); else printf("/___ W\n");
            printf(" Temp. edge %s C  junction %s C  memory %s C  Fan %s RPM", t[4], t[5], t[6], t[7]);
            if (s->pcie_gen != GT_NA) printf("  PCIe Gen%dx%d", s->pcie_gen, s->pcie_width);
            printf("  %s  %s\n", s->pci_power_state, s->power_profile);
        }
        if (s->nthr) {
            printf(" Throttle:");
            for (int k = 0; k < s->nthr; k++) printf(" %s", s->thr[k]);
            printf("\n");
        }
        printf(" %-20s %8s %6s %6s %4s %4s %4s %4s %4s\n", "Process", "PID", "VRAM", "GTT", "CPU", "GFX", "COMP", "DMA", "MEDIA");
        for (int k = 0; k < s->nproc && k < 12; k++) {
            const gt_proc *p = &s->proc[k];
            int v[5] = { p->cpu, p->gfx, p->compute, p->dma, p->media };
            printf(" %-20.20s %8d %5lldM %5lldM", p->name, p->pid, p->vram_kib >> 10, p->gtt_kib >> 10);
            for (int c = 0; c < 5; c++) { if (v[c] == GT_NA) printf("    -"); else printf(" %4d", v[c]); }
            printf("\n");
        }
    }
    fflush(stdout);
}

static int cmd_gpu_top(int argc, char **argv)
{
    static const char usage[] =
        "usage: sysreport-search gpu-top [--list | --dump | --gpu-metrics | --drm-info | --pp-table | --process | --xdna |\n"
        "                                 --smi | --tui] [-J|--json] [--device N [--wake]] [--pc] [--interval MS] [-n COUNT]\n"
        "  (also: sysreport-search big-top ...)\n"
        "  The Big Top's GPU part: what each GPU is doing now - a C reimplementation of amdgpu_top (AMD) with NVIDIA through NVML.\n"
        "  Read-only: it never changes a clock, a voltage, a fan or a power limit.\n"
        "  --list         the GPUs (number, name, PCI bus, vendor, driver, device nodes)\n"
        "  --dump         device info: ASIC, shaders, clocks, VRAM, caches, sensors, IP versions, firmware, video caps, VBIOS\n"
        "  --gpu-metrics  the decoded gpu_metrics table (every field the card reports)\n"
        "  --drm-info     display connectors, modes and their properties\n"
        "  --pp-table     the PowerPlay table (Radeon RX 5000 / 6000 / 7000 only)\n"
        "  --process      the processes using each GPU and their VRAM / GTT\n"
        "  --xdna         the AMD XDNA NPU (Ryzen AI), where there is one\n"
        "  --smi          a compact table, one block per GPU (after one interval)\n"
        "  --tui          a live terminal view (default in a terminal); q or Ctrl+C quits\n"
        "  -J, --json     JSON in amdgpu_top's shape; alone it prints one sample per interval (-n COUNT, 0 = forever)\n"
        "  --device N     only GPU N (number from --list)\n"
        "  --wake         with --device N: wake GPU N up and read it when it is asleep (runtime suspended); without it a\n"
        "                 sleeping card is not read (\"asleep (runtime suspended) - not read\"), so it can stay asleep\n"
        "  --pc           read the GRBM / GRBM2 performance counters (--smi, --tui, the -J stream). Off by default, as in the\n"
        "                 window: reading them can keep the GPU out of its power-saving states (--no-pc is accepted, a no-op)\n"
        "  --interval MS  sampling interval, 100..60000 ms (default 1000)";
    enum { M_NONE, M_LIST, M_DUMP, M_METRICS, M_DRM, M_PPT, M_PROC, M_XDNA, M_SMI, M_TUI, M_CAPTURE } mode = M_NONE;
    int json = 0, dev = -1, interval = 1000, count = 0, count_set = 0, n, first, last, rc = 0, wake = 0;
    gt_opts op;
    gt_device list[GT_MAX_DEV];
    const char *capture = NULL;
    memset(&op, 0, sizeof op);
    op.no_pc = 1;   /* GRBM off by default, as in the window (2.5): --pc turns it on */
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        int m = M_NONE;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(usage); return 0; }
        if (!strcmp(a, "--list")) m = M_LIST;
        else if (!strcmp(a, "--dump") || !strcmp(a, "-d")) m = M_DUMP;
        else if (!strcmp(a, "--gpu-metrics")) m = M_METRICS;
        else if (!strcmp(a, "--drm-info")) m = M_DRM;
        else if (!strcmp(a, "--pp-table")) m = M_PPT;
        else if (!strcmp(a, "--process")) m = M_PROC;
        else if (!strcmp(a, "--xdna")) m = M_XDNA;
        else if (!strcmp(a, "--smi")) m = M_SMI;
        else if (!strcmp(a, "--tui")) m = M_TUI;
        else if (!strcmp(a, "--capture-info")) { if (!v) { fprintf(stderr, "gpu-top: --capture-info needs a file\n%s\n", usage); return 2; } capture = v; i++; m = M_CAPTURE; }
        else if (!strcmp(a, "-J") || !strcmp(a, "--json")) { json = 1; continue; }
        else if (!strcmp(a, "--no-pc")) { op.no_pc = 1; continue; }   /* the default since 2.5; kept for amdgpu_top users */
        else if (!strcmp(a, "--pc")) { op.no_pc = 0; continue; }
        else if (!strcmp(a, "--wake")) { wake = 1; continue; }
        else if (!strcmp(a, "--device") || !strcmp(a, "-i")) { if (gt_parse_int(a, v, 0, GT_MAX_DEV - 1, &dev)) return 2; i++; continue; }
        else if (!strcmp(a, "--interval") || !strcmp(a, "-s")) { if (gt_parse_int(a, v, 100, 60000, &interval)) return 2; i++; continue; }
        else if (!strcmp(a, "-n") || !strcmp(a, "--count")) { if (gt_parse_int(a, v, 0, 1000000, &count)) return 2; count_set = 1; i++; continue; }
        else { fprintf(stderr, "gpu-top: unknown option '%s'\n%s\n", a, usage); return 2; }
        if (mode != M_NONE && (int)mode != m) { fprintf(stderr, "gpu-top: choose one of --list, --dump, --gpu-metrics, --drm-info, --pp-table, --process, --xdna, --smi, --tui\n"); return 2; }
        mode = m;
    }
    if (mode == M_TUI && json) { fprintf(stderr, "gpu-top: --tui and --json do not go together\n"); return 2; }
    if (mode == M_NONE) mode = json ? M_NONE : (isatty(1) ? M_TUI : M_SMI);
    if (mode == M_XDNA) {
        char b[8192] = "";
        int r = gt_xdna_text(b, sizeof b);
        if (json) { printf("{\"xdna\":%s}\n", r ? "null" : "\"present\""); return 0; }
        fputs(b, stdout);
        return 0;
    }
    n = gt_device_list(list, GT_MAX_DEV);
    if (n == 0) { fprintf(stderr, "gpu-top: no GPU found\n"); return 1; }
    if (dev >= n) { fprintf(stderr, "gpu-top: there is no GPU %d (see --list)\n", dev); return 2; }
    first = dev >= 0 ? dev : 0;
    last = dev >= 0 ? dev : n - 1;
    if (mode == M_LIST) {
        if (json) printf("[");
        for (int i = first; i <= last; i++) {
            const gt_device *g = &list[i];
            char nm[600], drv[200];
            gt_json_escape(nm, sizeof nm, g->name);   /* names come from pci.ids / amdgpu.ids / NVML: escape them */
            gt_json_escape(drv, sizeof drv, g->driver);
            if (json) printf("%s{\"index\":%d,\"render\":\"%s\",\"card\":\"%s\",\"pci\":\"%s\",\"DeviceID\":%u,\"RevisionID\":%u,"
                             "\"DeviceName\":\"%s\",\"Vendor\":\"%s\",\"Driver\":\"%s\",\"active\":%s}",
                             i > first ? "," : "", i, g->render, g->card, g->pci, g->device_id, g->revision_id, nm,
                             gt_vendor_name(g->vendor), drv, g->active ? "true" : "false");
            else printf("#%d: %s (%s)\n    vendor %s (0x%04x), device 0x%04x rev 0x%02x, driver %s\n    card %s, render %s%s\n",
                        i, g->name, g->pci, gt_vendor_name(g->vendor), g->vendor_id, g->device_id, g->revision_id,
                        g->driver[0] ? g->driver : "(none)", g->card[0] ? g->card : "-", g->render[0] ? g->render : "-",
                        g->active ? "" : "\n    asleep (runtime suspended): not read by the other pages (--device N --wake reads it)");
        }
        if (json) printf("]\n");
        return 0;
    }
    {
        gt_dev *dv[GT_MAX_DEV];
        int idx[GT_MAX_DEV];   /* the --list number of each opened GPU */
        gt_stat *st = calloc(GT_MAX_DEV, sizeof *st);
        char *buf = malloc(1 << 20);
        int nd = 0;
        char err[200];
        if (!st || !buf) { free(st); free(buf); fprintf(stderr, "gpu-top: out of memory\n"); return 1; }
        /* one-shot pages never read GRBM registers */
        if (mode != M_SMI && mode != M_TUI && !(json && mode == M_NONE)) op.no_pc = 1;
        for (int i = first; i <= last; i++) {
            gt_dev *d;
            if (!list[i].active && !(dev >= 0 && wake)) {   /* opening it would wake it (a laptop's dGPU): only when asked */
                fprintf(stderr, "gpu-top: #%d %s: asleep (runtime suspended) - not read%s\n", i, list[i].pci,
                        dev >= 0 ? "; add --wake to wake it up and read it" : " (--device N --wake reads it)");
                if (dev >= 0) { free(st); free(buf); return 2; }
                continue;
            }
            d = gt_open(i, &op, err, sizeof err);
            if (!d) { fprintf(stderr, "gpu-top: #%d %s: %s\n", i, list[i].pci, err); rc = 1; continue; }
            idx[nd] = i;
            dv[nd++] = d;
        }
        if (!nd) { fprintf(stderr, "gpu-top: no GPU was read\n"); free(st); free(buf); return 1; }
        if (mode == M_CAPTURE) {
            rc = gt_capture_info(dv[0], capture);
            if (rc) fprintf(stderr, "gpu-top: could not write %s (AMD GPUs only)\n", capture);
        } else if (mode == M_DUMP || mode == M_METRICS || mode == M_PROC) {
            for (int i = 0; i < nd; i++) gt_finish(dv[i], 0, &st[i]);
            if (json) {
                int np = 0;
                printf("[");
                for (int i = 0; i < nd; i++) {
                    const gt_info *in = gt_info_of(dv[i]);
                    buf[0] = 0;
                    if (mode == M_DUMP) gt_json_dump(dv[i], &st[i], buf, 1 << 20);
                    else if (mode == M_METRICS) {
                        if (!st[i].metrics.present) continue;
                        char nm[600];
                        gt_json_escape(nm, sizeof nm, in->dev.name);
                        printf("%s{\"device_path\":{\"render\":\"%s\",\"card\":\"%s\",\"pci\":\"%s\",\"DeviceID\":%u,\"RevisionID\":%u,"
                               "\"DeviceName\":\"%s\"},\"gpu_metrics\":", np++ ? "," : "", in->dev.render, in->dev.card, in->dev.pci,
                               in->dev.device_id, in->dev.revision_id, nm);
                        gt_json_metrics(&st[i].metrics, buf, 1 << 20);
                        printf("%s}", buf);
                        continue;
                    } else gt_json_device(dv[i], &st[i], 1, buf, 1 << 20);
                    printf("%s%s", np++ ? "," : "", buf);
                }
                printf("]\n");
            } else {
                printf("SRS GPU Top %s (amdgpu_top-compatible)\n", SRS_VERSION);
                for (int i = 0; i < nd; i++) {
                    const gt_info *in = gt_info_of(dv[i]);
                    const gt_stat *s = &st[i];
                    if (mode == M_PROC) {
                        char vm[32], gm[32];
                        printf("\n%s (%s), VRAM %s MiB, GTT %s MiB\n", in->dev.pci, in->dev.name, gt_mib2(vm, sizeof vm, s->vram_used, s->vram_total, 5),
                               gt_mib2(gm, sizeof gm, s->gtt_used, s->gtt_total, 5));
                        for (int k = 0; k < s->nproc; k++) {
                            const gt_proc *p = &s->proc[k];
                            long long vt = s->vram_total >> 20, tt = s->gtt_total >> 20;
                            printf("    %-15s (%7d)%s, VRAM %5lld MiB (%3lld%%), GTT %5lld MiB (%3lld%%)\n", p->name, p->pid,
                                   p->is_kfd ? " KFD" : "", p->vram_kib >> 10, vt > 0 ? (p->vram_kib >> 10) * 100 / vt : 0,
                                   p->gtt_kib >> 10, tt > 0 ? (p->gtt_kib >> 10) * 100 / tt : 0);
                        }
                        if (!s->nproc) printf("    (no process has this GPU open, or none that this user may look at)\n");
                        continue;
                    }
                    printf("\n--------\n#%d %s (%s, 0x%X:0x%X)\n", idx[i], in->dev.name, in->dev.pci, in->dev.device_id, in->dev.revision_id);
                    if (mode == M_DUMP) {
                        if (in->drm_version[0]) printf("drm version: %s\n", in->drm_version);
                        gt_print_sections(in);
                        if (s->metrics.present) printf("\nGPU Metrics Version: v%d.%d\n", s->metrics.format_rev, s->metrics.content_rev);
                    } else {
                        buf[0] = 0;
                        gt_metrics_text(&s->metrics, buf, 1 << 20);
                        printf("\n%s", buf);
                    }
                }
            }
        } else if (mode == M_DRM || mode == M_PPT) {
            for (int i = 0; i < nd; i++) {
                buf[0] = 0;
                if (mode == M_DRM) gt_drm_info_text(dv[i], buf, 1 << 20); else gt_pp_table_text(dv[i], buf, 1 << 20);
                if (mode == M_PPT) printf("\n--------\n#%d ", idx[i]);
                fputs(buf, stdout);
            }
        } else if (mode == M_SMI) {
            /* every GPU over the same interval: the GRBM reads of all of them in one loop */
            int step = 10, steps = interval / step, rest = interval % step;   /* amdgpu_top's 10 ms reads; 250 ms = 25 steps */
            for (int i = 0; i < nd; i++) gt_pc_begin(dv[i]);
            for (int k = 0; k < steps; k++) {
                struct timespec ts = { 0, (long)step * 1000000L };
                for (int i = 0; i < nd; i++) gt_pc_read(dv[i]);
                nanosleep(&ts, NULL);
            }
            if (rest) { struct timespec ts = { 0, (long)rest * 1000000L }; nanosleep(&ts, NULL); }
            for (int i = 0; i < nd; i++) gt_finish(dv[i], interval, &st[i]);
            if (json) {
                printf("[");
                for (int i = 0; i < nd; i++) { buf[0] = 0; gt_json_device(dv[i], &st[i], op.no_pc, buf, 1 << 20); printf("%s%s", i ? "," : "", buf); }
                printf("]\n");
            } else {
                gt_smi_header();
                for (int i = 0; i < nd; i++) gt_smi_line(idx[i], gt_info_of(dv[i]), &st[i]);
            }
        } else {   /* JSON stream or the TUI */
            struct termios old, raw;
            int tty = mode == M_TUI && isatty(0);
            long it = 0;
            if (!count_set) count = 0;
            signal(SIGINT, gt_on_sig);
            signal(SIGTERM, gt_on_sig);
            if (tty && tcgetattr(0, &old) == 0) {
                raw = old;
                raw.c_lflag &= ~(tcflag_t)(ICANON | ECHO);
                tcsetattr(0, TCSANOW, &raw);
                printf("\033[?1049h");
            } else tty = 0;
            for (int i = 0; i < nd; i++) gt_finish(dv[i], 0, &st[i]);   /* the first fdinfo pass: percent from the next one */
            while (!gt_stop) {
                /* each GPU sampled over the same interval: GRBM reads for all of them in one loop */
                long long t0;
                int step = 10, steps = interval / step, rest = interval % step;   /* 10 ms reads: the interval exactly */
                for (int i = 0; i < nd; i++) gt_pc_begin(dv[i]);
                t0 = 0;
                for (int k = 0; k < steps && !gt_stop; k++) {
                    struct pollfd pf = { 0, POLLIN, 0 };
                    for (int i = 0; i < nd; i++) gt_pc_read(dv[i]);
                    if (tty && poll(&pf, 1, step) > 0) {
                        char c;
                        if (read(0, &c, 1) == 1 && (c == 'q' || c == 'Q' || c == 3)) gt_stop = 1;
                    } else if (!tty) {
                        struct timespec ts = { step / 1000, (long)(step % 1000) * 1000000L };
                        nanosleep(&ts, NULL);
                    }
                    t0 += step;
                }
                if (rest && !gt_stop) { struct timespec ts = { 0, (long)rest * 1000000L }; nanosleep(&ts, NULL); t0 += rest; }
                if (gt_stop) break;
                for (int i = 0; i < nd; i++) gt_finish(dv[i], (int)t0, &st[i]);
                if (mode == M_TUI) gt_tui_draw(nd, dv, st, op.no_pc, interval);
                else {
                    printf("{\"devices\":[");
                    for (int i = 0; i < nd; i++) { buf[0] = 0; gt_json_device(dv[i], &st[i], op.no_pc, buf, 1 << 20); printf("%s%s", i ? "," : "", buf); }
                    printf("],\"devices_len\":%d,\"period\":{\"duration\":%d,\"unit\":\"ms\"},\"title\":\"SRS GPU Top\"}\n", nd, (int)t0);
                    fflush(stdout);
                }
                if (count && ++it >= count) break;
            }
            if (tty) { printf("\033[?1049l"); tcsetattr(0, TCSANOW, &old); }
            signal(SIGINT, SIG_DFL);
            signal(SIGTERM, SIG_DFL);
        }
        for (int i = 0; i < nd; i++) gt_close(dv[i]);
        free(st);
        free(buf);
    }
    return rc;
}

/* ---- resets (SRS 4.2.1, "Reset history"): the last start-ups, how each ended, the AMD reset reason, machine checks, pstore ----
   Read only (journalctl as the user; the pstore folders are listed). Exit: 0 shown; 1 the boot list could not be read; 2 usage. */
#include "reset_hist.h"

static int cmd_resets(int argc, char **argv)
{
    static const char *const use = "usage: sysreport-search resets [--boots N]     (N = 1 .. 100, default 20)";
    srs_out o;
    rh_report *r;
    int i, n = RH_DEFAULT_BOOTS, ok;
    for (i = 2; i < argc; i++) {
        const char *a = argv[i];
        char *end;
        long v;
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(use); return 0; }
        if (!strcmp(a, "--boots") && i + 1 < argc) {
            v = strtol(argv[++i], &end, 10);
            if (*end || end == argv[i] || v < 1 || v > RH_MAX_BOOTS) { fprintf(stderr, "resets: --boots takes a number from 1 to %d\n%s\n", RH_MAX_BOOTS, use); return 2; }
            n = (int)v;
        } else { fprintf(stderr, "resets: unknown or incomplete option '%s'\n%s\n", a, use); return 2; }
    }
    if (!(r = malloc(sizeof *r))) { fprintf(stderr, "resets: out of memory\n"); return 1; }
    rh_collect(r, n);
    so_text_init(&o, stdout);
    rh_render(&o, r);
    ok = r->ok;
    free(r);
    return ok ? 0 : 1;
}

/* ---- boot-check (SRS 4.3, "Boot Check"): what changed since the good settings, and how the last start-up ended ----
   The snapshot of this start-up (srs-root's boot part, the user's part read after login, the ending) is stored once per
   boot ID (bootcheck_state.c) and compared with the good settings. Read only on the hardware; the only files written are
   Boot Check's own (~/.cache/srs/boot-check, ~/.local/share/srs/boot-check). Exit: 0 nothing to report; 1 changes since the
   good settings, or an ending worth reporting; 2 error or usage; 3 --notify could not show its notification.
   --notify is the login step: one at a time (<data>/login.lock, held: exit 0 at once), waits for the session to settle
   (bc_settle), stores this start-up's parts, and hands what is due to `srs-gui --boot-check-notify FILE` (which shows it,
   marks it as told and offers "Open Boot Check" / "Keep this change"). When srs-root's boot data was not there in time, a
   child keeps the login lock and looks for it every 30 s for up to BC_LATE_MAX_S, at idle priority; when it comes, the
   child stores it and hands over only the boot items (and the ending) that are due.
   The other forms never wait for the settle: they store the user part only when no login step is at work (another
   process holding login.lock, seen read-only in /proc/locks), so the login step's settled reading is the one kept. */
/* bootcheck.h names a FUNCTION bc_dirs, burner_card.h (through gpu_tune.h, above) a TYPE bc_dirs: the function is
   declared here under another C name with its link name, so both stay usable in this file */
int bcl_state_dirs(char *cache, size_t cn, char *data, size_t dn) __asm__("bc_dirs");
#define bc_dirs bcl_state_dirs
#include "bootcheck.h"
#include "bootcheck_share.h"   /* the reading, the sentences and the words shared with the report item and srs-gui's page */
#undef bc_dirs
#include <sys/file.h>
#include <sys/resource.h>
#include <sys/syscall.h>

#define BC_LATE_MAX_S 900   /* the late watch for srs-root's boot data: 15 minutes after the settle */

static const char *const bcl_use =
    "usage: sysreport-search boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]\n"
    "  Boot Check: what changed since your good settings (Curve Optimizer, PBO, FCLK, EXPO, memory interleaving, BIOS,\n"
    "  GPU tuning, ...) and since the previous start-up, and how the last start-up ended. --accept marks this start-up's\n"
    "  settings as your good settings; --keep KEY,... keeps just those changes (the keys --json lists); --json prints it\n"
    "  as JSON; --notify is the login step: it waits until the desktop has settled (at most 2 minutes), then shows one\n"
    "  desktop notification through srs-gui when something changed or the last start-up did not end normally.\n"
    "  Read only on the hardware. Identifiers are hidden unless --no-redact.\n"
    "  Exit status: 0 nothing to report, 1 changes or an ending worth reporting, 2 error or usage, 3 --notify could not\n"
    "  show its notification (the text is printed instead).";

static int bcl_testing(void) { const char *t = getenv("SRS_TESTING"); return t && !strcmp(t, "1"); }

/* this start-up's snapshot: what is stored for it, and what is read now (bc_read_now, shared with srs-gui's page). user:
   the user part may be stored. Returns bc_update's parts (now = the stored snapshot plus what was read now and not
   stored), -1 = error (why). (An ending not stored stays in now->end, so "not known (why)" is still shown) */
static int bcl_gather(bc_snap *now, const char *id, const char *root_cache, int user, char *why, size_t wn)
{
    bc_read_now(now, id, root_cache, 1, 1);
    return bc_update(now, BC_PART_ROOT | BC_PART_END | (user ? BC_PART_USER : 0), why, wn);
}

/* the pending file of srs-gui --boot-check-notify (bootcheck_notify_gui.c): boot_id, title, body (one line: "\n" and
   "\\" encoded), the due keys, end 0|1; through a temp file and rename, 0600. 0 = written */
static int bcl_pending(const char *path, const bc_snap *now, const bc_diffs *due, int end, const char *title, const char *body)
{
    char tmp[4200];
    int fd;
    FILE *f;
    if (snprintf(tmp, sizeof tmp, "%s.XXXXXX", path) >= (int)sizeof tmp || (fd = mkstemp(tmp)) < 0) return -1;
    if (fchmod(fd, 0600) || !(f = fdopen(fd, "w"))) { close(fd); unlink(tmp); return -1; }
    fprintf(f, "boot_id %s\ntitle ", now->boot_id);
    for (const char *p = title; *p; p++) fputc((unsigned char)*p < ' ' || *p == 0x7f ? ' ' : *p, f);
    fputs("\nbody ", f);
    for (const char *p = body; *p; p++) {
        if (*p == '\\') fputs("\\\\", f);
        else if (*p == '\n') fputs("\\n", f);
        else fputc((unsigned char)*p < ' ' || *p == 0x7f ? ' ' : *p, f);
    }
    fputc('\n', f);
    for (int i = 0; due && i < due->n; i++)
        if (due->d[i].key[0] && strspn(due->d[i].key, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") == strlen(due->d[i].key))
            fprintf(f, "due %s\n", due->d[i].key);
    fprintf(f, "end %d\n", end ? 1 : 0);
    if (fflush(f) || fsync(fileno(f)) || fclose(f)) { unlink(tmp); return -1; }
    if (rename(tmp, path)) { unlink(tmp); return -1; }
    return 0;
}

/* an absolute path to an executable regular file */
static int bcl_exe_ok(const char *path)
{
    struct stat st;
    return path && path[0] == '/' && stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, X_OK) == 0;
}

/* hand what is due to srs-gui (it shows it and marks it as told); srs-gui missing: the text here, exit 3, nothing marked,
   so the next login tries again. Returns only when srs-gui could not be started.
   Which srs-gui, first that starts: inside the AppImage (its runtime sets APPDIR and APPIMAGE; AppRun runs this program as
   $APPDIR/usr/bin/sysreport-search and leaves PATH as it was) its own $APPDIR/usr/bin/srs-gui; then the AppImage file
   itself, whose AppRun hands --boot-check-notify FILE to its srs-gui (a new mount: also when the first one is gone, as for
   the late watch after the login step ended); then srs-gui on PATH (a package). Tests set PATH, APPDIR and APPIMAGE */
static int bcl_hand(const char *cache, const char *name, const bc_snap *now, const bc_diffs *due, int end)
{
    char title[256], body[2048], p[4200];
    bc_notify_text(now, due, end, title, sizeof title, body, sizeof body);
    bc_redact(title, sizeof title);
    bc_redact(body, sizeof body);
    snprintf(p, sizeof p, "%s/%s", cache, name);
    if (bcl_pending(p, now, due, end, title, body)) {
        printf("%s\n%s\n", title, body);
        fprintf(stderr, "boot-check: the notification could not be handed to srs-gui (%s could not be written)\n", name);
        return 3;
    }
    fflush(stdout);
    fflush(stderr);
    {   /* AppRun execs the command line BEFORE its linuxdeploy hooks, so $APPDIR/usr/bin/srs-gui starts here without their
           GTK_PATH / GDK_PIXBUF_* / GSETTINGS_SCHEMA_DIR. That is safe: srs-gui --boot-check-notify opens no window and
           uses only GDBus and g_spawn (bootcheck_notify_gui.c), and its "Open Boot Check" starts $APPIMAGE, i.e. the full
           AppRun with its hooks */
        const char *ad = getenv("APPDIR"), *ai = getenv("APPIMAGE");
        char g[4200];
        if (ad && *ad && snprintf(g, sizeof g, "%s/usr/bin/srs-gui", ad) < (int)sizeof g && bcl_exe_ok(g))
            execl(g, "srs-gui", "--boot-check-notify", p, (char *)NULL);
        if (bcl_exe_ok(ai)) execl(ai, ai, "--boot-check-notify", p, (char *)NULL);
    }
    execlp("srs-gui", "srs-gui", "--boot-check-notify", p, (char *)NULL);
    {
        int er = errno;
        unlink(p);
        printf("%s\n%s\n", title, body);
        fprintf(stderr, "boot-check: srs-gui could not be started (%s): the notification was not shown\n", strerror(er));
    }
    return 3;
}

/* a test's number of seconds (SRS_TESTING=1 only): lo .. hi, else def */
static double bcl_test_s(const char *name, double def, double lo, double hi)
{
    const char *v = bcl_testing() ? getenv(name) : NULL;
    double d;
    if (!v || !*v) return def;
    d = opt_num(v);
    return d < lo ? lo : d > hi ? hi : d;
}

static void bcl_nap(double s)
{
    struct timespec t;
    if (s <= 0) return;
    t.tv_sec = (time_t)s;
    t.tv_nsec = (long)((s - (double)t.tv_sec) * 1e9);
    while (nanosleep(&t, &t) && errno == EINTR) {}
}

/* the late watch (a detached grandchild of the login step, stdio on /dev/null so its errors are dropped; it holds the login
   lock through the inherited descriptor): every 30 s, for up
   to BC_LATE_MAX_S, look for srs-root's boot data of this start-up; when it comes, store it and hand over only the boot
   items (and the ending) that are due. Idle priority; no terminal. Test (SRS_TESTING=1): SRS_TEST_BOOTCHECK_LATE_S (the
   limit), SRS_TEST_BOOTCHECK_LATE_STEP_S (the time between looks), SRS_TEST_BOOTCHECK_LATE_PIDFILE (its PID, so a test
   can wait for it) */
static int bcl_late(const char *cache, const char *id, const char *root_cache)
{
    double max = bcl_test_s("SRS_TEST_BOOTCHECK_LATE_S", BC_LATE_MAX_S, 0, BC_LATE_MAX_S);
    double step = bcl_test_s("SRS_TEST_BOOTCHECK_LATE_STEP_S", 30, 0.05, 30), el = 0;
    struct timespec t0, t1;
    char why[300];
    bc_snap *s = calloc(1, sizeof *s), *good = calloc(1, sizeof *good);
    bc_diffs *vs = calloc(1, sizeof *vs), *due = calloc(1, sizeof *due);
    be_result *e = calloc(1, sizeof *e);
    bc_opts op;
    if (!s || !good || !vs || !due || !e) return 2;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    while (el < max) {
        bcl_nap(max - el < step ? max - el : step);
        clock_gettime(CLOCK_MONOTONIC, &t1);
        el = (double)(t1.tv_sec - t0.tv_sec) + (double)(t1.tv_nsec - t0.tv_nsec) / 1e9;
        memset(s, 0, sizeof *s);
        s->format = BC_FORMAT;
        snprintf(s->boot_id, sizeof s->boot_id, "%s", id);
        bc_collect_root(root_cache, s);
        if (!(s->parts & BC_PART_ROOT)) continue;
        {
            bc_snap *st = calloc(1, sizeof *st);
            if (st && (bc_snap_for_boot(id, st) || !(st->parts & BC_PART_END)) && be_from_root(root_cache, e) == 0) {
                s->end = *e;
                s->parts |= BC_PART_END;
            }
            free(st);
        }
        if (bc_update(s, BC_PART_ROOT | BC_PART_END, why, sizeof why) < 0) return 2;
        bc_opts_load(&op);
        if (bc_good(good) == 0) bc_compare(good, s, vs);
        bc_due(s, vs, &op, due);
        {   /* only the boot items: the login step handed over the rest already */
            int k = 0;
            for (int i = 0; i < due->n; i++) {
                const bc_item *it = bc_snap_get(s, due->d[i].key), *g = bc_snap_get(good, due->d[i].key);
                int part = it ? it->part : g ? g->part : 0;
                if (part == BC_PART_ROOT) due->d[k++] = due->d[i];
            }
            due->n = k;
        }
        {
            int end = bc_end_due(s, &op);
            if (!due->n && !end) return 0;
            return bcl_hand(cache, "notify-pending-late.txt", s, due, end);
        }
    }
    return 0;
}

static void bcl_late_start(const char *cache, const char *id, const char *root_cache)
{
    pid_t pid;
    fflush(stdout);
    fflush(stderr);
    /* Two forks: the middle one ends at once and is reaped here, so the watch is nobody's child (srs-gui, exec'd next in
       this process, never reaps it) and leaves no zombie. It keeps the login lock (the shared open file). */
    if ((pid = fork()) < 0) return;   /* (fork failed: no late watch; the next login reads it) */
    if (pid > 0) { while (waitpid(pid, NULL, 0) < 0 && errno == EINTR) {} return; }
    setsid();
    if (fork() != 0) _exit(0);   /* the middle one (a failed second fork: no late watch) */
    {   /* nothing of the caller's: a caller that reads our output (2>&1 | ...) is not kept waiting for 15 minutes */
        int fd = open("/dev/null", O_RDWR | O_CLOEXEC);
        if (fd >= 0) { dup2(fd, 0); dup2(fd, 1); dup2(fd, 2); if (fd > 2) close(fd); }
    }
    if (setpriority(PRIO_PROCESS, 0, 19)) {}
#ifdef SYS_ioprio_set
    syscall(SYS_ioprio_set, 1 /* IOPRIO_WHO_PROCESS */, 0, 3 << 13 /* IOPRIO_CLASS_IDLE */);
#endif
    {
        const char *pf = bcl_testing() ? getenv("SRS_TEST_BOOTCHECK_LATE_PIDFILE") : NULL;
        FILE *f = pf && pf[0] == '/' ? fopen(pf, "w") : NULL;
        if (f) { fprintf(f, "%d\n", (int)getpid()); fclose(f); }
    }
    _exit(bcl_late(cache, id, root_cache));
}

static int bcl_notify(const char *cache, const char *data, const char *id, const char *root_cache)
{
    char lp[4200], why[300];
    int fd, parts, end, rc = 2;
    bc_snap *now = calloc(1, sizeof *now), *st = calloc(1, sizeof *st), *good = calloc(1, sizeof *good);
    bc_diffs *vs = calloc(1, sizeof *vs), *due = calloc(1, sizeof *due);
    bc_opts op;
    if (!now || !st || !good || !vs || !due) { fprintf(stderr, "boot-check: out of memory\n"); goto out; }
    snprintf(lp, sizeof lp, "%s/login.lock", data);
    if ((fd = open(lp, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600)) < 0) {
        fprintf(stderr, "boot-check: the login lock could not be opened (%s)\n", strerror(errno));
        goto out;
    }
    if (flock(fd, LOCK_EX | LOCK_NB)) {
        int e = errno;
        close(fd);
        if (e == EWOULDBLOCK || e == EAGAIN) { rc = 0; goto out; }   /* another login step is at work: it tells */
        fprintf(stderr, "boot-check: the login lock could not be taken (%s)\n", strerror(e));
        goto out;
    }
    if (bc_snap_for_boot(id, st) || !(st->parts & BC_PART_USER)) bc_settle(BC_SETTLE_MAX_S, why, sizeof why);
    if ((parts = bcl_gather(now, id, root_cache, 1, why, sizeof why)) < 0) {
        fprintf(stderr, "boot-check: %s\n", why);
        goto out;
    }
    bc_opts_load(&op);
    if (bc_good(good) == 0) bc_compare(good, now, vs);
    bc_due(now, vs, &op, due);
    end = bc_end_due(now, &op);
    if (!(parts & BC_PART_ROOT)) bcl_late_start(cache, id, root_cache);
    rc = due->n || end ? bcl_hand(cache, "notify-pending.txt", now, due, end) : 0;
out:
    free(now); free(st); free(good); free(vs); free(due);
    return rc;   /* (the login lock is let go at exit; the late watch keeps its own copy) */
}

/* --keep KEY,...: keep just those changes in the good settings. A key that is not a Boot Check item: exit 2; a key with
   nothing to keep (not different, not readable now, a part the good settings do not have): a plain sentence */
static int bcl_keep(FILE *out, const char *list, const bc_snap *now, const bc_snap *good, int have_good)
{
    char buf[2048], *save = NULL;
    const char *keys[64];
    int nk = 0;
    snprintf(buf, sizeof buf, "%s", list);
    for (char *k = strtok_r(buf, ",", &save); k; k = strtok_r(NULL, ",", &save)) {
        while (*k == ' ') k++;
        size_t l = strlen(k);
        while (l && k[l - 1] == ' ') k[--l] = 0;
        if (!l) continue;
        if (l >= BC_KEY || strspn(k, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-") != l || bc_kind_of(k) < 0) {
            fprintf(stderr, "boot-check: --keep: '%s' is not a Boot Check item (the keys are the \"key\" values of --json)\n%s\n", k, bcl_use);
            return 2;
        }
        if (nk < 64) keys[nk++] = k;
    }
    if (!nk) { fprintf(stderr, "boot-check: --keep needs at least one key\n%s\n", bcl_use); return 2; }
    if (!have_good) { fprintf(stderr, "boot-check: there are no good settings yet to keep a change in: mark them first (--accept)\n"); return 2; }
    char *msg = malloc(8192);
    if (!msg) { fprintf(stderr, "boot-check: out of memory\n"); return 2; }
    int r = bc_keep_say(now, good, keys, nk, msg, 8192);   /* the sentences shared with srs-gui's Keep */
    fputs(msg, out);
    free(msg);
    if (r == -2) { fprintf(stderr, "boot-check: out of memory\n"); return 2; }
    if (r) { fprintf(stderr, "boot-check: the good settings could not be saved\n"); return 2; }
    return 0;
}

static int cmd_bootcheck(int argc, char **argv)
{
    int json = 0, accept = 0, notify = 0, rc = 2, parts, user;
    const char *keep = NULL;
    char cache[4096], data[4096], id[33], rcache[4200], why[300];
    bc_snap *now = NULL, *good = NULL, *prev = NULL;
    bc_diffs *d = NULL;
    bc_opts op;
    for (int i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(bcl_use); return 0; }
        if (!strcmp(a, "--json")) json = 1;
        else if (!strcmp(a, "--accept")) accept = 1;
        else if (!strcmp(a, "--notify")) notify = 1;
        else if (!strcmp(a, "--keep") && i + 1 < argc) keep = argv[++i];
        else if (!strncmp(a, "--keep=", 7)) keep = a + 7;
        else { fprintf(stderr, "boot-check: unknown or incomplete option '%s'\n%s\n", a, bcl_use); return 2; }
    }
    if (notify && (json || accept || keep)) { fprintf(stderr, "boot-check: --notify goes alone (it is the login step)\n%s\n", bcl_use); return 2; }
    if (accept && keep) { fprintf(stderr, "boot-check: --accept and --keep do not go together (--accept keeps everything)\n%s\n", bcl_use); return 2; }
    if (bcl_state_dirs(cache, sizeof cache, data, sizeof data)) {
        fprintf(stderr, "boot-check: Boot Check's folders (~/.cache/srs/boot-check, ~/.local/share/srs/boot-check) could not be made\n");
        return 2;
    }
    if (bc_boot_id(id)) { fprintf(stderr, "boot-check: this start-up's ID could not be read\n"); return 2; }
    bc_root_cache(rcache, sizeof rcache);
    if (notify) return bcl_notify(cache, data, id, rcache);

    now = calloc(1, sizeof *now); good = calloc(1, sizeof *good); prev = calloc(1, sizeof *prev); d = calloc(1, sizeof *d);
    if (!now || !good || !prev || !d) { fprintf(stderr, "boot-check: out of memory\n"); goto out; }
    user = !bc_login_running();
    if ((parts = bcl_gather(now, id, rcache, user, why, sizeof why)) < 0) { fprintf(stderr, "boot-check: %s\n", why); goto out; }
    bc_opts_load(&op);
    int have_good = bc_good(good) == 0;
    if (accept) {
        char msg[300];
        if (bc_accept_say(now, msg, sizeof msg)) { fprintf(stderr, "boot-check: %s\n", msg); goto out; }   /* (refused: an ending alone) */
        fprintf(json ? stderr : stdout, "%s\n", msg);
        have_good = bc_good(good) == 0;
    }
    if (keep) {
        int k = bcl_keep(json ? stderr : stdout, keep, now, good, have_good);
        if (k) { rc = k; goto out; }
        have_good = bc_good(good) == 0;
    }
    {
        char notes[1200];
        bc_parts_notes(now, user, accept, "Run --accept again", notes, sizeof notes);
        fputs(notes, json ? stderr : stdout);
    }
    int havep = bc_prev(now, prev) == 0;
    if (json) bc_json(stdout, now, have_good ? good : NULL, havep ? prev : NULL);
    else {
        srs_out o;
        so_text_init(&o, stdout);
        bc_render(&o, now, have_good ? good : NULL, havep ? prev : NULL, &op);
    }
    if (have_good) bc_compare(good, now, d);
    rc = (have_good && bc_worth(d, &op)) || be_notifies(&now->end, op.notify_clean) ? 1 : 0;
out:
    free(now); free(good); free(prev); free(d);
    return rc;
}

/* ---- explain (SRS 3.1, "Problems and errors"): the PC's warnings and errors, explained; or explain given lines ----
   Read only. Its output is redacted by default (log lines carry host names, serials, addresses and the user's name),
   like a saved report: --no-redact keeps them. Exit: 0 = done (a list) or at least one line explained; 3 = only lines
   SRS does not know yet; 1 = no log could be read / the --data list does not load; 2 = usage. */
#include "explain.h"

static const char *const ex_usage =
    "usage: sysreport-search explain [--boot | --prev-boot | --since 24h|7d] [--kernel | --services] [--all] [--json]\n"
    "       sysreport-search explain --line TEXT [--line TEXT ...] [--json]     (--line - reads lines from standard input)\n"
    "       sysreport-search explain --entries [--json]\n"
    "  The PC's warnings and errors (the kernel log and the system journal), repeats grouped, each one marked as\n"
    "  explained (with its level) or unknown; --line explains one line (from this PC or any other) in plain words:\n"
    "  what it means, does it matter, detail, what you can do, which device, words used and sources.\n"
    "  --boot (default) this start-up, --prev-boot the one before, --since 24h / 7d; --kernel or --services only;\n"
    "  --all also shows lines known to be harmless; --entries lists the explanations SRS has; --data DIR uses the\n"
    "  entries in DIR/*.txt instead of the built-in list (to try a new entry). Read only. Identifiers are removed\n"
    "  (host name, serials, MAC and IP addresses, your user name) unless --no-redact is given.\n"
    "  Exit status: 0 done / a line explained, 3 no line explained, 1 nothing could be read, 2 usage.";

static void ex_red(char *s)   /* SRS's redaction and this page's extra masking, when redacting */
{
    char *r;
    if (!srs_redact || !s) return;
    if ((r = srs_redact_text(s))) { snprintf(s, strlen(s) + 1, "%s", r); free(r); }
    else if (errno == ENOMEM) { size_t i; for (i = 0; s[i]; i++) if (s[i] != '\n') s[i] = 'X'; return; }   /* not checked: all masked */
    ex_redact_more(s);
}

static const char *ex_when(long long t, char *b, size_t n)
{
    time_t tt = (time_t)t;
    struct tm tm;
    if (!t || !localtime_r(&tt, &tm)) { snprintf(b, n, "-"); return b; }
    strftime(b, n, "%b %d %H:%M:%S", &tm);
    return b;
}

/* a paragraph wrapped at 100 columns: first line after lead, the rest under indent */
static void ex_wrap(const char *lead, const char *indent, const char *t)
{
    size_t col = strlen(lead), il = strlen(indent);
    int fresh = 1;   /* at the start of a line: no space before the word */
    fputs(lead, stdout);
    while (*t == ' ') t++;
    while (*t) {
        size_t w = strcspn(t, " ");
        if (!fresh && col + 1 + w > 100) { printf("\n%s", indent); col = il; fresh = 1; }
        if (!fresh) { putchar(' '); col++; }
        fwrite(t, 1, w, stdout);
        col += w;
        fresh = 0;
        t += w;
        while (*t == ' ') t++;
    }
    putchar('\n');
}

static void ex_cli_emit(void *ctx, int kind, int n, const char *text)
{
    char b[4000], lead[16];
    (void)ctx;
    snprintf(b, sizeof b, "%s", text);
    if (kind != EX_K_SOURCE && kind != EX_K_HEAD) ex_red(b);
    switch (kind) {
    case EX_K_HEAD: printf("\n  %s\n", b); break;
    case EX_K_ITEM: snprintf(lead, sizeof lead, "    %d. ", n); ex_wrap(lead, "       ", b); break;
    case EX_K_WORD: case EX_K_SOURCE: ex_wrap("    - ", "      ", b); break;
    case EX_K_NOTE: putchar('\n'); strncat(b, ")", sizeof b - strlen(b) - 1); ex_wrap("  (", "   ", b); break;
    default: ex_wrap("    ", "    ", b); break;
    }
}

static void ex_json_entry(const ex_set *set, int k, char parts[][EX_PARTLEN], const ex_device *dev)
{
    const ex_entry *e = &set->e[k];
    char b[4000];
    int i;
    printf("{\"id\":"); srs_json_str(stdout, e->id);
    printf(",\"level\":\"%s\",\"level_words\":", ex_level_key(e->level)); srs_json_str(stdout, ex_level_word(e->level));
    printf(",\"checked\":%s", e->checked ? "true" : "false");
    ex_fill(e, parts, e->plain, b, sizeof b); ex_red(b); printf(",\"plain\":"); srs_json_str(stdout, b);
    ex_fill(e, parts, e->matters, b, sizeof b); ex_red(b); printf(",\"matters\":"); srs_json_str(stdout, b);
    ex_fill(e, parts, e->detail, b, sizeof b); ex_red(b); printf(",\"detail\":"); srs_json_str(stdout, b);
    printf(",\"do\":[");
    for (i = 0; i < e->ntodo; i++) { ex_fill(e, parts, e->todo[i], b, sizeof b); ex_red(b); printf("%s", i ? "," : ""); srs_json_str(stdout, b); }
    printf("],\"device\":");
    if (dev && dev->kind[0]) {
        char w[200], nw[200];
        snprintf(w, sizeof w, "%s", dev->what); ex_red(w);
        snprintf(nw, sizeof nw, "%s", dev->now); ex_red(nw);
        printf("{\"kind\":"); srs_json_str(stdout, dev->kind);
        printf(",\"item\":"); srs_json_str(stdout, dev->item);
        printf(",\"what\":"); srs_json_str(stdout, w);
        printf(",\"now\":"); srs_json_str(stdout, nw);
        printf("}");
    } else printf("null");
    printf(",\"words\":[");
    for (i = 0; i < e->nwords; i++) {
        const char *eq = strstr(e->words[i], " = ");
        snprintf(b, sizeof b, "%.*s", (int)(eq - e->words[i]), e->words[i]);
        printf("%s{\"term\":", i ? "," : ""); srs_json_str(stdout, b);
        printf(",\"meaning\":"); srs_json_str(stdout, eq + 3); printf("}");
    }
    printf("],\"sources\":[");
    for (i = 0; i < e->nsources; i++) { printf("%s", i ? "," : ""); srs_json_str(stdout, e->sources[i]); }
    printf("]}");
}

/* one line: text and JSON. 1 = explained */
static int ex_cli_line(const ex_set *set, const char *line, int json, int nth)
{
    char msg[EX_MAXLINE], parts[EX_MAXPARTS][EX_PARTLEN], shown[EX_MAXLINE + 8];
    int org, k;
    ex_device dev;
    ex_clean(line, msg, sizeof msg, &org);
    k = msg[0] ? ex_match(set, msg, org, parts) : -1;
    if (k >= 0 && !ex_device_of(&set->e[k], parts, &dev)) memset(&dev, 0, sizeof dev);
    snprintf(shown, sizeof shown, "%s", msg);
    ex_red(shown);
    if (json) {
        printf("%s{\"message\":", nth ? "," : "");
        srs_json_str(stdout, shown);
        printf(",\"explained\":%s,\"entry\":", k >= 0 ? "true" : "false");
        if (k >= 0) ex_json_entry(set, k, parts, &dev); else printf("null");
        printf("}");
    } else {
        printf("%s%s\n", nth ? "\n----------------------------------------\n" : "", shown[0] ? shown : "(an empty line)");
        if (k >= 0) {
            printf("  Explained: %s [%s]\n", ex_level_word(set->e[k].level), set->e[k].id);
            ex_explain(set, k, parts, &dev, ex_cli_emit, NULL);
        } else
            printf("  SRS does not know this line yet. To suggest an explanation, open an issue with the \"Suggest an\n"
                   "  explanation\" form at https://github.com/eugenesflanagin-spec/srs-sysinfo/issues (copy the line from\n"
                   "  here: identifiers are already removed).\n");
    }
    return k >= 0;
}

static int cmd_explain(int argc, char **argv)
{
    int i, json = 0, all = 0, period = EX_P_BOOT, which = EX_W_BOTH, entries = 0, nperiod = 0, nwhich = 0;
    const char *data = NULL;
    char **lines = NULL;
    int nlines = 0, rc = 0;
    ex_set own = { 0 };
    const ex_set *set;
    char err[400];
    for (i = 2; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "-h") || !strcmp(a, "--help")) { puts(ex_usage); free(lines); return 0; }
        else if (!strcmp(a, "--json") || !strcmp(a, "-J")) json = 1;
        else if (!strcmp(a, "--all")) all = 1;
        else if (!strcmp(a, "--entries")) entries = 1;
        else if (!strcmp(a, "--boot")) { period = EX_P_BOOT; nperiod++; }
        else if (!strcmp(a, "--prev-boot")) { period = EX_P_PREV; nperiod++; }
        else if (!strcmp(a, "--since") && i + 1 < argc) {
            const char *v = argv[++i];
            if (!strcmp(v, "24h")) period = EX_P_24H;
            else if (!strcmp(v, "7d")) period = EX_P_7D;
            else { fprintf(stderr, "explain: --since takes 24h or 7d\n%s\n", ex_usage); free(lines); return 2; }
            nperiod++;
        }
        else if (!strcmp(a, "--kernel")) { which = EX_W_KERNEL; nwhich++; }
        else if (!strcmp(a, "--services")) { which = EX_W_SERVICES; nwhich++; }
        else if (!strcmp(a, "--data") && i + 1 < argc) data = argv[++i];
        else if (!strcmp(a, "--line") && i + 1 < argc) {
            char **x = realloc(lines, sizeof *lines * (size_t)(nlines + 1));
            if (!x) { free(lines); return 1; }
            lines = x;
            lines[nlines++] = argv[++i];
        } else { fprintf(stderr, "explain: unknown or incomplete option '%s'\n%s\n", a, ex_usage); free(lines); return 2; }
    }
    if (nperiod > 1 || nwhich > 1 || (entries && (nlines || nperiod || nwhich || all)) || (nlines && (nperiod || nwhich || all))) {
        fprintf(stderr, "explain: these options do not go together\n%s\n", ex_usage);
        free(lines);
        return 2;
    }
    if (data) {
        if (ex_load_dir(&own, data, err, sizeof err)) { fprintf(stderr, "explain: %s\n", err); ex_free(&own); free(lines); return 1; }
        if (ex_check(&own, NULL, 0)) {
            char out[4000];
            ex_check(&own, out, sizeof out);
            fprintf(stderr, "explain: the entries in %s do not pass the list's checks:\n%s", data, out);
        }
        set = &own;
    } else if (!(set = ex_builtin(err, sizeof err))) { fprintf(stderr, "explain: the built-in list does not load: %s\n", err); free(lines); return 1; }

    if (entries) {
        if (json) printf("{\"format\":\"srs-explain-entries\",\"version\":1,\"entries\":[");
        for (i = 0; i < set->n; i++) {
            const ex_entry *e = &set->e[i];
            if (json) {
                printf("%s{\"id\":", i ? "," : ""); srs_json_str(stdout, e->id);
                printf(",\"level\":\"%s\",\"source\":\"%s\",\"checked\":%s,\"file\":", ex_level_key(e->level),
                       e->source == EX_FROM_KERNEL ? "kernel" : e->source == EX_FROM_JOURNAL ? "journal" : "any", e->checked ? "true" : "false");
                srs_json_str(stdout, e->file);
                printf(",\"sample\":"); srs_json_str(stdout, e->samples[0]); printf("}");
            } else printf("%-30s %-13s %-8s %-4s %s\n", e->id, ex_level_word(e->level), e->source == EX_FROM_KERNEL ? "kernel" : e->source == EX_FROM_JOURNAL ? "journal" : "any",
                          e->checked ? "yes" : "no", e->samples[0]);
        }
        if (json) printf("]}\n"); else printf("%d explanations (columns: id, level, where the line is printed, source-checked, sample)\n", set->n);
        ex_free(&own);
        return 0;
    }

    if (nlines) {
        int explained = 0, n = 0;
        if (json) printf("{\"format\":\"srs-explain-lines\",\"version\":1,\"redacted\":%s,\"lines\":[", srs_redact ? "true" : "false");
        else if (srs_redact) printf("(Identifiers removed: host name, serials, MAC and IP addresses, your user name. --no-redact keeps them.)\n\n");
        for (i = 0; i < nlines; i++) {
            if (!strcmp(lines[i], "-")) {   /* up to 200 lines from standard input */
                char b[8192];
                while (n < 200 && fgets(b, sizeof b, stdin)) {
                    if (strspn(b, " \t\r\n") == strlen(b)) continue;
                    explained += ex_cli_line(set, b, json, n++);
                }
            } else explained += ex_cli_line(set, lines[i], json, n++);
        }
        if (json) printf("],\"explained\":%d,\"unknown\":%d}\n", explained, n - explained);
        free(lines);
        ex_free(&own);
        return explained ? 0 : 3;
    }

    {
        ex_report r;
        char when1[40], when2[40];
        ex_collect(set, period, which, all, &r);
        if (json) {
            printf("{\"format\":\"srs-explain\",\"version\":1,\"period\":\"%s\",\"which\":\"%s\",\"redacted\":%s,\"read_from\":{\"kernel\":",
                   period == EX_P_BOOT ? "boot" : period == EX_P_PREV ? "prev-boot" : period == EX_P_24H ? "24h" : "7d",
                   which == EX_W_KERNEL ? "kernel" : which == EX_W_SERVICES ? "services" : "both", srs_redact ? "true" : "false");
            if (r.kernel_src[0]) srs_json_str(stdout, r.kernel_src); else printf("null");
            printf(",\"journal\":");
            if (r.journal_src[0]) srs_json_str(stdout, r.journal_src); else printf("null");
            printf("},\"note\":"); srs_json_str(stdout, r.note);
            printf(",\"lines_read\":%d,\"hidden_harmless\":%d,\"groups\":[", r.lines, r.hidden_harmless);
            for (i = 0; i < r.n; i++) {
                const ex_group *g = &r.g[i];
                char m[EX_MAXLINE], u[64];
                snprintf(m, sizeof m, "%s", g->msg); ex_red(m);
                snprintf(u, sizeof u, "%s", g->unit); ex_red(u);
                printf("%s{\"level\":\"%s\",\"entry\":", i ? "," : "", g->entry >= 0 ? ex_level_key(set->e[g->entry].level) : "unknown");
                if (g->entry >= 0) srs_json_str(stdout, set->e[g->entry].id); else printf("null");
                printf(",\"priority\":\"%s\",\"count\":%d,\"first\":%lld,\"last\":%lld,\"origin\":\"%s\",\"unit\":", ex_prio_word(g->prio), g->count, g->first, g->last,
                       g->origin == EX_FROM_KERNEL ? "kernel" : "service");
                srs_json_str(stdout, u);
                printf(",\"line\":"); srs_json_str(stdout, m); printf("}");
            }
            printf("]}\n");
        } else {
            printf("Problems and errors - %s, %s\n", ex_period_word(period), which == EX_W_KERNEL ? "kernel only" : which == EX_W_SERVICES ? "services only" : "kernel and services");
            printf("Read from: %s%s%s\n", r.kernel_src[0] ? r.kernel_src : "", r.kernel_src[0] && r.journal_src[0] ? "; " : "",
                   r.journal_src[0] ? r.journal_src : r.kernel_src[0] ? "" : "nothing");
            if (r.note[0]) printf("Note: %s\n", r.note);
            if (srs_redact) printf("Identifiers removed (host name, serials, MAC and IP addresses, your user name); --no-redact keeps them.\n");
            if (r.hidden_harmless) printf("%d line%s known to be harmless hidden (--all shows them).\n", r.hidden_harmless, r.hidden_harmless == 1 ? "" : "s");
            printf("\n");
            if (!r.n) printf("No warnings or errors found.\n");
            else {
                printf("%-17s %5s  %-15s  %-15s  %-16s %s\n", "Level", "Count", "First", "Last", "From", "Line");
                for (i = 0; i < r.n; i++) {
                    const ex_group *g = &r.g[i];
                    char m[EX_MAXLINE], u[64], lv[40];
                    snprintf(m, sizeof m, "%s", g->msg); ex_red(m);
                    snprintf(u, sizeof u, "%s", g->unit); ex_red(u);
                    if (g->entry >= 0) snprintf(lv, sizeof lv, "%s", ex_level_word(set->e[g->entry].level));
                    else snprintf(lv, sizeof lv, "Unknown (%s)", ex_prio_word(g->prio));
                    printf("%-17s %5d  %-15s  %-15s  %-16.16s %s\n", lv, g->count, ex_when(g->first, when1, sizeof when1), ex_when(g->last, when2, sizeof when2), u, m);
                }
                printf("\nExplain one: sysreport-search explain --line \"<the line>\"\n");
            }
        }
        rc = !r.kernel_src[0] && !r.journal_src[0] ? 1 : 0;
        ex_report_free(&r);
    }
    free(lines);
    ex_free(&own);
    return rc;
}

#endif

/* the first line of --version (also the window's Report a Problem dialog and its Copy version) */
void srs_version_line(char *buf, size_t n)
{
    snprintf(buf, n, "sysreport-search %s (%s)", SRS_VERSION, plat_build_info());
}

int srs_cli_main(int argc, char **argv)
{
    opts o;
    const char *cmd;
    int redact_opt = -1;   /* -1 = neither --redact nor --no-redact given */
    memset(&o, 0, sizeof o);
    o.max = 20;
    o.color = "auto";
    o.mode = "tree";
    {   /* --redact / --no-redact may appear anywhere (SIV-style "-save=..." is a single argument). 3.0 (owner): a saved
           report is redacted unless --no-redact is given; --redact also masks the other commands' section output */
        int i, j;
        for (i = j = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--redact") || !strcmp(argv[i], "--no-redact")) {
                int want = argv[i][2] == 'r';
                if (redact_opt >= 0 && redact_opt != want) return usage_error("--redact and --no-redact do not go together");
                redact_opt = want;
#ifdef SRS_HAVE_SECTIONS
                srs_redact = want;
#endif
                continue;
            }
            argv[j++] = argv[i];
        }
        argc = j;
        argv[argc] = NULL;
    }
    if (argc < 2) return usage_error("the following arguments are required: cmd");
    cmd = argv[1];
#ifdef SRS_HAVE_SECTIONS
    /* SIV syntax: -SAVE[=<item>[<item>]...][=<filename>]  (filename STDOUT = console) */
    if (!strncasecmp(cmd, "-save", 5) && (cmd[5] == 0 || cmd[5] == '=')) {
        const char *a = cmd[5] ? cmd + 6 : "", *items = NULL, *file = "STDOUT";
        char ibuf[8192];
        if (*a == '[') {
            const char *eq = strstr(a, "]=");
            if (eq) { snprintf(ibuf, sizeof ibuf, "%.*s", (int)(eq - a + 1), a); file = eq + 2; }
            else snprintf(ibuf, sizeof ibuf, "%s", a);
            items = ibuf;
        } else if (*a) {
            file = a;
        }
        srs_redact = redact_opt != 0;   /* 3.0 (owner): redacted by default; --no-redact keeps the identifiers */
        return srs_save(items, file);
    }
#ifdef __linux__
    if (!strcmp(cmd, "--memtest-engine")) return mtk_engine_main(argc, argv);   /* the Memory Test's engine child (stdin/stdout pipes) */
    {   /* the commands that load the PC: one at a time across SRS processes (bench.lock, see bench.h) */
        static const char *const load[] = { "burn", "bench", "ipi", "latency", "pi", "crypto", "prime", "cachemem", "storage",
                                            "os-latency", "compute", "work", "net", "gpu", "gpu-burn", "gpu-compare", NULL };
        int k, is_load = 0, help = 0, yes = 0, rc;
        for (k = 0; load[k]; k++) if (!strcmp(cmd, load[k])) is_load = 1;
        for (k = 2; k < argc; k++) {
            if (!strcmp(argv[k], "--yes") || !strcmp(argv[k], "-y")) yes = 1;
        }
        /* help starts no load, but only as the command's sole argument: a "--help" that is an option's value must not skip the gate */
        help = argc == 3 && (!strcmp(argv[2], "-h") || !strcmp(argv[2], "--help"));
        if (is_load && !help) {
            char who[100], what[300];
            int pid = 0;
            if (!(argc == 3 && (!strcmp(cmd, "gpu") || !strcmp(cmd, "gpu-burn")) && !strcmp(argv[2], "--list")) && lg_blocked(!strcmp(cmd, "burn") ? LG_STRESS : !strncmp(cmd, "gpu", 3) ? LG_GPU : LG_BENCH, what, sizeof what)) {   /* 4.0: not beside a heavy load */
                fprintf(stderr, "%s: not started - %s\n", cmd, what);
                return 2;
            }
            if (bench_lock_other(who, sizeof who, &pid)) {
                snprintf(what, sizeof what, "another SRS benchmark (%s, PID %d) is running; two loads at once skew each other's results.", who, pid);
                if (yes) fprintf(stderr, "%s: warning - %s Starting anyway (--yes).\n", cmd, what);
                else if (!ask_start(cmd, what)) return 2;
            }
            bench_lock_take(cmd);
            if (!strcmp(cmd, "burn")) rc = cmd_burn(argc, argv);
            else if (!strcmp(cmd, "bench") || !strcmp(cmd, "ipi") || !strcmp(cmd, "latency")) rc = cmd_bench(argc, argv);
            else if (!strcmp(cmd, "pi") || !strcmp(cmd, "crypto") || !strcmp(cmd, "prime")) rc = cmd_bench2(argc, argv);
            else if (!strcmp(cmd, "cachemem")) rc = cmd_cachemem(argc, argv);
            else if (!strcmp(cmd, "storage")) rc = cmd_storage(argc, argv);
            else if (!strcmp(cmd, "os-latency")) rc = cmd_os_latency(argc, argv);
            else if (!strcmp(cmd, "compute")) rc = cmd_compute(argc, argv);
            else if (!strcmp(cmd, "work")) rc = cmd_work(argc, argv);
            else if (!strcmp(cmd, "net")) rc = cmd_net(argc, argv);
            else if (!strcmp(cmd, "gpu")) rc = cmd_gpu(argc, argv);
            else if (!strcmp(cmd, "gpu-burn")) rc = cmd_gpu_burn(argc, argv);
            else rc = cmd_gpu_compare(argc, argv);
            bench_lock_release();
            return rc;
        }
    }
    if (!strcmp(cmd, "burn")) return cmd_burn(argc, argv);
    if (!strcmp(cmd, "cycle")) return cmd_cycle(argc, argv);
    if (!strcmp(cmd, "co-search")) return cmd_co_search(argc, argv);
    if (!strcmp(cmd, "memtest")) { srs_redact = redact_opt != 0; return cmd_memtest(argc, argv); }   /* the saved report is redacted unless --no-redact */
    if (!strcmp(cmd, "bench") || !strcmp(cmd, "ipi") || !strcmp(cmd, "latency")) return cmd_bench(argc, argv);
    if (!strcmp(cmd, "pi") || !strcmp(cmd, "crypto") || !strcmp(cmd, "prime")) return cmd_bench2(argc, argv);
    if (!strcmp(cmd, "cachemem")) return cmd_cachemem(argc, argv);
    if (!strcmp(cmd, "storage")) return cmd_storage(argc, argv);
    if (!strcmp(cmd, "os-latency")) return cmd_os_latency(argc, argv);
    if (!strcmp(cmd, "compute")) return cmd_compute(argc, argv);
    if (!strcmp(cmd, "work")) return cmd_work(argc, argv);
    if (!strcmp(cmd, "net")) return cmd_net(argc, argv);
    if (!strcmp(cmd, "gpu")) return cmd_gpu(argc, argv);
    if (!strcmp(cmd, "gpu-burn")) return cmd_gpu_burn(argc, argv);
    if (!strcmp(cmd, "gpu-compare")) return cmd_gpu_compare(argc, argv);
    if (!strcmp(cmd, "gpu-tune") || !strcmp(cmd, "burner")) return cmd_gpu_tune(argc, argv);
    if (!strcmp(cmd, "cpu")) return cmd_cpu(argc, argv);   /* 4.0: cpu status | monitor | checks | mce */
    if (!strcmp(cmd, "cpu-tune")) return cmd_cpu_tune(argc, argv);
    if (!strcmp(cmd, "sensors")) return slog_cli(argc, argv);   /* 4.2.1: the timed CSV sensor log (sensor_log_src.c) */
    if (!strcmp(cmd, "cuda-toolkit")) return cmd_cuda_toolkit(argc, argv);
    if (!strcmp(cmd, "gpu-top") || !strcmp(cmd, "big-top")) return cmd_gpu_top(argc, argv);   /* big-top: the window's name since 2.5 */
    if (!strcmp(cmd, "ir")) return cmd_ir(argc, argv);
    if (!strcmp(cmd, "update-lists")) return cmd_update_lists(argc, argv);
    if (!strcmp(cmd, "explain")) {   /* 3.1: Problems and errors; redacted unless --no-redact, like a saved report */
        srs_redact = redact_opt != 0;
        return cmd_explain(argc, argv);
    }
    if (!strcmp(cmd, "resets")) return cmd_resets(argc, argv);   /* 4.2.1: Reset history, read only */
    if (!strcmp(cmd, "boot-check")) { srs_redact = redact_opt != 0; return cmd_bootcheck(argc, argv); }   /* 4.3: Boot Check; hidden identifiers unless --no-redact */
    if (!strcmp(cmd, "intel-imc-dump")) return mt_intel_dump(stdout);   /* srs-root only (root): Intel memory timings, read-only */
#endif
    if (!strcmp(cmd, "guide")) {
        const char *id = NULL;
        int i, dry = 0, ok;
        char msg[8000];
        for (i = 2; i < argc; i++) {
            if (!strcmp(argv[i], "--print")) dry = 1;
            else if (argv[i][0] == '-') return usage_error("guide [ITEM] [--print]");
            else id = argv[i];
        }
        if (id && !srs_section_find(id)) { fprintf(stderr, "guide: unknown item '%s' (see --list)\n", id); return 2; }
        ok = srs_guide_open(id, dry, msg, sizeof msg);
        if (dry && ok) printf("Item     %s\nSection  %s\nCommand  %s\n", id ? id : "(start)", srs_guide_anchor(id), msg);
        else if (*msg) fprintf(ok ? stdout : stderr, "%s\n", msg);
        return ok ? 0 : 1;
    }
    if (!strcmp(cmd, "--list")) {
        int i;
        static const char *bk[] = { "linux", "absent", "windows-only" };
        for (i = 0; i < srs_section_count(); i++) {
            const srs_item *s = srs_section_at(i);
            printf("%-20s %-9s %-13s %-8s %s%s\n", s->id, s->category, bk[s->bucket], s->group ? s->group : "",
                   s->title, s->fn ? "" : (s->bucket == B_LINUX ? "  [stub]" : ""));
        }
        return 0;
    }
#endif
    if (!strcmp(cmd, "-h") || !strcmp(cmd, "--help")) { fputs(USAGE, stdout); fputs("\n", stdout); fputs(HELP, stdout); return 0; }
    if (!strcmp(cmd, "--version")) { char v[400]; srs_version_line(v, sizeof v); printf("%s\nInspired by SIV64X (System Information Viewer) by Ray Hinchliffe, RH Software (rh-software.com),\nbuilt to improve on it; free for the Linux and open-source community.\nIndependent project, not affiliated with SIV or its author.\nSRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later).\nHome page: https://github.com/eugenesflanagin-spec/srs-sysinfo\n", v); return 0; }
    if (!strcmp(cmd, "--report-issue")) {   /* 4.2 C: where and how to report a problem; prints only, opens and sends nothing */
        char v[400];
        if (argc > 2) return usage_error("--report-issue takes no other arguments (it only prints; open the address yourself)");
        srs_version_line(v, sizeof v);
        printf("Report a problem with SRS: open this page in your web browser and choose a form (a bug, a wrong\n"
               "hardware value, or an explanation for a log line). Sending it needs a free GitHub account.\n\n"
               "  " SRS_ISSUES_URL "\n\n"
               "The form asks for your SRS version. Paste this line:\n\n"
               "  %s\n\n"
               "And, if you can, a saved report. By default it hides\n"
               "serial numbers, MAC addresses and your PC's name:\n\n"
               "  sysreport-search -save=srs-report.txt\n\n"
               "For a wrong hardware value, every item: sysreport-search '-save=[all]' --redact > srs-report.txt\n"
               "In the window: Menu -> Save Report..., with Menu -> Options -> Redact on (the default).\n"
               "IP addresses, Wi-Fi names and folder paths (which can hold your user name) are not\n"
               "hidden: check the file before you post it.\n\n"
               "SRS sends nothing itself: only what you type or paste into the form leaves this PC.\n", v);
        return 0;
    }
    if (strcmp(cmd, "id") && strcmp(cmd, "find") && strcmp(cmd, "devices")) {
        char m[200];
        snprintf(m, sizeof m, "argument cmd: invalid choice: '%s' (choose from 'id', 'find', 'devices')", cmd);
        return usage_error(m);
    }
    o.bus = !strcmp(cmd, "devices") ? "all" : "pci";
    if (parse(argc, argv, 2, &o)) return usage_error(o.err);
    if (!strcmp(cmd, "devices")) {
        if (!choice(o.bus, "pci", "usb", "all")) return usage_error("argument --bus: invalid choice");
        if (o.npos) return usage_error("unrecognized arguments");
        return cmd_devices(&o);
    }
    if (o.npos != 1) return usage_error(!strcmp(cmd, "id") ? "the following arguments are required: id"
                                                          : "the following arguments are required: pattern");
    if (!strcmp(cmd, "id")) {
        if (!choice(o.bus, "pci", "usb", NULL)) return usage_error("argument --bus: invalid choice");
        if (!choice(o.mode, "tree", "scan", "info")) return usage_error("argument --mode: invalid choice");
        return cmd_id(&o);
    }
    if (!choice(o.color, "auto", "always", "never")) return usage_error("argument --color: invalid choice");
    return cmd_find(&o);
}

#ifndef SRS_NO_MAIN
int main(int argc, char **argv) { return srs_cli_main(argc, argv); }
#endif
