# How the SIV64X specification was gathered

SIV (System Information Viewer) is freeware by Ray Hinchliffe, RH Software (https://rh-software.com).
SRS is an independent project and is not affiliated with RH Software. No SIV code was used, disassembled or decompiled.

## Original search-feature evidence

Source: the SIV64X 5.87 distribution (freeware, rh-software.com). Gathered 2026-10-15 by black-box means only:
the shipped data files, the batch files, and printable strings in `SIV64X.exe`
(`strings -n3` + `strings -n3 -el`, line numbers refer to that combined dump).
No disassembly/decompilation (SIV is closed freeware). Menu resources are not stored
as RT_MENU (`wrestool -x --type=menu` returns nothing) — SIV builds its menus at runtime
from the strings below.

SIV has **three separate search mechanisms**.

## 1. Device-ID lookup (`pcidevs.txt`, `usbdevs.txt`, `mondevs.txt`, `pnpdevs.txt`, …)

**Data format** — flat `KEY=Name` text, one header line, `;` comments:

```
= Date 2026-05-13 Version 273 Records 183,259        (pcidevs.txt line 1)
1002=ATI Technologies                                 line 1993
1002:7550=Radeon RX 9070 XT                           line 20246
1002:7550:C0==                                        line 20247   ("=" value = inherit parent name)
1002:7550:C2=Radeon RX 9070 GRE                       line 20248   (revision-specific name)
1002:7550:1025:1878:C0==                              line 20250
```

Key shapes counted across the file (hex digits → `h`):

| file | records | dominant key shapes |
|---|---|---|
| pcidevs.txt | 183,259 | `V:D:S:s` 122,773 · `V:D:S:s:RR` 29,450 · `V:D` 25,893 · `V` 3,328 · `V:D:RR` 1,815 |
| usbdevs.txt | 71,439 | `V:P` 45,443 · `V:P:RR` 19,132 · `V` 4,273 |
| mondevs.txt | 25,650 | EDID PnP IDs (`GSMhhhh`, …) |
| pnpdevs.txt | 9,019 | ACPI/PnP IDs — 0 out-of-order |

**Sorted for binary search.** Only 164 of 183,259 adjacent pairs in pcidevs.txt are
out of plain string order, and every one is the same pattern — the revision-only key
sorts before the subsystem keys of the same device:

```
1002:1114:E5  >  1002:1114:1019:A10B:C2      (lines 2003/2004)
0E11:A0F8:11  >  0E11:A0F8:0E11:A0F8         (lines 425/426)
```

i.e. a custom comparator, not corruption. The binary imports both halves of a
sort-then-binary-search design:

```
177101: qsort
177119: bsearch
```

**Fallback chain + result reporting** strings (around line 198872):

```
UNK%=Unknown Vendor
UNK%:0000=Unknown Device
:DID:OID:SID:RID          <- key segment order: device, OEM(subsys vendor), subsys ID, revision
:PID:RID:MID              <- USB: product, revision, ...
%s Matches
No Matches for %s
No Context for %s
   Hits
Matches	Vendor	Stock %s%s%s	Resolved %s%s%s
```

→ Lookup = most specific key first, falling back toward vendor; it reports what
matched, the stock (device-level) name and the resolved (most specific) name.

## 2. Text find (Software / Registry / BIOS-ID find, highlight)

```
181090: S/W &Find                       (menu item)
181961: &Find Port
210800: RegFind	[<]%-128s
221602: %s find in %s
221603: Searching %s for "%s"%s
221604: Failed to Crrate Worker Thread   (sic — find runs on a worker thread)
221605: Match String [%s] is Invalid     (pattern is validated before searching)
221606: Invalid Call - No worker Thread
221608: BID-FIND
221609: BIOS ID Find from %s
213956: &%s Matches                      (menu shows match count)
212567: %s	[Highlight Matches]	%s%s   (hot-key action)
220401: Colour Find Text                 (configurable highlight colour)
```

## 3. Port-name lookup (Ports panel, `etc\services`) — tri-state mode

```
246133:  Checked      	Tree Lookup mode	Do bsearch() of a %s B-Tree
         Indeterminate	Scan Lookup mode	Scan the %s file
         Unchecked    	Info Lookup mode	Use Windows GetNameInfo() API
208936: %s used %u thread%s, %s mode, found %u Port Names out of %s checked after %.3f seconds ...
```

The same three strategies (sorted bsearch / linear file scan / ask the OS) are what
`sysreport-search id --mode tree|scan|info` re-creates, over open data.

## Independent rebuild — `~/.local/bin/sysreport-search`

Now native C (`~/.local/src/sysreport-search/`): `sysreport-search` CLI and the `srs-gui` GTK3 GUI on
Linux, plus `SRS64X.exe` / `SRS32X.exe` Win32 images. The CLI output is byte-identical to the original
Python version (41/41 parity cases).

| SIV | sysreport-search / srs-gui |
|---|---|
| `pcidevs.txt`/`usbdevs.txt` (SIV's own DB — not reused) | `/usr/share/hwdata/pci.ids`, `usb.ids` flattened to `V`, `V:D`, `V:D:S:s` keys |
| qsort at load + bsearch | `qsort` at load + `bsearch` (tree mode) - the same libc pair SIV imports |
| Scan Lookup mode | `--mode scan` (linear re-read of the .ids file) |
| Info Lookup (OS API) | `--mode info` → `systemd-hwdb query pci:v…d…sv…sd…` |
| `:DID:OID:SID:RID` fallback | `V:D:S:s:RR → V:D:S:s → V:D:RR → V:D → V` |
| Matches / Vendor / Stock / Resolved | `devices` table: Matched / Vendor / Resolved + `[subsystem: …]` |
| Searching %s for "%s" / Match String Invalid / No Matches / Highlight | `find PATTERN` over the newest `~/sysreports/sysreport-*` |

Measured on this box (RX 9070 XT, XFX 1eae:8811 — not in pci.ids, so it falls back):
tree lookup 0.016–0.058 ms vs scan 29.6 ms vs hwdb 1.65 ms; 42,228 PCI records load in ~16 ms.
(Native C: tree 0.003 ms, scan ~2–26 ms, hwdb ~3–5 ms.)

## How SIV64X is built (header metadata only)

From `objdump -p`, the PE Rich header, and SIV's own Lookup panel (which prints
`SIV64X.exe  V5.87 Released 14-May-2026  WDK 6001.18000  V14.00 ... x64 APP 6.00 5.02`):

| Field | SIV64X.exe | SIV32X.exe | SRS64X.exe | SRS32X.exe |
|---|---|---|---|---|
| Format | PE32+ x64 | PE32 x86 | PE32+ x64 | PE32 x86 |
| Toolchain | WDK 6001.18000, cl 14.00 (Rich: build 50727 / 40310) | same | mingw-w64 GCC 16 | same |
| Language | C (64 C objects, 16 C++) + Win32 API | same | C + Win32 API | same |
| C runtime | system `msvcrt.dll` | `msvcrt.dll` | `msvcrt.dll` (`-mcrtdll=msvcrt-os`) | `msvcrt.dll` |
| Subsystem | GUI, OS 6.00, subsys 5.02 | GUI, subsys 5.00 | GUI, OS 6.00, subsys 5.02 | GUI, subsys 5.00 |
| ImageBase | 0x1000000 | 0x01000000 | 0x1000000 | 0x01000000 |
| Stack reserve / commit | 0x1800000 / 0x200000 | 0x1800000 / 0x200000 | same | same |
| DllCharacteristics | 0x8040 | 0x8140 | 0x8040 | 0x8140 |
| Images per source | 8 (32A/L/N/O/P/X, 64I/X) | | 5 (Linux x86-64/i686/aarch64 + Win x64/x86) | |

Not reproduced: `.rdata` merged into `.text` (GNU ld), the WDK compiler itself.

The **native Linux GUI** (`srs-gui`) is the same feature set on GTK3 with Linux equivalents
for the Windows-only APIs: sysfs for SetupAPI, systemd-hwdb for the OS name database,
`~/.config/srs/SRSDEF.ini` for the exe-side ini, GThread for the find worker thread.

## SIV's UI, observed under wine (screenshots, no code inspection)

A main text panel with coloured label/value columns (Tahoma, #F5F5F5 background) and a row of
buttons along the bottom (OK, Copy, Windows, Machine, Sensors, USB Bus, Processors, Volumes,
Adapters, PCI Bus, About, Help). Each button opens a separate panel window with its own button
row. Help -> Lookup lists every data file (Description / File Specification / Current
Identification / Code Page / Latest WEB Update / WEB Download Location). SRS keeps that
layout: main panel + PCI Bus / USB Bus / ALL Dev / Lookup / Find / Data Files / About / Help.

## How the full item list was derived

- **Item names (538):** the `[item]` tokens in SIV64X.exe's printable string table (`strings`), e.g. `[cpuid]`, `[smart]`, `[usb-bus]`.
- **Layouts and wording:** SIV64X's own `-save` text dump (its documented command-line option), which writes every default item as `[item]  [category]` followed by its content.
- **Panels and button rows:** screenshots of SIV64X's windows, taken while running it.
- **Classification:** each item was then mapped to a Linux data source, or marked "not present" (hardware SIV supports that a typical PC lacks) or "Windows-only" with the nearest Linux equivalent, in `CHECKLIST.tsv`.

No part of SIV's executable code was disassembled, decompiled or reused, and none of SIV's data files (`PCIDEVS.txt`, `USBDEVS.txt`, ...) are included. Device names come from the hwdata project instead.

## Cache & Memory benchmark (SRS 2.2)

The Cache & Memory benchmark's measuring engine (`bench_cachemem.c`) is the engine of Linux System
Audit (LSA) 0.2.0, the same author's GPL-2.0-or-later project, moved into SRS unchanged; LSA was
written from published descriptions of how cache and memory bandwidth and latency are measured
(Read / Write / Copy per cache level, random pointer-chase latency), not from any other program's
code. SRS adds its own window, wording and system lines. The LSA repository keeps its own
EVIDENCE.md and its releases, including the Windows build.

## Benchmarks added in SRS 2.2 (OS Latency and later)

These benchmarks are SRS's own code, written for SRS from the operating system's public
interfaces and from published algorithm descriptions; no other benchmark program's code, binaries
or result files were used or looked at for them. Public sources are credited in CREDITS.md.

- **OS Latency** (`bench_os.c`): Linux system calls and POSIX interfaces as documented in the
  man-pages project (`syscall(2)`, `clock_gettime(2)`, `futex(2)`, `pipe(2)`, `fork(2)`,
  `posix_spawn(3)`, `clock_nanosleep(2)`, `mmap(2)`, `madvise(2)`), the kernel's sysfs / procfs
  files for the scheduler, clock source and transparent huge pages, and the kernel documentation
  for sched_ext. Timing a context switch by passing a byte back and forth through
  a pipe is a long-standing, widely published method.
- **SLC cache size test** (`slc.c`, the SLC part of `bench_storage.c`): own code, written from public interfaces: `open(2)`
  with O_DIRECT, the btrfs NOCOW flag (`FS_NOCOW_FL`, as `chattr +C`), `statfs(2)`, the kernel's sysfs files, and the NVM
  Express Base Specification's Identify Controller field HMPRE (read only through `nvme id-ctrl`, run by srs-root). The knee
  rule (write one long file, watch the speed, call the first long drop the end of the cache) is the common method reviewers
  describe, not any program's code.
- **Huge-page reader** (`thp_info.c`): own code that reads `/sys/kernel/mm/transparent_hugepage`, `/proc/buddyinfo`,
  `/proc/meminfo`, `/proc/vmstat` and `/proc/self/smaps` as documented in the kernel documentation and `proc(5)`.
- **CPU Compute** (`bench_compute.c`): textbook algorithms (register-blocked matrix multiply,
  radix-2 Cooley-Tukey FFT, direct-sum N-body, Mandelbrot escape time, Whitted ray tracing) and the
  Intel Intrinsics Guide for the SSE2 / AVX2 / AVX-512 code; the results are checked against
  references computed by SRS itself.
- **Everyday Work** (`bench_work.c`): published algorithm descriptions (xxHash64 specification,
  CRC32 / CRC32C polynomials and slicing-by-8, FNV-1a, Boyer-Moore-Horspool, multikey quicksort,
  radix sort) and the public APIs of zlib, zstd, lz4 and liblzma, declared in the file and loaded
  with `dlopen` (no headers or code from those projects are included).
- **Network** (`bench_net.c`): POSIX sockets and `getaddrinfo`; the libcurl easy API from its
  public documentation (option numbers are libcurl's stable ABI values, checked against `curl.h`
  by the test script with `-DNET_CHECK_CURL_ABI`); Cloudflare's public speed test endpoints as its
  own web page uses them.
- **GPU Benchmark** (`bench_gpu.c`, `gpu_vk.c`, `shaders/gpu/*.comp`): the Vulkan 1.1 and SPIR-V
  specifications from the Khronos registry; the few Vulkan structures SRS needs are declared in
  `gpu_vk.h` with their layouts as in the Khronos Vulkan-Headers (checked against the real header
  for 64-bit and 32-bit by `tests/bench-gpu-test.sh` with `-DGVK_LAYOUT_CHECK`); the loader is
  opened with `dlopen`. The GLSL compute shaders were written for SRS and compiled with glslang;
  the generated SPIR-V is in `bench_gpu_spv.inc`. Developed and tested on lavapipe only.
- **GPU Burnin** (`bench_gpuburn.c`, `gpu_backend.c`, `gpuburn_vk.c`, `gpuburn_rt.c`,
  `gpuburn_cl.c`, `gpu_kernels.h`): the idea of comparing every matrix multiplication with the
  first follows gpu-burn (Ville Timonen, BSD-2-Clause), from its README and its published
  description, not its code; the HIP, CUDA, hipRTC, NVRTC, hipBLAS, cuBLAS, OpenCL and CLBlast
  functions are declared in SRS from the vendors' public API documentation and opened with
  `dlopen`; the sensors are the kernel's documented hwmon files. HIP, NVIDIA CUDA and OpenCL work was
  not run by the author (only loading the libraries and finding their functions was tested); CUDA
  through ZLUDA was run once in the GPU Compute comparison (see below), GPU Burnin with CUDA was not.
  Since 2.3 the CUDA kernels (the same `gpu_kernels.h` source) are also compiled ahead of time to
  PTX with clang's NVPTX back end, without any NVIDIA headers or libraries (`tools/gen-cuda-ptx.sh`;
  the output is in `gpu_kernels_ptx.inc`), using clang's own documented NVVM builtins; PTX ISA 6.0
  and `sm_50` were chosen from NVIDIA's public PTX ISA documentation. They were checked offline and
  against a fake driver (`tests/gpu-stub-test.sh`), and on 2026-10-29 run by the author through ZLUDA
  (preview build, no NVRTC) on a Radeon RX 9070 XT in the GPU Compute comparison: every CUDA row ran
  from them (own-kernel FP32 matrix multiply 5377 GFLOPS, cuBLAS FP32 16392, cuBLAS FP16 77046, own-kernel FP64 860); cuBLAS FP64 "not available" (ZLUDA's cuBLAS answers NOT_SUPPORTED, error 15).
  Never run on NVIDIA hardware.
- **NVIDIA CUDA toolkit option** (`cuda_toolkit.c`): package names and sizes from the Arch
  package database (`pacman -Si cuda`, `pacman -Fl cuda`), packages.debian.org (`libnvrtc12`,
  `libnvrtc11.2`) and Launchpad (Ubuntu's `nvidia-cuda-toolkit` in multiverse); NVIDIA's
  download page for other distributions. Tested with fake package managers only. The package
  manager, `sudo` and `pkexec` are taken only from `/usr/bin`, `/usr/sbin`, `/bin`, `/sbin` by full
  path (review finding: `pkexec` looks a bare name up in the caller's `PATH`, see `man pkexec`).
- **GPU Compute comparison** (`bench_gpucompare.c`): the same back ends and kernels; ZLUDA is
  recognised by marker strings in the loaded CUDA library file; OpenCL platforms are named from
  their own platform names; devices of different back ends are matched by PCI address
  (`VK_EXT_pci_bus_info`, `hipDeviceGetPCIBusId`, `cuDeviceGetPCIBusId`, `cl_khr_pci_bus_info`).
  2.6.0, the compile, wait and copy changes: found by compiling SRS's own kernel text for the
  RX 9070 XT (`gfx1201`) with ROCm's compiler without running it (`hipcc --offload-arch=gfx1201 -S`,
  `clang -x cl -target amdgcn-amd-amdhsa -mcpu=gfx1201 -S`) and reading the instructions, and by
  disassembling the code ZLUDA had made from SRS's PTX (its own cache file). Facts taken from public
  sources, no code copied: Mesa's source (RADV builds compute shaders for 64-wide waves unless
  `RADV_PERFTEST=cswave32`; Rusticl keeps a `CL_MEM_ALLOC_HOST_PTR` buffer in system memory, copies
  `clEnqueueWriteBuffer` / `ReadBuffer` data on the CPU, and on a profiling queue waits for two
  timestamp queries per command), ROCm's public HIP header (`__syncthreads()` fences global and local
  memory, `__barrier(__CLK_LOCAL_MEM_FENCE)` local memory only) and the `-mwavefrontsize64` compiler
  option, which the ROCm runtime names itself (`GPU_ENABLE_WAVE32_MODE`). Also from Mesa's source:
  radeonsi (the driver under Rusticl) builds a compute shader 64 wide on RDNA 3 / 4 unless its fixed
  work-group size is not a multiple of 64 (an OpenCL kernel has no fixed size) or it has a loop whose
  length differs between threads (the multiply-add loop's does not) - so Rusticl's multiply-add chain
  should not be behind for the wave width; this was read, not measured (the later run on the card, below, has it
  at 65 to 68% of Vulkan before and after, so something else holds it back there: not found). The same offline compile shows that the plain
  kernel text GPU Burnin gets gives exactly the instructions of the 2.5 text (FP32 and FP64, HIP and
  OpenCL), and that the tuned text changes only `gemm_r` and `fma_r`. None of the 2.6.0 changes
  was run on a real GPU before the commit: compiler output and the fake runtime
  (`tests/gpu-stub-test.sh`) only. They were measured on the card afterwards (the table below).
  The gaps quoted in brackets in the 2.6.0 changelog are **before** numbers, from the author's GPU Compute
  comparison run of 2026-11-23 04:58 on a Radeon RX 9070 XT (60 s per test, 1024 x 1024 matrices; RADV on
  Mesa 27.0-devel, HIP 7.16, ZLUDA, ROCm's OpenCL, Rusticl), as kept in SRS's Benchmark History: FP32 matrix
  multiply, own kernel, Vulkan 6089 GFLOPS, ROCm / HIP 3298 (54%), Rusticl 3036 (50%); FP32 multiply-add chain
  Vulkan 51495, ROCm / HIP 18246 and ZLUDA 18040 (35%); launch round trip Vulkan 47.6 µs, ROCm / HIP 155.2,
  ZLUDA 212.9, OpenCL (ROCm) 225.4, Rusticl 436.1. The 155 µs launch round trip of ROCm / HIP is the value of
  every run kept from 2026-10-27 to 2026-11-23 04:58, so that run had the waits as they were in 2.5. Later the
  same day the same PC, with a build from before the changes, measured 105 µs (the "before" column below; the
  untouched Vulkan row also differs, 47.6 µs then and 24.4 now, in a 60 s and a 10 s run; why was not looked
  into), which is why
  the launch row is compared with 105 and not with 155. The Rusticl upload / download
  figures (17 and 4.9 GB/s against about 55 / 52) are not in the history line (it keeps four numbers per back
  end), so the run they are from is not recorded here.

  **2.6.0, the changes measured on the card (2026-11-23, 15:54 to 16:09).** One Radeon RX 9070 XT (RDNA 4,
  `gfx1201`); Vulkan 1.4.368 by RADV and OpenCL 3.1 by Rusticl, both Mesa 27.0.0-devel; HIP 7.16.0; CUDA 13.0
  through ZLUDA (built-in PTX kernels, no NVRTC); ROCm's OpenCL 2.1 (driver 3684.0); CLBlast for both OpenCL
  drivers. Method: `sysreport-search gpu-compare --seconds 10 --yes` twice, one run straight after the other
  from one script, same session, same GPU settings: **before** = the installed 2.6.0 pre-release package of
  2026-11-07, which has none of the changes (no "how it ran" lines; a gcc 16.2 x86-64-v4 build), **after** =
  this source at commit `111a27c` (a gcc 16.2 baseline x86-64 build; the GPU kernels do not depend on that).
  1024 x 1024 matrices, 256 MiB memory tests, 10.0 s of GPU time per test. Both runs ended with exit code 0 and
  every result checked (no error cell), and the kernel log of that time has no ring timeout, GPU reset or lost
  video memory. The after run's "how it ran" lines say: ROCm / HIP and OpenCL (ROCm) "FP32 own kernels built
  for 64-wide waves", Rusticl "timed on the host, on a queue without profiling; upload / download are GPU
  copies from / to a system-memory buffer". Each cell is before -> after; the percentage is of the Vulkan value
  of the same run. GFLOPS unless a unit is given.

  | Test | Vulkan | ROCm / HIP | CUDA (ZLUDA) | OpenCL (ROCm) | OpenCL (Rusticl) |
  |---|---|---|---|---|---|
  | FP32 matrix multiply, own kernel | 6082 -> 5888 | 3443 (57%) -> 3582 (61%) | 5389 (89%) -> 5378 (91%) | 3569 (59%) -> 3409 (58%) | 3526 (58%) -> 4083 (69%) |
  | FP32 matrix multiply, vendor library | - | 13683 -> 13318 | 13571 -> 13564 | 12786 -> 11521 | 5278 -> 9073 |
  | FP16 matrix multiply, own kernel | 7319 -> 7294 | - | - | - | - |
  | FP16 matrix multiply, vendor library | - | 13003 -> 12173 | 12988 -> 12960 | 15787 -> 15449 | 5689 -> 13738 |
  | FP64 matrix multiply, own kernel | 891 -> 895 | 890 (100%) -> 890 (99%) | 888 (100%) -> 887 (99%) | 889 (100%) -> 827 (92%) | no FP64 |
  | FP64 matrix multiply, vendor library | - | 889 -> 889 | not available | 882 -> 817 | no FP64 |
  | FP32 multiply-add chain (peak) | 52124 -> 52375 | 19715 (38%) -> 40680 (78%) | 19913 (38%) -> 20801 (40%) | 19918 (38%) -> 39156 (75%) | 35572 (68%) -> 34094 (65%) |
  | FP64 multiply-add chain (peak) | 913 -> 917 | 937 (103%) -> 937 (102%) | 937 (103%) -> 934 (102%) | 937 (103%) -> 870 (95%) | no FP64 |
  | Video memory copy, GB/s | 580 -> 579 | 605 -> 604 | 607 -> 602 | 605 -> 591 | 586 -> 611 |
  | Upload, GB/s | 55.80 -> 55.82 | 55.33 -> 55.33 | 55.33 -> 55.30 | 54.96 -> 54.91 | 25.91 (46%) -> 53.00 (95%) |
  | Download, GB/s | 52.63 -> 52.64 | 52.24 -> 52.25 | 52.24 -> 52.02 | 51.93 -> 51.89 | 5.25 (10%) -> 52.58 (100%) |
  | Kernel launch round trip, µs (lower is better) | 24.4 -> 23.7 | 105 -> 17.1 | 105 -> 17.4 | 106 -> 21.0 | 310 -> 40.4 |

  What the table shows, and what it does not:
  - Clear gains, each many times larger than the change of the untouched Vulkan column (under 4% in every
    row): the FP32 multiply-add chain on ROCm / HIP (2.06 times) and OpenCL (ROCm) (1.97 times); the launch round
    trip on all four (6.1, 6.0, 5.0 and 7.7 times shorter); Rusticl's upload (2.05 times), download (10 times),
    own-kernel FP32 matrix multiply (+16%) and its CLBlast rows (1.7 and 2.4 times, from the host timing).
  - No real change: the own-kernel FP32 matrix multiply on ROCm / HIP (+4%), OpenCL (ROCm) (-4%) and ZLUDA
    (0%), so the 64-wide waves and the lighter HIP barrier did not close that gap on this card; the FP32
    multiply-add chain on ZLUDA (+4%, it stays 32 wide) and on Rusticl (-4%).
  - Lower after, not explained: OpenCL (ROCm) FP64 own kernel, CLBlast FP64 and FP64 multiply-add chain (each
    about 7% down) and CLBlast FP32 (10% down); hipBLAS FP16 (6% down). The FP64 kernels are built 32 wide as
    before and CLBlast is not SRS's code, but one run cannot say whether this is the run or the change.
  - Limits: one run of each, 10 s per test, one card. From 16:08:45 the desktop shell (plasmashell) crashed and
    restarted again and again (16:08:45, 16:09:22, 16:09:39 ...) for reasons unrelated to SRS; the after run ended at about 16:09:50, so its last
    minute (columns run left to right, so most likely Rusticl) overlapped that. It can only have lowered the
    after numbers. No other GPU, no real NVIDIA CUDA and no Intel GPU was measured.

## Memory Test (4.0): what was checked, and what was not

Checked (2026-12): the 12 tests against an independent oracle with a fault layer that exists only in SRS's own test mode (stuck bits, bits that cannot rise, a write that flips its neighbour, two addresses sharing one page, a bit that fades during a refresh hold, a wrong read of right memory, bursts of flipped bits), and the same tests built with the checks off, which all fail; the profile format, the TestMem5 import and its sheet on made-up files; the controller, the safety net, Resume and the report on made-up kernel logs, made-up sysfs and areas of 16 to 256 MB; the command line, the tab (under a virtual display) and the load gate. No TestMem5 program file was opened and no TestMem5 profile is part of the tests.

Checked on real hardware (2026-12-07, the reference PC: Ryzen 7 7800X3D, DDR5-6000 CL30-38-38-96, two DIMMs, 31 GB, UCLK 1:2, kernel 7.4.0-rc5, 16 workers, build 3.99.3; each run right after a fresh boot with a quiet PC):

| Run | Where | Area | Locked | Test steps | Result | Hottest DIMM |
|---|---|---|---|---|---|---|
| Quick, 1 cycle | the tab | 16 x 864 MB = 13.5 GB (3.6 GB left free) | 13824 of 13824 MB, huge pages 24 % | not timed per step; the window's Time said 6 m 37 s, which includes the wait for late errors, so about 1 m 37 s of steps | PASS, 0 errors, 0 machine checks | 42 C |
| Light, 1 cycle | `sysreport-search memtest --profile light` | 16 x 1008 MB = 15.8 GB (4.4 GB left free) | 16128 of 16128 MB, huge pages 45 % | 08:54:18 to 08:58:14 = 3 m 56 s (Time 9 m 0 s with the 300 s wait) | PASS, 0 errors, 0 machine checks | 49 C |
| Standard, 3 cycles | `sysreport-search memtest --profile standard` | 16 x 1088 MB = 17.0 GB (4.6 GB left free) | 17408 of 17408 MB, huge pages 27 % | 09:08:12 to 09:17:02 = 8 m 50 s (Time 14 m 2 s with the wait) | PASS, 0 errors, 0 machine checks | 48 C |

All three: the whole area locked (the report's lock figures match the run), EDAC not present (memory without ECC), exit 0, report saved. The two command-line runs printed one line each that Linux had moved a few hundred KB of SRS's own memory to swap while the area was all locked (496 KB and 912 KB), "the result is not affected", and stayed green: that is the fixed swap rule at work. Two starts were refused correctly with exit 2 and nothing started: Light's first attempt (the "programs that load memory or the CPU" warning named an idle 13 MB steamos-manager and there was no `--yes`) and Standard's first attempt (a virtual machine held 10.3 GB, so only 6.8 GB was testable); the list now skips idle loaders under 100 MB, so the first would no longer be flagged, and the second was a real VM and still is. The F1 (lock figures after the area was reduced) and F2 (false swap warning) fixes from the author's first informal run were confirmed on the real PC.

The estimates were wrong before these runs and were recalibrated from them, per kind of test (a base round measured at about 21 s on 20 GB, not 15 s; random order about twice that; the command line also multiplied the cycles in twice). Estimate against measurement now: Quick 92 s against about 97 s, Light 231 s against 236 s, Standard 513 s against 530 s (each within x1.05, pinned by a unit test to x1.25). The Quick figure is the least firm: its steps have no time stamps, and its 97 s is the window's 6 m 37 s less the 300 s wait.

Not yet checked: a real memory error, a real ECC (EDAC) report, a real crash followed by Resume, a TestMem5 profile on real memory, the Heavy and Extreme profiles (their times of about 70 min and 6.5 h on 20 GB are estimates), and the base amount of work of each test on a second PC.
