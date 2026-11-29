#!/usr/bin/env bash
# tests/runenv-test.sh - the "virtual machine / sandbox" notice (runenv.c): the Hypervisor item, the classic Overview's
# first line and the first lines of a saved report, on made-up machines only.
#
#   tests/runenv-test.sh SYSREPORT-SEARCH      (make test-bench passes the path)
#
# SAFETY: read-only, no root, nothing of the real system decides a result. With SRS_TESTING=1, SRS_TEST_RUNENV_ROOT names a folder built
# here that stands for "/": proc/cpuinfo, sys/class/dmi/id/{sys_vendor,product_name}, sys/hypervisor/type,
# .flatpak-info, snap/.../meta/snap.yaml, and three files that replace what cannot be made up otherwise:
#   cpuid-hv   the hypervisor's CPUID signature (the real CPUID is not asked in a test)
#   environ    NAME=value lines read instead of the real environment (FLATPAK_ID, SNAP, SNAP_NAME)
#   exe        the path SRS believes its own program file has (for "is it inside $SNAP")
# The other rows of the Hypervisor item (the SVM / VT-x ticks, /dev/kvm) still come from this PC and are not checked.
# (SRS Burner inside a made-up sandbox / virtual machine: tests/burner-try-test.sh.)
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
[ "$(id -u)" = 0 ] && { echo "do not run this test as root"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$(dirname "$0")/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
export LC_ALL=C.UTF-8
mkdir -p "$HOME"
# the real environment must not matter: these would say "Flatpak" / "Snap" if SRS looked at them in a test
export FLATPAK_ID=org.example.Leaked SNAP=/snap/leaked/1 SNAP_NAME=leaked
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qE -- "$1" <<<"$OUT"; }

# machine NAME FLAG(0/1) CPUID-SIGNATURE SYS_VENDOR PRODUCT_NAME  -> $R, a made-up "/"
machine() {
    R=$TMP/$1; rm -rf "$R"; mkdir -p "$R/proc" "$R/sys/class/dmi/id"
    {
        printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: Made-up CPU\n'
        printf 'flags\t\t: fpu vme de pse tsc msr pae mce cx8 apic sep mtrr pge mca cmov sse sse2 ht syscall nx lm%s svm\n' "$([ "$2" = 1 ] && echo ' hypervisor')"
    } > "$R/proc/cpuinfo"
    [ -n "$3" ] && printf '%s\n' "$3" > "$R/cpuid-hv"
    printf '%s\n' "$4" > "$R/sys/class/dmi/id/sys_vendor"
    printf '%s\n' "$5" > "$R/sys/class/dmi/id/product_name"
    : > "$R/environ"
}
page() { OUT=$(SRS_TESTING=1 SRS_TEST_RUNENV_ROOT=$R timeout 60 "$BIN" "-save=[$1]=STDOUT" --no-redact "${@:2}" 2>/dev/null); }   # (3.0: --no-redact keeps the header layout the checks count lines of)   # stderr dropped: a loader notice (LD_PRELOAD of another word size) is not part of the report
# vm NAME EXPECTED-NAME ...machine args: the Hypervisor item names the virtual machine
vm() {
    local n=$1 want=$2; shift 2
    machine "$n" "$@"
    page hypervisor
    has "^Virtual machine +yes: $want\$" && ok "$n: Virtual machine yes: $want" || bad "$n: wanted '$want', got: $(grep '^Virtual machine' <<<"$OUT")"
}
# real NAME ...machine args: not a virtual machine
real() {
    local n=$1; shift
    machine "$n" "$@"
    page hypervisor
    has '^Virtual machine +no: this is the real PC' && ok "$n: not a virtual machine" || bad "$n: $(grep '^Virtual machine' <<<"$OUT")"
}

echo "== real PCs: no notice"
real desktop   0 ""             "ASUS"                  "System Product Name"
real laptop    0 ""             "LENOVO"                "21HMCTO1WW"
real surface   0 ""             "Microsoft Corporation" "Surface Laptop 5"
real oracle    0 ""             "Oracle Corporation"    "SUN FIRE X4170 M3"
real google    0 ""             "Google"                "Pixelbook"
real redhat    0 ""             "Red Hat"               "Some Real Server"
real dell      0 ""             "Dell Inc."             "OptiPlex 7090"
real ec2-metal 0 ""             "Amazon EC2"            "c5.metal"
real ec2-metal2 0 ""            "Amazon EC2"            "m5zn.metal-24xl"
has '^Sandbox +no: not inside Flatpak or Snap$' && ok "no sandbox either (FLATPAK_ID / SNAP of the real environment are not used)" || bad "sandbox line: $(grep '^Sandbox' <<<"$OUT")"
! has 'What is limited' && ok "no 'What is limited' list on a real PC" || bad "a limits list on a real PC"
page overview
! has 'Running in a virtual machine|Running inside' && ok "classic Overview: no notice line" || bad "notice on a real PC: $(head -3 <<<"$OUT")"
[ "$(sed -n 3p <<<"$OUT")" = "[overview]  [hardware]" ] && ok "saved report: the item follows the header directly" || bad "report line 3: $(sed -n 3p <<<"$OUT")"

echo "== virtual machines, by name"
vm qemu-kvm    'QEMU / KVM'                 1 "KVMKVMKVM"    "QEMU"                  "Standard PC (Q35 + ICH9, 2009)"
has 'how SRS knows +the processor.s hypervisor flag; CPUID signature "KVMKVMKVM"; the machine.s name \(DMI\)$' && ok "qemu-kvm: all three signs listed" || bad "how: $(grep 'how SRS knows' <<<"$OUT")"
has '^  machine name +QEMU Standard PC \(Q35 \+ ICH9, 2009\)$' && ok "qemu-kvm: the DMI name is shown" || bad "machine name: $(grep 'machine name' <<<"$OUT")"
has '^What is limited in a virtual machine$' && has '^  - Sensors: ' && has '^  - Drive health \(SMART\)' && has '^  - Memory: ' && has '^  - Graphics: ' && has '^  - Power & Cost' \
    && ok "qemu-kvm: the list of what is limited (sensors, SMART, memory, graphics, power)" || bad "limits list incomplete"
has '^  - SRS Burner \(GPU Tuning: Try a setting, Find a safe undervolt\): an emulated' && ok "qemu-kvm: the list names SRS Burner (3.0)" || bad "no SRS Burner line in the VM list"
! has 'What is limited inside' && ok "qemu-kvm: no sandbox list" || bad "sandbox list in a plain VM"
page overview
[ "$(sed -n 7p <<<"$OUT")" = "Running in a virtual machine (QEMU / KVM): some readings show the virtual hardware or nothing - see what is limited (Processors > Hypervisor)" ] \
    && ok "classic Overview: the notice is the first line" || bad "overview line 1: $(sed -n 7p <<<"$OUT")"
[ "$(sed -n 3p <<<"$OUT")" = "Running in a virtual machine (QEMU / KVM): some readings show the virtual hardware or nothing - see what is limited (item [hypervisor])" ] \
    && [ -z "$(sed -n 4p <<<"$OUT")" ] && ok "saved report: the notice right under the header, then a blank line" || bad "report line 3: $(sed -n 3p <<<"$OUT")"
OUT=$(SRS_TESTING=1 SRS_TEST_RUNENV_ROOT=$R timeout 60 "$BIN" "-save=[overview]=STDOUT" 2>/dev/null)   # 3.0: redacted by default
grep -q '^Identifiers removed for sharing' <<<"$(sed -n 2p <<<"$OUT")" && [ -z "$(sed -n 3p <<<"$OUT")" ] \
    && [ "$(sed -n 4p <<<"$OUT")" = "Running in a virtual machine (QEMU / KVM): some readings show the virtual hardware or nothing - see what is limited (item [hypervisor])" ] \
    && [ -z "$(sed -n 5p <<<"$OUT")" ] && ok "saved report, redacted (the default): header, the redaction note, a blank line, then the notice" || bad "redacted report lines 2-5: $(sed -n 2,5p <<<"$OUT" | cut -c1-60 | tr '\n' '|')"

vm qemu-tcg    'QEMU, emulated processor'   1 "TCGTCGTCGTCG" "QEMU"                  "Standard PC (i440FX + PIIX, 1996)"
vm vmware      'VMware'                     1 "VMwareVMware" "VMware, Inc."          "VMware Virtual Platform"
vm vmware20    'VMware'                     1 "VMwareVMware" "VMware, Inc."          "VMware20,1"
vm virtualbox  'VirtualBox'                 1 "KVMKVMKVM"    "innotek GmbH"          "VirtualBox"
vm vbox-own    'VirtualBox'                 1 "VBoxVBoxVBox" "innotek GmbH"          "VirtualBox"
vm vbox-oracle 'VirtualBox'                 1 "VBoxVBoxVBox" "Oracle Corporation"    "VirtualBox"
vm hyperv      'Microsoft Hyper-V'          1 "Microsoft Hv" "Microsoft Corporation" "Virtual Machine"
vm xen-hvm     'Xen'                        1 "XenVMMXenVMM" "Xen"                   "HVM domU"
vm parallels   'Parallels'                  1 " lrpepyh  vr" "Parallels Software International Inc." "Parallels Virtual Platform"
vm ec2         'Amazon EC2 on KVM'          1 "KVMKVMKVM"    "Amazon EC2"            "t3.micro"
vm gce         'Google Compute Engine on KVM' 1 "KVMKVMKVM"  "Google"                "Google Compute Engine"
vm kvm-only    'KVM'                        1 "KVMKVMKVM"    "Some Cloud"            "Server"
vm bhyve       'bhyve'                      1 "bhyve bhyve " "BHYVE"                 "BHYVE"
vm arm-kvm     'QEMU / KVM'                 0 ""             "QEMU"                  "KVM Virtual Machine"
vm qemu-hv     'QEMU'                       1 "Microsoft Hv" "QEMU"                  "Standard PC (Q35 + ICH9, 2009)"
vm alibaba     'Alibaba Cloud ECS on KVM'   1 "KVMKVMKVM"    "Alibaba Cloud"         "Alibaba Cloud ECS"
vm apple-vz    'Apple Virtualization'       1 "Apple VZ"     "Apple Inc."            "Apple Virtualization Generic Platform"
vm dmi-only    'QEMU'                       0 ""             "QEMU"                  "Standard PC (Q35 + ICH9, 2009)"
vm flag-only   'unknown kind'               1 ""             "Dell Inc."             "OptiPlex 7090"
vm unknown-sig 'unknown kind, signature "NewHyperNew1"' 1 "NewHyperNew1" "Acme"      "Box"
has 'how SRS knows +the processor.s hypervisor flag; CPUID signature "NewHyperNew1"$' && ok "unknown-sig: no DMI sign claimed" || bad "how: $(grep 'how SRS knows' <<<"$OUT")"
# DMI names matched as whole words / exact product names (no hypervisor flag, no signature: DMI alone decides)
real xenia     0 ""             "Xenia Systems"         "Desktop"
real kvm-switch 0 ""            "Acme"                  "KVM Switch Pro"
real vmw-model 0 ""             "Acme"                  "VMW1200 Workstation"
real vmwarex   0 ""             "Acme"                  "VMwareless Box"
vm kvm-product 'KVM'                        0 ""             "Acme"                  "KVM"
vm vmware-product 'VMware'                  0 ""             "Acme"                  "VMware7,1"
vm xen-vendor  'Xen'                        0 ""             "Xen"                   "HVM domU"
machine wsl2 1 "Microsoft Hv" "" ""; mkdir -p "$R/proc/sys/kernel"; echo 6.6.87.2-microsoft-standard-WSL2 > "$R/proc/sys/kernel/osrelease"
page hypervisor
has '^Virtual machine +yes: Windows Subsystem for Linux 2, on Microsoft Hyper-V$' && ok "wsl2: named from the kernel's release name" || bad "wsl2: $(grep '^Virtual machine' <<<"$OUT")"
machine vbox-sig 1 "VBoxVBoxVBox" "Acme" "Box"
page hypervisor
has '^Virtual machine +yes: VirtualBox$' && ok "vbox-sig: VBoxVBoxVBox alone names VirtualBox" || bad "vbox-sig: $(grep '^Virtual machine' <<<"$OUT")"
# Xen's control domain: hypervisor flag, Xen's signature and DMI name, but it is the host
machine xen-dom0 1 "XenVMMXenVMM" "Xen" "HVM domU"; mkdir -p "$R/sys/hypervisor" "$R/proc/xen"; echo xen > "$R/sys/hypervisor/type"; echo control_d > "$R/proc/xen/capabilities"
page hypervisor
has "^Virtual machine +no: this is the real PC, as Xen's control domain \(dom0\)" && ok "xen-dom0: control_d in /proc/xen/capabilities = the host, not a virtual machine" || bad "xen-dom0: $(grep '^Virtual machine' <<<"$OUT")"
! has 'What is limited' && ok "xen-dom0: no limits list" || bad "xen-dom0: a limits list"
page overview
! has 'Running in a virtual machine' && ok "xen-dom0: no notice" || bad "xen-dom0: notice shown"
machine xen-domu 1 "XenVMMXenVMM" "Xen" "HVM domU"; mkdir -p "$R/sys/hypervisor" "$R/proc/xen"; echo xen > "$R/sys/hypervisor/type"; : > "$R/proc/xen/capabilities"
page hypervisor
has '^Virtual machine +yes: Xen$' && ok "xen-domu: an empty capabilities file is a guest" || bad "xen-domu: $(grep '^Virtual machine' <<<"$OUT")"
# the made-up root only counts together with SRS_TESTING=1
machine no-flag 1 "KVMKVMKVM" "QEMU" "Standard PC (Q35 + ICH9, 2009)"
OUT=$(SRS_TEST_RUNENV_ROOT=$R timeout 60 "$BIN" "-save=[hypervisor]=STDOUT" --no-redact 2>/dev/null)
if grep -qw hypervisor /proc/cpuinfo; then ok "(this PC is itself a virtual machine: the SRS_TESTING check is skipped)"
else has '^Virtual machine +no: ' && ok "SRS_TEST_RUNENV_ROOT without SRS_TESTING=1 is ignored" || bad "seam without SRS_TESTING: $(grep '^Virtual machine' <<<"$OUT")"; fi
machine xen-pv 0 "" "" ""; mkdir -p "$R/sys/hypervisor"; echo xen > "$R/sys/hypervisor/type"
page hypervisor
has '^Virtual machine +yes: Xen$' && ok "xen-pv: /sys/hypervisor/type alone names Xen" || bad "xen-pv: $(grep '^Virtual machine' <<<"$OUT")"

echo "== Flatpak"
machine flatpak 0 "" "ASUS" "System Product Name"
printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\nruntime=runtime/org.gnome.Platform/x86_64/50\n' > "$R/.flatpak-info"
page hypervisor
has '^Virtual machine +no: this is the real PC' && ok "a sandbox on a real PC is not a virtual machine" || bad "$(grep '^Virtual machine' <<<"$OUT")"
has '^Sandbox +yes: Flatpak \(io\.github\.eugenesflanagin_spec\.srs_sysinfo\)$' && ok "Sandbox yes: Flatpak (app id from /.flatpak-info)" || bad "$(grep '^Sandbox' <<<"$OUT")"
has '^What is limited inside the Flatpak sandbox$' && has '^  - Processes: ' && has '^  - Run as root \(srs-root\) is not available' && ok "the Flatpak list (processes, Run as root)" || bad "Flatpak limits list"
has '^  - SRS Burner \(GPU Tuning\) shows the card.s values but changes nothing' && ok "the Flatpak list names SRS Burner: it changes nothing in the sandbox (3.0)" || bad "no SRS Burner line in the Flatpak list"
has '^  - For everything, install the SRS package for your distribution\. The AppImage shows everything too' \
    && has 'GPU tuning needs the package.s GPU service \(the AppImage has none\)$' && ! has 'or use the AppImage$' \
    && ok "  ... and says GPU tuning needs the package, not the AppImage (RTM review L83)" || bad "the Flatpak list's last line: $(grep 'For everything' <<<"$OUT")"
! has 'What is limited in a virtual machine' && ok "no virtual machine list" || bad "VM list without a VM"
page overview
[ "$(sed -n 3p <<<"$OUT")" = "Running inside a Flatpak sandbox: parts of this PC are hidden from SRS - see what is limited (item [hypervisor])" ] \
    && ok "saved report: the sandbox notice under the header" || bad "report line 3: $(sed -n 3p <<<"$OUT")"
machine flatpak-env-only 0 "" "ASUS" "System Product Name"
echo 'FLATPAK_ID=org.example.Terminal' > "$R/environ"
page hypervisor
has '^Sandbox +no: not inside Flatpak or Snap$' && ok "FLATPAK_ID without /.flatpak-info (a leaked variable) is not a sandbox" || bad "$(grep '^Sandbox' <<<"$OUT")"

echo "== Snap"
snap() {   # snap NAME CONFINEMENT EXE
    machine "$1" 0 "" "ASUS" "System Product Name"
    mkdir -p "$R/snap/srs-sysinfo/x1/meta"
    printf 'name: srs-sysinfo\nversion: 2.7.0\nbase: core24\nconfinement: %s\n' "$2" > "$R/snap/srs-sysinfo/x1/meta/snap.yaml"
    printf 'SNAP=/snap/srs-sysinfo/x1\nSNAP_NAME=srs-sysinfo\n' > "$R/environ"
    echo "$3" > "$R/exe"
    page hypervisor
}
snap snap-strict strict /snap/srs-sysinfo/x1/usr/bin/sysreport-search
has '^Sandbox +yes: Snap \(srs-sysinfo\)$' && ok "strict snap: Sandbox yes: Snap (srs-sysinfo)" || bad "$(grep '^Sandbox' <<<"$OUT")"
has '^What is limited inside the Snap sandbox$' && has 'snap connections srs-sysinfo' && ok "the Snap list (names snap connections)" || bad "Snap limits list"
has '^  - SRS Burner \(GPU Tuning\) shows the card.s values but changes nothing' && ok "the Snap list names SRS Burner (3.0)" || bad "no SRS Burner line in the Snap list"
has 'GPU tuning needs the package.s GPU service \(the AppImage has none\)$' && ok "  ... and says GPU tuning needs the package (RTM review L83)" || bad "the Snap list's last line: $(grep 'For everything' <<<"$OUT")"
snap snap-classic classic /snap/srs-sysinfo/x1/usr/bin/sysreport-search
has '^Sandbox +no: a snap with classic confinement \(srs-sysinfo\), which is not sandboxed$' && ok "classic snap: named, not a sandbox" || bad "$(grep '^Sandbox' <<<"$OUT")"
! has 'What is limited' && ok "classic snap: no limits list" || bad "limits list for a classic snap"
snap snap-leaked strict /usr/bin/sysreport-search
has '^Sandbox +no: not inside Flatpak or Snap$' && ok "SNAP variables but the program is outside \$SNAP (started from a snap's terminal): no sandbox" || bad "$(grep '^Sandbox' <<<"$OUT")"
snap snap-prefix strict /snap/srs-sysinfo/x11/usr/bin/sysreport-search
has '^Sandbox +no: not inside Flatpak or Snap$' && ok "a path that only starts like \$SNAP does not count" || bad "$(grep '^Sandbox' <<<"$OUT")"
machine snap-no-meta 0 "" "ASUS" "System Product Name"; mkdir -p "$R/snap/srs-sysinfo/x1/usr/bin"
printf 'SNAP=/snap/srs-sysinfo/x1\nSNAP_NAME=srs-sysinfo\n' > "$R/environ"; echo /snap/srs-sysinfo/x1/usr/bin/sysreport-search > "$R/exe"
page hypervisor
has '^Sandbox +no: not inside Flatpak or Snap$' && ok "SNAP variables and the program inside \$SNAP, but no \$SNAP/meta/snap.yaml: no sandbox" || bad "snap without meta: $(grep '^Sandbox' <<<"$OUT")"

echo "== both: Flatpak inside a virtual machine"
machine both 1 "KVMKVMKVM" "QEMU" "Standard PC (Q35 + ICH9, 2009)"
printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\n' > "$R/.flatpak-info"
page hypervisor
has '^Virtual machine +yes: QEMU / KVM$' && has '^Sandbox +yes: Flatpak' && has '^What is limited in a virtual machine$' && has '^What is limited inside the Flatpak sandbox$' \
    && ok "both named, both lists" || bad "both: $(grep -E '^(Virtual machine|Sandbox|What is)' <<<"$OUT")"
[ "$(sed -n 3p <<<"$OUT" | cut -c1-28)" = "Running in a virtual machine" ] && [ "$(sed -n 4p <<<"$OUT" | cut -c1-32)" = "Running inside a Flatpak sandbox" ] \
    && ok "saved report: two notice lines, virtual machine first" || bad "report lines 3-4: $(sed -n 3,4p <<<"$OUT")"

echo "== the made-up trees were only read"
[ -z "$(find "$TMP" -newer "$R/.flatpak-info" -type f ! -path "$TMP/home/*" ! -path "$TMP/runtime/*" 2>/dev/null)" ] && ok "no file in the made-up trees was written" || bad "files changed: $(find "$TMP" -newer "$R/.flatpak-info" -type f | head -3)"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "runenv-test: all ok" || echo "runenv-test: FAILED"
exit $fail
