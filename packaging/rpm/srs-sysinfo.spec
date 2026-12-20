Name:           srs-sysinfo
Version:        1.1.0
Release:        1%{?dist}
Summary:        Linux system information viewer inspired by SIV64X
# SRS itself is GPL-3.0-or-later; GPL-3.0-only: the three files of the GPU service srs-burnerd ported from
# PenguinBurner's daemon (srs_burnerd.c, burnerd_req.c, burnerd_api.c); MIT: the amdgpu_top-derived GPU view and
# IR Remote's parts; 0BSD: the elksmart-comm protocol in IR Blaster; CC-BY-4.0: the NREL ZIP-code rates and Ember
# CO2 data (CREDITS.md)
License:        GPL-3.0-or-later AND GPL-3.0-only AND MIT AND 0BSD AND CC-BY-4.0
URL:            https://github.com/eugenesflanagin-spec/srs-sysinfo
Source0:        %{url}/archive/refs/tags/v%{version}.tar.gz#/%{name}-%{version}.tar.gz
Source1:        srs-gui.1
Source2:        sysreport-search.1
Source3:        srs-sysreport.1
Source4:        srs-root.1
Source5:        srs-burnerd.8
ExclusiveArch:  x86_64

BuildRequires:  gcc
BuildRequires:  make
BuildRequires:  pkgconfig(gtk+-3.0)
BuildRequires:  pkgconfig(sqlite3)
BuildRequires:  desktop-file-utils
BuildRequires:  systemd-rpm-macros
Requires:       hwdata
Requires:       xdg-utils
%if !0%{?suse_version}
Requires:       hicolor-icon-theme
%endif
Recommends:     polkit
Recommends:     dmidecode
Recommends:     pciutils
Recommends:     systemd
Suggests:       i2c-tools
Suggests:       smartmontools
Suggests:       nvme-cli
Suggests:       usbutils
Suggests:       lm_sensors
Suggests:       vulkan-tools
Suggests:       clinfo
Suggests:       iw
Suggests:       inxi
Suggests:       lshw
Suggests:       hwinfo
# loaded at run time (dlopen) by the Everyday Work benchmark; a missing one only skips its rows
%if 0%{?suse_version}
Suggests:       libz1
Suggests:       libzstd1
Suggests:       liblz4-1
Suggests:       liblzma5
%else
Suggests:       zlib
Suggests:       libzstd
Suggests:       lz4-libs
Suggests:       xz-libs
%endif
# libcurl, loaded at run time by the Network benchmark's optional internet speed test
%if 0%{?suse_version}
Suggests:       libcurl4
%else
Suggests:       libcurl
%endif
# the curl command (or wget): Tools > Update hardware lists downloads pci.ids, usb.ids and pnp.ids with it (2.4)
Suggests:       curl
# the Vulkan loader, loaded at run time by the GPU benchmarks (with the GPU's own Vulkan driver)
%if 0%{?suse_version}
Suggests:       libvulkan1
%else
Suggests:       vulkan-loader
%endif
# The NVIDIA runtime compiler (NVRTC) is optional since 2.3 (the CUDA kernels are built in) and is not in Fedora's or
# openSUSE's own repositories: only NVIDIA's CUDA repository has it (cuda-nvrtc-<version>), with a version in every
# package name, so no weak dependency can name it. Options > NVIDIA CUDA toolkit (and sysreport-search cuda-toolkit)
# shows the instructions instead.
# ROCm / HIP, OpenCL and CLBlast, loaded at run time by GPU Burnin and the GPU Compute comparison
%if 0%{?suse_version}
Suggests:       libOpenCL1
%else
Suggests:       ocl-icd
Suggests:       rocm-hip
Suggests:       clblast
%endif
%if 0%{?suse_version}
Suggests:       libayatana-appindicator3-1
%else
Suggests:       libayatana-appindicator-gtk3
%endif

%description
SRS is a system information viewer for Linux that follows SIV64X, the System
Information Viewer by Ray Hinchliffe (RH Software), built to improve on it and
free for the Linux and open-source community. It is an independent project,
not affiliated with SIV or its author, and contains no SIV code or data.

It provides a GTK 3 GUI (srs-gui) with 573 report items, a CPU burn-in /
stress tester, a per-core CPU test (Core Cycler), a GPU burn-in,
Dhrystone/Whetstone, memory-latency, CPU,
GPU and other benchmarks, a
command-line report search (sysreport-search), a full text system report
(srs-sysreport) and an optional root-only data collector (srs-root, run
through pkexec or the srs-root@.service boot unit). It also ships srs-burnerd,
SRS's GPU service (the only part of SRS that changes GPU settings, inside
strict limits and at your own risk), which is not enabled by the package:
"pkexec /usr/lib/srs/srs-burnerd --setup" switches it on, and its changes stay
locked until the GPU tuning agreement is accepted (--setup
--accept-agreement=1).

A built-in user guide (PDF and HTML, in /usr/share/doc/srs-sysinfo) explains
every window, option and item; F1 or the Guide button in each panel opens it
at that item's section.

%prep
%autosetup -n %{name}-%{version}

%build
%set_build_flags
# the Makefile links without -pie; ask for a PIE explicitly (default on Fedora, not on openSUSE)
export CFLAGS="$CFLAGS -fPIE" LDFLAGS="$LDFLAGS -pie"
%make_build CC=gcc native

%install
%make_build CC=gcc DESTDIR=%{buildroot} SYSPREFIX=%{_prefix} install-system
# the licence is packaged with %%license below. The doc tree installed by
# install-system (README, CHANGELOG, user guide PDF/HTML/Markdown, images) is
# kept as it is: the app opens /usr/share/doc/srs-sysinfo/SRS-User-Guide.pdf
# and html/SRS-User-Guide.html by these exact paths (on openSUSE too, where
# %%{_docdir} is /usr/share/doc/packages).
rm -rf %{buildroot}%{_datadir}/licenses
%if "%{_unitdir}" != "/usr/lib/systemd/system"
install -Dm644 %{buildroot}/usr/lib/systemd/system/srs-root@.service %{buildroot}%{_unitdir}/srs-root@.service
install -Dm644 %{buildroot}/usr/lib/systemd/system/srs-burnerd.socket %{buildroot}%{_unitdir}/srs-burnerd.socket
install -Dm644 %{buildroot}/usr/lib/systemd/system/srs-burnerd.service %{buildroot}%{_unitdir}/srs-burnerd.service
rm -rf %{buildroot}/usr/lib/systemd
%endif

install -Dm644 -t %{buildroot}%{_mandir}/man1 %{SOURCE1} %{SOURCE2} %{SOURCE3} %{SOURCE4}
install -Dm644 -t %{buildroot}%{_mandir}/man8 %{SOURCE5}

%check
make CC=gcc test-power
if command -v python3 >/dev/null 2>&1; then make check-licence; fi
for f in %{buildroot}%{_datadir}/applications/*.desktop; do desktop-file-validate "$f"; done

# srs-root@.service is a per-user template; the GUI enables it on request,
# so it is not preset or started here. srs-burnerd (SRS's GPU service) is
# switched on only by "pkexec /usr/lib/srs/srs-burnerd --setup": no
# %%systemd_post here. On removal (not on an upgrade: $1 = 0) it is switched off:
# if it was set up, "srs-burnerd --remove" deletes the list of allowed users with
# the accepted agreement, the start-up profile and the unit's NVIDIA drop-in, and
# warns about an open tuning session; before that the scriptlet says when SRS
# changed a graphics card in this start of the PC, afterwards what stays (the limits
# files in /etc/srs-burner: limits.conf and cpu.conf, the notes in /var/lib/srs-burnerd) and how to delete it.
# The acceptance of the CPU agreement (cpu_agreement in cpu.conf) goes with the service,
# and an open CPU session has its start values put back by --remove (a warning if that fails).
# The same steps as packaging/arch/srs-sysinfo.install and
# packaging/debian/srs-sysinfo.prerm (tests/package-hooks-test.sh).
# 4.0: /run/srs-smn.lock (srs-root and SRS's GPU service read the memory
# controller one at a time) is made at once, not only at the next start.
%post
%tmpfiles_create srs-smn.conf

%preun
if [ $1 -eq 0 ]; then
  srs_prog=%{_prefix}/lib/srs/srs-burnerd
  srs_conf=/etc/srs-burner
  srs_state=/var/lib/srs-burnerd
  srs_dropin=/etc/systemd/system/srs-burnerd.service.d
  srs_bootid=/proc/sys/kernel/random/boot_id
  # SRS changed a card since this PC started: its note "tuned" names this start (an open session warns by itself)
  if [ ! -e "$srs_state/session" ] && [ -r "$srs_bootid" ] && [ -r "$srs_state/tuned" ] &&
     grep -qx "boot = $(cat "$srs_bootid")" "$srs_state/tuned" 2>/dev/null; then
    echo "srs-sysinfo: NOTE: SRS changed a graphics card's settings since this PC was started. The card keeps the values"
    echo "  it has now (for example a kept trial or a start-up profile) until the PC restarts; nothing puts them back once"
    echo "  SRS is removed. Restart the PC to get the card's factory settings (or LACT's) back."
  fi
  if [ -e "$srs_conf/srs-burnerd.conf" ] || [ -e "$srs_state/boot-profile" ] || [ -e "$srs_state/session" ] ||
     [ -e "$srs_dropin/50-srs-nvidia.conf" ] || [ -e "$srs_conf/cpu.conf" ] || [ -e "$srs_state/cpu-co-session" ]; then
    if [ -x "$srs_prog" ]; then
      echo "srs-sysinfo: SRS's GPU service was set up on this PC. Switching it off and removing its settings (srs-burnerd --remove):"
      "$srs_prog" --remove || echo "srs-sysinfo: srs-burnerd --remove did not finish (see above); the package removal goes on."
    fi
  fi
fi
%systemd_preun 'srs-root@*.service'
%systemd_preun srs-burnerd.socket srs-burnerd.service
# the same steps without the program, in case it is missing or --remove stopped early
if [ $1 -eq 0 ]; then
  srs_conf=/etc/srs-burner
  srs_state=/var/lib/srs-burnerd
  srs_dropin=/etc/systemd/system/srs-burnerd.service.d
  if [ -e "$srs_dropin/50-srs-nvidia.conf" ]; then
    rm -f "$srs_dropin/50-srs-nvidia.conf"
    rmdir "$srs_dropin" 2>/dev/null || :
    echo "srs-sysinfo: the GPU service's NVIDIA drop-in was removed ($srs_dropin/50-srs-nvidia.conf)."
  fi
  if [ -e "$srs_conf/srs-burnerd.conf" ]; then
    rm -f "$srs_conf/srs-burnerd.conf"
    echo "srs-sysinfo: the GPU service's list of allowed users and the accepted agreement were removed ($srs_conf/srs-burnerd.conf)."
  fi
  rm -f "$srs_state/boot-profile" "$srs_state/tuned" "$srs_state/session" 2>/dev/null || :
  srs_cpu=$srs_conf/cpu.conf
  # (4.0) the CPU part, for when the program was missing or --remove stopped early (--remove itself puts an open CPU session's start values back first): an open CPU session is warned
  # about (the program's own warning already came when it ran), its records go, and the acceptance of the CPU agreement goes out of cpu.conf
  # (else a later install would find it accepted without the administrator being asked); the limit lines and any comment stay, as limits.conf stays (the file goes only when nothing is left in it)
  if [ -e "$srs_state/cpu-co-session" ]; then
    echo "srs-sysinfo: WARNING: a CPU session of SRS was still open and its start values were not confirmed back. Nothing puts a CPU session's values (CO, limits, boost, highest clocks) back once SRS is removed:"
    echo "  restart the PC to be sure the BIOS values are back."
  fi
  for srs_rec in cpu-co-session cpu-co-prev cpu-co-bad cpu-limits-prev cpu-boost-prev; do   # named, never deleted silently (the -prev / cpu-co-bad files are crash evidence)
    if [ -e "$srs_state/$srs_rec" ]; then
      if rm -f "$srs_state/$srs_rec" 2>/dev/null; then
        echo "srs-sysinfo: the CPU session record $srs_state/$srs_rec was removed."
      else
        echo "srs-sysinfo: WARNING: the CPU session record $srs_state/$srs_rec could not be removed; delete it by hand if it stays."
      fi
    fi
  done
  if [ -f "$srs_cpu" ] && grep -q '^[[:space:]]*cpu_agreement[[:space:]]*=' "$srs_cpu" 2>/dev/null; then
    if sed -i '/^[[:space:]]*cpu_agreement[[:space:]]*=/d' "$srs_cpu" 2>/dev/null; then
      echo "srs-sysinfo: the administrator's acceptance of the CPU agreement was removed from $srs_cpu."
    else
      echo "srs-sysinfo: WARNING: the line cpu_agreement could not be taken out of $srs_cpu. Delete that line (or the file) yourself: otherwise a"
      echo "  later install finds the CPU agreement already accepted."
    fi
  fi
  if [ -f "$srs_cpu" ] && ! grep -q '[^[:space:]]' "$srs_cpu" 2>/dev/null; then rm -f "$srs_cpu" 2>/dev/null || :; fi
  rmdir "$srs_conf" 2>/dev/null || :
  if [ -d "$srs_conf" ] && [ -e "$srs_cpu" ]; then
    echo "srs-sysinfo: kept: $srs_conf (limits files an administrator set: limits.conf with --set-limit, and cpu.conf, the CPU's lowest CO and other"
    echo "  CPU limits; the acceptance of the CPU agreement is out of cpu.conf). Delete it if you like:"
    echo "  sudo rm -r $srs_conf"
  elif [ -d "$srs_conf" ]; then
    echo "srs-sysinfo: kept: $srs_conf (a limits file an administrator set with --set-limit). Delete it if you like:"
    echo "  sudo rm -r $srs_conf"
  fi
  if [ -d "$srs_state" ] && [ -n "$(ls -A "$srs_state" 2>/dev/null)" ]; then
    echo "srs-sysinfo: kept: $srs_state (the GPU service's notes: how each card was before SRS's first change in this"
    echo "  start of the PC, fan notes). Nothing reads them without SRS. Delete them if you like: sudo rm -r $srs_state"
  fi
fi
:

%postun
%systemd_postun srs-burnerd.socket srs-burnerd.service

%files
%license LICENSE
%doc %{_datadir}/doc/%{name}/
%{_bindir}/srs-gui
%{_bindir}/srs-root
%{_bindir}/srs-sysreport
%{_bindir}/sysreport-search
%{_unitdir}/srs-root@.service
%{_unitdir}/srs-burnerd.socket
%{_unitdir}/srs-burnerd.service
%{_tmpfilesdir}/srs-smn.conf
%dir %{_prefix}/lib/srs
%{_prefix}/lib/srs/srs-burnerd
%{_datadir}/applications/srs-gui.desktop
%{_datadir}/applications/srs-burnin.desktop
%{_datadir}/applications/srs-benchmark.desktop
%{_datadir}/applications/srs-sysreport.desktop
%{_datadir}/applications/srs-user-guide.desktop
%{_datadir}/icons/hicolor/256x256/apps/srs.png
%{_datadir}/icons/hicolor/256x256/apps/srs-benchmark.png
%{_datadir}/icons/hicolor/256x256/apps/srs-burnin.png
%{_datadir}/icons/hicolor/256x256/apps/srs-sysreport.png
%{_datadir}/srs-sysinfo/
%{_mandir}/man1/srs-gui.1*
%{_mandir}/man1/sysreport-search.1*
%{_mandir}/man1/srs-sysreport.1*
%{_mandir}/man1/srs-root.1*
%{_mandir}/man8/srs-burnerd.8*

%changelog
* Sun Oct 25 2026 Eugene Flanagin <eflanagin@pm.me> - 1.1.0-1
- Package of upstream release 1.1.0 (see CHANGELOG.md)

* Sun Oct 25 2026 Eugene Flanagin <eflanagin@pm.me> - 1.0.8-1
- Native package of upstream release 1.0.8
