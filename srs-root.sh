#!/bin/bash
# srs-root - collect root-only data for srs-gui (run through pkexec; one prompt).
# Fills ~/.cache/srs/root/ of the invoking user (PKEXEC_UID, or SUDO_UID under sudo).
# Read-only on the hardware side: dmidecode, decode-dimms, smartctl/nvme queries, MSR reads,
# lspci config dumps, copies of /sys/firmware/acpi/tables and AMD memory-controller registers (SMN reads through
# ryzen_smu: an address is written to its smn file, which only selects what to read), the EBDA (/dev/mem below 1 MB),
# and copies of the kernel's debugfs GPIO table and amdgpu VBIOS copy, and (3.0) the NAMES of two amdgpu debug files a
# kernel patch adds (dri-debugfs.txt; the files themselves are never read). Nothing is written to devices.
# Kernel modules it loads (modprobe, left loaded): msr at every run (the MSR reads need /dev/cpu/N/msr), i2c-dev only
# with the Read DIMM PMIC option (i2cdump needs /dev/i2c-N), acpi_call only for --acpi-eval; ec_sys (Read EC, with
# write_support=0) is unloaded again if srs-root loaded it.
# `srs-root --user NAME` collects for NAME (used by the srs-root@NAME.service boot unit).
# 4.0: `srs-root --ec-sys load|unload|status` loads the EC reader ec_sys (write_support=0 ONLY) for SRS's live EC Registers page,
# unloads only what it loaded (the marker /run/srs-ec-sys.loaded), and says what is loaded. It never writes the EC.
#
# 2.6.0, how the data gets to the user (root writes nothing inside the user's home):
#   1. the arguments are checked and anyone but root is refused BEFORE anything is created or changed;
#   2. everything is collected in a new folder only root can enter (/run/srs-root.XXXXXX), removed on every exit;
#   3. when the collection is complete the folder is given to the user and put in place of ~/.cache/srs/root BY A
#      PROCESS RUNNING AS THAT USER (install_cache below), so a link planted in the user's cache can never make root
#      write somewhere else, and a failed or interrupted run leaves the earlier data as it was;
#   4. one srs-root at a time (a lock in /run), so the boot unit and the window's Run as root cannot mix their files.
# Exit codes: 0 done; 2 wrong arguments, not root, or no such user (nothing was changed); 3 --acpi-eval without the
# acpi_call module, or --ec-sys could not load or unload ec_sys; 4 another srs-root did not finish in time; 5 collected, but the
# cache could not be replaced (the earlier data is unchanged).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
usage() {
  echo "usage: pkexec srs-root                              collect root-only data for the user who asks"
  echo "       srs-root --user NAME                         the same for NAME (as root; the boot unit)"
  echo "       pkexec srs-root --acpi-eval METHOD [ARG...]  evaluate one ACPI method"
  echo "       pkexec srs-root --ec-sys load|unload|status  the EC reader for the live EC Registers page (read only)"
  echo "       srs-root -h | --help                         this text"
}
# 1. the arguments, then root. Nothing above this line and nothing in this block creates, changes or deletes a file.
case "${1:-}" in
  "")          [ $# -eq 0 ] || { echo "srs-root: an empty argument" >&2; usage >&2; exit 2; } ;;
  --user)      [ $# -eq 2 ] && [ -n "$2" ] || { echo "srs-root: --user needs one name" >&2; usage >&2; exit 2; } ;;
  --acpi-eval) ;;
  --ec-sys)    [ $# -eq 2 ] && { [ "$2" = load ] || [ "$2" = unload ] || [ "$2" = status ]; } ||
                 { echo "srs-root: --ec-sys needs one of: load, unload, status" >&2; usage >&2; exit 2; } ;;
  -h|--help)   usage; exit 0 ;;
  *)           echo "srs-root: unknown option: $1" >&2; usage >&2; exit 2 ;;
esac
me=$(id -u)
# Test seams (tests/srs-root-args-test.sh), looked at ONLY when not root, where srs-root can do nothing a user could
# not do anyway: SRS_ROOT_TEST_HOME stands in for the user's home, and with SRS_ROOT_TEST_DRYRUN=1 the checks run and
# srs-root stops with "dry run" where the work would begin. Without the dry run, a caller who is not root is refused.
# 4.0: SRS_ROOT_TEST_ROOT stands in for / where --ec-sys looks (sys/module/ec_sys, run/srs-ec-sys.loaded); the dry run of --ec-sys
# reads only there and says what it would do.
# 4.3: SRS_ROOT_TEST_JOURNALCTL names a stand-in journalctl for the boot-check step, and SRS_ROOT_TEST_ROOT stands in for / where
# that step reads the boot ID, /sys/fs/pstore and /var/lib/systemd/pstore (tests/srs-root-bootcheck-test.sh runs the step's block on its own; as a user
# srs-root itself still stops at the dry run before collecting). SRS_ROOT_TEST_BC_BUDGET_S replaces that step's 60 s time budget.
test_home="" dry="" test_root="" test_jc="" test_bcb=""
if [ "$me" != 0 ]; then
  test_home=${SRS_ROOT_TEST_HOME:-}
  test_root=${SRS_ROOT_TEST_ROOT:-}
  test_jc=${SRS_ROOT_TEST_JOURNALCTL:-}
  test_bcb=${SRS_ROOT_TEST_BC_BUDGET_S:-}
  [ -n "$test_home" ] && [ -d "$test_home" ] && [ -n "${SRS_ROOT_TEST_DRYRUN:-}" ] && dry=1
  [ -n "$dry" ] || { echo "srs-root: needs root (use: pkexec srs-root). Nothing was changed." >&2; exit 2; }
  uid=$me
else
  uid=${PKEXEC_UID:-${SUDO_UID:-0}}   # the user who asked: through pkexec, through sudo, or root itself
fi
if [ "${1:-}" = "--user" ]; then
  uid=$(getent passwd "$2" | cut -d: -f3)
  [ -n "$uid" ] || { echo "srs-root: no such user: $2" >&2; exit 2; }
fi
case $uid in ""|*[!0-9]*) echo "srs-root: cannot resolve the invoking user" >&2; exit 2 ;; esac
user=$(getent passwd "$uid" | cut -d: -f1)
gid=$(getent passwd "$uid" | cut -d: -f4)
home=$(getent passwd "$uid" | cut -d: -f6)
[ -n "$test_home" ] && home=$test_home
[ -n "$user" ] && [ -n "$gid" ] && [ -d "$home" ] || { echo "srs-root: cannot resolve the invoking user" >&2; exit 2; }
out="$home/.cache/srs/root"
log() { echo "srs-root: $*"; }

# Everything inside the user's home is done by a process running AS THAT USER (never as root): runuser, or setpriv
# where runuser cannot be used. Root itself (uid 0) and the tests (not root) need no switch.
runas=""
if [ "$me" = 0 ] && [ "$uid" != 0 ]; then
  if command -v runuser >/dev/null && runuser -u "$user" -- true 2>/dev/null; then runas=runuser
  elif command -v setpriv >/dev/null && setpriv --reuid "$uid" --regid "$gid" --init-groups -- true 2>/dev/null; then runas=setpriv
  else echo "srs-root: cannot switch to $user (needs runuser or setpriv from util-linux). Nothing was changed." >&2; exit 2; fi
fi
as_user() {
  case $runas in
    runuser) runuser -u "$user" -- "$@" ;;
    setpriv) setpriv --reuid "$uid" --regid "$gid" --init-groups -- "$@" ;;
    *)       "$@" ;;
  esac
}
# one srs-root at a time. The lock file is in /run, where only root can create files (not in /run/lock, which
# everyone may write to on some systems). lock SECONDS: 0 = got it.
lock() {
  ( umask 077; : >> /run/srs-root.lock ) 2>/dev/null
  exec 8< /run/srs-root.lock || return 1
  flock -w "$1" 8
}
# install_cache OUT NEW - runs AS THE USER. The finished collection NEW becomes the cache OUT. OUT is replaced only
# when the copy is whole; if anything fails before that, OUT is as it was. The ACPI call log is carried over.
install_cache() {
  local out=$1 new=$2 name=${1##*/} tmp old="" d
  mkdir -p "${out%/*}" || return 1
  for d in "$out".old.*; do   # an earlier run that was cut off in the middle of the swap: put its old cache back
    [ -d "$d" ] || continue
    if [ ! -e "$out" ] && [ ! -L "$out" ] && [ -d "$d/$name" ]; then mv "$d/$name" "$out"; fi
    rm -rf "$d"
  done
  rm -rf "$out".new.*
  tmp=$(mktemp -d "$out.new.XXXXXX") || return 1
  cp -a "$new/." "$tmp/" && chmod 700 "$tmp" || { rm -rf "$tmp"; return 1; }   # serial numbers inside: the user's alone
  [ -s "$tmp/collected.txt" ] || { rm -rf "$tmp"; return 1; }   # written last: without it the collection is not whole
  if [ -f "$out/acpi-calls.txt" ] && [ ! -L "$out/acpi-calls.txt" ]; then
    cp -p "$out/acpi-calls.txt" "$tmp/" || { rm -rf "$tmp"; return 1; }
  fi
  if [ -e "$out" ] || [ -L "$out" ]; then
    old=$(mktemp -d "$out.old.XXXXXX") || { rm -rf "$tmp"; return 1; }
    mv "$out" "$old/$name" || { rm -rf "$tmp"; rmdir "$old"; return 1; }
  fi
  if mv -T "$tmp" "$out"; then
    [ -n "$old" ] && rm -rf "$old"
    return 0
  fi
  [ -n "$old" ] && mv "$old/$name" "$out" && rmdir "$old"   # could not put the new one in place: the old one back
  rm -rf "$tmp"
  return 1
}

# 2.4: `srs-root --acpi-eval METHOD [ARG...]` evaluates ONE ACPI method through the acpi_call module, for the user's
# Tools > ACPI method evaluation (asked twice in the GUI first). This runs BIOS code and can change hardware state, so
# the method path and every argument are checked here, as root: an ACPI name path (\_SB.PCI0.GPP0._STA style) and
# arguments that are numbers (decimal or 0x hex), "strings" (letters, digits, space . _ -) or buffers bXXXX...
# Every call is logged to acpi-calls.txt with the time, the call and the result.
if [ "${1:-}" = "--acpi-eval" ]; then
  shift
  m=${1:-}; shift || true
  [[ $m =~ ^\\?(\^)*[A-Z_][A-Z0-9_]{0,3}(\.[A-Z_][A-Z0-9_]{0,3})*$ ]] || { echo "srs-root: not an ACPI method path: $m" >&2; exit 2; }
  [ "${m:0:1}" = '\' ] || m="\\$m"
  args=""
  for a in "$@"; do
    [[ $a =~ ^(0x[0-9a-fA-F]{1,16}|[0-9]{1,20}|\"[A-Za-z0-9\ ._-]{0,64}\"|b([0-9a-fA-F]{2}){1,256})$ ]] || { echo "srs-root: argument not allowed: $a" >&2; exit 2; }
    args="$args $a"
  done
  [ $# -le 7 ] || { echo "srs-root: at most 7 arguments" >&2; exit 2; }
  [ -z "$dry" ] || { echo "srs-root: dry run (test): would evaluate $m$args for $user"; exit 0; }
  modprobe acpi_call 2>/dev/null
  [ -w /proc/acpi/call ] || { echo "srs-root: the acpi_call module is not installed (Arch: acpi_call-dkms)" >&2; exit 3; }
  printf '%s%s' "$m" "$args" > /proc/acpi/call
  res=$(tr -d '\000' < /proc/acpi/call)
  # the log line is appended by a process running as the user, and not while a collection swaps the cache
  lock 30 || true
  printf '%s\t%s%s\t%s\n' "$(date -Is)" "$m" "$args" "$res" |
    as_user sh -c 'mkdir -p "$1" && cat >> "$1/acpi-calls.txt"' sh "$out" ||
    echo "srs-root: the call could not be logged to $out/acpi-calls.txt" >&2
  printf '%s\n' "$res"
  exit 0
fi

# 4.0 (owner answer Q6): `--ec-sys load|unload|status`, the EC reader ec_sys for SRS's live EC Registers page (srs-burnerd's
# ec_read reads /sys/kernel/debug/ec/ec0/io read-only). SRS never writes the EC (not even the bank register 0xFF, which belongs
# to the board's own EC driver), so ec_sys is loaded ONLY with write_support=0. SRS unloads only what it loaded: after its own
# modprobe --first-time, load writes the marker /run/srs-ec-sys.loaded (in /run, where only root creates files) holding the
# inode number of /sys/module/ec_sys - the module INSTANCE (fix round 1, review I1: kernfs gives a module that is loaded again a
# new number). The marker counts only while it names the instance that is loaded now. A marker of another instance (ec_sys was
# removed and loaded again by someone else) or without the module is removed and the module left alone. unload removes SRS's
# instance only while write_support still reads N; if it reads Y, another program turned writing on, so SRS no longer treats it
# as its own: the module is left, the marker removed, exit 3 with how to unload it by hand. The collection's Read EC option keeps
# its own rule (it unloads only what that run loaded, and sees SRS's module as already loaded).
if [ "${1:-}" = "--ec-sys" ]; then
  er=""
  if [ -n "$dry" ]; then
    case $test_root in /?*) [ -d "$test_root" ] && er=$test_root ;; esac
    [ -n "$er" ] || { echo "srs-root: dry run (test): --ec-sys needs SRS_ROOT_TEST_ROOT (a made-up root)" >&2; exit 2; }
  fi
  mod=$er/sys/module/ec_sys
  wsf=$mod/parameters/write_support
  mark=$er/run/srs-ec-sys.loaded
  ec_ws() { local v=""; [ -r "$wsf" ] && read -r v < "$wsf"; case $v in Y*) echo Y ;; N*) echo N ;; *) echo "not known" ;; esac; }
  # the marker's state: none, gone (no module), mine (it names the instance loaded now), other (another instance, or no number)
  ec_state() {
    local m="" i
    [ -f "$mark" ] && [ ! -L "$mark" ] || { echo none; return; }
    [ -d "$mod" ] || { echo gone; return; }
    read -r m < "$mark" 2>/dev/null
    i=$(stat -c %i "$mod" 2>/dev/null)
    case $m in ""|*[!0-9]*) echo other; return ;; esac
    [ "$m" = "$i" ] && echo mine || echo other
  }
  drop_marker() {   # drop_marker WHY [>&2]: the marker no longer names SRS's module: removed (the module is never touched)
    if [ -n "$dry" ]; then echo "srs-root: dry run (test): $1; would remove the marker $mark"
    else rm -f "$mark"; echo "srs-root: $1; the marker is removed"; fi
  }
  reloaded="ec_sys was loaded again by another program since SRS loaded it: left alone"
  warn="ec_sys was loaded with writing allowed by another program or setting; SRS still only reads"
  case $2 in
    status)
      # srs-root's own lock first, as load and unload do: a status racing a load must not remove the marker the load just wrote
      [ -n "$dry" ] || lock 30 || { echo "srs-root: another srs-root is still running; status not taken, nothing was changed." >&2; exit 4; }
      if [ -d "$mod" ]; then echo "ec_sys: loaded"; echo "write_support: $(ec_ws)"; else echo "ec_sys: not loaded"; fi
      case $(ec_state) in
        mine)  echo "marker: $mark (SRS loaded it; unload it after use: pkexec srs-root --ec-sys unload)" ;;
        none)  echo "marker: none" ;;
        gone)  echo "marker: stale (ec_sys is not loaded any more)"; drop_marker "ec_sys is not loaded any more" ;;
        other) echo "marker: stale (it names another ec_sys than the one loaded now: not SRS's)"; drop_marker "$reloaded" ;;
      esac
      exit 0 ;;
    load)
      [ -n "$dry" ] || lock 30 || { echo "srs-root: another srs-root is still running; nothing was changed." >&2; exit 4; }
      st=$(ec_state)
      if [ -d "$mod" ]; then
        [ "$st" = other ] && drop_marker "$reloaded"
        if [ "$st" = mine ]; then echo "srs-root: ec_sys is already loaded by SRS; write_support=$(ec_ws); nothing was changed"
        else echo "srs-root: ec_sys is already loaded (not by SRS); write_support=$(ec_ws); nothing was changed"; fi
        [ "$(ec_ws)" = Y ] && echo "srs-root: $warn"
        exit 0
      fi
      if [ -n "$dry" ]; then
        [ "$st" = gone ] && drop_marker "ec_sys is not loaded any more"
        echo "srs-root: dry run (test): would load ec_sys write_support=0 and create $mark"
        exit 0
      fi
      rm -f "$mark"   # (left by a module that is gone: never honoured)
      # --first-time: fails if another program loaded ec_sys since the check above, so SRS never marks (or unloads) a module it did not load
      modprobe --first-time ec_sys write_support=0 ||
        { echo "srs-root: ec_sys could not be loaded (is CONFIG_ACPI_EC_DEBUGFS built as a module? or another program loaded it just now)" >&2; exit 3; }
      if [ "$(ec_ws)" != N ]; then   # it must be read-only: anything else is unloaded again at once
        modprobe -r ec_sys
        echo "srs-root: ec_sys came up with write_support=$(ec_ws), not read-only; it was unloaded again" >&2
        exit 3
      fi
      ( umask 022; stat -c %i "$mod" > "$mark" ) && [ -s "$mark" ] ||
        { rm -f "$mark"; modprobe -r ec_sys; echo "srs-root: the marker $mark could not be made; ec_sys was unloaded again" >&2; exit 3; }
      echo "srs-root: ec_sys loaded read-only (write_support=N); unload it after use: pkexec srs-root --ec-sys unload"
      exit 0 ;;
    unload)
      [ -n "$dry" ] || lock 30 || { echo "srs-root: another srs-root is still running; nothing was changed." >&2; exit 4; }
      case $(ec_state) in
        none)  echo "srs-root: ec_sys not loaded by SRS: left alone"; exit 0 ;;
        gone)  drop_marker "ec_sys is not loaded any more"; exit 0 ;;
        other) drop_marker "$reloaded"; exit 0 ;;
      esac
      if [ "$(ec_ws)" != N ]; then   # SRS's instance, but writing was turned on since (write_support is 0644): not SRS's to remove
        drop_marker "write_support was turned on by another program (write_support=$(ec_ws)), so SRS no longer treats this module as its own and leaves it loaded. To unload it yourself: sudo modprobe -r ec_sys" >&2
        exit 3
      fi
      [ -z "$dry" ] || { echo "srs-root: dry run (test): would unload ec_sys (SRS loaded it) and remove $mark"; exit 0; }
      modprobe -r ec_sys || { echo "srs-root: ec_sys could not be unloaded (in use?); the marker stays, try again later" >&2; exit 3; }
      rm -f "$mark"
      echo "srs-root: ec_sys unloaded (SRS had loaded it)"
      exit 0 ;;
  esac
fi

[ -z "$dry" ] || { echo "srs-root: dry run (test): would collect for $user into $out"; exit 0; }
# 4. one at a time; 2. a new folder only root can enter, removed on every exit
lock 180 || { echo "srs-root: another srs-root is still running; nothing was collected this time. Nothing was changed." >&2; exit 4; }
new=$(mktemp -d /run/srs-root.XXXXXX 2>/dev/null) || new=$(mktemp -d "${TMPDIR:-/tmp}/srs-root.XXXXXX") ||
  { echo "srs-root: cannot create a folder to collect into. Nothing was changed." >&2; exit 2; }
trap 'cd /; rm -rf "$new"' EXIT
trap 'exit 130' HUP INT TERM
cd "$new" || exit 2

command -v dmidecode >/dev/null && { dmidecode > dmidecode.txt 2>&1; log dmidecode; }
command -v decode-dimms >/dev/null && { decode-dimms > spd.txt 2>&1; log decode-dimms; }
for d in /sys/block/*; do
  n=${d##*/}
  case $n in loop*|ram*|zram*|dm-*|sr*) continue ;; esac
  # USB bridges: SMART pass-through is meaningless on sticks and can upset flaky enclosures
  if [ -z "${SRS_SMART_USB:-}" ] && readlink -f "/sys/block/$n" | grep -q '/usb[0-9]'; then
    echo "skipped: USB-attached (set SRS_SMART_USB=1 to include)" > "smart-$n.txt"; continue
  fi
  command -v smartctl >/dev/null && smartctl -x "/dev/$n" > "smart-$n.txt" 2>&1
  case $n in nvme*) command -v nvme >/dev/null && nvme smart-log "/dev/$n" > "nvme-$n.txt" 2>&1
    # 4.2: Identify Controller, read only (HMPRE: does the drive borrow the PC's RAM?). It holds the serial number: SRS reads only the hmpre line
    command -v nvme >/dev/null && nvme id-ctrl "/dev/$n" > "nvme-idctrl-$n.txt" 2>&1 ;; esac
done
log smart
rm -rf acpi-tables && mkdir acpi-tables && cp -r /sys/firmware/acpi/tables/. acpi-tables/ 2>/dev/null; log acpi-tables
command -v lspci >/dev/null && { lspci -vvvnnxxx > pci-all.txt 2>&1; log lspci; }
cat /proc/ioports > ioports.txt; cat /proc/iomem > iomem.txt
# 2.4: UEFI System Table pointers and the firmware-update table (ESRT): root-only files, copied as text
rm -f efi-systab.txt esrt.txt
[ -r /sys/firmware/efi/systab ] && cp /sys/firmware/efi/systab efi-systab.txt
for d in /sys/firmware/efi/esrt/entries/entry*; do
  [ -d "$d" ] || continue
  for f in fw_class fw_type fw_version lowest_supported_fw_version capsule_flags last_attempt_version last_attempt_status; do
    [ -r "$d/$f" ] && printf '%s %s %s\n' "${d##*/}" "$f" "$(tr -d '\n' < "$d/$f")"
  done
done > esrt.txt
[ -s esrt.txt ] || rm -f esrt.txt
dmesg > dmesg.txt 2>&1
# 3.1: the same with each line's level ("<4>[  12.3] ..."), for Problems and errors; a dmesg without -r leaves its error
# text there, and SRS then uses dmesg.txt as before
dmesg -r > dmesg-raw.txt 2>&1
command -v smbstatus >/dev/null && smbstatus > smbstatus.txt 2>&1
# MSRs (AMD family 17h+ and architectural): read-only via /dev/cpu/N/msr
modprobe msr 2>/dev/null
{
  printf "%-12s %-34s" "MSR" "Name"
  CPUS=$(printf '%s\n' /dev/cpu/[0-9]* | sort -V)   # CPU-0, 1, 2 ... 15 (the glob gave 0, 1, 10, 11 ... 2)
  for c in $CPUS; do printf " %-18s" "CPU-${c##*/}"; done; echo
  while read -r addr name; do
    printf "%-12s %-34s" "$addr" "$name"
    for c in $CPUS; do
      v=$(dd if="$c/msr" bs=8 count=1 skip=$((addr)) iflag=skip_bytes 2>/dev/null | od -An -tx8 | tr -d ' ')
      printf " %-18s" "${v:-n/a}"
    done
    echo
  done <<'EOF'
0x0000001B APIC_BASE
0x000000E7 MPERF
0x000000E8 APERF
0xC0000080 EFER
0xC0010015 HWCR
0xC0010061 PSTATE_CURRENT_LIMIT
0xC0010062 PSTATE_CONTROL
0xC0010063 PSTATE_STATUS
0xC0010064 PSTATE_DEF_0
0xC0010065 PSTATE_DEF_1
0xC0010066 PSTATE_DEF_2
0xC0010293 HW_PSTATE_STATUS
0xC00102B0 CPPC_CAP1
0xC00102B1 CPPC_ENABLE
0xC00102B3 CPPC_REQUEST
EOF
} > msrs.txt 2>&1
log msrs
# 4.0: the RAPL energy MSRs (power unit, core and package energy) are NOT read any more - owner rule PLATYPUS (12-06), contract
# AM-5: SRS excludes the RAPL MSRs. The list above no longer has them, and an old rapl.txt is removed (MSR Setup then shows no
# watts from it; live power: Power & Cost, Sensors > Power status)
rm -f rapl.txt
# 2.4: AMD memory controller (UMC) registers for the Memory Timings page, read through the ryzen_smu driver.
# Writing exactly 4 bytes (an SMN address) to its smn file makes the driver READ that address; never 8 bytes (= a write).
# Only Ryzen 7000 / 9000 desktop (family 19h models 60h-7Fh, 1Ah models 40h-4Fh), whose register map was checked.
fam=$(awk -F': ' '/^cpu family/{print $2; exit}' /proc/cpuinfo); mod=$(awk -F': ' '/^model\t/{print $2; exit}' /proc/cpuinfo)
vend=$(awk -F': ' '/^vendor_id/{print $2; exit}' /proc/cpuinfo)
SMN=/sys/kernel/ryzen_smu_drv/smn
rm -f umc.txt
if [ "$vend" = AuthenticAMD ] && { { [ "${fam:-0}" = 25 ] && [ "${mod:-0}" -ge 96 ] && [ "${mod:-0}" -le 127 ]; } ||
                                   { [ "${fam:-0}" = 26 ] && [ "${mod:-0}" -ge 64 ] && [ "${mod:-0}" -le 79 ]; }; }; then
  if [ -w "$SMN" ]; then
    tmp=$(mktemp "$new/smn.XXXXXX")   # in the root-only collecting folder, so the exit trap removes it (RTM Gemini p4 G3)
    # 4.3.3: every request is made ahead, 4 bytes each (lowest byte first), and the file's size is checked once before the first
    # one goes out; each then goes out in one 4-byte write() through dd as before. (608 reads: seven processes fewer for each.)
    smn_offs=(0x50000 0x50004 0x50008 0x5000C 0x50020 0x50024 0x50028 0x5002C 0x50040 0x50044 0x50048 0x5004C
              0x50100 0x5012C 0x50130 0x5014C 0x50198 $(seq 0x50200 4 0x502E0 | xargs printf '0x%X ') 0x50DF0 0x50DF4)
    smn_req=""
    for ch in 0 1 2 3; do
      for off in "${smn_offs[@]}"; do
        a=$(((ch << 20) | off))
        printf -v v1 '\\x%02x\\x%02x\\x%02x\\x%02x' $((a & 255)) $(((a >> 8) & 255)) $(((a >> 16) & 255)) $(((a >> 24) & 255))
        smn_req=$smn_req$v1
      done
    done
    printf "$smn_req" > "$tmp"
    smn_ok=0; [ "$(stat -c %s "$tmp")" = $((4 * 4 * ${#smn_offs[@]})) ] && smn_ok=1
    smn_rd() {   # request number $1 (counted from 0) -> smn_v = 8 hex digits
      dd if="$tmp" of="$SMN" bs=4 count=1 skip="$1" status=none 2>/dev/null || return 1
      smn_v=$(od -An -tx4 -N4 "$SMN")
      smn_v=${smn_v//[[:space:]]/}
    }
    # the lock file is in /run, opened without truncating (as the srs-root lock above: not in /run/lock, which
    # everyone may write to on some systems)
    (
      flock -w 10 9 || exit 1   # one SMN user at a time (the driver keeps a single result)
      echo "# AMD UMC registers, family $fam model $mod, $(date -Is)"
      [ "$smn_ok" = 1 ] || exit 1   # a request file that is not whole: nothing is sent
      n=0
      for ch in 0 1 2 3; do
        for off in "${smn_offs[@]}"; do
          r=$n n=$((n + 1))
          smn_rd $r && v1=$smn_v && smn_rd $r && v2=$smn_v || continue
          [ "$v1" = "$v2" ] && printf 'ch%d 0x%05X %s\n' "$ch" "$off" "$v1"   # a value that changed between reads is left out
        done
      done
    ) 9>>/run/srs-smn.lock > umc.txt
    rm -f "$tmp"
    log umc
  else
    echo "# not read: the ryzen_smu driver is not loaded (no $SMN)" > umc.txt
  fi
fi
# 2.4 (experimental): Intel memory timings from the memory controller's register window (MCHBAR), read with aligned
# 32-bit loads by SRS's own reader; the window is never switched on. Core 6th gen to Core Ultra.
rm -f intel-imc.txt
if [ "$vend" = GenuineIntel ]; then
  rd=$(dirname "$(readlink -f "$0")")/sysreport-search
  [ -x "$rd" ] || rd=$(command -v sysreport-search)
  if [ -n "$rd" ]; then "$rd" intel-imc-dump > intel-imc.txt 2>&1
  else echo "error SRS's own reader (sysreport-search) is not installed next to srs-root, so the Intel timings could not be read" > intel-imc.txt; fi
  log intel-imc
fi
# 2.4: the BIOS's AMD Overclocking Data (AOD) table: memory ProcODT, RTT, drive strengths and set voltages. An SSDT names
# its place (OperationRegion AODE, SystemMemory); it lies in ACPI NVS memory, which kernels with IO_STRICT_DEVMEM keep
# from /dev/mem unless booted with iomem=relaxed. Only that region is read, and only when the kernel allows it.
rm -f aod.bin aod.txt
aodt=$(grep -l -a "AODE" /sys/firmware/acpi/tables/SSDT* 2>/dev/null | head -1)
if [ "$vend" = AuthenticAMD ] && [ -n "$aodt" ]; then
  o=$(grep -abo "AODE" "$aodt" | head -1 | cut -d: -f1)
  read -r -a b < <(od -An -tu1 -v -j $((o - 2)) -N 24 "$aodt" | tr '\n' ' ')
  aml_int() {   # AML integer at index $1 of b[]: ByteConst 0x0A, WordConst 0x0B, DWordConst 0x0C, QWordConst 0x0E -> "value next-index"
    local i=$1 n k v=0
    case ${b[$i]:-0} in 10) n=1 ;; 11) n=2 ;; 12) n=4 ;; 14) n=8 ;; *) echo "0 0"; return ;; esac
    for ((k = n; k >= 1; k--)); do v=$(( (v << 8) | ${b[$((i + k))]:-0} )); done
    echo "$v $((i + n + 1))"
  }
  if [ "${b[0]:-}" = 91 ] && [ "${b[1]:-}" = 128 ] && [ "${b[6]:-}" = 0 ]; then   # 5B 80 'AODE' 00 = OperationRegion, SystemMemory
    read -r aaddr nx < <(aml_int 7); read -r alen _ < <(aml_int "$nx")
    if [ "$aaddr" -gt 0 ] && [ "$alen" -gt 0 ] && [ "$alen" -le 65536 ]; then
      if dd if=/dev/mem of=aod.bin bs="$alen" count=1 skip="$aaddr" iflag=skip_bytes status=none 2>aod.err && [ -s aod.bin ]; then
        printf 'AOD table at 0x%X, %d bytes, from %s\n' "$aaddr" "$alen" "${aodt##*/}" > aod.txt
      else
        rm -f aod.bin
        printf 'not readable: AOD table at 0x%X (%d bytes) is in ACPI NVS memory, which this kernel keeps from /dev/mem (%s)\n' \
          "$aaddr" "$alen" "$(tr -d '\n' < aod.err | sed 's/^dd: //')" > aod.txt
      fi
    fi
  fi
  rm -f aod.err
  log aod
fi
# 2.4, opt-in (Options > Read DIMM voltages (PMIC)): the set voltages of each DDR5 module's PMIC, its registers 0x00-0x3F
# read over SMBus with i2cdump (read byte data; nothing is written to the PMIC; no -f, so a device a driver owns is skipped)
rm -f pmic-*.txt
# 2.4, opt-in (Options > Read the embedded controller): the EC's 256 registers through ec_sys, loaded read-only
# (write_support stays 0); unloaded again if this run loaded it
rm -f ec.bin
# The user's options file is read by a process running as the user, never by root (a link there cannot make root read
# another file), and with a time limit where there is one (a named pipe planted there cannot hold the lock for ever).
opt_on() {
  if command -v timeout >/dev/null; then as_user timeout 5 grep -qs "^$1=1" "$home/.config/srs/SRSDEF.ini"
  else as_user grep -qs "^$1=1" "$home/.config/srs/SRSDEF.ini"; fi
}
if opt_on 'Read EC'; then
  had=0; [ -d /sys/module/ec_sys ] && had=1
  modprobe ec_sys write_support=0 2>/dev/null
  [ -r /sys/kernel/debug/ec/ec0/io ] && dd if=/sys/kernel/debug/ec/ec0/io of=ec.bin bs=256 count=1 status=none 2>/dev/null
  [ "$had" = 0 ] && modprobe -r ec_sys 2>/dev/null
  log ec
fi
if opt_on 'Read DIMM PMIC' && command -v i2cdump >/dev/null; then
  modprobe i2c-dev 2>/dev/null
  for d in /sys/bus/i2c/drivers/spd5118/*-00[5][0-7]; do
    [ -e "$d/eeprom" ] || continue
    n=${d##*/}; bus=${n%%-*}; hub=$((16#${n#*-}))
    t=$(od -An -tu1 -j 200 -N 1 "$d/eeprom" | tr -d ' ')   # SPD byte 200: PMIC0 device type, bit 7 = installed
    [ $((t & 128)) = 128 ] && [ $((t & 127)) -le 6 ] || continue
    pm=$((0x48 | (hub & 7)))
    { printf '# PMIC of module %s (SPD hub 0x%02X) at 0x%02X, type %d\n' "$n" "$hub" "$pm" $((t & 127))
      i2cdump -y -r 0x00-0x3F "$bus" "$pm" b 2>&1; } > "pmic-${n#*-}.txt"
  done
  log pmic
fi
# 2.4: the Extended BIOS Data Area. The BIOS Data Area word at 0x40E holds its segment (0 = none, normal on UEFI);
# the first EBDA byte is its size in KiB. Only memory below 1 MB is read (kernels with STRICT_DEVMEM allow that range).
rm -f ebda.txt ebda.bin ebda.err
if [ -e /dev/mem ]; then
  seg=$(dd if=/dev/mem bs=2 count=1 skip=$((0x40E)) iflag=skip_bytes status=none 2>ebda.err | od -An -tu2 | tr -d ' ')
  if [ -z "$seg" ]; then
    printf 'error %s\n' "$(tr -d '\n' < ebda.err | sed 's/^dd: //')" > ebda.txt
  else
    ea=$((seg * 16))
    { printf 'segment 0x%04X\n' "$seg"; printf 'address 0x%X\n' "$ea"; } > ebda.txt
    if [ "$seg" -gt 0 ] && [ "$ea" -lt $((0xA0000)) ]; then
      kib=$(dd if=/dev/mem bs=1 count=1 skip="$ea" iflag=skip_bytes status=none 2>>ebda.err | od -An -tu1 | tr -d ' ')
      if [ -n "$kib" ]; then
        echo "size_kib $kib" >> ebda.txt
        len=$((kib * 1024)); [ "$len" -gt 65536 ] && len=65536; [ "$len" -gt $((0xA0000 - ea)) ] && len=$((0xA0000 - ea))
        if [ "$len" -gt 0 ]; then
          if dd if=/dev/mem of=ebda.bin bs="$len" count=1 skip="$ea" iflag=skip_bytes status=none 2>>ebda.err && [ -s ebda.bin ]; then
            echo "bytes $(stat -c %s ebda.bin)" >> ebda.txt
          else
            rm -f ebda.bin
            printf 'error %s\n' "$(tr -d '\n' < ebda.err | sed 's/^dd: //')" >> ebda.txt
          fi
        fi
      else
        printf 'error %s\n' "$(tr -d '\n' < ebda.err | sed 's/^dd: //')" >> ebda.txt
      fi
    elif [ "$seg" -gt 0 ]; then
      echo "invalid pointer (at or above 0xA0000), not read" >> ebda.txt
    fi
  fi
  rm -f ebda.err
  log ebda
else
  echo "error /dev/mem is not present on this kernel" > ebda.txt
fi
# 2.4: the GPU driver's own cached copy of each AMD VBIOS (debugfs, root only; a memory copy, the GPU is not accessed).
# The PCI ROM BAR (sysfs .../rom) is never used: reading it needs a write to enable it first.
rm -f vbios-*.bin
if [ -d /sys/kernel/debug/dri ]; then
  for v in /sys/kernel/debug/dri/*/amdgpu_vbios; do
    [ -r "$v" ] || continue
    d=${v%/amdgpu_vbios}
    pci=$(sed -n 's/.* dev=\([^ ]*\).*/\1/p' "$d/name" 2>/dev/null)
    [ -z "$pci" ] && case ${d##*/} in [0-9a-f][0-9a-f][0-9a-f][0-9a-f]:[0-9a-f][0-9a-f]:[0-9a-f][0-9a-f].[0-7]) pci=${d##*/} ;; esac
    [ -z "$pci" ] && pci=$(basename "$(readlink -f "/sys/class/drm/card${d##*/}/device" 2>/dev/null)")
    case $pci in [0-9a-f][0-9a-f][0-9a-f][0-9a-f]:[0-9a-f][0-9a-f]:[0-9a-f][0-9a-f].[0-7]) ;; *) continue ;; esac   # hex only (3.0 phase 12)
    [ -e "vbios-$pci.bin" ] && continue   # the same GPU under its minor number and its PCI name
    cat "$v" > "vbios-$pci.bin" 2>/dev/null && [ -s "vbios-$pci.bin" ] || rm -f "vbios-$pci.bin"
  done
  log vbios
fi
# 3.0 (SRS Burner's expert page "Exact clock floor / ceiling"): which amdgpu cards have the two debug files that fpsflow's
# debugfs.patch adds - their NAMES only (test -e); the two files are never opened, read or written. BEGIN dri-debugfs
rm -f dri-debugfs.txt
if [ -d /sys/kernel/debug/dri ]; then
  # 3.0 phase 12 triple check: the card is told by the folder's own NAME (a PCI address, or a minor number through
  # /sys/class/drm: 0..63 = cardN, 128..191 = renderDN) - nothing inside the folder is opened, not even its "name" file;
  # an address must be hex (0000:03:00.0); each card once (it has a folder under every one of its names); printf
  seen=
  {
    echo "# srs-root: the debug files of fpsflow's debugfs.patch, by name only (the two files were not opened); PCI and name, or PCI -"
    for d in /sys/kernel/debug/dri/*; do
      [ -d "$d" ] || continue
      [ -e "$d/amdgpu_vbios" ] || [ -e "$d/amdgpu_pm_info" ] || [ -e "$d/amdgpu_firmware_info" ] || continue   # amdgpu only
      n=${d##*/}; pci=
      case $n in
        [0-9a-f][0-9a-f][0-9a-f][0-9a-f]:[0-9a-f][0-9a-f]:[0-9a-f][0-9a-f].[0-7]) pci=$n ;;
        [0-9]|[1-5][0-9]|6[0-3]) pci=$(basename "$(readlink -f "/sys/class/drm/card$n/device" 2>/dev/null)") ;;
        12[89]|1[3-8][0-9]|19[01]) pci=$(basename "$(readlink -f "/sys/class/drm/renderD$n/device" 2>/dev/null)") ;;
      esac
      case $pci in [0-9a-f][0-9a-f][0-9a-f][0-9a-f]:[0-9a-f][0-9a-f]:[0-9a-f][0-9a-f].[0-7]) ;; *) continue ;; esac
      case " $seen " in *" $pci "*) continue ;; esac
      seen="$seen $pci"
      found=0
      for f in amdgpu_soft_min_sclk amdgpu_soft_min_max_sclk; do
        [ -e "$d/$f" ] && { printf '%s %s\n' "$pci" "$f"; found=1; }
      done
      [ "$found" = 0 ] && printf '%s -\n' "$pci"
    done
  } > dri-debugfs.txt
  log dri-debugfs
fi
# END dri-debugfs
# 2.4: the kernel's GPIO table (chips, lines, names, direction and level of lines in use); debugfs, root only
rm -f gpio.txt
[ -r /sys/kernel/debug/gpio ] && { cat /sys/kernel/debug/gpio > gpio.txt 2>&1; log gpio; }
# 4.3 Boot Check: how the previous start-up ended, read only, into boot-check/ (read by sysreport-search boot-check as the user):
# this start-up's ID, the previous start-up's journal lines that matter (never its full log), the name, size and time of each
# crash record in /sys/fs/pstore and /var/lib/systemd/pstore (never their contents) and, for start-ups -2 to -6, whether a shutdown was asked for and
# finished (this PC's own habit). Every journal query has a fixed argument list, a clean environment, a 20 s time limit and a
# line cap; one that fails writes its line in status.txt and the rest go on. The whole step has a 60 s budget: once it is spent,
# every journal query not yet run is skipped ("skipped time budget"; a query already running may still take its 20 s).
# Nothing is written outside the collecting folder. boot.txt is written last. In every collecting mode (the boot unit and Run as root). BEGIN boot-check
mkdir -p boot-check
bc_jc=journalctl bc_pre=""
bc_budget=60
# tests only (never as root): a stand-in and a made-up root (or nothing), and a shorter budget
if [ "$me" != 0 ]; then bc_jc=$test_jc bc_pre=$test_root bc_budget=${test_bcb:-60}; fi
case $bc_budget in ""|*[!0-9]*) bc_budget=60 ;; esac
bc_t0=$SECONDS
bc_late() { [ $((SECONDS - bc_t0)) -ge "$bc_budget" ]; }   # the time budget is spent
bc_st() { printf '%s\n' "$*" >> boot-check/status.txt; }
# bc_q FILE CAP ARG...: one journal query into boot-check/FILE, at most CAP lines. bc_rc = its exit status; 0 also when the cap
# cut it short (the reader then dies of SIGPIPE, or exits non-zero where SIGPIPE is ignored, as under systemd), never on timeout
bc_q() {
  local f=boot-check/$1 cap=$2; shift 2
  timeout 20 env -i PATH=/usr/bin:/bin LC_ALL=C TZ=UTC SYSTEMD_COLORS=0 SYSTEMD_PAGER= "$bc_jc" --no-pager "$@" 2>/dev/null | head -n "$cap" > "$f"
  bc_rc=${PIPESTATUS[0]}
  [ "$bc_rc" != 0 ] && [ "$bc_rc" != 124 ] && [ "$(wc -l < "$f")" -ge "$cap" ] && bc_rc=0
  [ "$bc_rc" = 0 ]
}
bc_step() {
  if bc_late; then : > "boot-check/$1"; bc_st "$1 skipped time budget"; return 1; fi
  if bc_q "$@"; then bc_st "$1 ok"; else bc_st "$1 failed $bc_rc"; return 1; fi
}
bc_has() { awk -v i="$1" '$1 == i { f = 1 } END { exit !f }' boot-check/list.txt; }   # start-up index I is in list.txt
bc_why=""   # why the previous start-up's files are skipped
bc_list=0
if [ -z "$bc_jc" ]; then
  bc_why="no journal reader (a test without its stand-in)"
  : > boot-check/list.txt; bc_st "list.txt skipped $bc_why"
elif bc_step list.txt 10000 --list-boots; then
  bc_list=1
  bc_has -1 || bc_why="no previous start-up in the journal"
fi
bc_prev() { if [ -n "$bc_why" ]; then : > "boot-check/$1"; bc_st "$1 skipped $bc_why"; else bc_step "$@"; fi; }
bc_prev prev-markers.json 2000 -b -1 -o json -n 2000 \
  --output-fields=MESSAGE,MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT,UNIT_RESULT,SYSLOG_IDENTIFIER,_SOURCE_REALTIME_TIMESTAMP \
  MESSAGE_ID=98268866d1d54a499c4e98921d93bc40 + MESSAGE_ID=39f53479d3a045ac8e11786248231fbf + \
  MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b + MESSAGE_ID=9d1aaa27d60140bd96365438aad20286 + MESSAGE_ID=d9b373ed55a64feb8242e02dbe79a49c + \
  MESSAGE_ID=f77379a8490b408bbe5f6940505a777b
bc_prev prev-kernel.json 20000 -b -1 -k -o json -n 20000 --output-fields=MESSAGE,PRIORITY,_SOURCE_MONOTONIC_TIMESTAMP
bc_prev prev-tail.json 300 -b -1 -o json -n 300 -p warning --output-fields=MESSAGE,SYSLOG_IDENTIFIER,PRIORITY
bc_prev prev-logind.json 50 -b -1 -o json -n 50 SYSLOG_IDENTIFIER=systemd-logind --output-fields=MESSAGE
bc_prev prev-ras.json 200 -b -1 -o json -n 200 SYSLOG_IDENTIFIER=rasdaemon --output-fields=MESSAGE
# pstore: names, sizes and times only (stat); a link or an odd name is left out. "name size mtime" for the firmware's own
# folder; "name size mtime var" for /var/lib/systemd/pstore, where systemd-pstore.service has already moved the records by the
# time this runs (4.3 final review, B3; its dated folders, two levels at most, the name with its folders). Never the contents.
# The saved-records folder only grows: at most 64 of its records are listed, and they are the NEWEST 64 by their date, in
# the order they were always listed (4.3 re-review, N1: never the first 64 by name - the last crash's record sorts last).
# At most 4096 of its names are looked at (a bound on the time a huge or hostile folder can take: RH_PSTORE_SCAN in
# reset_hist.h), from the END of the sorted list: the dated folders sort oldest first, so past the limit it is the oldest
# names that are not seen. One stat for all of them
bc_ps=$bc_pre/sys/fs/pstore bc_pv=$bc_pre/var/lib/systemd/pstore
: > boot-check/pstore.txt
if [ "$me" != 0 ] && [ -z "$bc_pre" ]; then bc_st "pstore.txt skipped no made-up root (a test)"
elif [ -d "$bc_ps" ] || [ -d "$bc_pv" ]; then
  {
    for bc_p in "$bc_ps"/*; do
      [ -f "$bc_p" ] && [ ! -L "$bc_p" ] || continue
      case ${bc_p##*/} in *[!A-Za-z0-9._-]*) continue ;; esac
      printf '%s %s\n' "${bc_p##*/}" "$(stat -c '%s %Y' -- "$bc_p")"
    done
    bc_w=("$bc_pv"/* "$bc_pv"/*/* "$bc_pv"/*/*/*) bc_k=0 bc_a=()
    bc_n=${#bc_w[@]}
    while [ "$bc_n" -gt 0 ] && [ "$bc_k" -lt 4096 ]; do
      bc_n=$((bc_n - 1)) bc_k=$((bc_k + 1)); bc_p=${bc_w[bc_n]}
      [ -f "$bc_p" ] && [ ! -L "$bc_p" ] || continue
      bc_v=${bc_p#"$bc_pv"/}
      case $bc_v in *[!A-Za-z0-9._/-]*) continue ;; esac
      [ ${#bc_v} -le 150 ] || continue
      case /${bc_v%/*}/ in */../*|*/./*) continue ;; esac
      bc_d=${bc_p%/*}; while [ "$bc_d" != "$bc_pv" ] && [ ! -L "$bc_d" ]; do bc_d=${bc_d%/*}; done
      [ "$bc_d" = "$bc_pv" ] || continue   # (a linked folder is not followed)
      bc_a+=("$bc_v")
    done
    # "mtime size name" per record, numbered as looked at (the last name first); the 64 newest (the same date: the later
    # name); back in the sorted list's order. (sort's "broken pipe" complaint when head has its 64 is not an error)
    [ ${#bc_a[@]} -eq 0 ] || (cd "$bc_pv" && stat -c '%Y %s %n' -- "${bc_a[@]}" 2>/dev/null) | awk '{ print NR, $0 }' \
      | LC_ALL=C sort -k2,2nr -k1,1n 2>/dev/null | head -n 64 | LC_ALL=C sort -k1,1nr \
      | while read -r bc_q bc_t bc_s bc_v; do
          case $bc_t$bc_s in ''|*[!0-9]*) continue ;; esac
          printf '%s %s %s var\n' "$bc_v" "$bc_s" "$bc_t"
        done
  } >> boot-check/pstore.txt
  bc_st "pstore.txt ok"
else bc_st "pstore.txt skipped /sys/fs/pstore is not there"; fi
# habit: for start-ups -2 to -6 that list.txt has, "boot -N completion 0|1 request 0|1". request 1: the start-up has logind's
# shutdown-initiated line (98268866...); the newest one is asked for (-n 1). completion 1: request is 1 and a line that proves
# this PC logs a good shutdown is NEWER than that shutdown line (__REALTIME_TIMESTAMP, which -o json always prints): a stop
# job finished (9d1aaa27...) with JOB_TYPE stop and JOB_RESULT done for a .mount or .swap unit (4.3 final review, B2: never a
# "Failed unmounting" line - a PC that logs at notice level stores those and no good unmount, so they prove nothing about a
# shutdown with no line after it), a start job finished (39f53479...) for shutdown.target, umount.target, final.target,
# poweroff.target, reboot.target, halt.target or kexec.target, or "Journal stopped" (d93fb3c9...) with no "Journal started"
# (f77379a8...) after it; the newest 50 of these four are asked for. A hit is a JSON line ("{"), so an older journalctl's
# "-- No entries --" is none. Fields are matched with fixed patterns; a time counts only when it is 1 to 18 digits and is
# compared as a base-10 number (anything else: completion 0); journal text never becomes code. One or two queries per start-up
bc_f() { local re="\"$1\":\"([^\"]*)\""; bc_v=""; [[ $2 =~ $re ]] && bc_v=${BASH_REMATCH[1]}; }   # bc_f KEY LINE: bc_v = KEY's string value
bc_dre='^[0-9]{1,18}$' bc_ure='^[-A-Za-z0-9@._:\]+\.(mount|swap)$'   # a time; a .mount or .swap unit (escaped names keep their \)
bc_ts() { bc_f __REALTIME_TIMESTAMP "$1"; [[ $bc_v =~ $bc_dre ]] || bc_v=""; }   # bc_v = the line's time, digits only, or ""
# bc_done SHUTDOWN-TIME: bc_c = 1 when boot-check/habit.q has such a line newer than SHUTDOWN-TIME (digits)
bc_done() {
  local l id u t js=0
  bc_c=0
  while IFS= read -r l; do
    [[ $l == "{"* ]] || continue
    bc_ts "$l"; t=$bc_v
    bc_f MESSAGE_ID "$l"; id=$bc_v
    [ "$id" = f77379a8490b408bbe5f6940505a777b ] && { js=0; continue; }   # "Journal started" after a "Journal stopped" undoes it
    [ -n "$t" ] && (( 10#$t > 10#$1 )) || continue
    bc_f UNIT "$l"; u=$bc_v
    case $id in
      d93fb3c9c24d451a97cea615ce59c00b) js=1 ;;
      9d1aaa27d60140bd96365438aad20286)
        bc_f JOB_TYPE "$l"; [ "$bc_v" = stop ] && [[ $u =~ $bc_ure ]] || continue
        bc_f JOB_RESULT "$l"; [ "$bc_v" = done ] && bc_c=1 ;;
      39f53479d3a045ac8e11786248231fbf)
        case $u in shutdown.target|umount.target|final.target|poweroff.target|reboot.target|halt.target|kexec.target) bc_c=1 ;; esac ;;
    esac
  done < boot-check/habit.q
  [ "$js" = 1 ] && bc_c=1
  return 0
}
: > boot-check/habit.txt
if bc_late; then bc_st "habit.txt skipped time budget"
elif [ "$bc_list" != 1 ]; then bc_st "habit.txt skipped ${bc_why:-the list of start-ups could not be read}"
else
  bc_hrc=0 bc_hlate=0
  for bc_i in 2 3 4 5 6; do
    bc_has "-$bc_i" || continue
    bc_late && { bc_hlate=1; break; }
    bc_q habit.q 1 -b "-$bc_i" -o json -n 1 MESSAGE_ID=98268866d1d54a499c4e98921d93bc40 || { bc_hrc=$bc_rc; continue; }
    bc_r=0 bc_c=0 bc_sd=""
    if read -r bc_l < boot-check/habit.q && [[ $bc_l == "{"* ]]; then bc_r=1; bc_ts "$bc_l"; bc_sd=$bc_v; fi
    if [ -n "$bc_sd" ]; then
      bc_late && { bc_hlate=1; break; }
      bc_q habit.q 50 -b "-$bc_i" -o json -n 50 --output-fields=MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT MESSAGE_ID=9d1aaa27d60140bd96365438aad20286 + \
        MESSAGE_ID=39f53479d3a045ac8e11786248231fbf + MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b + MESSAGE_ID=f77379a8490b408bbe5f6940505a777b ||
        { bc_hrc=$bc_rc; continue; }
      bc_done "$bc_sd"
    fi
    printf 'boot -%d completion %d request %d\n' "$bc_i" "$bc_c" "$bc_r" >> boot-check/habit.txt
  done
  rm -f boot-check/habit.q
  if [ "$bc_hlate" = 1 ]; then : > boot-check/habit.txt; bc_st "habit.txt skipped time budget"
  elif [ "$bc_hrc" = 0 ]; then bc_st "habit.txt ok"; else bc_st "habit.txt failed $bc_hrc"; fi
fi
# df.txt: the memory interleaving register is not read: it is reachable only through a PCI config write, and srs-root
# never writes to the chip (see the user guide). The file says so, so the report shows "not readable", not a guess.
echo "not-read no read-only path on this CPU" > boot-check/df.txt
bc_st "df.txt skipped no read-only path on this CPU"
# this start-up's ID (the kernel's boot_id without dashes; 32 hex digits or nothing), written last
bc_id=""
if [ "$me" = 0 ] || [ -n "$bc_pre" ]; then read -r bc_id 2>/dev/null < "$bc_pre/proc/sys/kernel/random/boot_id"; bc_id=${bc_id//-/}; fi
case $bc_id in *[!0-9a-f]*) bc_id="" ;; esac
[ ${#bc_id} = 32 ] || bc_id=""
if [ -n "$bc_id" ]; then
  bc_st "boot.txt ok"
  printf 'boot_id=%s\ncollected=%s\n' "$bc_id" "$(date +%s)" > boot-check/boot.txt
else bc_st "boot.txt skipped the boot ID could not be read"; fi
log boot-check
# END boot-check
date > collected.txt
# 3. the collection is complete: give the folder to the user (root writes nothing into it after this line) and let a
# process running as the user put it in place of the cache
chown -R "$uid:$gid" "$new"
if as_user bash -c "$(declare -f install_cache)"'; install_cache "$1" "$2"' bash "$out" "$new"; then
  log "done -> $out"
else
  echo "srs-root: the data was collected but could not be put into $out; the earlier data there is unchanged" >&2
  exit 5
fi
