# Credits

SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under the GNU General Public License v3.0 or later (GPL-3.0-or-later).
(SRS 2.7 and earlier releases were GPL-2.0-or-later and stay under it; SRS 3.0 and newer are GPL-3.0-or-later.)
Three files of SRS's GPU service `srs-burnerd` (`srs_burnerd.c`, `burnerd_req.c`, `burnerd_api.c`) are **GPL-3.0-only** - GPL version 3 only, not "or any later version" - because they are ported from PenguinBurner's daemon, whose own label (its `burnerd/Cargo.toml`) says GPL-3.0-only; so the program `srs-burnerd` as a whole can be shared under GPL version 3 only. They can become GPL-3.0-or-later like the rest of SRS if PenguinBurner's author confirms that licence for the daemon.

SIV - System Information Viewer - is the work of Ray Hinchliffe, RH Software (<https://rh-software.com>).
SRS is an independent project, not affiliated with SIV or its author (see [README.md](README.md)).

## Libraries

| What | Used for | Licence |
|---|---|---|
| GTK 3, GLib, Pango, cairo | the GUI | LGPL-2.1-or-later (cairo: LGPL-2.1 / MPL-1.1) |
| SQLite | the Power & Cost history (`srs-gui` only) | public domain |
| libcurl (<https://curl.se/libcurl/>) | the Network Benchmark's HTTPS and speed tests; the system's own library, loaded at run time when installed, not shipped or linked; no code copied | curl licence (MIT-style) |
| zlib (or zlib-ng in zlib mode), Zstandard, LZ4, XZ Utils liblzma | Everyday Work's compression rows; the system's own libraries, loaded at run time when installed, not shipped or linked | zlib licence; BSD-3-Clause / GPL-2.0; BSD-2-Clause (library); 0BSD / public domain |
| Vulkan loader (`libvulkan.so.1`) and your GPU's Vulkan driver | the GPU Benchmarks; the system's own, loaded at run time when installed, not shipped or linked | Apache-2.0 (loader); the driver's own |
| Khronos Vulkan-Headers (<https://github.com/KhronosGroup/Vulkan-Headers>) | the layouts of the few Vulkan structures copied field for field into `gpu_vk.h` (prefix `vki_`), so SRS needs no Vulkan header to build; checked against the real header by `tests/bench-gpu-test.sh` | Apache-2.0 OR MIT |
| Khronos `VK_KHR_cooperative_matrix` (Vulkan), `SPV_KHR_cooperative_matrix` (SPIR-V) and `GL_KHR_cooperative_matrix` (GLSL) specifications (<https://registry.khronos.org/vulkan/>, <https://github.com/KhronosGroup/SPIRV-Registry>, <https://github.com/KhronosGroup/GLSL>) | 4.2: the cooperative-matrix structures and values copied into `gpu_vk.h` (prefix `vki_`, checked against the real header like the others) and the use of cooperative matrices in `shaders/gpu/gemm16mx.comp` and `tests/coopmat_probe.comp`; the shaders are SRS's own | public specifications; no code copied (the structure layouts as in Vulkan-Headers, Apache-2.0 OR MIT) |
| ROCm / HIP (`libamdhip64`, hipRTC, hipBLAS, 4.1: hipBLASLt), CUDA (`libcuda`, NVRTC, cuBLAS, 4.1: cuBLASLt), an OpenCL loader and drivers | the ROCm / HIP, CUDA and OpenCL back ends of GPU Burnin and the GPU Compute comparison; the system's own, loaded at run time when installed, not shipped or linked; no code copied | MIT (ROCm); NVIDIA's licence (CUDA); the loader's and drivers' own |
| CLBlast by Cedric Nugteren (<https://github.com/CNugteren/CLBlast>) | the "vendor library" variant of the OpenCL matrix multiply; loaded at run time (`libclblast`) when installed, not bundled | Apache-2.0 |
| LLVM / clang (<https://llvm.org>) | compiles SRS's own CUDA kernels (`gpu_kernels.h`) to PTX at development time (`tools/gen-cuda-ptx.sh`); the generated PTX text in `gpu_kernels_ptx.inc` is compiler output of SRS's own source, built in so CUDA needs no runtime compiler; clang is not needed to build SRS and not shipped | Apache-2.0 WITH LLVM-exception |
| NVIDIA CUDA toolkit (NVRTC) | optional: the runtime compiler fallback for the CUDA kernels; installed only when the user chooses (Options > NVIDIA CUDA toolkit), never shipped | NVIDIA CUDA Toolkit EULA |
| Mesa lavapipe (<https://www.mesa3d.org>) | the software Vulkan renderer the GPU tests run on, so they never touch a real GPU (test only, not shipped) | MIT |
| Khronos Vulkan Validation Layers (<https://github.com/KhronosGroup/Vulkan-ValidationLayers>), Mesa's drm-shim (<https://www.mesa3d.org>) | 4.2: the validation layer checks the cooperative-matrix runs on lavapipe when it is installed (test only); the drm-shim stands in for the card while `tools/vk-isa-dump` reads the driver's machine code (development only); neither is shipped | Apache-2.0; MIT |
| hwdata (`pci.ids`, `usb.ids`, `pnp.ids`) | device names (not part of SRS) | GPL-2.0-or-later / BSD-3-Clause |

## Virtual machine and sandbox notice

| What | Used for | Licence |
|---|---|---|
| systemd-detect-virt (<https://systemd.io>, `src/basic/virt.c`) | read as the reference for which signs identify a virtual machine: its lists of CPUID signatures (leaf 0x40000000: `KVMKVMKVM`, `VMwareVMware`, `Microsoft Hv`, `XenVMMXenVMM`, `TCGTCGTCGTCG` ...) and of DMI names, the Amazon "metal" exception, `/sys/hypervisor/type` and the WSL kernel name. `runenv.c` has its own table and code; the names and signatures are the hypervisors' own published facts | LGPL-2.1-or-later |
| Flatpak (<https://flatpak.org>) and its documentation | `/.flatpak-info` as the sign of a Flatpak sandbox, `/run/host/os-release`; the manifest format | LGPL-2.1-or-later |
| snapd / Snapcraft documentation (<https://snapcraft.io/docs>) | the `SNAP` variables, `meta/snap.yaml`, the interfaces in `snap/snapcraft.yaml` | GPL-3.0 (snapd) |
| GNOME runtime (org.gnome.Platform, <https://gitlab.gnome.org/GNOME/gnome-build-meta>) | what the Flatpak runs on: GTK 3, SQLite, hwdata and the rest; fetched by Flatpak from Flathub, not shipped in the bundle | various free licences |
| flatpak-builder-lint (<https://github.com/flathub-infra/flatpak-builder-lint>) | checking the manifest (development only) | MIT |

## The Big Top: GPU view, Performance tab and tray meters (2.5)

The Big Top window, the `gpu-top` / `big-top` command, the Performance tab and the tray meters are
SRS's own C code. The GPU view is a C reimplementation of the projects below (their data, sampling,
idle rules, names and output shapes); the task-manager layout of the Performance tab is inspired by
classic task-manager designs (own code, Cairo drawing and the GTK theme's icons; nothing taken from
any other task manager).

| What | Used for | Licence / terms |
|---|---|---|
| amdgpu_top by Umio Yasuno (<https://github.com/Umio-Yasuno/amdgpu_top>) | The Big Top's GPU tabs and `sysreport-search gpu-top` reimplement it in C: the device info and its order, GRBM / GRBM2 sampling (100 reads per interval), the fdinfo arithmetic, the idle (D3) rule, the SMI table, the dump, gpu_metrics and JSON output shapes | MIT, "Copyright (c) 2023 Umio Yasuno"; credited here and in the source headers |
| libdrm_amdgpu_sys by Umio Yasuno (the Rust crate amdgpu_top is built on) | the parts amdgpu_top uses, reimplemented in C: ASIC tables, cache sizes, peak rates and output order; its bindings of the kernel's gpu_metrics structs (rev a6a7746), from which SRS's gpu_metrics layout tables were generated | MIT |
| The Linux kernel's `kgd_pp_interface.h`, `amdgpu_drm.h`, `drm_mode.h` and the AMD SMU PowerPlay table headers | the gpu_metrics v1.0-1.5, v2.0-2.4 and v3.0 layouts (by way of libdrm_amdgpu_sys), the amdgpu info query and DRM connector structures, and the RX 5000 / 6000 / 7000 PowerPlay table layouts | MIT |
| libdrm (`libdrm_amdgpu.so.1`, `libdrm.so.2`, `amdgpu.ids`) (<https://gitlab.freedesktop.org/mesa/drm>) | AMD device info and GRBM register reads; display connectors for DRM Info; marketing names from `amdgpu.ids`. The system's own, loaded or read at run time, not shipped or linked | MIT |
| NVIDIA Management Library (`libnvidia-ml.so.1`) | NVIDIA cards in The Big Top; loaded at run time only when an NVIDIA card is present; SRS uses its own prototypes of the documented API (no NVIDIA header, no code from other NVML tools) | NVIDIA driver licence |
| StatusNotifierItem and com.canonical.dbusmenu (freedesktop.org / KDE specifications) | the tray meters, spoken over D-Bus directly with GDBus | public specifications; no code copied |
| xdg-desktop-portal GlobalShortcuts (<https://flatpak.github.io/xdg-desktop-portal/>) | the optional summon shortcut | public specification |
| XDG Autostart and Desktop Entry specifications (freedesktop.org) | Startup Apps (and the Startup manager) | public specifications |

## GPU Tuning, SRS Burner's GPU service and GPU Burnin for programs (2.6, 3.0)

The SRS Burner (GPU Tuning) tab, `sysreport-search burner status` / `plan` / `agree` / `apply` / `restore`
(`gpu-tune` is the same command) and `gpu-burn --json` / `--watch-kernel` are SRS's own C code (`gpu_tune.c`,
`gpu_tune_gui.c`, `burner_warn.c`, `burner_agree.h`, `burner_card.c`, `kmsg_watch.c`). SRS's GPU service
`srs-burnerd` (3.0; `srs_burnerd.c`, `burnerd_api.c`, `burnerd_req.c`, `burnerd_write.c`) and its planner
(`burner_plan.c`) are SRS's C code **based on** Tux Burner's service (first row below). Its tuning session with the
automatic return and its reset watch (3.0; `burnerd_session.c`, `burnerd_watch.c`) build Tux Burner's plan for
a later version (a session that remembers the starting values and puts
them back after a quiet wait when the client goes silent, and a reset-events request), which was never built in Tux
Burner; written new in C for SRS (no Tux Burner code exists for it). The reset watch reads the kernel's DRM "device
wedged" event (`drm_dev_wedged_event`, sent by amdgpu after a recovery; read in the Linux kernel's `drm_drv.c`,
`amdgpu_device.c`, `amdgpu_job.c` and `lib/kobject_uevent.c`: facts only, no code copied). The tab and the command line
never write to a graphics card themselves: from 3.0 their **Try a setting** page and `burner apply /
restore` send one change request to `srs-burnerd`, the one part of SRS that writes (AMD cards, inside its limits,
after the GPU tuning agreement is accepted - by the administrator for the service and by each user for the window
and command line - and after the warning for that change is confirmed). The Try a setting page's ideas - one row
per setting with its range at both ends, staged changes with Show what would change / Cancel / Apply, the go-back
buttons, the dry run - come from SRS's own design and Tux Burner's dry run (`plan.py`);
its warnings, typed confirmations and badge are SRS's own text. Feature ideas comparable to Windows GPU tuning
tools; no code, text or artwork used. "Go back to LACT's settings" runs LACT's own command `lact cli profile set`
as the user, as Tux Burner's `--amd-restore lact` does (`cli/amd_commands.py`; idea only, no code). **Find a safe
undervolt** (3.0: the search runner `gpu_tune_run.c`, `sysreport-search burner search undervolt`, and its
deciding part `burner_search.c`) is **based on** Tux Burner's AMD Auto-UV ladder (`auto_uv/amd_sweep.py`, `run_ladder`: the ladder
plan, the classification of SRS GPU Burnin's exit codes in `classify_srs_exit`, the "rung in progress" marker, the run
records and the margin of `tier_plans`; Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by jpietek, both
GPL-3.0-or-later), rewritten in C - a derived work, said in both files' headers. Changes: an axis table (voltage,
core clock, memory clock, power limit) instead of one voltage ladder; every step through `srs-burnerd` inside one tuning
session; the service's floor as the search's floor (Tux Burner: its own app floor, −150 mV); the runner's own
kernel-log reader, the service's reset watch, a step deadline and a vanished card judged too; a quiet wait and a
step back after a failure; a final check of the suggestion; no suggestion after an ending without a verdict (only a
labelled partial suggestion after Stop or the temperature limit); the
marker kept per card until the user forgets it; one suggestion with its margin instead of three tiers; the event
lines, the run and result records and the window's page are SRS's own. The JSON reader (`tjson.c`, moved out of
`gpu_tune.c`) is SRS's own. **Find a safe overclock** and **Find best efficiency** (3.0; `burner search overclock`,
`burner search efficiency`) run on that same runner, so the credit above covers the code they share with Find a
safe undervolt. The two searches themselves are SRS's own: Tux Burner has no AMD overclock search and no AMD
efficiency search, and no Tux Burner code or text was used for them. SRS's own are the speed-drop rule, the pause
at the suggested cap with its typed number, the work-per-watt table and the rule that a search never raises the
power limit. The value of the suggested cap, +500 MHz, is the number Tux Burner's unreleased safety branch uses for its
clock limit (a number only). **Find best VRAM speed** (3.0; `burner search vram`) runs on the same runner too, so the
same credit covers the shared code; the search itself - the bandwidth rule (a step with no wrong values whose bandwidth
did not rise by more than 0.5 %, or a quarter of the memory clock's rise, fails), one step below the best, the memory
error counters - is SRS's own, from the publicly known behaviour of graphics memory (data that arrives wrong is
re-sent); no Tux Burner code or text was used for it. **GPU Burnin's VRAM
pattern load** (3.0, `gpu-burn --load vram`, `shaders/gpu/vram_pat.comp`) is SRS's own: the patterns (an address hash,
its inverse, a checkerboard, a walking one) are textbook memory-test patterns, written for SRS, with no code from any
memory tester; its bandwidth probe is the GPU benchmark's own checked copy, with only the copies timed. The memory error counters' file
(`ras/umc_err_count`) and its format are read as the Linux kernel's amdgpu driver documents them (facts only).
**Profiles, Save for LACT, the import from Tux Burner and the start-up profile** (3.0;
`burner_profile.c`, `gpu_tune_profile_gui.c`, `burnerd_boot.c`, `sysreport-search burner profile` / `startup`) are
SRS's own C code. Facts read from Tux Burner's source (Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner by
jpietek, GPL-3.0-or-later; no code copied): the shape of its saved AMD profiles (`profiles/uv/profile_store.py`,
`drivers/amdgpu/plan.py` `plan_profile_payload`: the `amd` block, `gpu_identity`, `profile_tier`, the verification
words, the `TuxBurner` / `PenguinBurner` folders under the home folder), the names of LACT's settings in the entries it
wrote (`integrations/lact/export.py`: `power_cap`, `max_memory_clock`, `gpu_clock_offsets`, `voltage_offset`, the
card's key) and Tux Burner's rule that a boot replay is skipped while LACT runs (its `supervisor.rs`, `LactSkipped`).
Changes: SRS's profile file is its own format; an imported profile is never "checked" and never carries a power limit;
the LACT entry names the profile's values and, unchanged, the fan settings LACT's own main settings hold for that
card (SRS makes up no fan value; Tux Burner wrote its own fan and performance-level settings), and is a new
file of SRS's own, never LACT's; the start-up profile is never applied by the service on its own nor while the PC
starts, but once after login; it is skipped once (and stays on) after an unclean shutdown, and is turned off after a
GPU reset the kernel reports after it was applied, or an apply that never ended; a Tux Burner profile made for another card model is not imported. LACT's
settings file is only read. **Tested on one PC, and there only on made-up cards and files:** the profiles, Save for
LACT, the import and every guard of the start-up profile ran on the made-up card with the service's test build; no
real start-up apply, no real LACT import of a file SRS wrote and no real Tux Burner profile have been tried, nor a
real shutdown (is it seen as clean?), a real login on KDE Plasma and GNOME, or a real GPU reset.
**The fan, the live strip, "limited by", the voltage / clock chart, CSV export and the launch-option helper** (3.0;
`burner_fan.c`, `burner_live.c`, `gpu_tune_live_gui.c`, the fan part of `burnerd_write.c` and `gpu_tune_gui.c`,
`sysreport-search burner fan / live / csv / launch-options`) are SRS's own C code; no third-party code was added.
Facts only: the OverDrive fan files (`gpu_od/fan_ctrl/fan_curve`, `fan_zero_rpm_enable`,
`fan_zero_rpm_stop_temperature`), their text, their ranges, that a point write switches the staged table to the
manual curve and that `c` / `r` commit the driver's whole table, and that hwmon `pwm1` cannot be set on RDNA 4 cards,
were read in the Linux kernel's `amdgpu_pm.c` and `smu_v14_0_2_ppt.c` and in the documentation they carry; "limited
by" reads the firmware's throttler bits (`SMU_THROTTLER_*` of the kernel's `amdgpu_smu.h`) through the Big Top's
existing gpu_metrics decoder (from amdgpu_top, MIT, credited below), sorted into SRS's own four words. The launch
options use Steam's documented `%command%` placeholder; SRS never edits Steam's or a launcher's files. **Tested on one
PC, on a made-up card only:** no real card's fan has been changed by SRS, and a real Steam has not started a launch
line yet. **NVIDIA support** (3.0; `burner_nvml.c`, `burner_nvplan.c`, `burnerd_nvidia.c`, the NVIDIA parts of
`gpu_tune.c`, `gpu_tune_gui.c`, `burner_warn.c` and `cli.c`) is SRS's own C code, **based on facts from Tux Burner's
service** (`burnerd/src/gpu/backend.rs` and `gpu/nvapi.rs`; Copyright (C) 2026 Eugene Flanagin, a fork of PenguinBurner
by jpietek, GPL-3.0-or-later; no code copied): which NVML calls read and change an NVIDIA card's clock offsets (P-state 0),
clock lock and power limit; that a memory offset is written before the curve; the NVAPI interface ids and struct sizes of
the curve's READ calls (SRS never asks for the write call); matching the NVAPI card by its PCI bus number. NVML's own
types and calls were taken from NVIDIA's published interface as the `nvml-wrapper-sys` Rust bindings Tux Burner uses carry
it (MIT / Apache-2.0; facts only, nothing copied). Changes: NVML loaded by SRS's own prototypes, only for an NVIDIA card
the service found, and used only when its file is root's and its driver version is the loaded kernel module's; the
card named by PCI address and its ids compared with NVML's; SRS's own limits (the power limit never above factory, in
NVML's exact milliwatts); the lock kept as SRS's own record, written before the lock is set; no curve write; no index
fallback for the curve, and no curve when two cards share a PCI bus number. **Untested on
real hardware: no NVIDIA card was ever used** - only a stand-in library (`tests/nvml_stub.c`). **The expert pages**
(3.0; `burner_expert.c`, `burner_expert_out.c`, `gpu_tune_expert_gui.c`, `sysreport-search burner vrm / expert`) are
SRS's own C code and only read. Facts only, with their sources named on the pages: the history of
`amdgpu/smu_14_0_3.bin` and `smu_14_0_2.bin` in linux-firmware (<https://gitlab.com/kernel-firmware/linux-firmware>:
commits b8ee4087, 4a2eda3f, 5698af42, 9db3ba0d; packages 20251111 and 20251125) and the title and description of the
amdgpu bug report 4735 (<https://gitlab.freedesktop.org/drm/amd/-/issues/4735>); from fpsflow's public notes and
patches (<https://gitlab.com/fpsflow/power_limit_removal>, GPL-3.0, commit 508533d, read for a study in November 2026;
no text or code of it is in SRS): that its RDNA 4 scripts expect MPS MP2868A regulator controllers and that a few boards
use others, the method it uses (the regulator made to under-report current), and the names of the two debug files its
`debugfs.patch` adds (`amdgpu_soft_min_sclk`, `amdgpu_soft_min_max_sclk`) and that the same patch raises the driver's
highest clock level to 160 % of the game clock; from the Linux kernel's amdgpu driver: the firmware file names
(`smu_X_Y_Z.bin` from the power-management block's IP version, the "kicker" variant for two device and revision
pairs), `fw_version` and `ip_discovery` in sysfs, and the kernel's firmware search order (`firmware_class.path`,
`/lib/firmware/updates`, the compressed forms); the card names from the PCI ID Repository (below). The board's VRM
sensors are whatever the board's hwmon driver labels "VRM" (for example the kernel's `asus-ec-sensors`; nothing is
taken from any driver). No code of any regulator tool, and nothing of any closed Windows tool, is in SRS; SRS has no
regulator write code at all. **Tested on made-up system files only.** SRS ships none of the
programs below.

| What | Used for | Licence / terms |
|---|---|---|
| Tux Burner by Eugene Flanagin (<https://github.com/eugenesflanagin-spec/tux-burner>), a fork of PenguinBurner by jpietek (<https://github.com/jpietek/PenguinBurner>), whose Rust root service (`tux-burnerd`, from PenguinBurner's daemon) is the reference for SRS Burner's safety rules | `srs-burnerd` (3.0) follows that service's design: one JSON object per line on a world-connectable Unix socket gated by the caller's user id (SO_PEERCRED), an empty allow list that refuses everybody, a bounded request line, unknown request fields refused, the method and capability names `status`, `gpu_capabilities`, `gpu_telemetry` and the `ok` / `result` / `error` answer shape. `srs_burnerd.c`, `burnerd_req.c` and `burnerd_api.c` are **based on** that service: those parts are ported to C for SRS from Tux Burner's `burnerd/src/server.rs`, `api.rs` and `gpu_rpc.rs` (its unreleased safety branch), so they are a derived work and say so in their headers. Changes: written in C; settings file instead of an environment variable; root refused too while the list is empty; 64 KB line cap; one flat request object, no field twice, nothing after it; cards named by PCI address, all in one answer, a sleeping card not read; limits and a refusal code in the answers; socket made by systemd. **The write path (3.0)** - `burnerd_write.c` and `burner_plan.c` - is **based on** Tux Burner's `burnerd/src/gpu/amdgpu.rs` (range check, floor, overvolt refusal, the OverDrive write and commit, the power-limit check after a commit, the voltage read-back), `gpu/mod.rs` (the SCLK-offset ceiling and the LACT gate of its unreleased safety branch, commit 27138a8) and `drivers/amdgpu/plan.py` (the write order), ported to C. How the driver stages and commits OverDrive values (a commit sends its whole staged table, the fan settings in `gpu_od/fan_ctrl` too; a highest memory clock is assigned before it is refused; a power limit is first set to the firmware's message limit, so a failed write can leave it moved) and keeps power limits above its firmware's message limit in whole percent of that limit was read in the Linux kernel's `smu_v14_0_2_ppt.c` and `amdgpu_pm.c` (facts only). Changes: one pure planner shared with `burner plan`; one lock around a whole request; a card named by PCI address **and** its four ids; every value read back, a mismatch puts the earlier values back (never one outside the limits); a missing power range is a refusal (Tux Burner skipped the check) and a failed power-limit write-back is an error (Tux Burner logged it); the suggested clock cap and the factory power limit need a flag in the request; floor default −110 mV (Tux Burner −150 mV); limits only from a root-owned file changed with `--set-limit` (no environment variables, no socket request); "back to factory" with the driver's own reset; changes locked until the agreement is accepted; every other value of the driver's table checked against the limits before a commit, a memory clock below the card's lowest refused, a refused staging line set back, only an "active" card written; no commit while the OverDrive fan settings changed during the request; a refused power-limit write read again and put back if the driver moved the limit. The conformance test (`tests/burnerd-conformance.py`) runs the same requests against Tux Burner's service and lists every difference with its reason. Up to SRS 2.7 GPU Tuning asked Tux Burner's service itself; from 3.0 it no longer does | Tux Burner: GPL-3.0-or-later. PenguinBurner: its own package files (`packaging/debian/copyright` "Files: *", the PKGBUILD, the RPM spec, the AppStream metainfo) and `pyproject.toml` name GPL-3.0-or-later for the whole project, the daemon included, but its daemon's `burnerd/Cargo.toml` (0.8.3) says `GPL-3.0-only` (Tux Burner's copy of that file says `GPL-3.0-or-later`). SRS follows the strictest label: **`srs_burnerd.c`, `burnerd_req.c` and `burnerd_api.c` are GPL-3.0-only** (SPDX line in each), the rest of SRS stays GPL-3.0-or-later; they can become GPL-3.0-or-later if PenguinBurner's author confirms that licence for the daemon. Ported, credited, changes listed |
| LACT - Linux GPU Configuration Tool by Ilya Zlobintsev (<https://github.com/ilya-zlobintsev/LACT>) | SRS Burner (and `srs-burnerd`) checks whether LACT's service runs (`/run/lactd.sock` and its process name) and reads LACT's settings file (`/etc/lact/config.yaml`) for the card's saved values, the active profile and its confirmation timer (`apply_settings_timer`). It never changes that file. **Apply through LACT** (3.0, Quick tune; `lact_api.c`) talks to LACT's own service over its socket: the requests and answers it uses (`system_info`, `list_devices`, `list_profiles`, `get_gpu_config`, `set_gpu_config`, `confirm_pending_config`), their JSON shapes (the command tag and its args, struct and newtype variants), the settings' field names and LACT's error words follow LACT 0.10.1's source (`lact-schema/src/request.rs`, `response.rs`, `config.rs`, `lact-daemon/src/server.rs`, `server/handler.rs`; facts only), and the test stand-in `tests/fake-lactd.py` (SRS's own code) reads and answers them the same way. "Go back to LACT's settings" (3.0) runs LACT's own command line tool `lact cli profile set NAME` as the user; not shipped with SRS | MIT, "Copyright (c) 2023 Ilya Zlobintsev" (checked in LACT's `LICENSE` file, 2026-11-23); no code copied |
| The Linux kernel's amdgpu driver (its OverDrive and power files are documented at <https://docs.kernel.org/gpu/amdgpu/thermal.html>) | the files GPU Tuning reads and `srs-burnerd` writes - the OverDrive table `pp_od_clk_voltage` (its sections, ranges and the commands `vo`, `s`, `m`, `c`, `r`, which the test stand-in `tests/fake_sysfs.c` imitates), the power limit and hwmon - and the wording of the driver's ring timeout, GPU reset, MODE1 / MODE2 reset, VRAM lost and parser error messages that `--watch-kernel` looks for (also, best effort, i915 / xe) | GPL-2.0 (kernel); facts only (file formats, message wording), no code copied |
| NVIDIA Management Library (NVML, `libnvidia-ml.so.1`) and the driver's NVAPI (`libnvidia-api.so.1`), parts of the NVIDIA driver | `srs-burnerd` (3.0, untested on real cards) loads them at run time, only for an NVIDIA card, to read and change its clock offsets, power limit and clock lock and to READ its voltage / clock curve (NVAPI's undocumented calls, as facts from Tux Burner); SRS is not linked to them and ships neither | NVIDIA's driver licence; facts only (the published NVML interface), no code copied, nothing shipped |
| NVIDIA's `NVRM: Xid` kernel log lines (Xid errors are documented at <https://docs.nvidia.com/deploy/xid-errors/index.html>) | the lines `--watch-kernel` counts as a GPU fault for the tested card | facts only (message wording) |

## Stress & Burnin loads (2.7)

The Matrix multiply, SHA-256, Square root, memory, sync and disk-write loads are SRS's own C code (`burner.c`, the
Matrix multiply kernels of `bench_compute.c`, the SHA-256 of `bench_crypto.c`). No code is copied from the programs
below; they gave the idea of which loads to offer.

| What | Used for | Licence / terms |
|---|---|---|
| s-tui by Alex Manuskin and Gil Tsuker (<https://github.com/amanusk/s-tui>) | the choice of loads: its built-in matrix-multiply and SHA-256 burn, and its options for the `stress` tool (square-root, sync, memory and disk-write workers, bytes per worker) | GPL-2.0-or-later |
| stress by Amos Waterland (<https://github.com/resurrecting-open-source-projects/stress>) | the meaning of its `-c` (sqrt), `-i` (sync), `--vm` (memory) and `--hdd` (disk write) workers, which the side loads follow | GPL-2.0-or-later |

## Core Cycler (3.2)

The Core Cycler (`cycler.c`, `cycler_gui.c`, its loads in `cpu_loads.c`, the cores in `cpu_topo.c`, the machine-check
reader in `mce_watch.c`, the CO read in `cpu_smu.c`) is SRS's own C code. No code is copied from the programs below; they gave the ideas.

| What | Used for | Licence / terms |
|---|---|---|
| CoreCycler by sp00n (<https://github.com/sp00n/corecycler>) | the idea: test one core at a time with single-thread loads, so a core that is not stable at its Curve Optimizer value fails at its own highest boost clock, and move on to the next core when one fails | idea only, no code (CoreCycler is PowerShell driving Prime95 / y-cruncher; SRS's loads are its own) |
| ZenSMU's core cycler | the idea of a per-core cycler for Ryzen Curve Optimizer testing | idea only, no code |
| A community Bash "Ryzen Curve Optimizer Stability Tester" script (author unknown, no licence stated) | the ideas of the thread modes (one thread, both, each in turn), a custom time per core, resuming after a crash, and a temperature column | ideas only, no code |
| The Linux kernel source (<https://github.com/torvalds/linux>): its AMD machine-check decoder, `drivers/edac/mce_amd.c` | the wording of the kernel log lines SRS reads ("Corrected error", the CPU and bank line, the unit names such as "Load Store Unit" or "L3 Cache") to tie an error to a core or to a shared part | GPL-2.0 (source); facts only (message wording) |

### CO Search (4.0): the CO read (3.2) and the CO set (`cpu_smu.c`, `cpu_smu_msgs.c`, `co_search.c`, `co_run.c`)

The Core Cycler (3.2) reads each core's Curve Optimizer value through the ryzen_smu driver; the CO Search (4.0) also sets
it, one core at a time, through srs-burnerd. The code is SRS's own, and so is the search (its steps, back-off and final
round); the test it runs is the Core Cycler's, from the idea of CoreCycler by sp00n and the core cycler of ZenSMU (see
the Core Cycler table above; ideas only). The facts below come from these projects' source, read at the commits named
(Dec 2026). No code was copied.

| What | Used for | Licence / terms |
|---|---|---|
| ZenSMU by Braulio Oliveira (<https://github.com/brauliobo/zensmu>, commit e5ebbd4): `crates/zensmu-core/src/hw/profiles/mod.rs` (`get_co_per_core` per family), `ops/co/mod.rs` (the answer's low 16 bits as a signed number; the echoed-mask check), `types.rs` (`smu_mask`, the codename numbers), `transport/sysfs.rs` (the four steps through `smu_args` / `rsmu_cmd`) | the read message per family: RSMU 0xD5 Raphael / Granite Ridge, 0x7C Vermeer, 0xC3 Cezanne, 0xE1 Phoenix / Hawk Point; the argument `(CCD << 28) \| (core << 20)` (the core's number on an APU); the decoding; the idea of catching the driver's "false OK" by an echoed argument; the CCD by the L3 cache. 4.0 (the same commit): `hw/profiles/mod.rs` zen4_desktop (`set_co_per_core`: RSMU 0x06 with an MP1 0x35 fallback, and the all-core 0x07 / 0x36 that SRS never sends), `ops/co/mod.rs` (`encode_per_core_arg`; the read-back after every set), `transport/sysfs.rs` (its lock file `/run/lock/zensmu.lock` held with `flock` around each command, which SRS takes as cooperation), and its log on a Ryzen 7 7800X3D (core 3 at -25 = `0x0030FFE7`): the second source for the set message and its argument, the read-back rule, the lock | MIT (facts; ZenSMU's notice: "Copyright (c) 2026 Braulio Oliveira", MIT License) |
| ZenStates-Core by Ivan Rusanov (<https://github.com/irusanov/ZenStates-Core>, commit 869b7e8): `Hardware/Smu/Settings/Zen4Settings.cs` (`SMU_MSG_GetDldoPsmMargin = 0xD5`), `Zen5Settings.cs`, `Zen2Settings.cs` (0x7C, marked "Not sure" there), `APUSettings1_Cezanne.cs` (0xC3), `APUSettings1_Phoenix.cs` (0xE1), `Cpu.cs` (`MakeCoreMask`; an APU core by its number), `Hardware/SMU.cs` (Dragon Range uses the Zen 4 settings) | the same message IDs and core mask, as a second source (ZenSMU names ZenStates-Core as its source, so the two are not independent). 4.0: `Zen4Settings.cs` (`SMU_MSG_SetDldoPsmMargin = 0x6`, and the all-core `SMU_MSG_SetAllDldoPsmMargin = 0x7` that SRS never sends), `Hardware/Smu/Commands/SetPsmMarginSingleCore.cs` (the argument's bit layout), `Utils.cs` (`MakePsmMarginArg`: the CO's low 16 bits), `Cpu.cs` (CPUID package type 1 = Dragon Range); the history: RSMU 0x06 on Raphael in 2022-09..2022-11 (4819c50, "-40 is successfully set") and 2024-03..2026-05 (bd49a6a), MP1 0x35 in between and since 2c957d7: the per-core CO set message, its argument, the all-core message to block, the Dragon Range test | GPL-3.0 (facts only) |
| ryzen_smu by leogx9r, maintained by amkillam (<https://github.com/amkillam/ryzen_smu>, commit d298366; and ryzen_smu 0.1.7 (a Raphael-patched build)): README (the sysfs files, the codename numbers, the status codes), `drv.c` (`smu_args` takes exactly 24 bytes, `rsmu_cmd` 1 or 4, else nothing), `smu.c` (one argument buffer and no lock between programs; a command the SMU refuses at once is answered "OK" with the arguments left as they were; family 19h model 61h = Raphael) | how SRS sends one read command and reads the answer, and why it reads twice. 4.0: `smu.c` steps 6 and 7 (a refusal or a timeout is answered "OK"; the SMU's answer after a set proves nothing, so every set is read back), family 19h model 61h = Raphael for desktop and Dragon Range alike, and the package type it logs | GPL-2.0 (facts only) |
| RyzenAdj by FlyGoat and contributors (<https://github.com/FlyGoat/RyzenAdj>, commit 44438e1): `lib/api.c` (`set_coper` / `set_coall`; Dragon Range: PSMU 0x6 / 0x7), `lib/nb_smu_ops.c` (the PSMU is the RSMU) | 4.0: corroboration of the set and all-core messages on the same silicon, and a program SRS warns about (it can bypass the driver's lock through `smn`) | LGPL-3.0 (facts only) |
| Universal x86 Tuning Utility by JamesCJ60 (<https://github.com/JamesCJ60/Universal-x86-Tuning-Utility>, commit c6fa182): `Scripts/AMD Backend/RyzenSmu.cs` (AM5: RSMU 0x06 before MP1 0x35; all-core 0x07 / 0x36), `Scripts/Family.cs` (model 97 with "HX" = Dragon Range) | 4.0: corroboration, and the model-name test that keeps a Dragon Range laptop read only | GPL-3.0 (facts only) |
| RyzenAdj by FlyGoat and contributors (<https://github.com/FlyGoat/RyzenAdj>, commit 44438e1) | the units of the Zen 4 PBO limit values (PPT in mW, TDC and EDC in mA, Tctl in degrees C) and the PM-table positions of the PPT, TDC and Tctl limits | LGPL-3.0 (facts only, no code copied) |
| zenthusiast by linuxxxer (<https://github.com/linuxxxer/zenthusiast>, commit 42d3419) | the same limit units (mW, mA, degrees C) and the PM-table positions of the Raphael limit fields, as an independent second source | GPL-2.0-or-later (facts only, no code copied) |
| The Linux kernel source and documentation (<https://github.com/torvalds/linux>, v7.4-rc5 `fe6ff8d5d675`): `drivers/cpufreq/cpufreq.c`, `drivers/cpufreq/amd-pstate.c`, `kernel/power/qos.c`, `Documentation/admin-guide/pm/cpufreq.rst` and `amd-pstate.rst` | how the `boost`, `energy_performance_preference` and `scaling_max_freq` files behave (what a write returns, EBUSY / EINVAL, the clamp to the policy's limits, the boost coupling and its deferred update), used by `cpu_pstate.c`, `cpu_pstate_w.c` and the made-up cpufreq tree in `tests/fake_hw_d.c`; where the documentation and the source differ, the source is followed | GPL-2.0 (source); facts only (file behaviour), no code copied |
| ryzen_monitor by hattedsquirrel (<https://github.com/hattedsquirrel/ryzen_monitor>) | checked: it reads the PM table only and has no CO read; it takes no lock file (a mutex inside one process), so SRS cannot cooperate with it | - |

## Memory Test (4.0)

The Memory Test (`memtest.c`, `memtest_cli.c`, `memtest_gui.c`, the profiles in `memtest_profile.c`, the tests in
`memtest_algo.c`, the test process in `memtest_engine.c`, the system facts in `memtest_sys.c`, the fault layer for the
tests in `memtest_fault.c`) is SRS's own C code, **written clean-room**: from public descriptions and the textbook, with
no code copied from, and no program file opened of, any program below. Nothing inside TestMem5's `TM5.exe` or `MT0.dll`
was opened; the `.cfg` file layout was read from ordinary configuration files only. No TestMem5 profile (none by anta777,
1usmus, Ollie or serj) is shipped, copied, renamed or paraphrased into a fixture or a built-in profile: SRS's own five
profiles and its test files use SRS's own names and numbers. SRS's tests are **not** TestMem5's tests, and results are not
comparable.

| What | Used for | Licence / terms |
|---|---|---|
| TestMem5 by Serj (testmem.tz.ru) | the idea of a profile-driven sequence of memory tests with cycles, and the `.cfg` file layout the Memory Test can open (each number read by SRS's own rules, shown as "approximated" where the file does not say) | idea and file layout only; no code, no TestMem5 file shipped |
| The authors of TestMem5 profiles SRS can open: anta777, 1usmus, Ollie and serj (the author of TestMem5's Default) | named because the Memory Test is built to open their profiles | their profiles are not shipped, copied or paraphrased |
| A. J. van de Goor, *Testing Semiconductor Memories*, and the March test literature | the March tests: sweeps up and down the memory that read the value written and write its opposite; SRS's six-element March is its own | published algorithms, credited |
| memtest86 and memtest86+ (<https://github.com/memtest86plus/memtest86plus>) | the moving-inversions and bit-fade (refresh hold) ideas as publicly described | ideas only, no code (GPL) |
| stressapptest (<https://github.com/stressapptest/stressapptest>) | the idea of heavy copy traffic with every result verified (block move, wide move) | idea only, no code (Apache-2.0) |
| The Linux kernel's EDAC sysfs files (`/sys/devices/system/edac/mc/mc*/dimm*/dimm_label`, `dimm_ce_count`, `dimm_ue_count`) and its memory-failure log wording ("Memory failure: 0x...: recovery action ...") | the counts SRS reads and the lines it recognises | facts only, no code copied |
| MurmurHash3's finaliser `fmix64`, by Austin Appleby | SRS's seeded data generator (the same mix function `burner.c` uses), so a fixed seed repeats the data exactly | public domain |
| Run record, run lock, boot identity and the synced write | the same patterns as the Core Cycler (SRS's own `run_record.c`) | SRS's own code |

## CPU Tuning (4.0)

The CPU Tuning window, the CPU Monitor, Machine Checks, MSR Viewer, UMC Registers and EC Registers (live) items, `sysreport-search cpu`
and the four CPU reads of `srs-burnerd` are SRS's own C code. The facts below (register numbers, table positions, how a driver or
systemd behaves) come from the sources named, read at the versions named (Dec 2026). **No code was copied.** A table position or
register is shown only when two sources agree on it. ZenSMU's MIT notice is reproduced once, in the section "CO Search (4.0): the CO read (3.2) and the CO set" above.

| What | Used for | Licence / terms |
|---|---|---|
| ZenStates-Core by Ivan Rusanov (<https://github.com/irusanov/ZenStates-Core>, commit 869b7e8): `Hardware/PowerTable.cs` (the 0x540104 table row and the SVI3 rail layout), `Dictionaries/DDR5Dictionary.cs` (the UMC register and field names) | the PM table positions of VDDCR_SOC and VDD_MISC on Zen 4 desktop; the labels of the UMC registers and their fields | GPL-3.0 (facts only, no code copied) |
| ZenSMU by Braulio Oliveira (<https://github.com/brauliobo/zensmu>, commit e5ebbd4): `crates/zensmu-core/src/ops/pm_table/layouts.rs` | the same PM table positions as a second source (ZenSMU names ZenStates-Core as a cross-reference, so the two are not independent) | MIT (facts; see the notice above) |
| ryzen_smu by leogx9r, maintained by amkillam (<https://github.com/amkillam/ryzen_smu>, commit d298366, the 0.1.7 in use): the driver's source | how `pm_table` is refreshed (at most once per millisecond, no lock between programs), that `pm_table` is readable by every user, the `smn` file's read and write sizes (4 bytes selects a register, 8 bytes writes one; SRS only uses 4) | GPL-2.0 (facts only) |
| The Linux kernel source (<https://git.kernel.org>, v7.4-rc5): `arch/x86/include/asm/msr-index.h`, `asm/mce.h`, `arch/x86/kernel/msr.c`, `drivers/acpi/ec_sys.c`, `drivers/edac/mce_amd.c`, `drivers/edac/amd64_edac.h`, `Documentation/ABI/testing/dev-kmsg` | MSR numbers and names, which MSRs hold an address and are left out, where the MSR driver checks its capability (at open only), the `ec_sys` parameters, the names of the UMC registers and machine-check units, the kernel log's record format | GPL-2.0 (facts only) |
| systemd (<https://github.com/systemd/systemd>, v262.2): `systemd.service(5)`, `systemd.exec(5)`, `systemd.resource-control(5)` | how `OpenFile=`, `PrivateDevices=`, `DeviceAllow=` and `PrivateNetwork=` behave, so the service can be handed each CPU's MSR file read-only without a capability | LGPL-2.1-or-later (facts only) |
| AMD's public Processor Programming Reference (PPR) for family 19h and 1Ah | the memory-controller register layout and the machine-check bank names | published specification, credited |
| ZenTune | the idea of a tabbed layout for a CPU tuning window | idea only, no code |
| OCTool | the idea list of what a CPU tuning window can show, and what it must never do | ideas only, no code |
| PLATYPUS (Lipp et al., 2020; CVE-2020-8694, CVE-2020-8695, CVE-2020-12912) | the reason SRS offers no RAPL energy MSR and reads the PM table at most once a second per user | published research, credited |
| Cross-checks only, not used for any table position: SMUDebugTool (GPL-3.0), Saku Overclock.Core by Erruar (AGPL-3.0), LibreHardwareMonitor (MPL-2.0), TuxTimings (GPL-3.0), zenthusiast (GPL-2.0-or-later), ZenSMU issue #3 (a public 7950X3D table dump) | corroboration of the PM table map (cross-checks only for the table map; the one exception is zenthusiast, used as a second source for the limit positions, see the CO Search section) | facts only |

### CPU writes (4.0): live limits, boost, EPP, highest clock, manual CO, profiles (`cpu_smu.c`, `cpw_limits.c`, `cpu_pstate.c`, `cpu_pstate_w.c`, `cpu_profile.c`, the `cpw_*_gui.c` pages)

All of it is SRS's own C code. **No code was copied** from any project below, nor from ZenTune or OCTool. A message ID, a unit or a
kernel file's behaviour is used only as a fact read in the source named (Dec 2026). The manual CO uses the same set message as the CO
Search (rows of "CO Search (4.0): the CO read (3.2) and the CO set" above). ZenSMU's MIT notice is reproduced once, in that section. RyzenAdj, zenthusiast and the Linux
kernel's cpufreq files are credited for the limit units, the read-back positions and the kernel's power files in the rows of that same
section.

| What | Used for | Licence / terms |
|---|---|---|
| ZenStates-Core by Ivan Rusanov (<https://github.com/irusanov/ZenStates-Core>, commit 869b7e8): `Hardware/Smu/Settings/Zen4Settings.cs` (the RSMU set messages SetFastLimit 0x56, SetTDCVDDLimit 0x57, SetEDCVDDLimit 0x58, SetTctlMax 0x59), `Hardware/Smu/Commands/SetSmuLimit.cs` (the value in thousandths), `SetTctlMax.cs` (plain degrees C) | the four PBO limit set messages and how their value is encoded (`cpu_smu_msgs.h`, `cpu_smu.c`); SRS sends no "get" message | GPL-3.0 (facts only, no code copied) |
| ZenSMU by Braulio Oliveira (<https://github.com/brauliobo/zensmu>, commit e5ebbd4): `hw/profiles/mod.rs` (the limit messages), `ops/pm_table/layouts.rs` (the PM table positions of the limits) | the same message IDs and read-back positions as a second reading of the same lineage (ZenSMU takes them from ZenStates-Core, so the two are not independent) | MIT (facts; see the notice above) |
| Universal x86 Tuning Utility by JamesCJ60 (<https://github.com/JamesCJ60/Universal-x86-Tuning-Utility>, commit c6fa182): `Scripts/AMD Backend/RyzenSmu.cs` (the list of RSMU 0x56 to 0x59) | corroboration of the four message IDs (not shown independent of ZenStates-Core) | GPL-3.0 (facts only) |
| The Linux kernel's `cpufreq` and `amd-pstate` documentation and source (<https://github.com/torvalds/linux>, v7.4-rc5): see the row of "CO Search (4.0): the CO read (3.2) and the CO set" above | which files hold boost, the energy preference and a highest clock, and what a write to them does | as in that row (facts only, no code copied) |
| The power programs SRS warns about, read at their public source (power-profiles-daemon 96e23f2b, tuned 7e72aef7, auto-cpufreq ae942795, gamemode a74b8106, TLP 231b6b1a, system76-power 9a334723, cpupower-gui ffe7776e, CoreCtrl 3d3a46ae) | which kernel power files each one writes and when, so that SRS can name it in a warning and not fight it | facts only; no code, no licence text taken |
| ZenTune; OCTool | the idea of a tabbed layout for a CPU tuning window, and the idea list of what such a window can show and must never do (the rows above); D's Limits, Curve Optimizer and Profiles tabs follow them as ideas only | ideas only, no code |

## Memory Timings, hardware lists and ACPI (2.4)

SRS's code for these is its own. The register layouts below are facts taken from the projects named;
no code was copied from them.

| What | Used for | Licence / terms |
|---|---|---|
| ZenStates-Core / ZenTimings by Ivan Rusanov (<https://github.com/irusanov/ZenStates-Core>, <https://github.com/irusanov/ZenTimings>) | the AMD memory controller (UMC) register map, the PM table offsets of the memory clocks and SoC voltages, the DDR5 SPD and the BIOS AOD table layouts and value tables of the Memory Timings page | facts only, credited; ZenStates-Core is GPL-3.0, no code copied |
| QTuxTimings by drizzt (<https://github.com/drizzt/QTuxTimings>) and TuxTimings by Death4two (<https://github.com/Death4two/TuxTimings>) | (2.6.0) the UMC fields tMODPDA, tMRDPDA, tTRCPAGE, tWRPRE and tRDPRE of the Memory Timings page, the PM table 0x540104 positions of PPT, its limit, hotspot, VCORE, VID and the per-core voltages, temperatures and effective clocks (checked on a 7800X3D), the idea of showing the AGESA version (SRS reads it from SMBIOS), and the sysfs file of their `aod_voltages` kernel module (`/sys/kernel/aod_voltages/full_raw`, the whole AOD table), which Memory Timings reads when that module is loaded (SRS never loads it) | facts only, credited; both are GPL-3.0 (the module GPL-2.0), no code copied |
| memtest86+ by Sam Demeulemeester and contributors (<https://github.com/memtest86plus/memtest86plus>) | the AMD and Intel memory controller timing register layouts (Intel: MCHBAR, Core 6th gen to Core Ultra), a cross-check of the AMD ones | facts only, credited; memtest86+ is GPL-2.0, no code copied |
| ryzen_smu driver (leogx9r; the amkillam fork, <https://github.com/amkillam/ryzen_smu>) | SRS reads the AMD PM table and, through srs-root, the memory controller registers through this kernel driver (AUR `ryzen_smu-dkms-git`); not shipped | GPL-2.0 |
| acpi_call kernel module (<https://github.com/nix-community/acpi_call>) | Tools > ACPI method evaluation evaluates methods through it (Arch `acpi_call-dkms`); not shipped | GPL-3.0-or-later |
| JEDEC JESD301-2 (DDR5 PMIC) and the DDR5 SPD specification | the PMIC voltage codes and the SPD fields | published standards, credited |
| The PCI ID Repository (<https://pci-ids.ucw.cz>) | `pci.ids`, which Update hardware lists can download | GPL-2.0-or-later or BSD-3-Clause |
| The Linux USB ID list (<http://www.linux-usb.org/usb.ids>) | `usb.ids`, which Update hardware lists can download | the list's own terms; distributed with hwdata (GPL-2.0-or-later / BSD-3-Clause) |
| hwdata (<https://github.com/vcrhonek/hwdata>) | `pnp.ids` (PnP / monitor maker IDs, from the UEFI PNP ID list), which Update hardware lists can download | GPL-2.0-or-later (hwdata) |

## IR Blaster

| What | Used for | Licence / terms |
|---|---|---|
| elksmart-comm by Přemysl Eric Janouch (janouch), from usb-drivers (<https://git.janouch.name/p/usb-drivers>, commit d48653a) | the ELK Smart / OCRUSTAR dongle protocol (identify, learn, the transmit encoding with its Huffman variant, packet framing and checksum), ported into `ir.c`. The author's copyright and 0BSD notice are kept in the file header. SRS's changes are marked there: the kernel's usbfs replaces libusb, learning can be cancelled and has a deadline, and the 045c:0132 learn-acknowledgement fix from IR Remote's packaging is included. `tests/ir-test.sh` checks that the packets are byte-identical to `/usr/bin/elksmart-comm` | 0BSD |
| IR Remote (<https://github.com/eugenesflanagin-spec/irremote>), Copyright (C) 2026 Eugene Flanagin | the codes file (`~/.config/irremote/remotes.json`, read and written in the same format and shared with that app), the lock file, the wording, the behaviour of reset after a failed learn, and the udev rule `70-elksmart-ir.rules` | MIT |

## Data in the Power & Cost page

SRS shows these figures unchanged, apart from unit conversion (cents to currency units) and
reformatting. The organisations below are not responsible for SRS's use of their data. The tables
are made by `tools/gen_power_rates.py` from the files listed in that script; the dates are those of
the copies in SRS 2.3.0.

| Data | Source | Licence / terms |
|---|---|---|
| US average residential electricity price by state (`power_rates_data.inc`) | U.S. Energy Information Administration, *Electric Power Monthly*, Table 5.6.B, year to date through August 2026: <https://www.eia.gov/electricity/monthly/xls/table_5_06_b.xlsx> | U.S. government work, public domain; source credited as EIA asks |
| US electric utility by ZIP code, with its average residential price (`data/power-zip-rates.tsv`) | National Renewable Energy Laboratory (NREL), *U.S. Electric Utility Companies and Rates: Look-up by Zip Code (2024)*, from EIA Form EIA-861 data: <https://catalog.data.gov/dataset/u-s-electric-utility-companies-and-rates-look-up-by-zip-code-2024> (files at <https://data.openei.org/files/8563/>) | Creative Commons Attribution 4.0 (CC BY 4.0); reformatted by SRS (one line per utility and per ZIP code) |
| European household electricity prices by country | Eurostat, dataset `nrg_pc_204` (households, 2 500-4 999 kWh a year, all taxes and levies), 2026-S1: <https://ec.europa.eu/eurostat/databrowser/view/nrg_pc_204/default/table> | Reuse authorised with the source acknowledged (<https://ec.europa.eu/eurostat/web/main/help/copyright-notice>). Eurostat is not responsible for SRS's use of the data. |
| Great Britain energy price cap (GB average, Direct Debit), 1 October to 31 December 2026 | Ofgem: <https://www.ofgem.gov.uk/your-energy-supply/your-energy-bill/energy-price-cap-unit-rates-and-standing-charges> | Published figures, credited to Ofgem |
| Grid CO2 intensity by country (gCO2e/kWh) | Ember, *Yearly electricity data*: <https://ember-energy.org/data/yearly-electricity-data/> | Creative Commons Attribution 4.0 (CC BY 4.0) |
| 80 PLUS efficiency levels (PSU presets) | Wikipedia, "80 Plus" (<https://en.wikipedia.org/wiki/80_Plus>), citing CLEAResult, the certifier (<https://www.clearesult.com/80plus/program-details>) | Facts, credited |
| Montech CENTURY II 1200W preset | HWbusters review (<https://hwbusters.com/psus/montech-century-ii-1200w-atx-v3-1-psu-review/7/>, <https://hwbusters.com/psus/montech-century-ii-1200w-atx-v3-1-psu-review/11/>): Cybenetics Platinum average efficiency, under 70 % at 2 % load; PCPartPicker: 80 PLUS Gold certified | Facts, credited; the curve is derived, not copied |
| Typical part figures (fans, drives, memory, chipset) | Samsung 980 PRO data sheet, Noctua NF-A12x25 specification, reseller spec sheets for the Seagate ST4000NM0033, published AMD Promontory 21 figures | Facts, credited here |

## Benchmarks

The benchmarks are SRS's own code, written from published sources.

| What | Source | Licence / terms |
|---|---|---|
| CPU Benchmark (Dhrystone, Whetstone) and the Whetstone load of Stress & Burnin | Dhrystone 2.1 (R. P. Weicker, 1988): its published C source's structure and names (`Rec_Type`, `Ptr_Glob`, `Proc_1` .. `Proc_8`, `Func_1` .. `Func_3`), its globals made per thread so every CPU runs its own copy; Whetstone (H. J. Curnow and B. A. Wichmann, 1976): the published benchmark, double precision, in MWIPS | published benchmarks, freely distributed; credited; rewritten for SRS (`bench.c`, `burner.c`) |
| SRS Pi | the Chudnovsky series (D. V. and G. V. Chudnovsky, 1988) and the Gauss-Legendre / Brent-Salamin AGM (1976); reference checksums computed once with [mpmath](https://mpmath.org) | published methods; mpmath (BSD licence) is not part of SRS |
| Crypto | FIPS 197 (AES) and FIPS 180-4 (SHA-256), with their published test vectors | U.S. government standards |
| Prime Sieve | the sieve of Eratosthenes; known prime counts pi(10^n) | published facts |
| Cache & Memory | the measuring engine of Linux System Audit (LSA) 0.2.0, the author's own project (GPL-2.0-or-later), now part of SRS | GPL-2.0-or-later (LSA); in SRS under GPL-3.0-or-later |
| CPU Compute | matrix multiply: the register-blocked micro-kernel described in K. Goto and R. van de Geijn, "Anatomy of High-Performance Matrix Multiplication" (2008), as used in GotoBLAS / BLIS; FFT: iterative radix-2 Cooley-Tukey (J. W. Cooley and J. W. Tukey, 1965), with the usual 5 N log2 N operation count (as used by benchFFT); N-body: direct-sum gravity with Plummer softening (H. C. Plummer, 1911; S. Aarseth); Mandelbrot: the escape-time algorithm (B. Mandelbrot, 1980); ray tracer: Whitted-style recursive ray tracing (T. Whitted, 1980); vector code: the Intel Intrinsics Guide | published methods; all code written for SRS, none copied |
| GPU Benchmark | the Vulkan 1.1 specification and SPIR-V (Khronos, <https://registry.khronos.org/vulkan/>) for the compute pipelines and timestamp queries; peak multiply-add by long chains of fused multiply-adds per thread, memory bandwidth by large streaming reads / writes / copies, both widely published measuring methods | public specification; all code and shaders written for SRS, none copied |
| GPU Compute comparison | the back ends' own public documentation (Vulkan, HIP, CUDA, OpenCL) and the vendor libraries' public APIs (hipBLAS, cuBLAS, CLBlast), loaded at run time when installed. 2.6.0: facts about wave width, Rusticl's buffers and profiling queues from the Mesa source (<https://gitlab.freedesktop.org/mesa/mesa>, MIT) and about HIP's barriers from ROCm's public HIP header (<https://github.com/ROCm/HIP>, MIT). 4.1: the hipBLASLt / cuBLASLt public APIs (the installed headers), rocBLAS's and hipBLASLt's kernel file names as installed (read, not copied), and from ZLUDA's public source (<https://github.com/vosen/ZLUDA>, MIT / Apache-2.0; v7-preview.23: the cuBLASLt type values and the compute capability 8.5 it reports by default) | public documentation and facts read from public source; no code copied |
| GPU Burnin | gpu-burn by Ville Timonen (<https://github.com/wilicc/gpu-burn>, BSD-2-Clause, "Copyright (c) 2020, Ville Timonen", and its ROCm / HIP port gpu-burn-rocm): the idea of a GPU burn-in by repeated matrix multiplications whose results are compared with a reference, errors counted | inspiration only; all code written for SRS, none copied |
| Network | Cloudflare speed test (<https://speed.cloudflare.com>): the public endpoints `GET /__down?bytes=N` and `POST /__up` are the default server - a public service run by Cloudflare, Inc. (the endpoints its own speed test page uses), not a documented API; SRS is not affiliated with Cloudflare and uses no Cloudflare code | public service, used as is |
| Everyday Work | xxHash64: the xxHash design by Yann Collet (BSD-2-Clause reference, <https://github.com/Cyan4973/xxHash>), written for SRS from the published specification and checked against its known values; CRC32 (IEEE 802.3, polynomial 0xEDB88320) and CRC32C (Castagnoli, 0x82F63B78), slicing-by-8 after M. Kounavis and F. Berry (Intel); FNV-1a (G. Fowler, L. C. Noll, K.-P. Vo); Boyer-Moore-Horspool (R. N. Horspool, 1980); multikey quicksort (J. Bentley and R. Sedgewick, 1997); LSD radix sort (textbook) | published methods; all code written for SRS, none copied |
| OS Latency | Linux and POSIX interfaces as documented in the Linux man-pages project (<https://man7.org/linux/man-pages/>) and the kernel documentation (<https://docs.kernel.org/>: sched_ext, transparent huge pages, clock sources); pipe ping-pong timing of context switches, a widely published method | public documentation; no code copied |
| SLC cache size test and Drive memory (DRAM) | the NVM Express Base Specification (Identify Controller: the HMPRE field, host memory buffer preferred size, in 4 KiB units; <https://nvmexpress.org/specifications/>); nvme-cli (`nvme id-ctrl`, run read only by `srs-root`; <https://github.com/linux-nvme/nvme-cli>); the btrfs documentation on NOCOW and `chattr +C` (<https://btrfs.readthedocs.io/>); `open(2)` O_DIRECT in the Linux man-pages | Public specifications and documentation: facts only, no code copied |
| Huge pages and TLB (OS Latency context lines, Memory Latency 2 MiB column and TLB-bound label) | the kernel documentation `admin-guide/mm/transhuge` (<https://docs.kernel.org/admin-guide/mm/transhuge.html>); `proc(5)` for `/proc/buddyinfo`, `/proc/meminfo`, `/proc/vmstat` and `/proc/self/smaps` (<https://man7.org/linux/man-pages/>) | Public documentation: facts only, no code copied |

## Problems and errors: the explanations (3.1)

The explanations in `data/explain/` (what a log line means, does it matter, what you can do) and the MSRs item's
decimal table are SRS's own words and code (GPL-3.0-or-later). Each entry's message text was looked up in the source
that prints it, and the entry's `sources:` lines name that file and quote the few words of the message it matches
(facts only; no code of these projects is in SRS).

| Source | Used for | Licence / terms |
|---|---|---|
| The Linux kernel source (<https://github.com/torvalds/linux>, tags v6.12, v7.3 and v7.4-rc5, and older or newer tags where an entry names them) and its documentation (<https://docs.kernel.org/>) | the kernel's message texts (USB, NVMe, SATA / SCSI, block layer, Btrfs, ext4 / jbd2, XFS, FAT, NTFS3, amdgpu, i915, nouveau, ACPI, PCIe AER, IOMMU, machine checks, EDAC, thermal, lockups, OOM, modules, Bluetooth, Wi-Fi, Ethernet, HD Audio) and what they mean | GPL-2.0 (source); the documentation's own licences |
| systemd (<https://github.com/systemd/systemd>, tag v257, and <https://www.freedesktop.org/software/systemd/man/>) | the systemd, journald, udev, coredump and unit-file message texts and the man pages they point to | LGPL-2.1-or-later (source); the man pages' own terms |
| NVIDIA's open GPU kernel modules (<https://github.com/NVIDIA/open-gpu-kernel-modules>, 560.35.03) and NVIDIA's Xid error documentation (<https://docs.nvidia.com/deploy/xid-errors/>) | the "NVRM: Xid" and "fallen off the bus" lines | MIT / GPL-2.0 (source); NVIDIA's documentation terms |
| The Linux man-pages project (<https://man7.org/linux/man-pages/>) and the Btrfs documentation (<https://btrfs.readthedocs.io/>) | error numbers, chmod and other commands named in "What you can do", Btrfs terms | the pages' own licences |
| AMD, *Processor Programming Reference (PPR) for AMD Family 19h Model 61h, Revision B1 Processors* (document 56713, rev. 3.05) and *BIOS and Kernel Developer's Guide for AMD Family 15h Models 00h-0Fh* (42301, rev. 3.14) | the bit positions of the P-state fields in the MSRs item's decimal table (PstateMaxVal, CurPstateLimit, PstateCmd, CurPstate) | AMD's published documents (facts only) |

## X3D V-Cache, interrupts, AOD, Run on, run conditions and power extras (4.3)

The X3D V-Cache panel (`x3d_cache.c`), Where Interrupts Land and the per-core interrupt note (`irq_map.c`), the AMD
overclocking interface line (`aod.c`), Run on one CCD, the amd-pstate extras (`pstate_extra.c`), the run conditions
(`runcond.c`), the PCIe power-saving line (`pcie_pm.c`), archmode in the other-programs warning (`cpu_pstate.c`) and the
battery charge limits (`sec_sensors.c`) are SRS's own C code, and all of them only read. **No code was copied or adapted**
from the projects below; each new file names in its header what it took from them (the charge-limit code, in the
older file `sec_sensors.c`, says so in a comment above it).

| What | Used for | Licence / terms |
|---|---|---|
| x3d-toggle by the X3D-Toggle project (<https://github.com/X3D-Toggle/x3d-toggle>, 2.1.1) | facts and patterns only: `scripts/framework/ccd.sh`'s L3 rule (CCDs told apart by L3 size, equal L3 of 64 MB or more = V-Cache on all, the V-Cache CCD may be listed second), the `amd_x3d_mode` sysfs paths of `src/sysfs.c` and `src/daemon/modes.c`, `src/irq.c`'s per-device grouping by driver name (`irq_status()`; the current-cores column and the per-core note are SRS's own), `src/aod.c`'s guard pattern (`aod_probe_knob_bounds`, `aod_validate_guarded_knob`, `aod_apply_limits`, recorded as a comment for a later option; no write code exists in SRS); the idea of Run on one CCD (`src/stress.c` moves a load from one CCD to the other, `scripts/framework/ccd.sh` builds a CPU mask per CCD); and the idea of showing amd-pstate's `dynamic_epp` and `amd_pstate_floor_freq` (read in its `src/daemon/config.c`, `src/gtk4/pages/gui_cpu.c`, `src/gtk4/popups/popup_topology.c`; idea and file names only) | GPL-3.0-or-later (facts, patterns and ideas only, no code copied) |
| archmode by the ArchMode Contributors (theofficalnoodles) (<https://github.com/theofficalnoodles/ArchMode>) | ideas only: recording the run conditions with benchmark results; the PCIe runtime power-management count; naming its background loops (`scaling`, `automode`, `charger`) in CPU Tuning's other-programs warning; the battery charge-limit line | MIT (idea only, no code adapted) |
| The Linux kernel's public patch series for amd-pstate: "[PATCH v6 1/5] cpufreq/amd-pstate: Add dynamic energy performance preference" (Mario Limonciello, <https://lkml.iu.edu/hypermail/linux/kernel/2603.3/11247.html>), "[PATCH v3 5/9] cpufreq/amd-pstate: Remove amd_dynamic_epp cmdline and dynamic_epp sysfs" (K Prateek Nayak, <https://lkml.iu.edu/hypermail/linux/kernel/2607.3/04281.html>), "[PATCH v4 06/12] amd-pstate: Add sysfs support for floor_freq and floor_count" (Gautham R. Shenoy, <https://lkml.iu.edu/hypermail/linux/kernel/2603.3/06091.html>) and its documentation patch (<https://lkml.iu.edu/hypermail/linux/kernel/2603.2/11181.html>) | the file names and values the amd-pstate extras read (`dynamic_epp`, `energy_performance_preference` = `dynamic`, `amd_pstate_floor_freq`); not merged yet, so untested on a real kernel | facts (published kernel patches, under the kernel's own licence; no code copied) |
| The Linux kernel's documentation and ABI files (<https://docs.kernel.org/>) | `/proc/interrupts` and `/proc/irq/N/*_affinity_list`, the `amd_x3d_vcache` driver's `amd_x3d_mode`, the PCI `power/control` and `link/*aspm` files, `pcie_aspm`'s `policy`, the power-supply class's `charge_control_start_threshold`, `charge_control_end_threshold` and `charge_behaviour` | facts |

## Licence texts of the third-party parts

The parts of SRS that follow or port other projects keep those projects' notices. The rest of SRS is
GPL-3.0-or-later (see LICENSE). The Cache & Memory engine is by the same author and came from
Linux System Audit (LSA) as GPL-2.0-or-later code; inside SRS it is used under its "or later" option, as
GPL-3.0-or-later.

### MIT licence - amdgpu_top and libdrm_amdgpu_sys (The Big Top's GPU view, `gpu_top*.c`, `gpu_top*.h`, `gpu_top_metrics.inc`)

```
Copyright (c) 2023 Umio Yasuno

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### MIT licence - IR Remote (IR Blaster's codes file, wording and udev rule, in `ir.c` and `gui_ir.c`)

```
Copyright (C) 2026 Eugene Flanagin

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

### 0BSD licence - elksmart-comm (IR Blaster's dongle protocol, ported in `ir.c`)

```
Copyright (c) 2024, Přemysl Eric Janouch <p@janouch.name>

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```
