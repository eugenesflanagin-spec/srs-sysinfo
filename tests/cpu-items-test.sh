#!/usr/bin/env bash
# tests/cpu-items-test.sh - SRS 4.0 chain C, the CPU items that come with "see everything" ([cpu-monitor], task 4;
# [machine-checks] and `cpu mce --follow`, task 5; tasks 9-11 add their own sections). make test-cpu-see runs it. Through sysreport-search -save on a made-up ryzen_smu
# folder (SRS_RSMU_DIR, the sentinel table 0x540104):
#   - the item exists (--list), the page shows each core row of this PC and its cpufreq clock;
#   - the limit rows (confirmed on a 7800X3D at the C-1 commit, 2026-12-07) show their numbers with no hook, "Held back by" is the
#     green "Not held by ..." line when nothing is near a limit, VDDP still carries "(not checked on a real CPU yet)", and nothing
#     reads "not read (waits for a check on a real CPU)" (no provisional row is left in 0x540104);
#   - a missing driver folder, an unreadable pm_table and test mode without SRS_RSMU_DIR say why and show no SMU number.
# [machine-checks] reads a made-up kernel log (SRS_TESTING=1 + SRS_TEST_CPUSEE_KMSG, raw /dev/kmsg records): the counts, one
# plain-English line per report, "not checked" for a restricted log, "since the oldest kernel line still kept" for a wrapped
# one, and `sysreport-search cpu mce --follow` printing a report appended while it runs. The real /dev/kmsg is never read.
# [umc-regs] (task 9): without a service it says why and shows no register; with SRS-BURNERD-TEST and FAKE-SYSFS.SO given, through
# srs-burnerd's TEST build on a made-up root (made-up SMN, tests/fake_hw_c.c): a labelled row per named register, per channel.
# [msr-view] (task 10): without a service it says why; through the test build, handed made-up ROOT/dev/cpu/N/msr descriptors by
# tests/fdpass-launch.py (as systemd's OpenFile= does): the named MSRs per CPU, HWCR decoded.
# [ec-live] (task 11): without a service it says why and falls back to srs-root's ec.bin ("not live: from the last Run as root");
# through the test build on a made-up ROOT/sys/kernel/debug/ec/ec0/io: the 16 x 16 grid, a byte changed between two reads in the
# same process listed and marked, the warning when write_support is on, and the unload line only with SRS's marker
# ROOT/run/srs-ec-sys.loaded naming the ec_sys instance loaded now (fix round 1, I1: the inode number of ROOT/sys/module/ec_sys).
#   tests/cpu-items-test.sh SYSREPORT-SEARCH [SRS-BURNERD-TEST FAKE-SYSFS.SO]
# SAFETY: made-up folders only; reads this PC's cpufreq / k10temp like every report (world-readable sysfs). No root, no SMU
# command, no real MSR (only the made-up ROOT/dev/cpu/N/msr files, which fake-sysfs.so answers), no write.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; BDT=${2:-}; SHIM=${3:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-BURNERD-TEST FAKE-SYSFS.SO]"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d); DPID=
trap '[ -n "$DPID" ] && kill "$DPID" 2>/dev/null; chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"' EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" <<<"$1" && ok "$3" || { bad "$3"; printf '        wanted: %s\n' "$2"; }; }
hasnt() { grep -qF -- "$2" <<<"$1" && { bad "$3"; printf '        did not want: %s\n' "$2"; } || ok "$3"; }
run() { timeout 60 "$BIN" "-save=$1=STDOUT" --no-redact 2>&1; }
# 4.0 task 9: an unreadable pm_table (and [umc-regs]) ask SRS's GPU service; also when run by hand, never the real one
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
# review M-6: a made-up 2 core x 2 thread /sys (as tests/cpu-cli-test.sh), so nothing here depends on this PC's core count
MR=$TMP/madeup; NC=2
for i in 0 1 2 3; do
    d=$MR/sys/devices/system/cpu/cpu$i; mkdir -p "$d/topology" "$d/cpufreq"
    echo $((i % 2)) >"$d/topology/core_id"; echo 0 >"$d/topology/physical_package_id"; echo 0 >"$d/topology/die_id"
    echo "$((i % 2)),$((i % 2 + 2))" >"$d/topology/thread_siblings_list"
    echo $((i % 2 ? 5100000 : 4900000)) >"$d/cpufreq/scaling_cur_freq"
done
echo 166 >"$MR/sys/devices/system/cpu/cpu0/cpufreq/amd_pstate_prefcore_ranking"; echo 231 >"$MR/sys/devices/system/cpu/cpu1/cpufreq/amd_pstate_prefcore_ranking"
mkdir -p "$MR/sys/class/hwmon/hwmon3"; echo k10temp >"$MR/sys/class/hwmon/hwmon3/name"; echo Tctl >"$MR/sys/class/hwmon/hwmon3/temp1_label"; echo 63000 >"$MR/sys/class/hwmon/hwmon3/temp1_input"
mrun() { SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$MR run "$@"; }   # the item on the made-up machine
NOTREAD="not read (waits for a check on a real CPU)"
CONF=ppt_limit,ppt,tdc_limit,tdc,edc_limit,edc,thm_limit

echo "== the item is listed"
n=$("$BIN" --list | grep -c '^cpu-monitor\b'); [ "$n" = 1 ] && ok "--list names cpu-monitor once" || bad "cpu-monitor listed $n times"

python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$TMP/s" || bad "the sentinel fixture"

if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then
    echo "== [cpu-monitor] on the made-up table ($NC cores here), no hook: the C-1 rows read"
    O=$(SRS_RSMU_DIR=$TMP/s mrun '[cpu-monitor]')
    has "$O" "CPU Monitor" "the page has its title"
    has "$O" "Held back by" "the Held back by line"
    hasnt "$O" "$NOTREAD" "no \"not read\" row: no field is provisional any more"
    grep -F "Held back by" <<<"$O" | grep -qF "Not held by a power, current or temperature limit" && ok "Held back by: the green line (all four limits read and checked, none near)" || bad "Held back by: the green line"
    for kv in "PPT limit|142" "Package power (PPT)|53" "TDC limit|108" "Current (TDC)|49" "Thermal limit (THM)|90" "EDC limit|161" "Peak current (EDC)|72"; do
        k=${kv%%|*}; v=${kv##*|}
        l=$(grep -F -- "$k" <<<"$O" | head -1)
        [ -n "$l" ] && grep -qF -- "$v" <<<"$l" && ! grep -qF "(not checked on a real CPU yet)" <<<"$l" && ok "$k: $v, no mark" || bad "$k: $v, no mark ($l)"
    done
    l=$(grep -F "CLDO VDDP voltage" <<<"$O" | head -1)
    grep -qF "1.268" <<<"$l" && grep -qF "(not checked on a real CPU yet)" <<<"$l" && ok "VDDP: shown with the mark, not unlocked (BIOS Auto)" || bad "VDDP unchecked mark ($l)"
    c=0; for i in $(seq 0 $((NC - 1))); do grep -qE "^Core $i \(CPU [0-9]+\)" <<<"$O" && c=$((c + 1)); done
    [ "$c" = "$NC" ] && ok "a row for each of the $NC cores" || bad "core rows: $c of $NC"
    has "$O" "1.052" "VDDCR_SOC (MAPPED, shown): the sentinel 1.052"
    has "$O" "(not checked on a real CPU yet)" "an unchecked field carries its mark"
    has "$O" "Base clock (eCLK)" "the base clock line"
    has "$O" "Frequency driver" "the driver line"
    echo "== the test hook has nothing left to unlock: the same page"
    O2=$(SRS_TESTING=1 SRS_TEST_CPUSEE_CONFIRMED=$CONF SRS_RSMU_DIR=$TMP/s mrun '[cpu-monitor]')
    hasnt "$O2" "$NOTREAD" "no \"not read\" with the hook either"
    has "$O2" "Not held by a power, current or temperature limit" "the same green line"
else
    echo "  skip  this PC has $NC cores (the core decode needs 1 .. 8)"
fi

echo "== a table with PPT at its limit: Held back by names PPT"
python3 -I - "$TMP/s" "$TMP/p" <<'PY'
import shutil, struct, sys
shutil.copytree(sys.argv[1], sys.argv[2])
f = open(sys.argv[2] + "/pm_table", "r+b")
f.seek(3 * 4); f.write(struct.pack("<f", 142.0)); f.close()
PY
if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then
    O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_CONFIRMED=$CONF SRS_RSMU_DIR=$TMP/p mrun '[cpu-monitor]')
    has "$O" "PPT (142 of 142 W)" "Held back by: PPT (142 of 142 W)"
fi

echo "== no driver folder, an unreadable pm_table, test mode without a folder"
O=$(SRS_RSMU_DIR=$TMP/none mrun '[cpu-monitor]')
has "$O" "needs the ryzen_smu driver" "a missing folder: needs the ryzen_smu driver"
hasnt "$O" "1.052" "... and no SMU number"
if [ "$(id -u)" != 0 ]; then
    # its own folder: a table of $TMP/s read less than a second ago would come from the user's shared PLATYPUS limiter (cpu_pm.c),
    # as a real second read would
    cp -r "$TMP/s" "$TMP/s-unreadable"
    chmod 000 "$TMP/s-unreadable/pm_table"
    O=$(SRS_RSMU_DIR=$TMP/s-unreadable mrun '[cpu-monitor]')
    if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then has "$O" "pm_table not readable as this user" "an unreadable pm_table says so"; fi
    chmod 644 "$TMP/s-unreadable/pm_table"
fi
O=$(unset SRS_RSMU_DIR; export SRS_TESTING=1; run '[cpu-monitor]')
has "$O" "test mode: the real CPU is never read" "test mode without SRS_RSMU_DIR: nothing real is read"

echo "== [machine-checks] on a made-up kernel log (mixed fixture: 8 reports)"
n=$("$BIN" --list | grep -c '^machine-checks\b'); [ "$n" = 1 ] && ok "--list names machine-checks once" || bad "machine-checks listed $n times"
mkrec() {   # fixture text -> raw /dev/kmsg records, first sequence number $2
python3 -I - "$1" "$2" <<'PY2'
import sys
seq = int(sys.argv[2])
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY2
}
mkrec "$HERE/fixtures/mce-zen4-mixed.txt" 0 >| "$TMP/kmsg-mixed"
mkrec "$HERE/fixtures/mce-zen4-mixed.txt" 1234 >| "$TMP/kmsg-wrapped"
# 4.2.3 (CI): "Core N" comes from the CPU list (a report's CPU:3 is the core that CPU 3 sits on), so the section runs on a
# made-up 8-core x 2-thread CPU (CPU N and N+8 share core N, as on a Ryzen 7) - on a 4-CPU cloud runner CPU 3 is core 1
# and CPU 7 is not there at all, which failed "Core 3" / "Core 7" there
MR8=$TMP/madeup8
for i in $(seq 0 15); do
    d=$MR8/sys/devices/system/cpu/cpu$i/topology; mkdir -p "$d"
    echo $((i % 8)) >"$d/core_id"; echo 0 >"$d/physical_package_id"; echo 0 >"$d/die_id"; echo "$((i % 8)),$((i % 8 + 8))" >"$d/thread_siblings_list"
done
OLD_ROOT=${SRS_TEST_SYSFS_ROOT-}
export SRS_TEST_SYSFS_ROOT=$MR8   # read only with SRS_TESTING=1, as every run below sets it; put back after this section
mc() { SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$1 run '[machine-checks]'; }
O=$(mc "$TMP/kmsg-mixed")
has "$O" "Machine Checks" "the page has its title"
has "$O" "since boot" "counted since boot"
has "$O" "5  (the hardware fixed it)" "5 corrected"
has "$O" "Uncorrected or deferred  2" "2 uncorrected or deferred"
has "$O" "Logged but not decoded  1" "1 logged but not decoded"
has "$O" "(deferred errors are counted with uncorrected ones in this version)" "the deferred note"
has "$O" "Core 3  2 corrected" "Core 3: 2 corrected"
has "$O" "Bank 3 (Decode Unit)  2 corrected, 1 uncorrected or deferred" "Bank 3 (Decode Unit)"
has "$O" "Core 3: corrected error in the Decode Unit (bank 3) - the part of a core that decodes instructions; the hardware fixed it" "one plain-English line"
has "$O" "Not one core's" "shared units are not put on a core"
echo "== a wrapped log, a restricted log, a lost-lines log, test mode without the hook"
O=$(mc "$TMP/kmsg-wrapped")
has "$O" "since the oldest kernel line still kept" "wrapped: since the oldest kernel line still kept"
hasnt "$O" "since boot" "wrapped: never since boot"
O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed SRS_TEST_CPUSEE_KMSG_EPERM=1 run '[machine-checks]')
has "$O" "Not checked: the kernel log cannot be read by this user" "restricted: not checked, with the reason"
hasnt "$O" "0 errors" "restricted: never 0 errors"
hasnt "$O" "no machine-check errors" "restricted: never clean"
O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed SRS_TEST_CPUSEE_KMSG_OVERRUN=1 run '[machine-checks]')
has "$O" "some kernel lines were lost: errors may have been missed" "lost lines are said"
O=$(SRS_TESTING=1 run '[machine-checks]')
has "$O" "test mode: the real kernel log is never read" "test mode without the hook: nothing real is read"
: >| "$TMP/kmsg-empty"
O=$(mc "$TMP/kmsg-empty")
has "$O" "no machine-check errors in the kernel log since boot" "a fully read log with none says so"

echo "== sysreport-search cpu mce"
SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed timeout 20 "$BIN" cpu mce >"$TMP/cm.out" 2>&1; rc=$?
[ $rc = 1 ] && ok "cpu mce on the fixture (it has errors): exit 1 (4.0 task 12: never cleaner than the result)" || bad "cpu mce exit $rc"
has "$(cat "$TMP/cm.out")" "Core 3  2 corrected" "cpu mce prints the same counts"
"$BIN" cpu >/dev/null 2>&1; [ $? = 2 ] && ok "cpu without a subcommand: usage, exit 2" || bad "cpu without a subcommand"
"$BIN" cpu mce --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "cpu mce --bogus: exit 2" || bad "cpu mce --bogus"
SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed SRS_TEST_CPUSEE_KMSG_EPERM=1 timeout 20 "$BIN" cpu mce >"$TMP/cm.out" 2>&1; rc=$?
[ $rc = 3 ] && ok "cpu mce on a restricted log: exit 3 (not checked)" || bad "cpu mce restricted: exit $rc"
has "$(cat "$TMP/cm.out")" "Not checked" "... and says not checked"
echo "== cpu mce --follow prints a report appended while it runs"
cp "$TMP/kmsg-mixed" "$TMP/kmsg-follow"
SRS_TESTING=1 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-follow SRS_TEST_CPUSEE_QUIET_MS=200 timeout 12 "$BIN" cpu mce --follow >"$TMP/follow.out" 2>&1 &
FPID=$!
for i in $(seq 1 40); do grep -q "Following the kernel log" "$TMP/follow.out" 2>/dev/null && break; sleep 0.25; done
printf '%s\n' '6,900,9999999,-;mce: [Hardware Error]: Machine check events logged' \
  '6,901,9999999,-;[Hardware Error]: Corrected error, no action required.' \
  '6,902,9999999,-;[Hardware Error]: CPU:7 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150' \
  '6,903,9999999,-;[Hardware Error]: Decode Unit Ext. Error Code: 1' >> "$TMP/kmsg-follow"
for i in $(seq 1 40); do grep -q "Core 7: corrected" "$TMP/follow.out" 2>/dev/null && break; sleep 0.25; done
kill -TERM "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; frc=$?
has "$(cat "$TMP/follow.out")" "Core 7: corrected error in the Decode Unit (bank 3)" "the new report is printed"
has "$(cat "$TMP/follow.out")" "totals now: 6 corrected, 2 uncorrected or deferred, 1 logged but not decoded" "... with the new totals"
[ "$frc" = 1 ] && ok "--follow ends cleanly on SIGTERM; errors were seen: exit 1" || bad "--follow exit $frc"
echo "== the same log on a 2-core x 2-thread CPU (4.2.3: as a 4-CPU cloud runner): threads of one core count as that core"
O=$(SRS_TEST_SYSFS_ROOT=$MR mc "$TMP/kmsg-mixed")
has "$O" "Core 1  2 corrected, 1 uncorrected or deferred" "CPU 3 (twice) and CPU 1 are counted on Core 1, their core"
has "$O" "Core 0  1 corrected" "CPU 2 is counted on Core 0"
has "$O" "CPU 4 (not in the core list)  1 uncorrected or deferred" "a CPU the list does not have is named as a CPU, not as a core"
if [ -n "$OLD_ROOT" ]; then SRS_TEST_SYSFS_ROOT=$OLD_ROOT; else unset SRS_TEST_SYSFS_ROOT; fi

echo "== [umc-regs] (task 9): the named UMC registers, through SRS's GPU service"
n=$("$BIN" --list | grep -c '^umc-regs\b'); [ "$n" = 1 ] && ok "--list names umc-regs once" || bad "umc-regs listed $n times"
O=$(run '[umc-regs]')
has "$O" "UMC Registers" "the page has its title"
has "$O" "test mode" "a test without a test socket: nothing asked, and it says so"
hasnt "$O" "0x50204" "... and shows no register"
if [ -n "$BDT" ] && [ -x "$BDT" ] && [ -f "$SHIM" ]; then
    R=$TMP/root; SMU=$R/sys/kernel/ryzen_smu_drv; SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf
    mkdir -p "$SMU" "$R/proc" "$R/run" "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
    printf 'vendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\n' >"$R/proc/cpuinfo"
    echo 20 >"$SMU/codename"; : >"$SMU/smn"; : >"$R/run/srs-smn.lock"
    printf '0x00050204 0x2626601E\n0x00150204 0x2828601E\n' >"$R/fake_smn"   # every other named word reads 0xFFFFFFFF
    printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
    SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh \
        FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$TMP/hw.log \
        "$BDT" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
    O=$(SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[umc-regs]')
    kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
    has "$O" "Channel 0" "through the test service: channel 0"
    has "$O" "Channel 1" "... and channel 1 (two on AM5)"
    grep -E "^Register +Offset +Value +Field names \(ZenStates-Core\)" <<<"$O" >/dev/null && ok "the grid's header row" || bad "the grid's header row"
    grep -E "^Timings: CL, RAS, RCD +0x50204 +0x2626601E +RCDWR RCDRD RAS CL" <<<"$O" >/dev/null && ok "a labelled row: name, offset, value, ZenStates-Core's field names" \
        || { bad "the labelled row of 0x50204"; grep -F 0x50204 <<<"$O"; }
    has "$O" "0x2828601E" "channel 1's own value"
    grep -E "^UMCCH_ECC_CTRL +0x5014C +0xFFFFFFFF +-" <<<"$O" >/dev/null && ok "a Linux EDAC name, no field names" || bad "the EDAC row"
    hasnt "$O" "0x50004" "no unnamed offset"
    ! grep -q -e BLOCKED -e DENIED -e FORBIDDEN "$TMP/hw.log" && grep -q "select 0x00050204" "$TMP/hw.log" && ok "the made-up SMN only (no BLOCKED / FORBIDDEN)" \
        || { bad "the made-up SMN log"; grep -e BLOCKED -e FORBIDDEN "$TMP/hw.log"; }
else
    echo "  skip  [umc-regs] through the service (no SRS-BURNERD-TEST / FAKE-SYSFS.SO given)"
fi

echo "== [msr-view] (task 10): the named MSRs per CPU, through SRS's GPU service (read-only descriptors systemd opens)"
n=$("$BIN" --list | grep -c '^msr-view\b'); [ "$n" = 1 ] && ok "--list names msr-view once" || bad "msr-view listed $n times"
mkdir -p "$TMP/home"   # (a scratch HOME: the fallback reads srs-root's cache from ~/.cache/srs/root, never the real one here)
O=$(HOME=$TMP/home run '[msr-view]')
has "$O" "MSR Viewer" "the page has its title"
has "$O" "test mode" "a test without a test socket: nothing asked, and it says so"
hasnt "$O" "0x0000000009000011" "... and shows no value"
has "$O" "no MSR cache from Run as root either" "... and says there is no srs-root list to fall back on"
# fix round 1 (review I2): the fallback shows srs-root's list WITHOUT the rows SRS does not show (an address, RAPL)
mkdir -p "$TMP/home2/.cache/srs/root"
{ printf '%-12s %-34s %-18s %-18s\n' MSR Name CPU-0 CPU-1
  printf '%-12s %-34s %-18s %-18s\n' 0x0000001B APIC_BASE 00000000fee00900 00000000fee00800
  printf '%-12s %-34s %-18s %-18s\n' 0xC0010015 HWCR 0000000009000011 0000000009000011
  printf '%-12s %-34s %-18s %-18s\n' 0xC0010299 RAPL_PWR_UNIT 00000000000a1003 00000000000a1003
  printf '%-12s %-34s %-18s %-18s\n' 0xC001029A CORE_ENERGY_STAT 0000000012345678 0000000012345679
  printf '%-12s %-34s %-18s %-18s\n' 0xC001029B PKG_ENERGY_STAT 0000000087654321 0000000087654321; } >"$TMP/home2/.cache/srs/root/msrs.txt"
O=$(HOME=$TMP/home2 run '[msr-view]')
has "$O" "From the last Run as root" "the fallback: srs-root's list, marked as such"
grep -qE "^0xC0010015 +HWCR +0000000009000011" <<<"$O" && ok "... HWCR (on SRS's list) is shown" || { bad "the fallback's HWCR row"; head -30 <<<"$O"; }
for q in 0x0000001B APIC_BASE fee00900 0xC0010299 0xC001029A 0xC001029B RAPL_PWR_UNIT ENERGY_STAT 12345678 87654321; do
    hasnt "$O" "$q" "... $q is left out (an address or RAPL: not shown)"
done
has "$O" "Registers SRS does not show (an address or the RAPL energy counters) are left out." "... and the page says so"
if [ -n "$BDT" ] && [ -x "$BDT" ] && [ -f "$SHIM" ]; then
    R=$TMP/root; SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf
    for c in 0 1; do
        mkdir -p "$R/dev/cpu/$c"; : >"$R/dev/cpu/$c/msr"
        printf '0xC0010015 0x0000000009000011\n0xC0010064 0x80000000000081A8\n0x00000010 0x00000001000000%02X\n' "$c" >"$R/dev/cpu/$c/msr.fake"
    done
    python3 -I "$HERE/fdpass-launch.py" --socket "$SOCK" --file "$R/dev/cpu/0/msr:msr0" --file "$R/dev/cpu/1/msr:msr1" -- \
        env SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh \
        FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$TMP/msr.log \
        "$BDT" >"$TMP/daemon-msr.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon-msr.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[msr-view]')
    kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
    grep -qE "^0xC0010015 HWCR +0x0000000009000011 \(all 2 CPUs\)" <<<"$O" && ok "through the test service: HWCR, the same value on both CPUs" || { bad "the HWCR row"; head -30 <<<"$O"; }
    has "$O" "Core Performance Boost" "HWCR decoded (MSR Setup's decoder)"
    has "$O" "on (HWCR CpbDis bit 25 = 0)" "... boost on, CpbDis bit 25 = 0"
    grep -qE "^0x00000010 TSC +CPU 0 0x0000000100000000, CPU 1 0x0000000100000001" <<<"$O" && ok "a register that differs per CPU: one value per CPU" || bad "the TSC row"
    grep -qE "^0xC0010015 HWCR" <<<"$O" && grep -qE "^0xC0011029 DE_CFG +not readable" <<<"$O" && ok "a register the CPU lacks: not readable (never 0)" || bad "DE_CFG not readable"
    for q in 0xC0010299 0xC001029A 0xC001029B; do hasnt "$O" "$q" "no RAPL register $q (AM-5)"; done
    ! grep -q -e BLOCKED -e DENIED -e FORBIDDEN "$TMP/msr.log" && grep -q "pread 0xC0010015" "$TMP/msr.log" && ok "the made-up MSRs only (no BLOCKED / FORBIDDEN)" \
        || { bad "the made-up MSR log"; grep -e BLOCKED -e FORBIDDEN "$TMP/msr.log"; }
else
    echo "  skip  [msr-view] through the service (no SRS-BURNERD-TEST / FAKE-SYSFS.SO given)"
fi

echo "== [ec-live] (task 11): the EC's 256 registers, live, through SRS's GPU service"
UNLOAD="SRS loaded the EC reader for this view. Unload it now: pkexec srs-root --ec-sys unload"
n=$("$BIN" --list | grep -c '^ec-live\b'); [ "$n" = 1 ] && ok "--list names ec-live once" || bad "ec-live listed $n times"
O=$(HOME=$TMP/home run '[ec-live]')
has "$O" "EC Registers (live)" "the page has its title"
has "$O" "test mode" "a test without a test socket: nothing asked, and it says so"
has "$O" "no EC copy from Run as root either" "... and there is no srs-root copy to fall back on"
hasnt "$O" "$UNLOAD" "... no marker: no unload line"
mkdir -p "$TMP/home3/.cache/srs/root"
python3 -I -c 'import sys; open(sys.argv[1], "wb").write(bytes((i * 3) & 255 for i in range(256)))' "$TMP/home3/.cache/srs/root/ec.bin"
O=$(HOME=$TMP/home3 run '[ec-live]')
has "$O" "not live: from the last Run as root" "the fallback: srs-root's ec.bin, labelled not live"
grep -qE "^0x10  30  33  36  39" <<<"$O" && ok "... in the 16 x 16 grid" || { bad "the fallback grid"; head -40 <<<"$O"; }
if [ -n "$BDT" ] && [ -x "$BDT" ] && [ -f "$SHIM" ]; then
    R=$TMP/root; SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf
    EC=$R/sys/kernel/debug/ec/ec0
    mkdir -p "$EC" "$R/sys/module/ec_sys/parameters" "$R/run"
    python3 -I -c 'import sys; open(sys.argv[1], "wb").write(bytes(i ^ 0x5A for i in range(256)))' "$EC/io"; chmod 600 "$EC/io"
    echo N >"$R/sys/module/ec_sys/parameters/write_support"
    ecsvc() {   # ecsvc [ENV=VALUE...]: the test service on the made-up root, with its 1 s cache off (the test build's hook) and the
                # fake's ec-tick fault: each read-open of io adds 1 to byte 0x42
        SRS_TEST_CPUSEE_EC_CACHE_MS=0 FAKE_SYSFS_FAULT=ec-tick SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF \
            SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent LD_PRELOAD=$SHIM \
            FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$TMP/ec.log "$@" "$BDT" >"$TMP/daemon-ec.log" 2>&1 &
        DPID=$!
        for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon-ec.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
    }
    ecstop() { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=; }
    ecsvc
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live][ec-live]')
    grep -qE "^      00  01  02  03  04  05  06  07  08  09  0A  0B  0C  0D  0E  0F" <<<"$O" && ok "the grid's header row (00 .. 0F)" || { bad "the grid header"; head -40 <<<"$O"; }
    [ "$(grep -cE '^0x[0-9A-F]0  ' <<<"$O")" = 32 ] && ok "16 rows a reading, twice" || bad "grid rows: $(grep -cE '^0x[0-9A-F]0  ' <<<"$O")"
    grep -qE "^0x00  5A  5B  58  59" <<<"$O" && ok "the made-up bytes, row 0x00" || bad "row 0x00"
    has "$O" "Refresh to see which registers change" "the first reading: no earlier one to compare"
    has "$O" "Changed since the last read" "the second reading in the same process: what changed"
    grep -F "Changed since the last read" <<<"$O" | grep -qF "0x42: 19 -> 1A" && ok "... byte 0x42 listed, old -> new value" || { bad "the changed byte 0x42"; grep -F "Changed" <<<"$O"; }
    [ "$(grep -F "Changed since the last read" <<<"$O" | grep -o '0x[0-9A-F][0-9A-F]:' | wc -l)" = 1 ] && ok "... and only that byte" || bad "other bytes listed as changed"
    grep -qE "^0x40  1A  1B  1A\* " <<<"$O" && ok "... and marked in the grid (1A*)" || { bad "the mark in the grid"; grep -E '^0x40' <<<"$O"; }
    has "$O" "bank register: SRS only reads it" "register 0xFF: the bank register note"
    has "$O" "Write support  off (ec_sys was loaded read-only)" "write_support N: read-only said"
    hasnt "$O" "$UNLOAD" "no marker: no unload line"
    : >"$R/run/srs-ec-sys.loaded"   # (the first version's empty marker: names no instance)
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    hasnt "$O" "$UNLOAD" "fix round 1: a marker that names no instance: no unload line"
    echo $(( $(stat -c %i "$R/sys/module") + 7 )) >"$R/run/srs-ec-sys.loaded"
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    hasnt "$O" "$UNLOAD" "fix round 1: a marker of another ec_sys instance (loaded again by someone else): no unload line"
    stat -c %i "$R/sys/module/ec_sys" >"$R/run/srs-ec-sys.loaded"
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    [ "$(grep -v '^[[:space:]]*$' <<<"$O" | tail -1)" = "$UNLOAD" ] && ok "SRS's marker naming the loaded instance: [ec-live] ends with the unload line" \
        || { bad "the unload line at the end"; tail -5 <<<"$O"; }
    ecstop
    echo Y >"$R/sys/module/ec_sys/parameters/write_support"
    ecsvc
    O=$(HOME=$TMP/home SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    has "$O" "ec_sys was loaded with writing allowed by another program or setting; SRS still only reads" "write_support Y: the warning, and the bytes still shown"
    grep -qE "^0x00  5A  5B" <<<"$O" && ok "... the grid is there" || bad "the grid with write_support Y"
    [ "$(grep -v '^[[:space:]]*$' <<<"$O" | tail -1)" = "$UNLOAD" ] && ok "... and the unload line still ends the page (the marker is there)" || bad "the unload line with Y"
    ecstop
    mv "$R/sys/kernel/debug/ec" "$R/ec-aside"
    ecsvc
    O=$(HOME=$TMP/home3 SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    ecstop
    has "$O" "the EC cannot be read from SRS's GPU service on this system" "ec_sys loaded but io not there: the fallback sentence"
    [ "$(grep -v '^[[:space:]]*$' <<<"$O" | tail -1)" = "$UNLOAD" ] && ok "... the unload line still ends the page on a refusal while SRS's module is loaded" || bad "the unload line on a refusal"
    rm -rf "$R/sys/module/ec_sys" "$R/ec-aside"
    ecsvc
    O=$(HOME=$TMP/home3 SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK run '[ec-live]')
    ecstop
    has "$O" "the EC reader (ec_sys) is not loaded" "ec_sys not loaded: says so"
    has "$O" "pkexec srs-root --ec-sys load" "... with the cure"
    has "$O" "not live: from the last Run as root" "... and srs-root's copy, labelled not live"
    hasnt "$O" "$UNLOAD" "fix round 1: the marker left behind with no module: no unload line (nothing to unload)"
    rm -f "$R/run/srs-ec-sys.loaded"
    ! grep -q -e BLOCKED -e DENIED -e FORBIDDEN -e '(write)' "$TMP/ec.log" && grep -q 'ec0/io	(read)	ok' "$TMP/ec.log" && ok "the made-up EC only, read-opened only (no BLOCKED / FORBIDDEN / write-open)" \
        || { bad "the made-up EC log"; grep -e BLOCKED -e FORBIDDEN -e '(write)' "$TMP/ec.log"; }
else
    echo "  skip  [ec-live] through the service (no SRS-BURNERD-TEST / FAKE-SYSFS.SO given)"
fi

echo "== [stornvme] (4.2.2 R1): each NVMe drive's power state in the report, through SRS's GPU service (asked once per report)"
n=$("$BIN" --list | grep -c '^stornvme\b'); [ "$n" = 1 ] && ok "--list names stornvme once" || bad "stornvme listed $n times"
O=$(run '[stornvme]')
hasnt "$O" "Power state" "no service asked (test mode, no test socket): no power-state row, the 4.2.1 report"
# the report reads the real /sys/class/nvme (names, model: plain sysfs reads, as every report does); the test service answers for
# those names from a made-up root - no real drive is ever sent a command
RN=$(ls /sys/class/nvme 2>/dev/null | grep -E '^nvme[0-9]+$' | sort -V | head -2 | tr '\n' ' ')
set -- $RN
if [ $# -ge 1 ] && [ -n "$BDT" ] && [ -x "$BDT" ]; then
    R=$TMP/nvroot; NF=$R/fake-nvme; SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf
    mkdir -p "$R/proc" "$R/run" "$R/dev" "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
    k=0
    for c in "$@"; do
        mkdir -p "$R/sys/class/nvme/$c" "$NF/$c"; : >"$R/dev/$c"
        printf 'pcie\n' >"$R/sys/class/nvme/$c/transport"; printf 'SN%s\n' "$c" >"$R/sys/class/nvme/$c/serial"; printf 'Made-up\n' >"$R/sys/class/nvme/$c/model"
        if [ $k = 0 ]; then printf 'live\n' >"$R/sys/class/nvme/$c/state"; else printf 'resetting\n' >"$R/sys/class/nvme/$c/state"; fi
        python3 -I -c 'import sys
b = bytearray(4096); b[263] = 4
for n, (mp, fl) in enumerate([(800, 0), (500, 0), (300, 0), (100, 2), (500, 3)]):
    o = 2048 + 32 * n; b[o] = mp & 255; b[o + 1] = mp >> 8; b[o + 3] = fl
open(sys.argv[1], "wb").write(b)' "$NF/$c/idctrl.bin"
        echo 4 >"$NF/$c/ps"; k=$((k + 1))
    done
    printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
    SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh \
        FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent "$BDT" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
    O=$(SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK run '[stornvme]')
    grep -E "^Power state +PS4, up to 0\.05 W \(sleeping\)$" <<<"$O" >/dev/null && ok "$1: \"Power state  PS4, up to 0.05 W (sleeping)\", the Power Usage page's text" \
        || { bad "$1's power-state row"; grep -F "Power state" <<<"$O"; }
    if [ $# -ge 2 ]; then
        grep -E "^Power state +n/a \(not live \(resetting\)\)$" <<<"$O" >/dev/null && ok "$2 (the service could not read it): \"n/a (not live (resetting))\"" \
            || { bad "$2's power-state row"; grep -F "Power state" <<<"$O"; }
    fi
    has "$O" "a rating, not a measurement" "the note under the list says what the number is"
    [ "$(grep -c . "$NF/opcodes.log" 2>/dev/null)" = 2 ] && ok "one ask for the whole report: Identify + Get Features, once, for the one live drive" \
        || { bad "commands for one report"; cat "$NF/opcodes.log"; }
    O=$(SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK run '[stornvme]')
    [ "$(grep -c . "$NF/opcodes.log" 2>/dev/null)" = 2 ] && ok "a second report within 5 s: the service's cache (no new command)" || bad "a second report sent commands"
    kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
    printf '{"ok":false,"error":"unknown method (the requests are: status, ...)","code":"bad-request"}\n' >"$TMP/old.reply"
    python3 -I - "$TMP/old.sock" "$TMP/old.reply" <<'PY' &
import os, socket, sys
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.bind(sys.argv[1]); s.listen(8); s.settimeout(20)
r = open(sys.argv[2], "rb").read()
try:
    while True:
        c, _ = s.accept(); c.recv(65536); c.sendall(r); c.close()
except Exception:
    pass
PY
    DPID=$!
    for i in $(seq 1 50); do [ -S "$TMP/old.sock" ] && break; sleep 0.05; done
    O=$(SRS_TESTING=1 SRS_BURNERD_SOCKET=$TMP/old.sock run '[stornvme]')
    hasnt "$O" "Power state" "an older service (unknown method): no power-state row, no error - the 4.2.1 report"
    kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
    # follow-up (the report's 1 s limit): a service that takes the connection and never answers - the report waits 1 s, no row
    python3 -I - "$TMP/mute.sock" <<'PY' &
import socket, sys, time
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.bind(sys.argv[1]); s.listen(8); s.settimeout(20)
held = []
try:
    while True:
        c, _ = s.accept(); held.append(c)
except Exception:
    pass
PY
    DPID=$!
    for i in $(seq 1 50); do [ -S "$TMP/mute.sock" ] && break; sleep 0.05; done
    t0=$(date +%s%N); O=$(SRS_TESTING=1 SRS_BURNERD_SOCKET=$TMP/mute.sock run '[stornvme]'); t1=$(date +%s%N); ms=$(( (t1 - t0) / 1000000 ))
    hasnt "$O" "Power state" "a service that never answers: no power-state row (the 4.2.1 report)"
    [ "$ms" -lt 1600 ] && ok "... the report waited at most about 1 s for it ($ms ms for the whole report)" || bad "the report took $ms ms with a mute service"
    kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
    # follow-up M-c: one slow drive (1.5 s) or one hung drive never blanks the healthy drives' rows
    if [ $# -ge 2 ]; then
        printf 'live\n' >"$R/sys/class/nvme/$2/state"; rm -f "$NF/opcodes.log"
        for dl in 1500 9000; do
            echo "$dl" >"$NF/$1/delay_0a"
            SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh \
                FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent SRS_TEST_NVME_CACHE_MS=0 "$BDT" >"$TMP/daemon.log" 2>&1 &
            DPID=$!
            for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
            for pass in 1 2; do
                t0=$(date +%s%N); O=$(SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK run '[stornvme]'); t1=$(date +%s%N); ms=$(( (t1 - t0) / 1000000 ))
                nps=$(grep -cE "^Power state +PS4, up to 0\.05 W \(sleeping\)$" <<<"$O"); nwt=$(grep -cE "^Power state +n/a \(still waiting for the drive's answer\)$" <<<"$O")
                if [ $pass = 2 ] && [ $dl = 1500 ]; then want="2 0"; what="both rows: the slow drive's late answer and the healthy one"
                else want="1 1"; what="the healthy row, and \"n/a (still waiting for the drive's answer)\" for the slow one"; fi
                [ "$nps $nwt" = "$want" ] && ok "$1 ${dl} ms slow, report $pass: $what ($ms ms)" \
                    || { bad "$1 ${dl} ms slow, report $pass: wanted $want PS4 / still-waiting rows, got $nps $nwt ($ms ms)"; grep -F "Power state" <<<"$O"; }
                [ $pass = 1 ] && sleep 1.5   # a new report (a new process: no client cache; the service keeps none here)
            done
            kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
            rm -f "$NF/$1/delay_0a"
        done
    fi
else
    echo "  skip  [stornvme] through the service (no NVMe controller on this PC, or no SRS-BURNERD-TEST given)"
fi

srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "cpu-items-test: FAILED"
exit $fail
