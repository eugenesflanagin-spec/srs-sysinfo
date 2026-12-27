# sysreport-search / SRS - one C source set, one image per platform, the way SIV
# ships SIV64X.exe, SIV32X.exe, ... from a single code base.
#
#   make            all images into dist/
#   make check      parity + GUI smoke tests are in the job scripts; this checks headers
#   make install    native CLI + native GTK GUI + Windows images under ~/.local
#
# Full paths for compilers: /opt/aocc/bin shadows bare gcc/clang on this box.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.

CC        := /usr/bin/gcc
CC32      := /usr/bin/gcc -m32
CCA64     := /usr/bin/aarch64-linux-gnu-gcc
MINGW64   := /usr/bin/x86_64-w64-mingw32-gcc
MINGW32   := /usr/bin/i686-w64-mingw32-gcc
WINDRES64 := /usr/bin/x86_64-w64-mingw32-windres
WINDRES32 := /usr/bin/i686-w64-mingw32-windres

WFLAGS    := -std=c11 -Wall -Wextra -Wno-format-truncation -ffp-contract=off
# -ffp-contract=off: no fused multiply-add the source did not ask for (gcc -std=gnu11 and clang fuse by default),
# so the CPU Compute Mandelbrot check matches exactly with every compiler and CFLAGS
CFLAGS    ?= -O2
BASE      = $(WFLAGS) $(CFLAGS)
CORE      := core.c cli.c
HDRS      := srs.h
# the SIV section engine (Linux images): every SIV item, the burner and the benchmarks
SECS      := sec_core.c sec_stubs.c sec_cpu.c sec_machine.c mem_timings.c lists.c sec_sensors.c sec_storage.c sec_network.c \
             sec_os.c sec_gpu.c sec_bus.c sec_tools.c sec_siv.c burner.c bench.c bench_pi.c bench_crypto.c \
             bench_prime.c bench_cachemem.c bench_storage.c bench_os.c thp_info.c slc.c bench_compute.c bench_work.c bench_net.c \
             bench_gpu.c bench_gpuburn.c bench_gpucompare.c gpu_vk.c gpu_backend.c gpu_rocm.c gpu_libscan.c gpuburn_vk.c gpuburn_rt.c gpuburn_cl.c cuda_toolkit.c guide.c cpu_clock.c \
             gpu_top.c gpu_top_amd.c gpu_top_nvml.c ir.c kmsg_watch.c gpu_tune.c burner_card.c burner_plan.c burner_nvplan.c burner_fan.c burner_live.c burner_warn.c tjson.c burner_search.c gpu_tune_run.c runenv.c burner_profile.c burner_expert.c burner_expert_out.c explain.c cpu_topo.c mce_watch.c cpu_loads.c cycler.c cpu_smu.c core_test.c run_record.c load_gate.c co_search.c cpu_smu_msgs.c cpu_tune.c co_run.c \
             memtest_profile.c memtest_algo.c memtest_fault.c memtest_sys.c memtest_engine.c memtest.c memtest_cli.c \
             cpu_pm.c cpu_mon.c mce_monitor.c cpu_hwread.c cpu_hwread_client.c cpu_checks.c cpu_pstate.c cpu_profile.c \
             reset_hist.c
SECS      += gpu_energy.c sensor_log.c sensor_log_src.c   # 4.2.1 F2: the GPU energy counter (Power & Cost, the sensor log); the CSV sensor log
SECHDRS   := sec.h cpu_clock.h burner.h bench.h bench_cachemem.h bench_os.h thp_info.h slc.h bench_compute.h bench_work.h bench_net.h \
             bench_gpu.h bench_gpuburn.h bench_gpucompare.h gpu_vk.h gpu_backend.h gpu_fill.h gpu_libscan.h gpuburn_vram.h gpu_kernels.h gpu_kernels_ptx.inc cuda_toolkit.h bench_gpu_spv.inc sec_default_save.inc guide_map.inc \
             gpu_top.h gpu_top_int.h gpu_top_metrics.inc ir.h kmsg_watch.h gpu_tune.h burner_card.h burner_plan.h burner_nvplan.h burner_fan.h burner_live.h burner_warn.h burner_agree.h tjson.h burner_search.h gpu_tune_run.h runenv.h burner_profile.h burner_expert.h explain.h explain_data.inc cpu_topo.h mce_watch.h cpu_loads.h cycler.h cpu_smu.h core_test.h run_record.h load_gate.h co_search.h cpu_smu_msgs.h cpu_tune.h cpu_agree.h co_run.h \
             memtest_profile.h memtest_algo.h memtest_fault.h memtest_sys.h memtest_engine.h memtest.h memtest_builtin.inc \
             cpu_pm.h cpu_mon.h mce_monitor.h cpu_hwread.h cpu_checks.h cpu_pstate.h cpu_profile.h reset_hist.h
HDRS      += live_note.h   # 4.0 chain D, Task 16: the one live-settings note line of the other reports
SECHDRS   += gpu_coopmat.h   # 4.2 part B: gpu_vk.h includes it (cooperative-matrix shape and block layout)
SECHDRS   += gpu_energy.h sensor_log.h
# 4.3: Boot Check (bootcheck_*.c), how the last start-up ended (bootend.c), the busy-PC sampler (busy.c), vs last / vs best
# (bench_cmp.c). Task 1 made them stubs with the shared headers; streams A - D fill them in without editing this file
SECS      += bootcheck_snap.c bootcheck_state.c bootcheck_collect.c bootcheck_il.c bootcheck_render.c bootend.c busy.c bench_cmp.c
SECHDRS   += bootcheck.h bootcheck_share.h bootend.h busy.h bench_cmp.h
# 4.3 streams: stream F/G append their new .c files here (Tasks 24/30/34/37), never to individual link lines.
# T43LIB is the 4.3 report-engine files plus the readers their code links against (reset_hist.c and what it reads with).
# Every hand-listed test link below that names a file a 4.3 stream changes (bench*.c, cpu_checks.c, cycler.c, core_test.c,
# cpu_tune.c, cpu_pstate.c, reset_hist.c, the memtest engine's bench_cachemem.c) adds $(call t43,<that line's own files>):
# T43LIB minus the files the line already names, so nothing is linked twice. Those links use -Wl,--gc-sections, so only the
# 4.3 functions a test really reaches are kept (ASan keeps every global, so a 4.3 file's globals must not point at code
# outside T43LIB). Not in T43LIB on purpose, because tests stand in for them: sec_core.c (the so_* output: several tests
# define their own so_*, others have no sec_* item tables), plat_posix.c, and bench.c (bench_lock_other, bench_save_render).
# So 4.3 code that the bench / CPU-check / memtest tests reach must not call so_*, plat_* or bench.c functions
# (bench_build_tag) itself: hand those in from the caller, or keep them in functions those tests never reach
T43LIB    := bootcheck_snap.c bootcheck_state.c bootcheck_collect.c bootcheck_il.c bootcheck_render.c bootend.c busy.c bench_cmp.c \
             reset_hist.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c runenv.c
T43HDRS   := bootcheck.h bootcheck_share.h bootend.h busy.h bench_cmp.h reset_hist.h mce_monitor.h mce_watch.h explain.h explain_data.inc cpu_topo.h tjson.h runenv.h
# 4.3 F (Task 24): the X3D V-Cache panel, where interrupts land, AOD detection. In SECS and in T43LIB, because C's hooks
# (Task 29) call irq_map.c / x3d_cache.c from cycler.c and the CPU checks, whose test links use T43LIB
SECS      += x3d_cache.c irq_map.c aod.c
SECHDRS   += x3d_cache.h irq_map.h aod.h
T43LIB    += x3d_cache.c irq_map.c aod.c
T43HDRS   += x3d_cache.h irq_map.h aod.h
# 4.3 F (Task 30): the amd-pstate extras (dynamic EPP, floor frequency) of the CPU section, read-only. In SECS and T43LIB
# like Task 24's files (the CPU section's hook may be reached from a T43LIB test link)
SECS      += pstate_extra.c
SECHDRS   += pstate_extra.h
T43LIB    += pstate_extra.c
T43HDRS   += pstate_extra.h
# 4.3 G (Task 34): the run conditions of a benchmark (governor, EPP, boost, clock range, tuned, sched_ext, THP, I/O
# scheduler). In SECS and T43LIB like F's files: C's bench hooks (Task 36) and D's bench_cmp.c (Task 35) call it from code
# whose tests link T43LIB. It reads through cpu_pstate.c (cpw_ps_read) and thp_info.c, two leaf files (libc only), so they
# join T43LIB too (already in SECS); the t43 filter-out keeps the lines that name them from linking them twice
SECS      += runcond.c
SECHDRS   += runcond.h
T43LIB    += runcond.c cpu_pstate.c thp_info.c
T43HDRS   += runcond.h cpu_pstate.h thp_info.h
# 4.3 G (Task 37): the PCIe power-saving summary (runtime PM count, ASPM policy, per-link L1). In SECS and T43LIB like the
# files above: the Power Usage page (perf_view.c) and A's Task 38 (sec_os.c) call it; libc only, no so_* / plat_* / bench.c
SECS      += pcie_pm.c
SECHDRS   += pcie_pm.h
T43LIB    += pcie_pm.c
T43HDRS   += pcie_pm.h
t43        = $(filter-out $(1),$(T43LIB))
# -ldl on the Linux link lines: the benchmarks load optional libraries (zlib, zstd, lz4, xz, libcurl) at
# run time with dlopen, and so do the GPU benchmarks (libvulkan, ROCm/HIP, CUDA, OpenCL, hipBLAS, cuBLAS, CLBlast);
# glibc 2.34+ has dlopen in libc, older glibc needs libdl. The GPU shaders are pre-compiled into
# bench_gpu_spv.inc, so no shader compiler is needed to build (make gpu-shaders regenerates it); the CUDA
# kernels likewise as PTX in gpu_kernels_ptx.inc (make cuda-ptx regenerates it with clang)
# FORTIFY_SOURCE like the distro and AppImage release builds, so a too-small buffer (realpath needs PATH_MAX)
# aborts in every build, not only in the release one (2.3.1). A packager's own -D_FORTIFY_SOURCE wins.
LINUX     := -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread $(if $(findstring _FORTIFY_SOURCE,$(CFLAGS) $(CPPFLAGS)),,-D_FORTIFY_SOURCE=2)

# --- PE layout copied field-for-field from SIV64X.exe / SIV32X.exe (objdump -p) ---
#   system msvcrt.dll (not UCRT), GUI subsystem, ImageBase 0x1000000,
#   stack 0x1800000 reserve / 0x200000 commit, OS version 6.00, TS-aware + dynamic base.
PE_COMMON := -mwindows -mcrtdll=msvcrt-os -static-libgcc -s \
             -Wl,--image-base,0x1000000 -Xlinker --stack -Xlinker 0x1800000,0x200000 \
             -Wl,--major-os-version,6 -Wl,--minor-os-version,0 \
             -Wl,--tsaware -Wl,--dynamicbase
PE64      := $(PE_COMMON) -Wl,--major-subsystem-version,5 -Wl,--minor-subsystem-version,2 \
             -Wl,--disable-nxcompat -Wl,--disable-high-entropy-va
PE32      := $(PE_COMMON) -Wl,--major-subsystem-version,5 -Wl,--minor-subsystem-version,0 \
             -Wl,--nxcompat
WINLIBS   := -lcomdlg32 -lshell32 -lole32 -lsetupapi -lgdi32 -luser32 -lkernel32
WINSRC    := gui.c plat_win32.c $(CORE)

DIST := dist

all: cli-x86_64 cli-i686 cli-aarch64 gui win64 win32 data

cli-x86_64: $(DIST)/linux-x86_64/sysreport-search
cli-i686: $(DIST)/linux-i686/sysreport-search
cli-aarch64: $(DIST)/linux-aarch64/sysreport-search
win64: $(DIST)/win/SRS64X.exe
win32: $(DIST)/win/SRS32X.exe
gui: $(DIST)/linux-x86_64/srs-gui

$(DIST)/linux-x86_64/sysreport-search: $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) -s -o $@ $(CORE) plat_posix.c $(SECS) -lm -ldl

$(DIST)/linux-i686/sysreport-search: $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS)
	@mkdir -p $(@D)
	$(CC32) $(BASE) $(LINUX) -s -o $@ $(CORE) plat_posix.c $(SECS) -lm -ldl

$(DIST)/linux-aarch64/sysreport-search: $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS)
	@mkdir -p $(@D)
	$(CCA64) $(BASE) $(LINUX) -s -o $@ $(CORE) plat_posix.c $(SECS) -lm -ldl

# the Windows images' version resource follows SRS_VERSION in srs.h (major, minor, patch as numbers; srs.rc makes the text)
SRS_VER  := $(shell sed -n 's/^\#define SRS_VERSION "\([0-9.]*\)".*/\1/p' srs.h)
RCVER    := $(subst ., ,$(SRS_VER))
RCDEFS   := -DSRS_RC_MAJ=$(word 1,$(RCVER)) -DSRS_RC_MIN=$(word 2,$(RCVER)) -DSRS_RC_PAT=$(word 3,$(RCVER))

$(DIST)/win/srs64.res.o: srs.rc srs.h srs.ico srs.manifest
	@mkdir -p $(@D)
	$(WINDRES64) $(RCDEFS) srs.rc -O coff -o $@

$(DIST)/win/srs32.res.o: srs.rc srs.h srs.ico srs.manifest
	@mkdir -p $(@D)
	$(WINDRES32) $(RCDEFS) srs.rc -O coff -o $@

$(DIST)/win/SRS64X.exe: $(WINSRC) $(HDRS) $(DIST)/win/srs64.res.o
	$(MINGW64) $(BASE) -DSRS_NO_MAIN -o $@ $(WINSRC) $(DIST)/win/srs64.res.o $(PE64) $(WINLIBS)

$(DIST)/win/SRS32X.exe: $(WINSRC) $(HDRS) $(DIST)/win/srs32.res.o
	$(MINGW32) $(BASE) -DSRS_NO_MAIN -o $@ $(WINSRC) $(DIST)/win/srs32.res.o $(PE32) $(WINLIBS)

# native Linux GUI: plain C + GTK3, same core, glibc + GTK only (no wine).
# The Power & Cost page (power*.c) is GUI-only and the only user of SQLite, so the CLI images and
# their i686 / aarch64 cross builds keep linking libm alone.
GTKFLAGS := $(shell pkg-config --cflags gtk+-3.0 sqlite3)
GTKLIBS  := $(shell pkg-config --libs gtk+-3.0 sqlite3)
POWER    := power.c power_src.c power_model.c power_db.c power_rates.c
POWERHDR := power.h power_src.h power_model.h power_db.h power_rates.h power_rates_data.inc gpu_energy.h
# the GTK GUI's own extra sources (main window: sortable tables, tab lineups, startup manager)
GUIX     := tblsort.c gui_ir.c gpu_top_gui.c gpu_tune_gui.c gpu_tune_search_gui.c gpu_tune_profile_gui.c gpu_tune_quick_gui.c lact_api.c gpu_tune_live_gui.c gpu_tune_expert_gui.c perf_data.c perf_view.c perf_admin.c perf_tray.c perf_sni.c perf_autostart.c perf_procs.c explain_gui.c cycler_gui.c co_search_gui.c agree_dialog.c memtest_gui.c cpu_tuning_gui.c cpu_tuning_mon_gui.c cpu_tuning_checks_gui.c
GUIX     += sensor_log_gui.c   # 4.2.1 F2: the Sensors tab's CSV sensor log
GUIX     += bootcheck_gui.c bootcheck_notify_gui.c srs_notify.c   # 4.3: the Boot Check page, its notification (no window), the sender
# chain D's CPU Tuning pages (4.0 Task 13). NOT in GUIX: cpw_gui.c defines ctw_install_pages, which C's header declares weak, so a build that
# also links tests/ctw_hook_probe.c (C's probe) would silently keep D's definition and lose the probe's. GUIXD goes only into the real srs-gui
# links below (the release build and the native one); C's own test builds stay C-only
GUIXD    := cpw_gui.c cpw_limits_gui.c cpw_co_gui.c cpw_profiles_gui.c
GUIXDHDRS := cpw_gui.h
GUIXHDRS := tblsort.h gui_tabs.inc gui_ir.h gpu_top_gui.h gpu_tune_gui.h gpu_tune_gui_dlg.h gpu_tune_quick_gui.h lact_api.h perf_data.h perf_view.h perf_admin.h perf_tray.h perf_sni.h perf_autostart.h perf_procs.h explain_gui.h cycler_gui.h co_search_gui.h agree_dialog.h memtest_gui.h cpu_tuning_gui.h load_terms_gui.h sensor_log_gui.h
GUIXHDRS += bootcheck_gui.h srs_notify.h
$(DIST)/linux-x86_64/srs-gui: gui_gtk.c $(GUIX) $(GUIXD) $(GUIXDHDRS) plat_posix.c $(POWER) $(CORE) $(SECS) $(HDRS) $(SECHDRS) $(GUIXHDRS) $(POWERHDR)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) -Wno-deprecated-declarations -DSRS_NO_MAIN $(GTKFLAGS) -s -o $@ gui_gtk.c $(GUIX) $(GUIXD) plat_posix.c $(POWER) $(CORE) $(SECS) $(GTKLIBS) -lm -ldl

# unit tests of the power arithmetic and history database, with synthetic counter data; 4.2.1: Power & Cost's counter reader
# with a driver that holds its value 1 - 2 s (tests/psrc_held_unit.c: a made-up counter file in a temp folder); 4.2.1 F2: the GPU
# energy counter (tests/gpu_energy_unit.c)
test-power: $(DIST)/test/test_power $(DIST)/test/psrc-held-unit $(DIST)/test/gpu-energy-unit
	$(DIST)/test/test_power
	$(DIST)/test/psrc-held-unit
	$(DIST)/test/gpu-energy-unit
# 4.2.1 F2: the amdgpu gpu_metrics energy counter (gpu_energy.c) and Power & Cost's use of it, on made-up gpu_metrics blobs
$(DIST)/test/gpu-energy-unit: tests/gpu_energy_unit.c power_src.c power_model.c plat_posix.c gpu_energy.c power_src.h power_model.h gpu_energy.h gpu_top_metrics.inc srs.h
	@mkdir -p $(@D)
	$(CC) $(BASE) -D_DEFAULT_SOURCE -o $@ tests/gpu_energy_unit.c power_src.c power_model.c plat_posix.c gpu_energy.c -lm
$(DIST)/test/psrc-held-unit: tests/psrc_held_unit.c power_src.c power_model.c plat_posix.c gpu_energy.c power_src.h power_model.h gpu_energy.h gpu_top_metrics.inc srs.h
	@mkdir -p $(@D)
	$(CC) $(BASE) -D_DEFAULT_SOURCE -o $@ tests/psrc_held_unit.c power_src.c power_model.c plat_posix.c gpu_energy.c -lm
$(DIST)/test/test_power: tests/test_power.c power_model.c power_db.c power_model.h power_db.h
	@mkdir -p $(@D)
	$(CC) $(BASE) -D_DEFAULT_SOURCE $(shell pkg-config --cflags sqlite3) -o $@ tests/test_power.c power_model.c power_db.c $(shell pkg-config --libs sqlite3) -lm

# ship the open data files beside the Windows images, the way SIV ships PCIDEVS.txt; from this PC's hwdata package,
# or (release step 4 in packaging/README.md) from a folder with the newest hwdata lists: make -B data HWDATA_DIR=...
HWDATA_DIR ?= /usr/share/hwdata
data: $(DIST)/win/pci.ids $(DIST)/win/usb.ids
$(DIST)/win/%.ids: $(HWDATA_DIR)/%.ids
	@mkdir -p $(@D)
	cp $< $@

# 4.2 part D: the companion menu entries (srs-benchmark, srs-burnin, srs-sysreport .desktop) name icons of their own,
# so an icon theme can draw each one differently; SRS installs each as a link to srs.png (the same picture without such a theme)
COMPANION_ICONS := srs-benchmark srs-burnin srs-sysreport
PREFIX ?= $(HOME)/.local
install: cli-x86_64 gui win64 win32 data
	install -Dm755 $(DIST)/linux-x86_64/sysreport-search $(PREFIX)/bin/sysreport-search
	install -Dm755 $(DIST)/linux-x86_64/srs-gui $(PREFIX)/bin/srs-gui
	install -Dm755 srs-root.sh $(PREFIX)/bin/srs-root
	install -Dm644 $(DIST)/win/SRS64X.exe $(PREFIX)/lib/srs/win/SRS64X.exe
	install -Dm644 $(DIST)/win/SRS32X.exe $(PREFIX)/lib/srs/win/SRS32X.exe
	install -Dm644 $(DIST)/win/pci.ids $(PREFIX)/lib/srs/win/pci.ids
	install -Dm644 $(DIST)/win/usb.ids $(PREFIX)/lib/srs/win/usb.ids
	install -Dm644 srs.png $(PREFIX)/share/icons/hicolor/256x256/apps/srs.png
	for n in $(COMPANION_ICONS); do ln -sf srs.png $(PREFIX)/share/icons/hicolor/256x256/apps/$$n.png; done
	install -Dm644 data/power-zip-rates.tsv $(PREFIX)/share/srs-sysinfo/power-zip-rates.tsv
	install -d $(PREFIX)/share/applications
	sed 's|^Exec=srs-gui|Exec=$(PREFIX)/bin/srs-gui|' srs-gui.desktop > $(PREFIX)/share/applications/srs-gui.desktop

# --- distribution packages (AUR): native build with the distro's CFLAGS/LDFLAGS, no cross tools ---
NATIVE := $(DIST)/native
SYSPREFIX ?= /usr
native: $(NATIVE)/srs-gui $(NATIVE)/sysreport-search $(NATIVE)/srs-burnerd

$(NATIVE)/sysreport-search: $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) $(CPPFLAGS) $(LDFLAGS) -o $@ $(CORE) plat_posix.c $(SECS) -lm -ldl

$(NATIVE)/srs-gui: gui_gtk.c $(GUIX) $(GUIXD) $(GUIXDHDRS) plat_posix.c $(POWER) $(CORE) $(SECS) $(HDRS) $(SECHDRS) $(GUIXHDRS) $(POWERHDR)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) -Wno-deprecated-declarations -DSRS_NO_MAIN $(GTKFLAGS) $(CPPFLAGS) $(LDFLAGS) -o $@ gui_gtk.c $(GUIX) $(GUIXD) plat_posix.c $(POWER) $(CORE) $(SECS) $(GTKLIBS) -lm -ldl

# srs-burnerd, SRS Burner's GPU service (3.0; it changes AMD settings from phase 3 on): a small program of its own, NOT linked with the
# report engine (SECS) or GLib. Hardened like a root service (design 2.7): stack protector, PIE, full RELRO, FORTIFY;
# a packager's CFLAGS / CPPFLAGS / LDFLAGS are added. Installed by install-system to SYSPREFIX/lib/srs (never to a
# home folder), with srs-burnerd.socket and srs-burnerd.service; nothing switches them on but "srs-burnerd --setup".
# (3.0: NVIDIA - burnerd_nvidia.c, burner_nvml.c, burner_nvplan.c; NVML and NVAPI are loaded at run time with dlopen, never
# linked: -ldl for glibc older than 2.34. Untested on real NVIDIA cards)
BURNERD    := srs_burnerd.c burnerd_api.c burnerd_req.c burnerd_write.c burnerd_session.c burnerd_boot.c burnerd_watch.c burnerd_nvidia.c burner_card.c burner_plan.c burner_nvplan.c burner_nvml.c burner_fan.c cpu_smu.c cpu_topo.c tjson.c cpu_smu_msgs.c burnerd_cpu.c cpu_pm.c cpu_hwread.c burnerd_hwread.c burnerd_nvme.c cpu_pstate.c cpu_pstate_w.c cpw_limits.c
# (3.2: cpu_smu.c, the CPU's SMU read only - cpu_co_read - over cpu_topo.c; tjson.c is in BURNERD and in each test's own list)
BURNERDLIB := burnerd_api.c burnerd_req.c burnerd_write.c burnerd_session.c burnerd_boot.c burnerd_watch.c burnerd_nvidia.c burner_card.c burner_plan.c burner_nvplan.c burner_nvml.c burner_fan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c burnerd_cpu.c cpu_pm.c cpu_hwread.c burnerd_hwread.c burnerd_nvme.c cpu_pstate.c cpu_pstate_w.c cpw_limits.c
BURNERDHDR := burner_agree.h burnerd_api.h burnerd_req.h burnerd_session.h burnerd_boot.h burnerd_watch.h burnerd_nvidia.h burner_card.h burner_plan.h burner_nvplan.h burner_nvml.h burner_fan.h srs.h cpu_smu.h cpu_topo.h tjson.h cpu_agree.h cpu_smu_msgs.h burnerd_cpu.h cpu_pm.h cpu_hwread.h burnerd_hwread.h burnerd_nvme.h cpu_pstate.h cpw_limits.h
BD_HARDEN  := -fstack-protector-strong -fstack-clash-protection -fPIE
BD_LDHARD  := -pie -Wl,-z,relro,-z,now
burnerd: $(NATIVE)/srs-burnerd
$(NATIVE)/srs-burnerd: $(BURNERD) $(BURNERDHDR)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) $(BD_HARDEN) $(CPPFLAGS) $(LDFLAGS) $(BD_LDHARD) -o $@ $(BURNERD) -ldl

# srs-burnerd's tests: its TEST build (-DSRS_BURNERD_TEST: the test switches exist only there, and work only with
# SRS_TESTING=1) on a made-up /sys with its socket and settings file in a scratch folder, run as the normal user; the
# release build is checked to ignore those switches. Never root, never the real socket, never the real systemctl.
# Plus the request reader's own checks and a replay of the fuzz seeds (and of mutations of them) under ASan + UBSan.
TESTSAN := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer
# (4.0 chain A Task 7) the test build and the unit test also link tests/bcp_ext_stub.c, the stand-in for chain D's use of the
# CPU session's extension points (registered only with SRS_BURNERD_TEST_EXT=1); the release build never has it
$(DIST)/test/srs-burnerd-test: $(BURNERD) $(BURNERDHDR) tests/bcp_ext_stub.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -DSRS_BURNERD_TEST -o $@ $(BURNERD) tests/bcp_ext_stub.c -ldl
$(DIST)/test/burnerd-unit: tests/burnerd_unit.c $(BURNERDLIB) $(BURNERDHDR) tests/bcp_ext_stub.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/burnerd_unit.c $(BURNERDLIB) tjson.c tests/bcp_ext_stub.c -ldl
# 4.2.2: the NVMe reader's one choke point (bn_admin) called directly: burnerd_nvme.c is INCLUDED, compiled with the test build's define
$(DIST)/test/burnerd-nvme-gate-unit: tests/burnerd_nvme_gate_unit.c burnerd_nvme.c burnerd_nvme.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -DSRS_BURNERD_TEST -o $@ tests/burnerd_nvme_gate_unit.c -pthread
# (3.0 phase 6: the search runner's readers too, burner_search.c over tjson.c: they read other programs' text)
SEARCHLIB  := burner_search.c tjson.c burner_profile.c
SEARCHHDR  := burner_search.h tjson.h burner_profile.h
# (3.0 phase 10 triple check: the comfort features' readers too - burner_live.c, over the Big Top's gpu_metrics decoder)
LIVELIB    := burner_live.c gpu_top.c gpu_top_amd.c gpu_top_nvml.c burner_expert.c
LIVEHDR    := burner_live.h gpu_top.h burner_expert.h
$(DIST)/test/burnerd-fuzz-replay: tests/burnerd_fuzz.c $(BURNERDLIB) $(BURNERDHDR) $(SEARCHLIB) $(SEARCHHDR) $(LIVELIB) $(LIVEHDR)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -DBD_FUZZ_REPLAY -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/burnerd_fuzz.c $(BURNERDLIB) $(SEARCHLIB) $(LIVELIB) -lm -ldl
# the write path (3.0 phase 3): a made-up amdgpu (tests/fake_sysfs.c, preloaded) that records every write; each check
# of design table 2.9 that lives in the service is tried there, and "burner plan" is compared with what the service
# writes. Phase 5 (tests/burnerd-session-test.sh): the tuning session, killed clients and the automatic return, the
# reset watch fed with made-up kernel device events (never the kernel's netlink socket), "how it was"; about 2 minutes,
# 3.0 (tests/burnerd-nvidia-test.sh): the NVIDIA path against a scripted stand-in NVML / NVAPI (tests/nvml_stub.c; untested on real cards);
# tests/burnerd-nvidia-scenarios-test.sh: what happens between two NVML calls of one change (3.0 phase 11 triple check);
# part of it with the real 20 s / 15 s waits. 4.2.2 (tests/burnerd-nvme-test.sh): nvme_ps_read against the test build's stand-in NVMe admin command (never a real /dev/nvme*). The conformance run compares srs-burnerd with Tux Burner's service on the same requests: against the
# recorded answers of tux-burnerd (tests/burnerd_conformance/tux-burnerd.json) here, live with make test-conformance.
# (4.0, chain A Task 5) it compiles the SMU message tables (cpu_smu_msgs.c) too: the made-up SMU allows exactly what
# cpu_smu.c may send and logs FORBIDDEN for everything else; (4.0 chain C) tests/fake_hw_c.c is the made-up SMN, MSR and EC
$(DIST)/test/fake-sysfs.so: tests/fake_sysfs.c tests/fake_hw_c.c cpu_smu_msgs.c cpu_smu_msgs.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) -O1 -g -shared -fPIC -I. -o $@ tests/fake_sysfs.c tests/fake_hw_c.c cpu_smu_msgs.c -ldl -pthread
test-burnerd: $(DIST)/test/srs-burnerd-test $(DIST)/test/burnerd-unit $(DIST)/test/burnerd-nvme-gate-unit $(DIST)/test/burnerd-fuzz-replay $(DIST)/test/fake-sysfs.so $(NATIVE)/srs-burnerd $(NATIVE)/sysreport-search
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burnerd-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burnerd-nvme-gate-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burnerd-fuzz-replay --mutate 20000 tests/burnerd_corpus/*
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-test.sh $(DIST)/test/srs-burnerd-test $(NATIVE)/srs-burnerd
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvme-test.sh $(DIST)/test/srs-burnerd-test
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-write-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search $(NATIVE)/srs-burnerd
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 python3 -I tests/burnerd-conformance.py --srs $(DIST)/test/srs-burnerd-test --shim $(DIST)/test/fake-sysfs.so --golden tests/burnerd_conformance/tux-burnerd.json
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-session-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvidia-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search $(NATIVE)/srs-burnerd
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvidia-scenarios-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search

# the same conformance run against a live Tux Burner service built from its phase 6 branch (TUX_BURNERD=path of a
# tux-burnerd binary, e.g. built with cargo build in Tux Burner's work/burnerd); it also refreshes nothing on disk
# unless RECORD=1 (then the recorded answers in tests/burnerd_conformance are written again)
TUX_BURNERD ?=
test-conformance: $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	@[ -x "$(TUX_BURNERD)" ] || { echo "set TUX_BURNERD to a tux-burnerd binary"; exit 2; }
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 python3 -I tests/burnerd-conformance.py --srs $(DIST)/test/srs-burnerd-test --shim $(DIST)/test/fake-sysfs.so --golden tests/burnerd_conformance/tux-burnerd.json --tux $(TUX_BURNERD) $(if $(RECORD),--record,)

# fuzz srs-burnerd's request reader and the OverDrive table reader with libFuzzer (needs clang): one thread, FUZZ_SECONDS
# (default 60). It works on a copy of the seeds in DIST and reads no real /sys (the answers are made on a root that does
# not exist). A crash leaves its input in $(DIST)/fuzz.
CLANG ?= /usr/bin/clang
FUZZ_SECONDS ?= 60
fuzz-burnerd: tests/burnerd_fuzz.c $(BURNERDLIB) $(BURNERDHDR) $(SEARCHLIB) $(SEARCHHDR) $(LIVELIB) $(LIVEHDR)
	@mkdir -p $(DIST)/fuzz/corpus
	$(CLANG) -std=c11 -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -D_DEFAULT_SOURCE -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $(DIST)/fuzz/burnerd-fuzz tests/burnerd_fuzz.c $(BURNERDLIB) $(SEARCHLIB) $(LIVELIB) -lm -ldl
	cp -n tests/burnerd_corpus/* $(DIST)/fuzz/corpus/
	cd $(DIST)/fuzz && ./burnerd-fuzz -max_total_time=$(FUZZ_SECONDS) -jobs=1 -workers=1 -max_len=70000 -rss_limit_mb=1024 corpus

# correctness tests of the benchmarks: short runs on a few threads, results in a throw-away HOME.
# Not part of the package builds' check (they time real work); run by hand before a release.
# 2.4: also the pages fed by made-up data (Memory Timings, the root-cache pages), Update hardware lists from file://
# URLs (no network) and srs-root's --acpi-eval input checks; none of them needs root, a GPU runtime or the network.
BENCHTESTS := tests/bench-test.sh tests/bench-os-test.sh tests/bench-compute-test.sh tests/bench-work-test.sh tests/bench-net-test.sh \
              tests/bench-gpu-test.sh tests/gpu-stub-test.sh tests/gpu-burn-json-test.sh tests/gpucompare-child-test.sh tests/gpucompare-large-test.sh tests/cuda-toolkit-test.sh tests/cuda-libs-test.sh \
              tests/mem-timings-test.sh tests/pm-cpu-test.sh tests/lists-test.sh tests/root-pages-test.sh tests/srs-root-args-test.sh \
              tests/gpu-top-test.sh tests/gpu-tune-test.sh tests/burner-try-test.sh tests/autostart-test.sh tests/perf-tray-test.sh tests/perf-view-test.sh tests/ir-test.sh tests/all-threads-only-test.sh tests/bench-lock-test.sh tests/runenv-test.sh tests/core-cycler-cli-test.sh tests/memtest-gates-test.sh tests/thp-info-test.sh tests/slc-test.sh \
              tests/latency-pages-test.sh
BENCHTESTS += tests/coopmat-probe-test.sh   # 4.2 part B: cooperative-matrix toolchain gate on lavapipe
# no test may reach the real GPU service socket (GPU Tuning reads srs-burnerd's): every test gets a socket path that does
# not exist; tests/gpu-tune-test.sh names its own service (srs-burnerd's test build, or a fake one)
NO_BD_SOCKET := /nonexistent/srs-test-no-srs-burnerd.sock
test-bench: $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	@for t in $(BENCHTESTS); do echo "== $$t"; X=; [ "$$t" = tests/memtest-gates-test.sh ] && X=SRS_TESTING=1; env $$X SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) BURNERD_TEST_BIN=$(DIST)/test/srs-burnerd-test FAKE_SYSFS_SO=$(DIST)/test/fake-sysfs.so ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 $$t $(NATIVE)/sysreport-search || exit 1; done

# the tests that read text from outside (a service's answers, settings files) once more under AddressSanitizer and
# UBSan: a command-line build only, made-up data only (2.6.0: a read after free() did not show in the normal build).
# The lavapipe chain of tests/burner-search-test.sh is skipped here (SRS_TEST_SKIP_LAVAPIPE=1): it runs once, in
# make test-search, so the two targets together load the CPU renderer for at most 3 steps of 2 s
ASANTESTS := tests/msrs-nonewline-test.sh tests/msr-setup-power-test.sh tests/reset-history-test.sh tests/gpu-tune-test.sh tests/burner-try-test.sh tests/burner-search-test.sh tests/burner-profile-test.sh tests/burner-find-test.sh tests/burner-vram-test.sh tests/burner-fan-test.sh tests/burner-expert-test.sh tests/explain-test.sh tests/memtest-cli-test.sh tests/thp-info-test.sh tests/slc-test.sh tests/sensor-log-test.sh
ASANTESTS += tests/bootcheck-cli-test.sh   # 4.3 (Task 1 placeholder; stream A's Task 8 fills it in)
test-asan: $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS) $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/cpu-profile-unit
	@mkdir -p $(DIST)/asan
	$(CC) $(WFLAGS) -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer $(LINUX) $(CPPFLAGS) -o $(DIST)/asan/sysreport-search $(CORE) plat_posix.c $(SECS) -lm -ldl
	@for t in $(ASANTESTS); do echo "== $$t (ASan + UBSan)"; SRS_TEST_SKIP_LAVAPIPE=1 ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) BURNERD_TEST_BIN=$(DIST)/test/srs-burnerd-test FAKE_SYSFS_SO=$(DIST)/test/fake-sysfs.so $$t $(DIST)/asan/sysreport-search || exit 1; done
	@echo "== cpu-profile-unit (chain D Task 9, ASan + UBSan)"; ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpu-profile-unit || exit 1
	@echo "== tests/burnerd-nvidia-test.sh (the command line under ASan + UBSan; 3.0, NVIDIA)"; ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvidia-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/asan/sysreport-search

# SRS Burner's Try a setting (3.0 phase 4): "burner agree / apply / restore" and the SRS Burner tab's page and every
# dialog under Xvfb, against a stand-in service that records every request and against srs-burnerd's TEST build on the
# made-up driver (tests/burner-try-test.sh: private runtime folder, private bus, no portal; never the real /sys or
# service). SRS_SHOT_DIR=docs/images also saves the guide's screenshots (from the made-up card only).
# RTM review L60 / L43: the gate of the pages' test scripts alone, without a window (no card file read, no socket)
$(DIST)/test/gui-hooks-unit: tests/gui_hooks_unit.c gpu_tune_gui_dlg.h gpu_tune.c gpu_tune.h burner_card.c burner_card.h burner_fan.c burner_fan.h burner_plan.c burner_plan.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. $(shell pkg-config --cflags gtk+-3.0) -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/gui_hooks_unit.c gpu_tune.c burner_card.c burner_fan.c burner_plan.c -lm -ldl
# (third Fable check L3, L4, L6) the LACT client without a window: the socket rule for every mix of the test settings (a
# path is only decided, never the real socket connected), the owner check on scratch files, the answers from a scripted
# server on a scratch socket (its own folder under /tmp, removed at its end)
$(DIST)/test/lact-api-unit: tests/lact_api_unit.c lact_api.c lact_api.h tjson.c tjson.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -D_DEFAULT_SOURCE -I. -o $@ tests/lact_api_unit.c lact_api.c tjson.c -lm
test-burner-try: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/gui-hooks-unit $(DIST)/test/lact-api-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 tests/gui-hooks-test.sh $(DIST)/test/gui-hooks-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/lact-api-unit
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) BURNERD_TEST_BIN=$(DIST)/test/srs-burnerd-test FAKE_SYSFS_SO=$(DIST)/test/fake-sysfs.so ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 tests/burner-try-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-quick-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# (owner, after the RTM build) the Quick tune page alone (also part of test-burner-try): the page on the made-up card, each row's Test... and
# Find best... through the search pages' own Start, Preview sends nothing, the deep tick, the LACT tick, Apply through Try a setting's
# dialog, a one-click search to its end, and Apply through LACT against a stand-in lactd on a scratch socket (tests/fake-lactd.py)
test-quick: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/lact-api-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/lact-api-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-quick-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# SRS Burner's "Find a safe undervolt" (3.0 phase 6): the deciding part alone (tests/burner_search_unit.c), whole searches
# by the runner against srs-burnerd's TEST build on the made-up card with a scripted step test (tests/fake-step.sh: every
# failure type, refusals, the marker, Stop, the records, the event stream) and ONE chain with the real GPU Burnin on
# lavapipe (3 steps of 2 s, 2 threads, nice 19), then the window's page under Xvfb on a private bus
# (tests/burner-search-gui-test.sh; SRS_SHOT_DIR=docs/images saves the guide's screenshots). Never the real /sys or service.
$(DIST)/test/burner-search-unit: tests/burner_search_unit.c $(SEARCHLIB) $(SEARCHHDR) kmsg_watch.c kmsg_watch.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -D_DEFAULT_SOURCE -I. -o $@ tests/burner_search_unit.c $(SEARCHLIB) kmsg_watch.c
test-search: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/burner-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-search-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-search-gui-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# SRS Burner's "Find a safe overclock" and "Find best efficiency" (3.0): the deciding part (tests/burner_search_unit.c) and
# whole searches by the runner against srs-burnerd's TEST build on the made-up card, with the scripted step test reporting
# scripted speeds and power draws (tests/burner-find-test.sh: a "faster clock, lower speed" step, the pause at the
# suggested cap and its typed number, Stop / a reset / a killed search during the pause, only the clock offset written;
# the efficiency table, never a power limit above the card's present or factory limit; results as profiles; 3.1.0:
# tests/burner-power-above-test.sh - the owner's card at 374 W of factory 304 W: a typed start above factory, the flag,
# never above the present limit, a suggestion only below factory, a Quick tune Test of one power limit; and
# tests/burner-safe-return-test.sh - a search never puts back start values that crashed the card). NO GPU load
# of any kind: the step test is a stand-in that loads nothing. The two pages are in tests/burner-search-gui-test.sh.
test-find: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/burner-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-find-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-power-above-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-safe-return-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# SRS Burner's "Find best VRAM speed" (3.0): whole searches by the runner against srs-burnerd's TEST build on the made-up
# card, with the scripted step test reporting scripted bandwidths (tests/burner-vram-test.sh: no wrong values but a FALLING
# bandwidth is a failure, so is a plateau; wrong values read back, the memory error counters, resets, Stop, a killed search,
# only the memory clock written; results as profiles). NO GPU load: the step test is a stand-in that loads nothing. GPU
# Burnin's VRAM pattern load itself runs on lavapipe only in tests/gpu-burn-vram-test.sh (make test-vram-load: 4
# runs of 5 s, 2 threads, nice 19; SRS_TEST_SKIP_LAVAPIPE=1 skips it). The page is in tests/burner-search-gui-test.sh.
# 3.0 phase 9 triple check: GPU Burnin's VRAM load (worker_vram, its controller, the pattern, the fill size) through a FAKE
# back end in host memory (tests/gpuburn_vram_unit.c: no Vulkan, no GPU)
$(DIST)/test/gpuburn-vram-unit: tests/gpuburn_vram_unit.c bench_gpuburn.c gpu_rocm.c bench_gpuburn.h gpuburn_vram.h gpu_backend.h shaders/gpu/vram_pat.comp $(T43LIB) $(T43HDRS)
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/gpuburn_vram_unit.c bench_gpuburn.c gpu_rocm.c $(call t43,tests/gpuburn_vram_unit.c bench_gpuburn.c gpu_rocm.c) -lpthread
# 4.0 (owner 2026-12-09): ROCm OpenCL on an RDNA4 card - the detection from made-up strings, gb_opencl.open's refusal before the
# choice and GPU Compute's gate on made-up columns (tests/gpu_rocm_unit.c: no OpenCL, no Vulkan, no GPU; the OpenCL library is pointed at a missing file)
$(DIST)/test/gpu-rocm-unit: tests/gpu_rocm_unit.c bench_gpucompare.c bench_gpucompare.h gpu_backend.c gpu_rocm.c gpu_libscan.c gpu_backend.h gpu_fill.h gpu_libscan.h gpuburn_cl.c gpu_kernels.h
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/gpu_rocm_unit.c gpu_backend.c gpu_rocm.c gpu_libscan.c gpuburn_cl.c -lpthread -ldl -lm
# 4.1: the FP16 vendor library's kernel files (gpu_libscan.c alone: made-up rocBLAS / hipBLASLt folders, tests/gpu_libscan_fixtures; no GPU
# runtime, nothing dlopened but zlib) - argv: the source folder, a scratch folder - and the input matrices' patterns A / B (gpu_fill.h: the
# FP16 bound by brute force, no all-zero row or column)
$(DIST)/test/gpu-libscan-unit: tests/gpu_libscan_unit.c gpu_libscan.c gpu_libscan.h gpu_backend.h $(wildcard tests/gpu_libscan_fixtures/*)
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/gpu_libscan_unit.c gpu_libscan.c -ldl -lm
$(DIST)/test/gpu-fill-unit: tests/gpu_fill_unit.c gpu_fill.h
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/gpu_fill_unit.c -lm
# 4.2 part B: the cooperative-matrix shape choice and block layout (gpu_coopmat.h)
$(DIST)/test/gpu-coopmat-unit: tests/gpu_coopmat_unit.c gpu_coopmat.h
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/gpu_coopmat_unit.c -lm
.PHONY: test-rocm
test-rocm: $(DIST)/test/gpu-rocm-unit $(DIST)/test/gpu-libscan-unit $(DIST)/test/gpu-fill-unit
test-rocm: $(DIST)/test/gpu-coopmat-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/gpu-rocm-unit
	@mkdir -p $(DIST)/test/libscan-tmp
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/gpu-libscan-unit . $(DIST)/test/libscan-tmp
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/gpu-fill-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/gpu-coopmat-unit
# 3.2 Core Cycler: CPU topology, machine-check parsing, the checked loads and whole engine runs on a made-up 2-core tree
# (1 s per load, one CPU loaded at a time; tests/cycler_unit.c stands in for burn_active / gpu_busy, and - 4.0, the gate is
# load_gate.c's - for bench_lock_other)
$(DIST)/test/cycler-unit: tests/cycler_unit.c cpu_smu.c cpu_smu.h cpu_smu_msgs.c cpu_smu_msgs.h cpu_topo.c cpu_topo.h mce_watch.c mce_watch.h explain.c explain.h tjson.c tjson.h tests/fixtures/mce-amd-zen4-decode.txt tests/fixtures/mce-amd-shared.txt cpu_loads.c cpu_loads.h bench_compute.c bench_compute.h bench_crypto.c bench.h cycler.c cycler.h sec_core.c sec.h plat_posix.c core_test.c core_test.h run_record.c run_record.h load_gate.c load_gate.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cycler_unit.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c mce_watch.c explain.c tjson.c cpu_loads.c bench_compute.c bench_crypto.c cycler.c sec_core.c plat_posix.c core_test.c run_record.c load_gate.c $(call t43,tests/cycler_unit.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c mce_watch.c explain.c tjson.c cpu_loads.c bench_compute.c bench_crypto.c cycler.c sec_core.c plat_posix.c core_test.c run_record.c load_gate.c) -lm -ldl
# (3.2, design 13: cpu_smu.c - the CO read - against the made-up ryzen_smu driver of tests/fake_sysfs.c, preloaded)
$(DIST)/test/cpu-smu-unit: tests/cpu_smu_unit.c cpu_smu.c cpu_smu.h cpu_smu_msgs.c cpu_smu_msgs.h cpu_topo.c cpu_topo.h tjson.c tjson.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -Wl,--export-dynamic-symbol=fake_hw_d_write -o $@ tests/cpu_smu_unit.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c tjson.c -pthread
test-cycler: $(DIST)/test/cycler-unit $(DIST)/test/cpu-smu-unit $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD=$(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpu-smu-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cycler-unit
# the Core Cycler tab (3.2) under Xvfb on a private bus: made-up cores only (2 x 2, 1 s per load, core 0, the Integer
# load), Stop, the window closed during a run, the crash banner and Resume, a run going in another SRS (the command line);
# the window's standard error checked for GLib / GTK CRITICAL and WARNING lines (tests/core-cycler-gui-test.sh)
test-cycler-gui: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/core-cycler-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search
test-vram: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/burner-search-unit $(DIST)/test/gpuburn-vram-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/gpuburn-vram-unit .
	@# 3.0 RTM final fixes (F2 L2, L58): the committed SPIR-V is what shaders/gpu/*.comp compile to (vram_pat's carry included)
	@if command -v glslangValidator >/dev/null; then shaders/gpu/build.sh --check; else echo "  skip  shaders/gpu/build.sh --check (no glslangValidator)"; fi
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-vram-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
test-vram-load: native
	tests/gpu-burn-vram-test.sh $(NATIVE)/sysreport-search

# SRS Burner's comfort features (3.0): the fan rules and the read-only parts alone (tests/burner_fan_unit.c: the fan
# files as amdgpu prints them, the safe minimum, the floor line, full speed at 85 C, zero RPM, "limited by" from
# gpu_metrics, CSV, sample sets, the launch-option text), then srs-burnerd's fan methods and "burner fan / live / csv /
# launch-options" and the launch line itself ("profile apply NAME --until-exit") on the made-up card
# (tests/burner-fan-test.sh: LACT and CoolerControl made up, every fan write recorded; never pwm1), then the window's
# fan section, live strip, chart, CSV and launch dialog under Xvfb on a private bus (tests/burner-comfort-gui-test.sh;
# SRS_SHOT_DIR=docs/images saves the guide's screenshots). NO GPU load; never the real /sys, service, LACT or CoolerControl.
$(DIST)/test/burner-fan-unit: tests/burner_fan_unit.c burner_fan.c burner_fan.h burner_live.c burner_live.h burner_card.c burner_card.h gpu_top.c gpu_top_amd.c gpu_top_nvml.c tjson.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/burner_fan_unit.c burner_fan.c burner_live.c burner_card.c gpu_top.c gpu_top_amd.c gpu_top_nvml.c tjson.c -lm -ldl
test-comfort: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/burner-fan-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-fan-unit . $(DIST)/test
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-fan-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-comfort-gui-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# SRS Burner's NVIDIA support (3.0; UNTESTED on real cards - no NVIDIA card was ever used): srs-burnerd's NVIDIA path, the
# command line and the window's NVIDIA panel, against a scripted stand-in for NVML and NVAPI (tests/nvml_stub.c) on a made-up
# NVIDIA card (tests/burnerd-nvidia-test.sh is also part of make test-burnerd; tests/burner-nvidia-gui-test.sh: Xvfb, a
# private bus; SRS_SHOT_DIR=docs/images saves the guide's screenshots). No real NVIDIA library is ever loaded, no GPU load.
# 3.0 RTM final fixes (F2 M3): the tests that keep NVIDIA's libraries from loading and the CUDA paths run here too, not only in
# test-bench (which times real work): which CUDA library files may load (M12, made-up folders), GPU Top's NVML rules (L63 /
# L64, the NVML stand-in), the CUDA toolkit check (made-up PCI tree, package managers faked, never run), GPU Burnin on the
# fake GPU runtime (tests/gpu_stub.c: the CUDA refusal texts, no leaked context) and gpu-burn's JSON and --watch-kernel
# (M27) on the fake HIP runtime - their lavapipe part skipped (SRS_TEST_SKIP_LAVAPIPE=1). No GPU, no real GPU library, no load.
NVTESTS := tests/cuda-libs-test.sh tests/gpu-top-test.sh tests/cuda-toolkit-test.sh tests/gpu-stub-test.sh tests/gpu-burn-json-test.sh
test-nvidia: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvidia-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search $(NATIVE)/srs-burnerd
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burnerd-nvidia-scenarios-test.sh $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-nvidia-gui-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	@for t in $(NVTESTS); do echo "== $$t"; SRS_TEST_SKIP_LAVAPIPE=1 SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) BURNERD_TEST_BIN=$(DIST)/test/srs-burnerd-test FAKE_SYSFS_SO=$(DIST)/test/fake-sysfs.so ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 $$t $(NATIVE)/sysreport-search || exit 1; done

# SRS Burner's profiles and the start-up profile (3.0): the readers and writers alone (tests/burner_profile_unit.c, ASan +
# UBSan), then "burner profile ..." and "burner startup ..." against srs-burnerd's TEST build on the made-up card
# (tests/burner-profile-test.sh: once per boot, LACT running or set to start, an unclean shutdown, an apply that never
# ended, another card, service restarts; made-up LACT and Tux Burner files), then the Profiles page under Xvfb on a private
# bus (tests/burner-profile-gui-test.sh; SRS_SHOT_DIR=docs/images saves the guide's screenshots). Never the real /sys,
# service, LACT or Tux Burner.
$(DIST)/test/burner-profile-unit: tests/burner_profile_unit.c burner_profile.c tjson.c burner_profile.h tjson.h $(BURNERDLIB) $(BURNERDHDR)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/burner_profile_unit.c burner_profile.c tjson.c $(BURNERDLIB) -ldl
test-profiles: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so $(DIST)/test/burner-profile-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-profile-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-profile-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/burner-profile-gui-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# SRS Burner's expert pages (3.0; read only): the pure parts alone (tests/burner_expert_unit.c, ASan + UBSan), then "burner
# vrm" and "burner expert ..." on a made-up "/" (tests/burner-expert-test.sh: the warning first, every time; what each page
# detects from the fixture files; every command under strace - no /dev/i2c* path, no module call, no program started, no file
# written, no socket - with a positive control), then the window's second row, the question that turns the pages on and
# the VRM page's warning on EVERY visit by every way in, under Xvfb on a private bus, the whole window under strace
# (tests/burner-expert-gui-test.sh; SRS_SHOT_DIR=docs/images saves the guide's screenshots). Never the real /sys or /dev.
$(DIST)/test/burner-expert-unit: tests/burner_expert_unit.c burner_expert.c burner_expert.h burner_card.c burner_card.h burner_live.c burner_live.h gpu_top.c gpu_top_amd.c gpu_top_nvml.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/burner_expert_unit.c burner_expert.c burner_card.c burner_live.c gpu_top.c gpu_top_amd.c gpu_top_nvml.c -lm -ldl
test-expert: native $(DIST)/test/burner-expert-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burner-expert-unit
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/burner-expert-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/burner-expert-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search

# "Problems and errors" (SRS 3.1): the explanation list data/explain/AREA.txt is compiled in as explain_data.inc (make
# explain-data writes it). check-explain: the .inc is what the files make, and every entry loads with SRS's own loader
# (POSIX regexes through regcomp, the strict format, every sample matches its own entry and no other). test-explain: the
# loader's refusals, the matcher (the owner's boot line in every form), the log readers' parsers and grouping on made-up
# kmsg / journal text, the device lookup on a made-up /sys, the extra masking; the fuzz seeds replayed with mutations; then
# "sysreport-search explain" and the report item [problems] on made-up logs (tests/explain-test.sh, also in test-asan: never
# this PC's kernel log, journal or root cache - checked under strace), and the window's page under Xvfb on a private bus
# (tests/explain-gui-test.sh; SRS_SHOT_DIR=docs/images saves the guide's screenshots, made-up logs only, OCR-checked)
EXPLAINLIB := explain.c tjson.c
EXPLAINHDR := explain.h explain_data.inc tjson.h
explain-data:
	python3 tools/gen_explain.py
$(DIST)/test/explain-unit: tests/explain_unit.c $(EXPLAINLIB) $(EXPLAINHDR)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -D_DEFAULT_SOURCE -I. -o $@ tests/explain_unit.c $(EXPLAINLIB) -lm
$(DIST)/test/explain-fuzz-replay: tests/explain_fuzz.c $(EXPLAINLIB) $(EXPLAINHDR)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -D_DEFAULT_SOURCE -I. -DEX_FUZZ_REPLAY -o $@ tests/explain_fuzz.c $(EXPLAINLIB) -lm
# (check-explain runs in the release workflow too: its own build without sanitizers, so it needs only gcc and python3;
# make test-explain runs the same checks under ASan + UBSan)
$(DIST)/test/explain-check: tests/explain_unit.c $(EXPLAINLIB) $(EXPLAINHDR)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) -O1 -D_DEFAULT_SOURCE -I. -o $@ tests/explain_unit.c $(EXPLAINLIB) -lm
check-explain: $(DIST)/test/explain-check
	python3 tools/gen_explain.py --check
	$(DIST)/test/explain-check --check data/explain
test-explain: native $(DIST)/test/explain-unit $(DIST)/test/explain-fuzz-replay
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/explain-unit --check data/explain
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/explain-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/explain-fuzz-replay --mutate 20000 tests/explain_corpus/*
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 tests/explain-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/explain-gui-test.sh $(NATIVE)/srs-gui
# fuzz the matcher and the readers with libFuzzer (needs clang): one thread, FUZZ_SECONDS (default 60), on a copy of the seeds
fuzz-explain: tests/explain_fuzz.c $(EXPLAINLIB) $(EXPLAINHDR)
	@mkdir -p $(DIST)/fuzz-explain/corpus
	$(CLANG) -std=c11 -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -D_DEFAULT_SOURCE -I. -o $(DIST)/fuzz-explain/explain-fuzz tests/explain_fuzz.c $(EXPLAINLIB) -lm
	cp -n tests/explain_corpus/* $(DIST)/fuzz-explain/corpus/
	cd $(DIST)/fuzz-explain && ./explain-fuzz -max_total_time=$(FUZZ_SECONDS) -jobs=1 -workers=1 -max_len=16384 -rss_limit_mb=1024 corpus
.PHONY: explain-data check-explain test-explain fuzz-explain

install-system: native
	install -Dm755 $(NATIVE)/srs-gui $(DESTDIR)$(SYSPREFIX)/bin/srs-gui
	install -Dm755 $(NATIVE)/sysreport-search $(DESTDIR)$(SYSPREFIX)/bin/sysreport-search
	install -Dm755 srs-root.sh $(DESTDIR)$(SYSPREFIX)/bin/srs-root
	install -Dm644 srs-root@.service $(DESTDIR)$(SYSPREFIX)/lib/systemd/system/srs-root@.service
	install -Dm755 $(NATIVE)/srs-burnerd $(DESTDIR)$(SYSPREFIX)/lib/srs/srs-burnerd
	install -Dm644 srs-burnerd.socket $(DESTDIR)$(SYSPREFIX)/lib/systemd/system/srs-burnerd.socket
	install -Dm644 packaging/tmpfiles/srs-smn.conf $(DESTDIR)$(SYSPREFIX)/lib/tmpfiles.d/srs-smn.conf
	@mkdir -p $(DESTDIR)$(SYSPREFIX)/lib/systemd/system
	sed 's|@LIBDIR@|$(SYSPREFIX)/lib|g' srs-burnerd.service.in > $(DESTDIR)$(SYSPREFIX)/lib/systemd/system/srs-burnerd.service
	chmod 644 $(DESTDIR)$(SYSPREFIX)/lib/systemd/system/srs-burnerd.service
	install -Dm755 sysreport.sh $(DESTDIR)$(SYSPREFIX)/bin/srs-sysreport
	install -Dm644 srs.png $(DESTDIR)$(SYSPREFIX)/share/icons/hicolor/256x256/apps/srs.png
	for n in $(COMPANION_ICONS); do ln -sf srs.png $(DESTDIR)$(SYSPREFIX)/share/icons/hicolor/256x256/apps/$$n.png; done
	install -Dm644 data/power-zip-rates.tsv $(DESTDIR)$(SYSPREFIX)/share/srs-sysinfo/power-zip-rates.tsv
	install -Dm644 srs-gui.desktop $(DESTDIR)$(SYSPREFIX)/share/applications/srs-gui.desktop
	install -Dm644 srs-burnin.desktop $(DESTDIR)$(SYSPREFIX)/share/applications/srs-burnin.desktop
	install -Dm644 srs-benchmark.desktop $(DESTDIR)$(SYSPREFIX)/share/applications/srs-benchmark.desktop
	install -Dm644 srs-sysreport.desktop $(DESTDIR)$(SYSPREFIX)/share/applications/srs-sysreport.desktop
	install -Dm644 README.md $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/README.md
	install -Dm644 CHANGELOG.md $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/CHANGELOG.md
	install -Dm644 EVIDENCE.md $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/EVIDENCE.md
	install -Dm644 CREDITS.md $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/CREDITS.md
	install -Dm644 CHECKLIST.tsv $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/CHECKLIST.tsv
	install -Dm644 LICENSE $(DESTDIR)$(SYSPREFIX)/share/licenses/srs-sysinfo/LICENSE
	install -Dm644 srs-user-guide.desktop $(DESTDIR)$(SYSPREFIX)/share/applications/srs-user-guide.desktop
	install -Dm644 docs/SRS-User-Guide.pdf $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/SRS-User-Guide.pdf
	install -Dm644 docs/html/SRS-User-Guide.html $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/html/SRS-User-Guide.html
	install -Dm644 -t $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo docs/USER-GUIDE.md docs/CLI-REFERENCE.md docs/GLOSSARY.md
	install -Dm644 -t $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/SECTIONS docs/SECTIONS/*.md
	install -Dm644 -t $(DESTDIR)$(SYSPREFIX)/share/doc/srs-sysinfo/images docs/images/*

# GPU benchmarks: recompile shaders/gpu/*.comp into bench_gpu_spv.inc (needs glslang; spirv-tools to validate)
gpu-shaders:
	shaders/gpu/build.sh

# CUDA: recompile the own kernels (gpu_kernels.h) to PTX into gpu_kernels_ptx.inc (needs clang with the NVPTX
# target, no NVIDIA toolkit); the .inc is committed, so building SRS needs no CUDA tools
cuda-ptx:
	tools/gen-cuda-ptx.sh

# docs: rebuild the guide (needs pandoc + weasyprint) / check that every item has a guide section
guide:
	python3 docs/gen_guide_map.py
	python3 -I docs/build_srs_pdf.py docs docs/SRS-User-Guide.pdf --html docs/html/SRS-User-Guide.html

check-guide:
	python3 docs/gen_guide_map.py --check

# no file of SRS names the old licence (of the 2.x releases) as SRS's licence; LICENSE, the packages, About and --version name GPL-3.0-or-later
check-licence:
	python3 tools/check-licence-strings.py
	python3 tools/check-licence-strings.py --self-test

# saved system reports (3.0): redacted by default, --no-redact keeps the identifiers, the header says so, the window's
# Options > Redact on by default also over an older SRSDEF.ini (tests/redact-test.sh: read-only items, a made-up CMOS
# image, this PC's identifiers compared inside a throw-away folder and never printed), and the virtual machine / sandbox
# notice of a saved report on made-up machines (tests/runenv-test.sh, RTM review L83). 3.1: the MSRs item's decimal table from a
# made-up srs-root cache, its redaction unchanged (tests/msr-decimal-test.sh). 4.0: on a made-up /sys
# with an RDNA4 card the OpenCL page runs only "clinfo -l" and says why and the DirectX page none, and plain clinfo without one (tests/report-clinfo-test.sh: a stand-in clinfo,
# never the real one). 4.2.1: MSR Setup's CPU watts from a made-up zenergy hwmon chip, and the one line without it
# (tests/msr-setup-power-test.sh); the timed CSV sensor log on a made-up sensor tree (tests/sensor-log-test.sh). 4.2.1: Reset history on made-up journal text (tests/reset_hist_unit.c, tests/reset-history-test.sh).
# No GPU, no service, no load.
test-reports: native $(DIST)/test/reset-hist-unit $(DIST)/test/redact-unit
	tests/item-count-check.sh $(NATIVE)/sysreport-search
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/reset-hist-unit
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/reset-history-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/redact-unit
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/redact-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/runenv-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/msr-decimal-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/bench-history-cpu-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/redact-oom-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/msrs-nonewline-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/report-clinfo-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/msr-setup-power-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/sensor-log-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/report-engine-test.sh $(NATIVE)/sysreport-search
	tests/sysreport-root-test.sh sysreport.sh
.PHONY: test-reports
# 4.2.1: Reset history (reset_hist.c): its pure parts on made-up journal text (tests/reset_hist_unit.c), and `sysreport-search
# resets`, `-save=[resets]` and the window's item against a stand-in journalctl and made-up pstore folders
# (tests/reset-history-test.sh; never the real journal)
$(DIST)/test/reset-hist-unit: tests/reset_hist_unit.c reset_hist.c reset_hist.h mce_monitor.c mce_monitor.h mce_watch.c mce_watch.h explain.c explain.h explain_data.inc cpu_topo.c cpu_topo.h tjson.c tjson.h sec_core.c sec.h runenv.c plat_posix.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/reset_hist_unit.c reset_hist.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c sec_core.c runenv.c plat_posix.c $(call t43,tests/reset_hist_unit.c reset_hist.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c sec_core.c runenv.c plat_posix.c) -lm -ldl -pthread

# 4.3.2: the redaction rules on made-up text and a made-up PC (tests/redact_unit.c)
$(DIST)/test/redact-unit: tests/redact_unit.c reset_hist.c reset_hist.h mce_monitor.c mce_monitor.h mce_watch.c mce_watch.h explain.c explain.h explain_data.inc cpu_topo.c cpu_topo.h tjson.c tjson.h sec_core.c sec.h runenv.c plat_posix.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/redact_unit.c reset_hist.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c sec_core.c runenv.c plat_posix.c $(call t43,tests/redact_unit.c reset_hist.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c sec_core.c runenv.c plat_posix.c) -lm -ldl -pthread

# 4.2.1 F2: the timed CSV sensor log - its engine on made-up readings (tests/sensor_log_unit.c), then the command
# (sysreport-search sensors) on a made-up hwmon / drm tree (tests/sensor-log-test.sh), then the Sensors tab's button under
# Xvfb (tests/sensor-log-gui-test.sh). Reads no real sensor; no GPU, no load
test-sensor-log: native $(DIST)/test/sensor-log-unit
	$(DIST)/test/sensor-log-unit
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/sensor-log-test.sh $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/sensor-log-gui-test.sh $(NATIVE)/srs-gui
.PHONY: test-sensor-log
$(DIST)/test/sensor-log-unit: tests/sensor_log_unit.c sensor_log.c sensor_log.h
	@mkdir -p $(@D)
	$(CC) $(BASE) -D_DEFAULT_SOURCE -o $@ tests/sensor_log_unit.c sensor_log.c -lm

# 3.1.1 (review F8 of 3.1.0): the item count the docs and the package descriptions name is the one sysreport-search --list
# gives (also run by make test-reports). Reads only --list and the repository's text files
check-items: $(NATIVE)/sysreport-search
	tests/item-count-check.sh $(NATIVE)/sysreport-search
.PHONY: check-items

# the packaging scripts that can run here: the package removal hooks of SRS's GPU service (Arch install hook, Debian
# prerm / postrm, RPM %preun), run as copies with every system path moved into a scratch folder and the service's TEST
# build (RTM review M25), and the release workflow's first check (release-info.sh check: notes length, "unreleased"; M26)
test-packaging: $(DIST)/test/srs-burnerd-test
	tests/package-hooks-test.sh $(DIST)/test/srs-burnerd-test
	tests/release-info-test.sh
.PHONY: test-packaging

# 4.2 part D: every menu entry's icon is there after the install - a hicolor icon SRS installs (the companion entries' own
# names, links to srs.png) or a theme-standard name - and desktop-file-validate passes; the user install's icon lines too,
# and the packages that drop the companion entries drop their icons. Installs only into a scratch folder
test-menu-icons: native
	tests/menu-icons-test.sh
.PHONY: test-menu-icons

# every menu and window page of the GUI: no two entries with the same Alt+letter
check-mnemonics:
	python3 tools/check-mnemonics.py

headers: win64 win32
	x86_64-w64-mingw32-objdump -p $(DIST)/win/SRS64X.exe | grep -E "^(Magic|ImageBase|Major|Minor|Subsystem|DllChar|SizeOfStack)|DLL Name"
	i686-w64-mingw32-objdump -p $(DIST)/win/SRS32X.exe | grep -E "^(Magic|ImageBase|Major|Minor|Subsystem|DllChar|SizeOfStack)|DLL Name"

clean:
	rm -rf $(DIST)

.PHONY: test-cycler test-cycler-gui burnerd test-burnerd test-nvidia test-expert test-burner-try test-quick test-search test-find test-vram test-vram-load test-comfort test-conformance fuzz-burnerd test-power test-bench test-asan gpu-shaders cuda-ptx guide check-guide check-licence check-mnemonics native install-system all cli-x86_64 cli-i686 cli-aarch64 gui win64 win32 data install headers clean test-load-gate test-co-search co-search-cli test-co-search-gui test-cpu-tuning-gui test-cpu-see cpu-cli cpu-tune-cli

# ==== 4.0 chain A ====
.PHONY: test-burnerd-cpu-v2
# (Task 3a, A-SHARED) load_gate.c, the one cross-chain load gate (contract section 7), with every lock-file row held by a
# child process in a scratch state folder; the real run_record.c and bench.c's bench_lock_other, stand-ins for
# burn_active / gpu_busy / gtr_running (tests/load_gate_harness.c). Starts no load
$(DIST)/test/load-gate-harness: tests/load_gate_harness.c load_gate.c load_gate.h run_record.c run_record.h bench.c bench.h burner.h bench_gpu.h gpu_tune_run.h sec.h burner_search.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/load_gate_harness.c load_gate.c run_record.c bench.c $(call t43,tests/load_gate_harness.c load_gate.c run_record.c bench.c) -lm -ldl
test-load-gate: $(DIST)/test/load-gate-harness
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 tests/load-gate-test.sh $(DIST)/test/load-gate-harness
# (Task 4) co_search.c, the CO search's decisions: pure (no I/O), so its unit needs nothing made up; with it the CPU SMU
# read unit (cpu-smu-unit, against the made-up ryzen_smu driver, preloaded), as test-cycler runs it
$(DIST)/test/co-search-unit: tests/co_search_unit.c co_search.c co_search.h cpu_smu.h cpu_smu_msgs.h cpu_topo.h tjson.c tjson.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/co_search_unit.c co_search.c tjson.c
test-co-search: $(DIST)/test/co-search-unit $(DIST)/test/cpu-smu-unit $(DIST)/test/fake-sysfs.so $(DIST)/test/cpu-tune-harness $(DIST)/test/srs-burnerd-test $(DIST)/test/co-run-unit test-burnerd-cpu-v2
	@bad=$$(grep -l 'cs_smu_writes_enable *(' *.c | grep -v -x -e srs_burnerd.c -e cpu_smu.c); \
	if [ -n "$$bad" ]; then echo "FAIL: only srs_burnerd.c may switch SMU writes on; also called in: $$bad"; exit 1; fi; \
	grep -q 'cs_smu_writes_enable();' srs_burnerd.c || { echo "FAIL: srs_burnerd.c does not switch SMU writes on"; exit 1; }; \
	self=$$(grep -n 'cs_smu_writes_enable *(' cpu_smu.c | grep -v ':void cs_smu_writes_enable(void) {'); \
	if [ -n "$$self" ]; then echo "FAIL: cpu_smu.c calls cs_smu_writes_enable itself: $$self"; exit 1; fi; \
	echo "ok    only srs_burnerd.c calls cs_smu_writes_enable (the window and the command line never send an SMU write)"
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/co-search-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD=$(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpu-smu-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 tests/cpu-tune-test.sh $(DIST)/test/cpu-tune-harness $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/co-run-unit $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so tests/fake-systemctl.sh
# (Task 9) cpu_tune.c, the window's and command line's side of the CPU CO session, in a tiny harness (tests/cpu_tune_harness.c) that
# tests/cpu-tune-test.sh drives against srs-burnerd's test build and the made-up SMU. The harness links gpu_tune.c for gtune_bd_send
# and the ini helpers; it never opens a socket by itself
$(DIST)/test/cpu-tune-harness: tests/cpu_tune_harness.c cpu_tune.c cpu_tune.h cpu_agree.h gpu_tune.c gpu_tune.h burner_card.c burner_fan.c burner_plan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c tjson.c runenv.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpu_tune_harness.c cpu_tune.c gpu_tune.c burner_card.c burner_fan.c burner_plan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c tjson.c runenv.c $(call t43,tests/cpu_tune_harness.c cpu_tune.c gpu_tune.c burner_card.c burner_fan.c burner_plan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c tjson.c runenv.c) -lm -ldl
# (Task 6) the same unit built with the CPU agreement's version at 2 (chain D bumps it): t_cpu_conf_version_param reads "cpu_agreement = 1"
# as "not accepted (version 1; this build needs 2)". The unit never includes cpu_agree.h or srs_burnerd.c, so the macro can differ
$(DIST)/test/burnerd-unit-cpu-v2: tests/burnerd_unit.c $(BURNERDLIB) $(BURNERDHDR) tests/bcp_ext_stub.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -DBD_CPU_AGREEMENT_VERSION=2 -o $@ tests/burnerd_unit.c $(BURNERDLIB) tjson.c tests/bcp_ext_stub.c -ldl

# ==== chain D (4.0 CPU writes) - Task 3: the PBO limit set messages ====
# tests/cpw_limits_unit.c includes A's cpu_smu_unit.c under other names (A's unit defines its own fake_hw_d_write and needs NO
# fake_hw_d_open, so tests/fake_hw_d.c cannot be linked into it) and links chain D's made-up hardware, tests/fake_hw_d.c
$(DIST)/test/cpw-limits-unit: tests/cpw_limits_unit.c tests/cpu_smu_unit.c tests/fake_hw_d.c cpu_smu.c cpu_smu.h cpu_smu_msgs.c cpu_smu_msgs.h cpu_topo.c cpu_topo.h tjson.c tjson.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -Itests -Wl,--export-dynamic-symbol=fake_hw_d_write -Wl,--export-dynamic-symbol=fake_hw_d_open -o $@ tests/cpw_limits_unit.c tests/fake_hw_d.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c tjson.c -pthread
# ==== chain D - Task 4: the kernel power files (boost, EPP, a core's highest clock) ====
# cpu_pstate.c (reads) is in SECS and BURNERDLIB; cpu_pstate_w.c (the three writers) is in BURNERD / BURNERDLIB and in this
# test ONLY - never in SECS, so srs-gui and sysreport-search have no cpufreq writer (tests/never-list-test.sh checks the nm)
$(DIST)/test/cpu-pstate-unit: tests/cpu_pstate_unit.c tests/fake_hw_d.c tests/fake_hw_d.h cpu_pstate.c cpu_pstate_w.c cpu_pstate.h cpu_smu.c cpu_smu.h cpu_smu_msgs.c cpu_smu_msgs.h cpu_topo.c cpu_topo.h tjson.c tjson.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -Itests -Wl,--export-dynamic-symbol=fake_hw_d_write -Wl,--export-dynamic-symbol=fake_hw_d_open -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpu_pstate_unit.c tests/fake_hw_d.c cpu_pstate.c cpu_pstate_w.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c tjson.c $(call t43,tests/cpu_pstate_unit.c tests/fake_hw_d.c cpu_pstate.c cpu_pstate_w.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c tjson.c) -pthread
# ==== chain D - Task 8: the client's side of the CPU writes (cpu_tune.c's chain D functions) in D's own harness (the same tests/cpu_tune_harness.c
# built with -DCTUNE_D_HARNESS, so A's cpu-tune-harness rule and its link line stay as they were), driven by tests/cpu-write-test.sh
# against srs-burnerd's D test build (srs-burnerd-dtest) on the made-up cpufreq tree, and against tests/fake-srs-burnerd.py (mode cpu17 = an older service)
CWHLIB := tests/cpu_tune_harness.c cpu_tune.c gpu_tune.c burner_card.c burner_fan.c burner_plan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c tjson.c runenv.c \
          cpu_pstate.c cpu_clock.c mce_watch.c explain.c run_record.c load_gate.c bench.c cpu_pm.c cpu_mon.c cpu_hwread_client.c
$(DIST)/test/cpu-write-harness: $(CWHLIB) cpu_tune.h cpu_agree.h cpu_pstate.h load_gate.h mce_watch.h run_record.h cpu_clock.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -DCTUNE_D_HARNESS -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ $(CWHLIB) $(call t43,$(CWHLIB)) -lm -ldl -pthread
# ==== chain D - Task 9: CPU profiles (cpu_profile.c, pure code: parse / check / format / files / plan), tests/cpu_profile_unit.c with a made-up
# XDG_CONFIG_HOME; it links the same set as the harness, minus the harness's main
CPUPROFLIB := $(filter-out tests/cpu_tune_harness.c,$(CWHLIB)) burner_profile.c cpu_profile.c
$(DIST)/test/cpu-profile-unit: tests/cpu_profile_unit.c $(CPUPROFLIB) cpu_profile.h burner_profile.h cpu_tune.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpu_profile_unit.c $(CPUPROFLIB) $(call t43,tests/cpu_profile_unit.c $(CPUPROFLIB)) -lm -ldl -pthread
# ==== chain D - Task 16: the one "live CPU settings in effect" line at the end of the other loads' reports. tests/live_note_unit.c: the Stress & Burnin
# report and every benchmark / GPU-test report (bench_save_render), with a stub for the service's status; the Core Cycler, CPU checks and Memory Test
# have their cases in cycler-unit, cpu-checks-unit and memtest-unit; tests/live-note-search-test.sh and the end of tests/cpu-tune-cli-test.sh: the real chain (a held CPU session on srs-burnerd's
# D test build, then a tiny made-up benchmark and a made-up search through sysreport-search)
$(DIST)/test/live-note-unit: tests/live_note_unit.c live_note.h burner.c bench.c bench_compute.c bench_crypto.c cpu_loads.c load_gate.c run_record.c sec_core.c plat_posix.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/live_note_unit.c burner.c bench.c bench_compute.c bench_crypto.c cpu_loads.c load_gate.c run_record.c sec_core.c plat_posix.c $(call t43,tests/live_note_unit.c burner.c bench.c bench_compute.c bench_crypto.c cpu_loads.c load_gate.c run_record.c sec_core.c plat_posix.c) -lm -ldl -pthread
test-cpu-write: $(DIST)/test/live-note-unit $(DIST)/test/cpu-profile-unit $(DIST)/test/cpw-limits-unit $(DIST)/test/cpu-pstate-unit $(DIST)/test/fake-sysfs.so $(DIST)/test/cpu-write-harness $(DIST)/test/srs-burnerd-dtest $(DIST)/test/fake-cpufreq $(NATIVE)/srs-gui $(NATIVE)/sysreport-search $(NATIVE)/srs-burnerd
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/live-note-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpu-profile-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD=$(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpw-limits-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD=$(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpu-pstate-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 tests/cpu-write-test.sh $(DIST)/test/cpu-write-harness $(DIST)/test/srs-burnerd-dtest $(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/fake-cpufreq
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/live-note-search-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-dtest $(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/fake-cpufreq
	DIST=$(DIST) tests/never-list-test.sh $(DIST)/test/cpw-limits-unit $(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpu-pstate-unit $(DIST)/test/burnerd-cpu-write.log
.PHONY: test-cpu-write
# ==== chain D - Task 6: the CPU session's boost / EPP / highest clock (tests/burnerd-cpu-write-test.sh, run at the end of
# tests/burnerd-write-test.sh, so make test-burnerd runs it). srs-burnerd's TEST build with chain D's made-up cpufreq tree linked
# in (tests/fake_hw_d.c, reached through fake_sysfs.c's two weak hooks; A's plain test build stays as A's tests know it), and the
# small tool that builds that tree under a scratch root. The suite leaves its whole made-up log at $(DIST)/test/burnerd-cpu-write.log,
# which tests/never-list-test.sh (make test-cpu-write) greps too
$(DIST)/test/srs-burnerd-dtest: $(BURNERD) $(BURNERDHDR) tests/bcp_ext_stub.c tests/fake_hw_d.c tests/fake_hw_d.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -DSRS_BURNERD_TEST -I. -Itests -Wl,--export-dynamic-symbol=fake_hw_d_write -Wl,--export-dynamic-symbol=fake_hw_d_open -o $@ $(BURNERD) tests/bcp_ext_stub.c tests/fake_hw_d.c -ldl -pthread
$(DIST)/test/fake-cpufreq: tests/fake_cpufreq_tool.c tests/fake_hw_d.c tests/fake_hw_d.h cpu_smu.c cpu_smu.h cpu_smu_msgs.c cpu_smu_msgs.h cpu_topo.c cpu_topo.h tjson.c tjson.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) -O1 -g $(LINUX) -I. -Itests -o $@ tests/fake_cpufreq_tool.c tests/fake_hw_d.c cpu_smu.c cpu_smu_msgs.c cpu_topo.c tjson.c -pthread
test-burnerd: $(DIST)/test/srs-burnerd-dtest $(DIST)/test/fake-cpufreq
# (M-9) that unit's run line lives here, not inside test-burnerd (chains C and D edit test-burnerd too); test-co-search runs it
test-burnerd-cpu-v2: $(DIST)/test/burnerd-unit-cpu-v2
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/burnerd-unit-cpu-v2
# (Task 10) co_run.c, the CO search runner: tests/co_search_unit.c built with -DCO_RUN_UNIT runs whole searches against
# srs-burnerd's test build on the made-up SMU (the made-up SMU preloaded into the service only), 1 s Integer loads on CPU 0 / 1
# (owner Q10). It links the Core Cycler's engine (cc_step_seconds, the gate both ways) and the load gate; burn_active,
# gpu_busy, gtr_running and bench_lock_other are its stand-ins
CORUNLIB := co_run.c co_search.c cpu_tune.c gpu_tune.c burner_card.c burner_fan.c burner_plan.c cpu_smu.c cpu_topo.c cpu_smu_msgs.c tjson.c \
            runenv.c cycler.c core_test.c run_record.c load_gate.c mce_watch.c explain.c cpu_loads.c bench_compute.c bench_crypto.c sec_core.c plat_posix.c
$(DIST)/test/co-run-unit: tests/co_search_unit.c $(CORUNLIB) co_run.h co_search.h cpu_tune.h cpu_agree.h cycler.h load_gate.h run_record.h core_test.h mce_watch.h cpu_loads.h sec.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -DCO_RUN_UNIT -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/co_search_unit.c $(CORUNLIB) $(call t43,tests/co_search_unit.c $(CORUNLIB)) -lm -ldl -pthread
# (Task 12) sysreport-search co-search on the command line: whole searches against srs-burnerd's test build on the made-up SMU
# (1 s Integer loads, a scratch HOME / state / runtime folder; never the real service or SMU)
co-search-cli: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/co-search-cli-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
# (Task 13) the CO Search tab under Xvfb on a private bus, against srs-burnerd's test build on the made-up SMU (1 s Integer loads, the
# fake pkexec; scratch HOME / state / runtime folders; never the real service or SMU)
test-co-search-gui: native $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/co-search-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so

# ==== 4.0 chain B: Memory Test ====
# (SRS 4.0 chain B. Every chain-B target lives in this block; the shared lists above are only appended to, by later tasks.)
# Each memtest .c compiles alone with -Werror on x86-64 and, where the toolchain can build it, -m32 and aarch64: the
# non-x86 stub paths are checked long before the files join SECS. Each later task appends its files to MEMTEST_SRCS.
MEMTEST_SRCS := memtest_profile.c memtest_algo.c memtest_fault.c memtest_sys.c memtest_engine.c memtest.c memtest_cli.c
MEMTEST_HDRS := memtest_profile.h memtest_algo.h memtest_fault.h memtest_sys.h memtest_engine.h memtest.h memtest_builtin.inc bench.h bench_cachemem.h busy.h cpu_topo.h mce_watch.h mem_timings.h run_record.h load_gate.h tjson.h sec.h srs.h
# memtest_profile.c uses memtest_algo.c (mtest_mix64, mtest_fade_wait_s, mtest_resolve_isa), which takes cm_isa_best from
# bench_cachemem.c: the rest of that file is dropped by --gc-sections, as cycler-unit links bench_compute.c. The kernels
# call the fault hooks (behind `if (faults)`), so memtest_fault.c goes wherever memtest_algo.c does.
MEMTEST_LINK := memtest_algo.c memtest_fault.c bench_cachemem.c
MEMTEST_GC   := -ffunction-sections -fdata-sections -Wl,--gc-sections
memtest-compile-check: $(MEMTEST_SRCS) $(MEMTEST_HDRS)
	@set -e; for f in $(MEMTEST_SRCS); do \
	  $(CC) $(WFLAGS) -Werror -O2 $(LINUX) -I. -c -o /dev/null $$f; \
	  if printf '#include <stdlib.h>\n' | $(CC) -m32 -x c -fsyntax-only - 2>/dev/null; then \
	    $(CC) -m32 $(WFLAGS) -Werror -O2 $(LINUX) -I. -c -o /dev/null $$f; else echo "memtest-compile-check: -m32 skipped (no 32-bit headers)"; fi; \
	  if printf '#include <stdlib.h>\n' | $(CCA64) -x c -fsyntax-only - 2>/dev/null; then \
	    $(CCA64) $(WFLAGS) -Werror -O2 $(LINUX) -I. -c -o /dev/null $$f; else echo "memtest-compile-check: aarch64 skipped (no cross headers)"; fi; \
	  echo "memtest-compile-check: $$f ok"; \
	done
$(DIST)/test/memtest-profile-unit: tests/memtest_profile_unit.c memtest_profile.c $(MEMTEST_LINK) $(MEMTEST_HDRS) $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. $(MEMTEST_GC) -o $@ tests/memtest_profile_unit.c memtest_profile.c $(MEMTEST_LINK) $(call t43,tests/memtest_profile_unit.c memtest_profile.c $(MEMTEST_LINK)) -lm
$(DIST)/test/memtest-fuzz-replay: tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK) $(MEMTEST_HDRS) $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -DMT_FUZZ_REPLAY $(LINUX) -I. $(MEMTEST_GC) -o $@ tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK) $(call t43,tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK)) -lm
# the 12 tests on small in-process buffers (2 x 32 MiB at most), with the test-build counters (-DMTEST_COUNTERS), and the
# fault-model x test matrix (spec 11.2) against the independent oracle in tests/memtest_oracle.h
$(DIST)/test/memtest-algo-unit: tests/memtest_algo_unit.c tests/memtest_oracle.h memtest_profile.c $(MEMTEST_LINK) $(MEMTEST_HDRS) $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -DMTEST_COUNTERS $(LINUX) -I. $(MEMTEST_GC) -o $@ tests/memtest_algo_unit.c memtest_profile.c $(MEMTEST_LINK) $(call t43,tests/memtest_algo_unit.c memtest_profile.c $(MEMTEST_LINK)) -lm
# the negative control (spec 11.3): the same unit with every verify compare skipped (-DMTEST_VERIFY_OFF) runs only the
# matrix rows, and passes only when every row fails its exact count
$(DIST)/test/memtest-algo-unit-noverify: tests/memtest_algo_unit.c tests/memtest_oracle.h memtest_profile.c $(MEMTEST_LINK) $(MEMTEST_HDRS) $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) -DMTEST_COUNTERS -DMTEST_VERIFY_OFF $(LINUX) -I. $(MEMTEST_GC) -o $@ tests/memtest_algo_unit.c memtest_profile.c $(MEMTEST_LINK) $(call t43,tests/memtest_algo_unit.c memtest_profile.c $(MEMTEST_LINK)) -lm
# Task 5: sizing, the safety-net decision, mce_class / mce_memfail in mce_watch.c, EDAC and the system readers
# (tests/memtest_unit.c; fixtures in tests/kmsg_fixtures/memtest-*.txt). Reads only a made-up root.
# Task 6: the engine child. memtest-unit is also the engine: its main runs mtk_engine_main for --memtest-engine, so the
# child is built with the same sanitizer flags; the engine runs only in test mode, on at most SRS_TEST_MEMTEST_MB=64.
MEMTEST_SYS_LINK := memtest_sys.c mce_watch.c explain.c tjson.c cpu_topo.c mem_timings.c sec_core.c plat_posix.c
MEMTEST_ENG_LINK := memtest_engine.c memtest_profile.c $(MEMTEST_LINK)
# Task 7: the controller (memtest.c) on A's run_record.c and load_gate.c (A-SHARED); load_gate.c's in-process probes
# (burn_active, gpu_busy, gtr_running, bench_lock_other) are stand-ins in tests/memtest_unit.c, its lock files are real.
# cycler.c is not linked.
MEMTEST_CTL_LINK := memtest.c run_record.c load_gate.c
$(DIST)/test/memtest-unit: tests/memtest_unit.c tests/memtest_oracle.h $(MEMTEST_SYS_LINK) $(MEMTEST_ENG_LINK) $(MEMTEST_CTL_LINK) $(MEMTEST_HDRS) sec.h explain.h tjson.h bench.h bench_gpu.h burner.h gpu_tune_run.h $(wildcard tests/kmsg_fixtures/memtest-*.txt) $(T43LIB) $(T43HDRS)
	@mkdir -p $(DIST)/test
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/memtest_unit.c $(MEMTEST_SYS_LINK) $(MEMTEST_ENG_LINK) $(MEMTEST_CTL_LINK) $(call t43,tests/memtest_unit.c $(MEMTEST_SYS_LINK) $(MEMTEST_ENG_LINK) $(MEMTEST_CTL_LINK)) -lm -ldl
# profiles: the INI reader, the .srsmt format, TM5 import, the five built-ins (tests/memtest_profile_unit.c, fixtures in
# tests/memtest_fixtures), then the fuzz replay of tests/memtest_corpus (20000 fixed-seed mutations); then the tests
# themselves and the fault matrix (tests/memtest_algo_unit.c), then the verify-off negative control
test-memtest: memtest-compile-check $(DIST)/test/memtest-unit $(DIST)/test/memtest-profile-unit $(DIST)/test/memtest-fuzz-replay $(DIST)/test/memtest-algo-unit $(DIST)/test/memtest-algo-unit-noverify $(wildcard tests/memtest_fixtures/*) $(wildcard tests/memtest_corpus/*)
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/memtest-unit tests/kmsg_fixtures
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/memtest-profile-unit tests/memtest_fixtures
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/memtest-fuzz-replay --mutate 20000 tests/memtest_corpus/*
	tests/memtest-owner-files-check.sh $(DIST)/test/memtest-profile-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/memtest-algo-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/memtest-algo-unit-noverify
# libFuzzer on the profile readers (needs clang; not a gate): one thread, FUZZ_SECONDS, on a copy of the seeds. Sanitizer
# coverage keeps bench_cachemem.c's unused code alive under GNU ld's --gc-sections, so lld links it when it is installed.
fuzz-memtest: tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK) $(MEMTEST_HDRS) $(T43LIB) $(T43HDRS)
	@mkdir -p $(DIST)/fuzz-memtest/corpus
	$(CLANG) -std=c11 -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined -D_DEFAULT_SOURCE $(LINUX) -I. $(if $(shell command -v ld.lld),-fuse-ld=lld) $(MEMTEST_GC) -o $(DIST)/fuzz-memtest/memtest-fuzz tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK) $(call t43,tests/memtest_profile_fuzz.c memtest_profile.c $(MEMTEST_LINK)) -lm
	cp -n tests/memtest_corpus/* $(DIST)/fuzz-memtest/corpus/
	cd $(DIST)/fuzz-memtest && ./memtest-fuzz -max_total_time=$(FUZZ_SECONDS) -jobs=1 -workers=1 -max_len=32768 -rss_limit_mb=1024 corpus
.PHONY: test-memtest memtest-compile-check fuzz-memtest

# Task 9: sysreport-search memtest. Runs the script with the window's binary as well (t_gui_binary_engine: srs-gui must pass
# --memtest-engine on to the engine, M9); only made-up, small (32 MB) test runs, throw-away HOME / XDG_* (tests/memtest-cli-test.sh)
# Task 11: the gates script too, WITH srs-gui so its window rows run (the BENCHTESTS run gets the CLI binary only)
memtest-cli: native tests/memtest-cli-test.sh tests/memtest-gates-test.sh tests/memtest-lib.sh $(wildcard tests/memtest_fixtures/*)
	tests/memtest-cli-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
	SRS_TESTING=1 SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/memtest-gates-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
.PHONY: memtest-cli

# Task 10: the Memory Test tab under Xvfb on a private bus (tests/memtest-gui-test.sh): a made-up 2 x 2 PC, 32 MB areas through
# tests/memtest-lib.sh, throw-away HOME / XDG_* / TMPDIR; srs-burnerd is never reached (SRS_BURNERD_SOCKET names no service)
test-memtest-gui: native tests/memtest-gui-test.sh tests/memtest-lib.sh $(wildcard tests/memtest_fixtures/*)
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/memtest-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search
.PHONY: test-memtest-gui

# ==== 4.0 chain C ====
# cpu_pm.c, the PM table map and reader (task 2): units on made-up tables and folders; the real driver path is blocked by the shim
# task 3: the researched rows (MAPPED / PROVISIONAL, cpm_get, the sentinel table tests/fixtures/pm-540104-sentinel.py) and the
# report side (tests/cpu-see-report-test.sh: the 3.2 report unchanged, gates before the pm_table read, the SMU pages in test mode)
$(DIST)/test/cpu-pm-unit: tests/cpu_pm_unit.c cpu_pm.c cpu_pm.h
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/cpu_pm_unit.c cpu_pm.c -lm
# task 4: cpu_mon.c, one CPU monitor sample and the [cpu-monitor] item (tests/cpu_mon_unit.c: made-up /sys and ryzen_smu folders;
# tests/cpu-items-test.sh: the item through sysreport-search -save; tests/cpu-see-report-test.sh also runs the three readers
# that used to open the real driver directly)
$(DIST)/test/cpu-mon-unit: tests/cpu_mon_unit.c cpu_mon.c cpu_mon.h cpu_hwread.c cpu_hwread_client.c cpu_hwread.h cpu_pm.c cpu_pm.h cpu_topo.c cpu_topo.h cpu_clock.c cpu_clock.h cpu_smu.c cpu_smu.h tjson.c tjson.h sec_core.c runenv.c sec.h plat_posix.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpu_mon_unit.c cpu_mon.c cpu_hwread.c cpu_hwread_client.c cpu_pm.c cpu_topo.c cpu_clock.c cpu_smu.c tjson.c sec_core.c runenv.c plat_posix.c -lm -ldl -pthread
# task 5: mce_monitor.c, the machine-check monitor and the [machine-checks] item (tests/mce_monitor_unit.c: made-up kernel logs through
# the SRS_TEST_CPUSEE_KMSG hook, never the real /dev/kmsg; tests/cpu-items-test.sh: the item and `cpu mce --follow`)
$(DIST)/test/mce-monitor-unit: tests/mce_monitor_unit.c mce_monitor.c mce_monitor.h mce_watch.c mce_watch.h explain.c explain.h explain_data.inc cpu_topo.c cpu_topo.h tjson.c tjson.h sec_core.c sec.h runenv.c plat_posix.c tests/fixtures/mce-zen4-mixed.txt tests/fixtures/mce-zen4-burst.txt tests/fixtures/mce-zen4-odd.txt
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/mce_monitor_unit.c mce_monitor.c mce_watch.c explain.c cpu_topo.c tjson.c sec_core.c runenv.c plat_posix.c -lm -ldl -pthread
# task 6: cpu_checks.c, the checks runner and Boost by core count (tests/cpu_checks_unit.c: a made-up 2 x 2 topology, PM table and
# kernel log, loads under 1 s per step through SRS_TEST_CPUSEE_SECS; the real load_gate.c / run_record.c / core_test.c with
# stand-ins for burn_active, gpu_busy, gtr_running and bench_lock_other; run under fake-sysfs.so, whose log must hold no BLOCKED)
$(DIST)/test/cpu-checks-unit: tests/cpu_checks_unit.c cpu_checks.c cpu_checks.h core_test.c core_test.h run_record.c run_record.h load_gate.c load_gate.h cpu_mon.c cpu_mon.h cpu_hwread.c cpu_hwread_client.c cpu_hwread.h cpu_pm.c cpu_pm.h cpu_topo.c cpu_topo.h cpu_clock.c cpu_clock.h cpu_smu.c cpu_smu.h mce_monitor.c mce_monitor.h mce_watch.c mce_watch.h explain.c explain.h explain_data.inc tjson.c tjson.h cpu_loads.c cpu_loads.h bench_compute.c bench_compute.h bench_crypto.c bench.h sec_core.c sec.h runenv.c plat_posix.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpu_checks_unit.c cpu_checks.c core_test.c run_record.c load_gate.c cpu_mon.c cpu_hwread.c cpu_hwread_client.c cpu_pm.c cpu_topo.c cpu_clock.c cpu_smu.c mce_monitor.c mce_watch.c explain.c tjson.c cpu_loads.c bench_compute.c bench_crypto.c sec_core.c runenv.c plat_posix.c $(call t43,tests/cpu_checks_unit.c cpu_checks.c core_test.c run_record.c load_gate.c cpu_mon.c cpu_hwread.c cpu_hwread_client.c cpu_pm.c cpu_topo.c cpu_clock.c cpu_smu.c mce_monitor.c mce_watch.c explain.c tjson.c cpu_loads.c bench_compute.c bench_crypto.c sec_core.c runenv.c plat_posix.c) -lm -ldl -pthread
# task 9: the CPU hardware reads - cpu_hwread.c (the allow-lists, in the service and in SRS), cpu_hwread_client.c (SRS's client),
# burnerd_hwread.c (srs-burnerd's cpu_pm_read / umc_read; msr_read task 10, ec_read task 11). tests/cpu_hwread_unit.c: the lists,
# the request reader's new fields, the per-user PM cache through bd_answer on a made-up root (SRS_TESTING=1, no real /sys);
# tests/burnerd-hwread-test.sh (run by tests/burnerd-write-test.sh): the test service on made-up SMN (tests/fake_hw_c.c)
# task 10: msr_read - the MSR allow-list, systemd's descriptors (bhr_take_open_files; the unit's child run under fake-sysfs.so checks
# that a kept descriptor cannot write), the made-up ROOT/dev/cpu/N/msr handed over by tests/fdpass-launch.py; tests/burnerd-unit-test.sh:
# the unit's OpenFile= / DeviceAllow= / modprobe@msr lines (systemd-analyze verify and security --offline on a scratch copy, when present)
# task 11: ec_read - the made-up ROOT/sys/kernel/debug/ec/ec0/io (tests/fake_hw_c.c: read-opens logged, any write refused, the real
# debugfs EC BLOCKED); the [ec-live] item in tests/cpu-items-test.sh; srs-root --ec-sys in tests/srs-root-args-test.sh (dry run only)
$(DIST)/test/cpu-hwread-unit: tests/cpu_hwread_unit.c $(BURNERDLIB) $(BURNERDHDR) tjson.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -o $@ tests/cpu_hwread_unit.c $(BURNERDLIB) tjson.c -ldl
test-cpu-see: $(DIST)/test/cpu-checks-unit $(DIST)/test/mce-monitor-unit $(DIST)/test/cpu-mon-unit $(DIST)/test/cpu-pm-unit $(DIST)/test/fake-sysfs.so $(NATIVE)/sysreport-search $(DIST)/test/cpu-hwread-unit $(DIST)/test/srs-burnerd-test
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/mce-monitor-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpu-mon-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpu-pm-unit $(abspath $(DIST)/test/fake-sysfs.so) tests/fixtures/pm-540104-sentinel.py
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/cpu-see-report-test.sh $(NATIVE)/sysreport-search $(DIST)/test/fake-sysfs.so
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/cpu-items-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpu-hwread-unit $(abspath $(DIST)/test/fake-sysfs.so)
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD=$(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/cpu-checks-unit
	tests/burnerd-unit-test.sh $(DIST)/test/srs-burnerd-test
# task 12: `sysreport-search cpu status | monitor | checks | mce` on made-up hardware (tests/cpu-cli-test.sh: a 2 x 2 made-up CPU,
# the sentinel PM table, a made-up kernel log, srs-burnerd's TEST build; every run under fake-sysfs.so; loads under 1 s a step)
cpu-cli: $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/cpu-cli-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-test $(DIST)/test/fake-sysfs.so
# task 13: the CPU Tuning window (cpu_tuning_gui.c, cpu_tuning_mon_gui.c; the sources are GUIX). tests/cpu-tuning-gui-test.sh: the window under Xvfb
# on made-up hardware (the sentinel PM table, a made-up /sys and kernel log); $(DIST)/test/srs-gui-hookprobe is srs-gui with tests/ctw_hook_probe.c, which
# defines the weak build hook ctw_install_pages() chain D will use (the normal srs-gui does not define it)
$(DIST)/test/srs-gui-hookprobe: gui_gtk.c $(GUIX) plat_posix.c $(POWER) $(CORE) $(SECS) $(HDRS) $(SECHDRS) $(GUIXHDRS) $(POWERHDR) tests/ctw_hook_probe.c
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) -Wno-deprecated-declarations -DSRS_NO_MAIN $(GTKFLAGS) $(CPPFLAGS) $(LDFLAGS) -I. -o $@ gui_gtk.c $(GUIX) tests/ctw_hook_probe.c plat_posix.c $(POWER) $(CORE) $(SECS) $(GTKLIBS) -lm -ldl
test-cpu-tuning-gui: native $(DIST)/test/srs-gui-hookprobe $(DIST)/test/fake-sysfs.so $(DIST)/test/srs-gui-conly
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/cpu-tuning-gui-test.sh $(DIST)/test/srs-gui-conly $(DIST)/test/srs-gui-hookprobe $(DIST)/test/fake-sysfs.so

# ==== chain D - Task 10: sysreport-search cpu-tune on the command line (status, agree, set-co, set-boost held in the foreground, profiles, check-write),
# against srs-burnerd's D test build on the made-up SMU and cpufreq tree (a scratch HOME / state / runtime folder; never the real service or /sys)
cpu-tune-cli: native $(DIST)/test/srs-burnerd-dtest $(DIST)/test/fake-sysfs.so $(DIST)/test/fake-cpufreq
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/cpu-tune-cli-test.sh $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-dtest $(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/fake-cpufreq

# ==== chain D - Task 13: the CPU Tuning window's pages (cpw_gui.c, cpw_limits_gui.c). C's test (test-cpu-tuning-gui) runs against a C-only srs-gui
# (srs-gui-conly: GUIX without GUIXD; recorded contract section 5 named exception, Task 13 ruling Q2), so C's read-only window keeps its own test;
# tests/cpu-write-gui-test.sh checks the shipped window (C and D together) on srs-burnerd's D test build and the made-up SMU / PM table / cpufreq
$(DIST)/test/srs-gui-conly: gui_gtk.c $(GUIX) plat_posix.c $(POWER) $(CORE) $(SECS) $(HDRS) $(SECHDRS) $(GUIXHDRS) $(POWERHDR)
	@mkdir -p $(@D)
	$(CC) $(BASE) $(LINUX) -Wno-deprecated-declarations -DSRS_NO_MAIN $(GTKFLAGS) $(CPPFLAGS) $(LDFLAGS) -o $@ gui_gtk.c $(GUIX) plat_posix.c $(POWER) $(CORE) $(SECS) $(GTKLIBS) -lm -ldl
test-cpu-write-gui: native $(DIST)/test/srs-burnerd-dtest $(DIST)/test/fake-sysfs.so $(DIST)/test/fake-cpufreq $(DIST)/test/cpw-earlier-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(DIST)/test/cpw-earlier-unit
	ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=0 tests/cpu-write-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search $(DIST)/test/srs-burnerd-dtest $(abspath $(DIST)/test/fake-sysfs.so) $(DIST)/test/fake-cpufreq
# A's earlier-boot sentence (co_run.c cor_earlier_text, IR-7) with chain D's words registered through cor_earlier_hook, on a CO-search record's
# service record that carries D's kinds; and the window's crash sentence (ctune_crash_sentence) on the same record
$(DIST)/test/cpw-earlier-unit: tests/cpw_earlier_unit.c $(CORUNLIB) co_run.h cpu_tune.h $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/cpw_earlier_unit.c $(CORUNLIB) $(call t43,tests/cpw_earlier_unit.c $(CORUNLIB)) -lm -ldl -pthread
.PHONY: test-cpu-write-gui

# ==== 4.2 chain C: Report a Problem. tests/report-issue-test.sh: sysreport-search --report-issue (the issue-form chooser
# address and the two hints; no browser) and the GitHub issue forms (valid YAML, the "Saved SRS report (redacted)" box, the
# version placeholders follow srs.h); tests/report-problem-gui-test.sh: the Menu entry, the About tab's and the classic About
# panel's button and the dialog under Xvfb on a private bus - the address is written to a file, never opened (SRS_TESTING=1)
test-report-problem: native
	tests/report-issue-test.sh $(NATIVE)/sysreport-search $(NATIVE)/srs-gui
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/report-problem-gui-test.sh $(NATIVE)/srs-gui $(NATIVE)/sysreport-search
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/save-report-gui-test.sh $(NATIVE)/srs-gui
.PHONY: test-report-problem

# ==== 4.2 A: the Storage window's Test choice (SLC cache size): made-up speed traces under Xvfb, nothing is written
test-slc-gui: native
	SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) tests/slc-gui-test.sh $(NATIVE)/srs-gui
.PHONY: test-slc-gui

# ==== 4.3: Boot Check (A), how the last start-up ended (B), the busy-PC warning (C), vs last / vs best (D).
# Task 1 (the shared scaffold) set these targets up so no stream needs to edit this file: each unit links the WHOLE report
# engine ($(CORE) plat_posix.c $(SECS), cli.c's main left out with SRS_NO_MAIN) under ASan + UBSan, so a stream may call any
# function of SECS without changing a link line. The units run from the repository root with SRS_BURNERD_SOCKET pointing at
# nothing (never the real GPU / CPU service) and FAKE_SYSFS_SO naming the made-up sysfs shim (bootcheck-unit also gets
# FAKE_NOTIFYD). A missing test script fails its target; each is called as
#   SCRIPT SYSREPORT-SEARCH SRS-GUI   (tests/busy-bench-test.sh: SCRIPT SYSREPORT-SEARCH)
# with SRS_BURNERD_SOCKET and FAKE_SYSFS_SO in the environment (the Boot Check scripts also FAKE_NOTIFYD:
# tests/fake_notifyd.c, a stand-in notification daemon), all paths absolute. make test-asan also runs
# tests/bootcheck-cli-test.sh with the ASan build of sysreport-search as its only argument. No GPU, no service, no load
# beyond the scripts' own.
T43ENV   = SRS_BURNERD_SOCKET=$(NO_BD_SOCKET) FAKE_SYSFS_SO=$(abspath $(DIST)/test/fake-sysfs.so)
T43NOTIFYD = FAKE_NOTIFYD=$(abspath $(DIST)/test/fake-notifyd)
T43UNIT  = ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 $(T43ENV)
T43DEPS  = $(CORE) plat_posix.c $(SECS) $(HDRS) $(SECHDRS)
T43LINK  = $(CC) $(WFLAGS) $(TESTSAN) $(LINUX) $(CPPFLAGS) -I. -DSRS_NO_MAIN -ffunction-sections -fdata-sections -Wl,--gc-sections \
           -o $@ $< $(CORE) plat_posix.c $(SECS) -lm -ldl -pthread
T43BOOTCHECK := tests/bootcheck-cli-test.sh tests/srs-root-bootcheck-test.sh tests/bootcheck-notify-test.sh tests/bootcheck-gui-test.sh
test-bootcheck: native $(DIST)/test/bootcheck-unit $(DIST)/test/fake-notifyd $(DIST)/test/fake-sysfs.so
	$(T43UNIT) $(T43NOTIFYD) $(DIST)/test/bootcheck-unit
	@for t in $(T43BOOTCHECK); do [ -f $$t ] || { echo "MISSING test script: $$t"; exit 1; }; echo "== $$t"; \
	    $(T43ENV) $(T43NOTIFYD) $$t $(abspath $(NATIVE)/sysreport-search) $(abspath $(NATIVE)/srs-gui) || exit 1; done
	@t=tests/run-on-cli-test.sh; [ -f $$t ] || { echo "MISSING test script: $$t"; exit 1; }; echo "== $$t"; \
	    $(T43ENV) $$t $(abspath $(NATIVE)/sysreport-search)
# 4.3 (Task 33b): a benchmark result keeps its colours in the window (tests/bench-colour-gui-test.sh, under Xvfb: two Cache &
# Memory runs at the smallest settings, one thread, 0.2 s a test, nice 19, on the made-up two-CCD tree)
test-bench-colour: native $(DIST)/test/fake-sysfs.so
	@t=tests/bench-colour-gui-test.sh; [ -f $$t ] || { echo "MISSING test script: $$t"; exit 1; }; echo "== $$t"; \
	    $(T43ENV) $$t $(abspath $(NATIVE)/srs-gui)
test-bootend: $(DIST)/test/bootend-unit $(DIST)/test/fake-sysfs.so
	$(T43UNIT) $(DIST)/test/bootend-unit
test-busy: $(DIST)/test/busy-unit $(NATIVE)/sysreport-search $(DIST)/test/fake-sysfs.so
	$(T43UNIT) $(DIST)/test/busy-unit
	@t=tests/busy-bench-test.sh; [ -f $$t ] || { echo "MISSING test script: $$t"; exit 1; }; echo "== $$t"; \
	    $(T43ENV) $$t $(abspath $(NATIVE)/sysreport-search)
test-bench-cmp: $(DIST)/test/bench-cmp-unit $(DIST)/test/fake-sysfs.so
	$(T43UNIT) $(DIST)/test/bench-cmp-unit
.PHONY: test-bootcheck test-bootend test-busy test-bench-cmp test-bench-colour
$(DIST)/test/bootcheck-unit: tests/bootcheck_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
$(DIST)/test/bootend-unit: tests/bootend_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
$(DIST)/test/busy-unit: tests/busy_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
$(DIST)/test/bench-cmp-unit: tests/bench_cmp_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
# 4.3 F (Task 24 on): the X3D V-Cache panel, the interrupt map and AOD detection on made-up /sys and /proc trees
# x3d-t43-probe: the link probe - the F / G functions other streams call from code whose tests link only $(T43LIB), linked
# from $(T43LIB) alone with the hand-listed lines' flags (no sec_core.c, plat_posix.c, bench.c)
test-x3d: $(DIST)/test/x3d-unit $(DIST)/test/x3d-t43-probe $(DIST)/test/fake-sysfs.so $(DIST)/test/runcond-unit $(DIST)/test/cpu-tune-harness
	$(T43UNIT) $(DIST)/test/x3d-unit
	$(T43UNIT) $(DIST)/test/x3d-t43-probe
	$(T43UNIT) $(DIST)/test/runcond-unit
	$(T43UNIT) $(DIST)/test/cpu-tune-harness archmode
.PHONY: test-x3d
$(DIST)/test/x3d-unit: tests/x3d_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
$(DIST)/test/x3d-t43-probe: tests/x3d_probe.c $(T43LIB) $(T43HDRS)
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) $(TESTSAN) $(LINUX) -I. -ffunction-sections -fdata-sections -Wl,--gc-sections -o $@ tests/x3d_probe.c $(T43LIB) -lm -ldl
# 4.3 G (Task 34): the run conditions reader on the made-up trees under tests/runcond_fixtures/
$(DIST)/test/runcond-unit: tests/runcond_unit.c $(T43DEPS)
	@mkdir -p $(@D)
	$(T43LINK)
$(DIST)/test/fake-notifyd: tests/fake_notifyd.c
	@mkdir -p $(@D)
	$(CC) $(WFLAGS) -O1 -g -o $@ tests/fake_notifyd.c $$(pkg-config --cflags --libs gio-2.0)
