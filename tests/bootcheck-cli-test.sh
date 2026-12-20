#!/usr/bin/env bash
# tests/bootcheck-cli-test.sh - SRS 4.3 Boot Check: `sysreport-search boot-check` (cli.c's cmd_bootcheck, bootcheck_render.c)
# on made-up start-ups. Run by make test-bootcheck as
#
#   tests/bootcheck-cli-test.sh SYSREPORT-SEARCH [SRS-GUI]     (absolute paths; make test-asan passes only the first)
#
# Cases: first run (no good settings: "Mark as my good settings?", exit 0, nothing notified); --json parses; --accept, then a
# changed start-up (exit 1, the items named, also "since the previous start-up"); --keep (an item gone from the changes; an
# unreadable key and a key with nothing to keep get a sentence; a key that is no item is exit 2); --notify hands what is due
# to srs-gui once, and a second --notify is silent; srs-gui missing (exit 3, the text printed, nothing marked); srs-root's
# boot data late (the login step tells the desktop items, a child of it tells only the boot items once the data comes);
# --accept while a --notify is settling (returns at once); srs-root's boot data whose journal read ran out of time (its "not
# known" is not used or stored, nothing told) and a shutdown that did not finish (the ending's title); no service and an Intel CPU (the items
# "not readable here", never a change); hidden identifiers (the command line's UUID; --no-redact shows it), never a boot ID,
# never the host name, never a serial number of the made-up machine.
#
# SAFETY: SRS_TESTING=1; a scratch HOME and all four XDG folders per case (nothing lands in the real ~/.cache/srs,
# ~/.local/share/srs or ~/.config/srs), a private runtime folder (tests/private-runtime.sh: the real /run/user/UID/srs is
# checked untouched); made-up /proc (tests/bootcheck_fixtures/proc-*), /sys (SRS_TEST_SYSFS_ROOT), PM table (SRS_RSMU_DIR),
# boot IDs (SRS_TEST_BOOTCHECK_BOOT_ID), root caches (tests/bootcheck_fixtures/root-amd, tests/bootend_fixtures), base clock
# (SRS_BASE_CLOCK_MHZ); SRS's GPU service socket points at nothing; the journal is never read (SRS_TESTING=1 without a
# stand-in journalctl). PATH's srs-gui is a stand-in that records its arguments and the pending file and marks the keys as
# srs-gui would (no notification, no desktop); for the "srs-gui missing" case PATH is an empty folder, so the real srs-gui
# can never be found. Every late-watch child is waited for (its login lock let go) or killed before the test ends.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}
[ -x "$SRS" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
SRC=$(cd "$(dirname "$0")/.." && pwd)
FIX=$SRC/tests/bootcheck_fixtures
BEFIX=$SRC/tests/bootend_fixtures
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srs-bc-cli.XXXXXX") || exit 2
chmod 700 "$TMP"
LATEPID=$TMP/late.pid
cleanup() {
    if [ -s "$LATEPID" ]; then kill "$(cat "$LATEPID")" 2>/dev/null; fi
    for p in $(jobs -p); do kill "$p" 2>/dev/null; done
    rm -rf "$TMP"
}
trap cleanup EXIT
. "$SRC/tests/private-runtime.sh" "$TMP"
fail=0 nok=0 nbad=0
ok()  { printf '  ok    %s\n' "$*"; nok=$((nok + 1)); }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; nbad=$((nbad + 1)); }
# 4.3 final review X4: the login step hands over to the srs-gui BESIDE its own file before PATH's. The build folder has the
# real srs-gui beside sysreport-search, so every case runs a COPY of the command line in a scratch folder that has no
# srs-gui (the stand-in on PATH is found as before); the X4 cases put a stand-in beside the copy
mkdir -p "$TMP/prog"
cp "$SRS" "$TMP/prog/sysreport-search" && chmod 755 "$TMP/prog/sysreport-search" || { echo "FAIL: could not copy $SRS into the scratch folder"; exit 1; }
SRS=$TMP/prog/sysreport-search

export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_BOOTEND_NOW=1797670800
unset DISPLAY WAYLAND_DISPLAY DBUS_SESSION_BUS_ADDRESS SRS_TEST_RESETS_JOURNALCTL SRS_SPD_DIR APPDIR APPIMAGE ARGV0
export SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
export SRS_BASE_CLOCK_MHZ=104 SRS_TEST_PM_LIMIT_DIR=$TMP/pm-limit SRS_SPD_DIR=$TMP/no-spd
export SRS_TEST_BOOTCHECK_PROC=$FIX/proc-amd SRS_TEST_SYSFS_ROOT=$TMP/sys SRS_RSMU_DIR=$TMP/rsmu
export SRS_TEST_BOOTCHECK_SETTLE_S=1 SRS_TEST_BOOTCHECK_SETTLE_STEP_S=0.2 SRS_TEST_BOOTCHECK_LATE_S=2 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.3
export SRS_TEST_BOOTCHECK_LATE_PIDFILE=$LATEPID
mkdir -p "$SRS_TEST_PM_LIMIT_DIR"

# ---- the made-up PC: /sys (a Raphael with the ryzen_smu driver folder, amd-pstate, sched_ext, two AMD cards: card1 asleep
# at the lower PCI address = gpu0, card0 awake = gpu1 with OverDrive, a 374 W power limit and firmware versions) and a PM
# table (FCLK 2033, UCLK = MCLK 3000, PPT 162 W, TDC 120 A, EDC 180 A) ----
S=$SRS_TEST_SYSFS_ROOT
put() { mkdir -p "$(dirname "$S/$1")"; printf '%s\n' "$2" >"$S/$1"; }
put sys/kernel/ryzen_smu_drv/codename 20
put sys/kernel/ryzen_smu_drv/rsmu_cmd 0
for c in 0 1 2 3; do
    put sys/devices/system/cpu/cpu$c/topology/core_id $((c / 2))
    P=sys/devices/system/cpu/cpufreq/policy$c
    put $P/scaling_driver amd-pstate-epp; put $P/scaling_governor powersave; put $P/energy_performance_preference balance_performance
    put $P/scaling_max_freq 5050000; put $P/cpuinfo_max_freq 5050000; put $P/scaling_min_freq 400000; put $P/cpuinfo_min_freq 400000
done
put sys/devices/system/cpu/cpufreq/boost 1
put sys/devices/system/cpu/amd_pstate/status active
put sys/kernel/sched_ext/root/ops madeup_lavd
for n in 0 1; do
    D=sys/class/drm/card$n/device
    put $D/vendor 0x1002; put $D/device 0x7550; put $D/subsystem_vendor 0x1eae; put $D/subsystem_device 0x8811; put $D/revision 0xc0
    if [ $n = 1 ]; then put $D/uevent "DRIVER=amdgpu
PCI_SLOT_NAME=0000:02:00.0"; put $D/power/runtime_status suspended; put $D/vbios_version 113-MADEUP-ASLEEP
    else put $D/uevent "DRIVER=amdgpu
PCI_SLOT_NAME=0000:03:00.0"; put $D/power/runtime_status active; put $D/vbios_version 113-MADEUP-100; fi
done
put sys/class/drm/card0/device/pp_od_clk_voltage "OD_SCLK_OFFSET:
220Mhz
OD_MCLK:
0: 600Mhz
1: 1350MHz
OD_RANGE:
SCLK_OFFSET:    -500Mhz       1000Mhz
MCLK:      97Mhz       1500Mhz
VDDGFX_OFFSET:    -200mv          0mv
OD_VDDGFX_OFFSET:
-95mV"
HW=sys/class/drm/card0/device/hwmon/hwmon4
put $HW/name amdgpu; put $HW/power1_cap 374000000; put $HW/power1_cap_min 212000000; put $HW/power1_cap_max 374000000
put $HW/power1_cap_default 304000000; put $HW/temp1_label edge; put $HW/temp1_input 27000
put sys/class/drm/card0/device/fw_version/smc_fw_version 0x00684200
put sys/class/drm/card0/device/fw_version/sos_fw_version 0x00270042
put sys/class/drm/card0/device/fw_version/mes_fw_version 0x00000080
cap() { printf '%s\n' "$(($1 * 1000000))" >"$S/$HW/power1_cap"; }   # the card's power limit, in W
python3 -I - "$SRS_RSMU_DIR" <<'PY' || { echo "FAIL: the made-up PM table could not be written"; exit 1; }
import os, struct, sys
d = sys.argv[1]
os.makedirs(d, exist_ok=True)
open(os.path.join(d, "pm_table_version"), "wb").write(struct.pack("<I", 0x540104))
open(os.path.join(d, "codename"), "w").write("20\n")
t = [0.0] * 426
for i, v in ((2, 162), (3, 60), (8, 120), (61, 180), (70, 2033), (74, 3000), (78, 3000)):
    t[i] = v
open(os.path.join(d, "pm_table"), "wb").write(struct.pack("<426f", *t))
PY

# ---- the stand-in srs-gui (first on PATH): records its arguments and the pending file, then marks the due keys (their
# values from the stored snapshot) and the ending as told, as srs-gui --boot-check-notify does after showing them ----
mkdir -p "$TMP/bin" "$TMP/nogui" "$TMP/gui"
cat >"$TMP/bin/srs-gui" <<'EOF'
#!/bin/sh
n=$(( $(cat "$GUI_DIR/count" 2>/dev/null || echo 0) + 1 )); echo "$n" >"$GUI_DIR/count"
printf '%s\n' "$*" >>"$GUI_DIR/argv"
f=$2
cp "$f" "$GUI_DIR/pending-$n.txt" 2>/dev/null || exit 2
id=$(sed -n 's/^boot_id //p' "$f")
snap=$(ls "$XDG_CACHE_HOME"/srs/boot-check/boots/*-"$id".snap 2>/dev/null | head -1)
N=$XDG_DATA_HOME/srs/boot-check/notified.txt
for k in $(sed -n 's/^due //p' "$f"); do
    v=$(awk -v k="$k" '$1 == "item" && $4 == k { sub(/^item [a-z]+ [01] [^ ]+ ?/, ""); print; exit }' "$snap")
    printf 'v %s %s\n' "$k" "$v" >>"$N"
done
# (4.3 final review, X6: with the class that was told, as srs-gui records it from the stored snapshot)
if grep -qx 'end 1' "$f"; then
    printf 'end %s\n' "$id" >>"$N"
    cls=$(awk '$1 == "end" { print $2; exit }' "$snap")
    [ -n "$cls" ] && printf 'end.class %s %s\n' "$id" "$cls" >>"$N"
fi
rm -f "$f"
# GUI_STAY=S: the login step's srs-gui stays S seconds (the real one shows the notification for up to 30 minutes), without
# the caller's output, so a late watch that is its child would show as one
case "$f" in *notify-pending.txt) [ -n "${GUI_STAY:-}" ] && { exec >/dev/null 2>&1 </dev/null; sleep "$GUI_STAY"; };; esac
exit 0
EOF
chmod 755 "$TMP/bin/srs-gui"
export GUI_DIR=$TMP/gui PATH=$TMP/bin:/usr/bin:/bin
gui_calls() { cat "$GUI_DIR/count" 2>/dev/null || echo 0; }

ID1=1111111111111111aaaaaaaaaaaaaaaa ID2=2222222222222222bbbbbbbbbbbbbbbb ID3=3333333333333333cccccccccccccccc
ID4=4444444444444444dddddddddddddddd ID5=5555555555555555eeeeeeeeeeeeeeee ID6=6666666666666666ffffffffffffffff
UNF=9a8b7c6d5e4f30211203f4e5d6c7b8a9   # the start-up ID of tests/bootend_fixtures/unfinished_frozen_pid1
ALLIDS="$ID1 $ID2 $ID3 $ID4 $ID5 $ID6 $UNF"
UUID=00000000-1111-2222-3333-444444444444   # the made-up root=UUID= in proc-amd/cmdline
HOSTN=$(uname -n)
TIMEOUT=$(command -v timeout)

# fresh NAME: a new scratch home (HOME and the four XDG folders)
fresh() {
    H=$TMP/home-$1; mkdir -p "$H/.cache" "$H/.local/share" "$H/.config" "$H/.local/state"
    export HOME=$H XDG_CACHE_HOME=$H/.cache XDG_DATA_HOME=$H/.local/share XDG_CONFIG_HOME=$H/.config XDG_STATE_HOME=$H/.local/state
    R=$HOME/.cache/srs/root C=$XDG_CACHE_HOME/srs/boot-check DATA=$XDG_DATA_HOME/srs/boot-check
}
# root ID [BIOS-VERSION [BIOS-DATE]]: srs-root's hand-over folder of start-up ID (the made-up root-amd data)
root() {
    rm -rf "$R"; mkdir -p "$R"; cp -r "$FIX/root-amd/." "$R/"
    [ -n "${2:-}" ] && sed -i "s/^\tVersion: 1817$/\tVersion: $2/" "$R/dmidecode.txt"
    [ -n "${3:-}" ] && sed -i "s#^\tRelease Date: 12/05/2026#\tRelease Date: $3#" "$R/dmidecode.txt"
    printf 'boot_id=%s\ncollected=1797670800\n' "$1" >"$R/boot-check/boot.txt"
}
# run ARGS...: sysreport-search boot-check ARGS (out, err, rc)
run() { timeout 60 "$SRS" boot-check "$@" >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); }
clean_err() { if grep -qE 'Sanitizer|runtime error' "$TMP/err"; then bad "$1: sanitizer report: $(head -3 "$TMP/err")"; fi; }
has() { case "$out" in *"$1"*) return 0;; esac; return 1; }
private() {   # no boot ID, no host name, no made-up serial number in the output
    local i
    for i in $ALLIDS; do has "$i" && { bad "$1: a boot ID is printed"; return; }; done
    [ ${#HOSTN} -ge 3 ] && has "$HOSTN" && { bad "$1: the host name is printed"; return; }
    case "$out" in *MADEUP-BOARD-0001*|*MADEUP-DIMM-000*|*MADEUP-SYS-0001*) bad "$1: a serial number is printed"; return;; esac
    ok "$1: no boot ID, no host name, no serial number"
}
section() {   # the text between two headings of the report
    printf '%s\n' "$out" | awk -v a="$1" -v b="$2" 'index($0, a) == 1 { on = 1; next } index($0, b) == 1 { on = 0 } on'
}
wait_late() {   # the late watch has let go of the login lock (it ended); else it is killed and the case fails
    local t
    [ -e "$DATA/login.lock" ] || return 0   # (no login step ever ran in this home)
    for t in $(seq 100); do flock -n "$DATA/login.lock" true 2>/dev/null && { rm -f "$LATEPID"; return 0; }; sleep 0.1; done
    bad "$1: the late watch still holds the login lock after 10 s"
    [ -s "$LATEPID" ] && kill "$(cat "$LATEPID")" 2>/dev/null; rm -f "$LATEPID"; return 1
}

echo "== usage"
fresh usage; root $ID1
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1
run --bogus; [ $rc = 2 ] && ok "an unknown option: exit 2" || bad "an unknown option: exit $rc"
run --notify --json; [ $rc = 2 ] && ok "--notify with --json: exit 2" || bad "--notify --json: exit $rc"
run --accept --keep bios.version; [ $rc = 2 ] && ok "--accept with --keep: exit 2" || bad "--accept --keep: exit $rc"
run --help; [ $rc = 0 ] && has "boot-check [--json] [--accept] [--keep KEY[,KEY...]] [--notify] [--no-redact]" && ok "--help: the usage" || bad "--help: exit $rc: $out"

echo "== first run: no good settings"
fresh main; root $ID1; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1
run; clean_err "first run"
[ $rc = 0 ] && ok "exit 0 (nothing is a change without good settings)" || bad "first run: exit $rc, expected 0: $(head -3 "$TMP/err")"
has "Mark as my good settings?" && ok "the text offers \"Mark as my good settings?\"" || bad "no \"Mark as my good settings?\": $out"
has "BIOS version" && has "1817" && has "Made-Up Boards Inc. TEST X870-BOARD WIFI" && has "2033" && has "374 W" && has "7.4.0-test" \
    && ok "the made-up PC is what was read (BIOS 1817, the board, FCLK 2033, 374 W, kernel 7.4.0-test)" || bad "the fixture values are missing: $out"
has "not readable here (no srs-burnerd)" && ok "Curve Optimizer without the service: not readable here (why)" \
    || bad "the CO line without the service: $(printf '%s\n' "$out" | grep -i 'curve')"
has "card asleep" && ok "the sleeping card says so" || bad "no \"card asleep\""
has "How the last start-up ended is not known" && ok "the ending: not known (no previous start-up in the made-up data)" || bad "the ending: $out"
has "root=UUID=$UUID" && bad "the command line's UUID is shown by default" || { has "root=UUID=XXXXXXXX-XXXX" && ok "the command line's UUID is hidden by default" || bad "no hidden UUID: $(printf '%s\n' "$out" | grep -i cmdline -A0)"; }
private "first run"
ls "$C"/boots/*-$ID1.snap >/dev/null 2>&1 && ok "this start-up is stored in the scratch home's ~/.cache/srs/boot-check" || bad "nothing stored in $C/boots"
# (4.3 final review, B1: a "not known" ending is not stored, srs-root's neither - a later reading may still answer; was "parts 7")
grep -qx 'parts 3' "$C"/boots/*-$ID1.snap 2>/dev/null && ! grep -q '^end ' "$C"/boots/*-$ID1.snap && ok "the boot and desktop parts stored (no login step at work); the \"not known\" ending is not" || bad "stored parts: $(grep '^parts' "$C"/boots/*-$ID1.snap 2>/dev/null)"
[ -e "$DATA/good.snap" ] && bad "good settings made without --accept" || ok "no good settings made"
run --no-redact; has "root=UUID=$UUID" && ok "--no-redact shows the UUID" || bad "--no-redact: the UUID is not shown"
private "--no-redact"
run --notify; [ $rc = 0 ] && [ "$(gui_calls)" = 0 ] && ok "--notify on the first run: exit 0, nothing handed to srs-gui" || bad "first-run --notify: exit $rc, srs-gui called $(gui_calls) times"
wait_late "first-run --notify"

echo "== --json"
run --json; clean_err "--json"
printf '%s' "$out" | python3 -I -m json.tool >/dev/null 2>&1 && ok "--json parses (python3 -m json.tool)" || bad "--json does not parse: $(head -c 300 "$TMP/out")"
has '"good":null,"vs_good":null' && ok "--json, first run: no good settings, no comparison" || bad "--json first run: $(head -c 300 "$TMP/out")"
has '"key":"mem.interleave"' && has '"readable":false' && ok "--json: the interleaving item, not readable" || bad "--json items"
has "$UUID" && bad "--json shows the UUID by default" || ok "--json hides the UUID by default"
private "--json"

echo "== --accept, then a changed start-up"
run --accept; clean_err "--accept"
[ $rc = 0 ] && has "Marked this start-up's settings as your good settings." && ok "--accept: exit 0, said so" || bad "--accept: exit $rc: $out $(cat "$TMP/err")"
[ -s "$DATA/good.snap" ] && ok "good.snap written in the scratch home" || bad "no good.snap"
run; [ $rc = 0 ] && has "Nothing changed since your good settings." && ok "same start-up again: exit 0, nothing changed" || bad "after --accept: exit $rc: $out"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2; root $ID2 1818 12/20/2026; cap 304
run; clean_err "changed"
[ $rc = 1 ] && ok "a changed start-up: exit 1" || bad "changed: exit $rc, expected 1: $(head -3 "$TMP/err")"
G=$(section "Changed since your good settings" "Changed since the previous start-up")
P=$(section "Changed since the previous start-up" "This start-up's settings")
case "$G" in *"BIOS version"*1818*"was 1817"*) ok "vs good: BIOS version 1818, was 1817";; *) bad "vs good, BIOS: $G";; esac
case "$G" in *"GPU 1 power limit"*"304 W"*"was 374 W"*) ok "vs good: GPU 1 power limit 304 W, was 374 W";; *) bad "vs good, power limit: $G";; esac
case "$P" in *"GPU 1 power limit"*"was 374 W"*) ok "since the previous start-up: the power limit too";; *) bad "vs previous: $P";; esac
case "$G" in *Curve*) bad "the unreadable CO is listed as a change";; *) ok "the unreadable CO is no change";; esac
private "changed"
run --json; printf '%s' "$out" | python3 -I -m json.tool >/dev/null 2>&1 && has '"key":"bios.version","label":"BIOS version","kind":"identity","state":"changed","was":"1817","now":"1818"' \
    && ok "--json with changes parses and names them" || bad "--json with changes: $(head -c 400 "$TMP/out")"

echo "== --keep"
run --keep gpu1.power_cap_w; clean_err "--keep"
has "GPU 1 power limit: kept in your good settings." && ok "--keep gpu1.power_cap_w: kept" || bad "--keep: exit $rc: $out $(cat "$TMP/err")"
G=$(section "Changed since your good settings" "Changed since the previous start-up")
case "$G" in *"GPU 1 power limit"*) bad "the kept item is still a change: $G";; *) ok "the kept item is gone from the changes";; esac
case "$G" in *"BIOS version"*) ok "the other change stays";; *) bad "the BIOS change is gone too: $G";; esac
[ $rc = 1 ] && ok "exit 1 (the BIOS change is left)" || bad "--keep: exit $rc"
run --keep cpu.co.3; has "Curve Optimizer core 3: not readable now (no srs-burnerd); nothing kept." \
    && [ $rc = 1 ] && ok "--keep cpu.co.3 (not readable here): a plain sentence, nothing kept" || bad "--keep cpu.co.3: exit $rc: $out"
run --keep mem.mts; has "Memory speed: not different from your good settings; nothing kept." && ok "--keep of an unchanged item: a sentence" || bad "--keep mem.mts: $out"
run --keep no.such.item; [ $rc = 2 ] && grep -q "not a Boot Check item" "$TMP/err" && ok "--keep of a key that is no item: exit 2" || bad "--keep no.such.item: exit $rc"
run --keep 'bios.version;rm'; [ $rc = 2 ] && ok "--keep of a malformed key: exit 2" || bad "--keep malformed: exit $rc"
run --keep bios.version,bios.date; [ $rc = 0 ] && has "BIOS version: kept" && has "BIOS date: kept" && ok "--keep KEY,KEY: both kept, nothing left (exit 0)" \
    || bad "--keep bios.version,bios.date: exit $rc: $out"

echo "== the [bootcheck] report item: shows, stores nothing"
snaps() { ls "$C"/boots 2>/dev/null | wc -l; }
B0=$(snaps); G0=$(cat "$DATA/good.snap"); T0=$(cat "$DATA/notified.txt" 2>/dev/null)
timeout 60 "$SRS" '-save=[bootcheck]=STDOUT' >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); clean_err "[bootcheck]"
[ $rc = 0 ] && has "Boot Check - what changed since your good settings" && has "Changed since your good settings" && has "Changed since the previous start-up" \
    && ok "-save=[bootcheck]: the page (good settings, previous start-up)" || bad "-save=[bootcheck]: exit $rc: $(head -5 "$TMP/out")"
has "Nothing changed since your good settings." && ok "[bootcheck]: this start-up's stored snapshot, nothing changed after --keep" || bad "[bootcheck]: $(section "Changed since your good settings" "Changed since the previous start-up")"
has "root=UUID=$UUID" && bad "[bootcheck] shows the UUID by default" || ok "[bootcheck] hides the UUID by default"
private "[bootcheck]"
[ "$(snaps)" = "$B0" ] && [ "$(cat "$DATA/good.snap")" = "$G0" ] && [ "$(cat "$DATA/notified.txt" 2>/dev/null)" = "$T0" ] \
    && ok "[bootcheck] stored nothing, changed nothing" || bad "[bootcheck] changed Boot Check's files"
fresh item; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1; root $ID1
timeout 60 "$SRS" '-save=[bootcheck]=STDOUT' --no-redact >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); clean_err "[bootcheck] fresh"
has "read now from srs-root's data, not stored yet" && has "Mark as my good settings?" && has "BIOS version" && has "root=UUID=$UUID" \
    && ok "[bootcheck] with nothing stored: read now, shown, not stored (--no-redact shows the UUID)" || bad "[bootcheck] fresh: $(head -12 "$TMP/out")"
[ "$(ls "$C"/boots 2>/dev/null | wc -l)" = 0 ] && [ ! -e "$DATA/good.snap" ] && ok "[bootcheck] with nothing stored: still nothing stored" || bad "[bootcheck] stored a start-up"
[ ! -e "$C" ] && [ ! -e "$DATA" ] && ok "[bootcheck] made no Boot Check folder (a report run as root with this HOME leaves nothing behind)" \
    || bad "[bootcheck] made folders: $(ls -d "$C" "$DATA" 2>/dev/null)"
fresh main; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2; root $ID2 1818 12/20/2026

echo "== --notify: told once, a second --notify is silent"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID3; root $ID3 1819 12/20/2026
run --notify; clean_err "--notify"
[ $rc = 0 ] && [ "$(gui_calls)" = 1 ] && ok "--notify: srs-gui called once (exit 0)" || bad "--notify: exit $rc, srs-gui called $(gui_calls) times: $(cat "$TMP/err")"
PF=$GUI_DIR/pending-1.txt
A=$(head -1 "$GUI_DIR/argv" 2>/dev/null)
[ "$A" = "--boot-check-notify $C/notify-pending.txt" ] && ok "srs-gui --boot-check-notify <cache>/notify-pending.txt" || bad "srs-gui's arguments: $A"
grep -qx "boot_id $ID3" "$PF" && grep -qx "title Settings changed since your good settings" "$PF" && grep -qx "due bios.version" "$PF" && grep -qx "end 0" "$PF" \
    && ok "the pending file: boot_id, the title, due bios.version, end 0" || bad "the pending file: $(cat "$PF")"
grep -qx "body Changed since your good settings: BIOS version 1819 (was 1818)." "$PF" && ok "the body: \"Changed since your good settings: BIOS version 1819 (was 1818).\"" \
    || bad "the body: $(grep '^body' "$PF")"
grep -q "^due gpu\|^due cpu.co\|^due os\." "$PF" && bad "something unchanged or software is due: $(grep '^due' "$PF")" || ok "only the change is due"
wait_late "--notify"
run --notify; [ $rc = 0 ] && [ "$(gui_calls)" = 1 ] && [ -z "$out" ] && ok "a second --notify: silent (exit 0, srs-gui not called again)" \
    || bad "second --notify: exit $rc, srs-gui called $(gui_calls) times: $out"
wait_late "second --notify"

echo "== srs-gui missing: exit 3, the text printed, nothing marked"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID4; root $ID4 1820 12/20/2026
N0=$(cat "$DATA/notified.txt" 2>/dev/null)
PATH=$TMP/nogui "$TIMEOUT" 60 "$SRS" boot-check --notify >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out")
clean_err "no srs-gui"
[ $rc = 3 ] && ok "exit 3" || bad "srs-gui missing: exit $rc, expected 3: $(cat "$TMP/err")"
has "Settings changed since your good settings" && has "BIOS version 1820 (was 1818)" && ok "the title and body printed" || bad "srs-gui missing: printed: $out"
[ "$(cat "$DATA/notified.txt" 2>/dev/null)" = "$N0" ] && ok "nothing marked as told (the next login tries again)" || bad "notified.txt changed"
[ -e "$C/notify-pending.txt" ] && bad "a pending file is left behind" || ok "no pending file left behind"
[ "$(gui_calls)" = 1 ] && ok "the stand-in was not run" || bad "the stand-in ran"
wait_late "srs-gui missing"
"$TIMEOUT" 60 "$SRS" boot-check --notify >"$TMP/out" 2>"$TMP/err"; rc=$?; clean_err "next login"
[ $rc = 0 ] && [ "$(gui_calls)" = 2 ] && grep -qx "due bios.version" "$GUI_DIR/pending-2.txt" 2>/dev/null \
    && ok "the next login (srs-gui there again) tells the same change" || bad "next login: exit $rc, calls $(gui_calls): $(cat "$TMP/err")"
wait_late "next login"

echo "== srs-root's boot data comes late: the desktop items now, the boot items once it comes"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID5 SRS_TEST_BOOTCHECK_SETTLE_S=1 SRS_TEST_BOOTCHECK_LATE_S=14 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.5
cap 250   # a desktop item that differs (good: 304 W)
# the root cache is still the previous start-up's ($ID4): not this start-up's. Its output is read through a pipe (2>&1 | cat),
# as a caller that captures it would: the late watch must not keep the pipe open
t0=$SECONDS
rm -f "$TMP/npid"
{ GUI_STAY=4 sh -c 'echo $$ >"$1"; shift; exec "$@"' sh "$TMP/npid" "$SRS" boot-check --notify 2>&1; echo $? >"$TMP/rc.late"; } | cat >"$TMP/out" & NPID=$!
sleep 4   # settle 1 s: the login step is long done (its srs-gui stays up 4 s)
lp=$(cat "$LATEPID" 2>/dev/null); np=$(cat "$TMP/npid" 2>/dev/null)
[ -n "$np" ] && [ -r "/proc/$np/status" ] && ok "late: the login step's srs-gui is still up (GUI_STAY)" || bad "late: the stand-in srs-gui is gone already"
if [ -n "$lp" ] && [ -r "/proc/$lp/status" ]; then
    pp=$(awk '/^PPid:/ { print $2 }' "/proc/$lp/status")
    [ "$pp" != "$np" ] && ok "late: the watch is not the login step's child (double fork: no zombie under srs-gui)" || bad "late: the watch's parent is the login step ($pp)"
    [ "$(readlink "/proc/$lp/fd/2")" = /dev/null ] && ok "late: the watch's stderr is /dev/null" || bad "late: the watch's stderr: $(readlink "/proc/$lp/fd/2")"
else bad "late: no late watch running (pid file: '$lp')"; fi
# the root data comes now, at about 4 s (the watch looks for up to 14 s, every 0.5 s)
sed -i "s/^\tVersion: 1820$/\tVersion: 1821/" "$R/dmidecode.txt"
printf 'boot_id=%s\ncollected=1797670900\n' "$ID5" >"$R/boot-check/boot.txt.new" && mv "$R/boot-check/boot.txt.new" "$R/boot-check/boot.txt"
sleep 3   # the stand-in has ended (about 1 s + 4 s)
kill -0 $NPID 2>/dev/null && bad "late: the login step's output pipe was still open after 7 s (the late watch holds it)" || ok "late: the output pipe closed with the login step's srs-gui (the watch has no stdout or stderr of ours)"
wait $NPID; rc=$(cat "$TMP/rc.late" 2>/dev/null); : >"$TMP/err"
[ "$rc" = 0 ] && [ ! -s "$TMP/out" ] && ok "the login step: exit 0, nothing printed" || bad "late: exit $rc: $(cat "$TMP/out")"
wait_late "late root data"
# the watch lets go of the login lock when it execs srs-gui (close-on-exec): give the stand-in a moment to count its call
for t in $(seq 50); do [ "$(gui_calls)" -ge 4 ] && [ ! -e "$C/notify-pending-late.txt" ] && break; sleep 0.1; done
secs=$((SECONDS - t0))
[ "$(gui_calls)" = 4 ] && ok "srs-gui called twice more (the login step, then the late watch)" || bad "late: srs-gui called $(gui_calls) times in all (want 4)"
P2=$GUI_DIR/pending-3.txt P3=$GUI_DIR/pending-4.txt
grep -qx "due gpu1.power_cap_w" "$P2" && ! grep -q "^due bios" "$P2" && ok "first: the desktop item (gpu1.power_cap_w), no boot item" || bad "the login step's pending file: $(grep '^due' "$P2" 2>/dev/null)"
grep -qx "due bios.version" "$P3" && ! grep -q "^due gpu" "$P3" && ok "then: only the boot item (bios.version)" || bad "the late pending file: $(grep '^due' "$P3" 2>/dev/null)"
[ "$(sed -n 4p "$GUI_DIR/argv")" = "--boot-check-notify $C/notify-pending-late.txt" ] && ok "the late one has its own pending file" || bad "late argv: $(sed -n 4p "$GUI_DIR/argv")"
grep -qx 'parts 3' "$C"/boots/*-$ID5.snap 2>/dev/null && ok "the boot part stored when it came (its \"not known\" ending is not final: B1)" || bad "late: stored parts $(grep '^parts' "$C"/boots/*-$ID5.snap 2>/dev/null)"
[ $secs -le 15 ] && ok "done in ${secs} s (the late watch ended)" || bad "late: ${secs} s"
export SRS_TEST_BOOTCHECK_SETTLE_S=1 SRS_TEST_BOOTCHECK_LATE_S=2 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.3

echo "== --accept while a --notify is settling"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID6 SRS_TEST_BOOTCHECK_SETTLE_S=4 SRS_TEST_BOOTCHECK_SETTLE_STEP_S=5; root $ID6 1821 12/20/2026
timeout 60 "$SRS" boot-check --notify >"$TMP/out.n" 2>"$TMP/err.n" & NPID=$!
sleep 1
t0=$(date +%s.%N)
run --accept; clean_err "accept during --notify"
t1=$(date +%s.%N)
el=$(python3 -I -c "import sys; print('%.2f' % (float(sys.argv[2]) - float(sys.argv[1])))" "$t0" "$t1")
python3 -I -c "import sys; sys.exit(0 if float(sys.argv[1]) < 2 else 1)" "$el" && ok "--accept returned in ${el} s (never waits for the settle)" || bad "--accept took ${el} s"
[ $rc = 1 ] && has "Marked this start-up's settings as your good settings." && ok "--accept: marked; exit 1 (a desktop item, read now, still differs)" || bad "--accept during --notify: exit $rc: $out $(cat "$TMP/err")"
sec=$(section "Changed since your good settings" "Changed since the previous start-up")
printf '%s\n' "$sec" | grep -q "^GPU 1 power limit  *250 W  *was 304 W (setting)" && [ "$(printf '%s\n' "$sec" | grep -c " was ")" = 1 ] \
    && ok "--accept during --notify: only the desktop item left as changed (GPU 1 power limit, not stored by --accept)" || bad "--accept during --notify: changes left: $sec"
has "The login step is still reading this start-up's desktop settings" && ok "it says the login step is still reading the desktop settings" || bad "no login-step note: $out"
kill -0 $NPID 2>/dev/null && ok "the --notify was still settling meanwhile" || bad "the --notify had already ended"
wait $NPID; nrc=$?
[ $nrc = 0 ] && ok "the --notify: exit 0" || bad "--notify: exit $nrc: $(cat "$TMP/err.n")"
grep -qx 'parts 3' "$C"/boots/*-$ID6.snap 2>/dev/null && ok "the login step stored its settled desktop part afterwards" || bad "stored parts: $(grep '^parts' "$C"/boots/*-$ID6.snap 2>/dev/null)"
wait_late "accept during --notify"
export SRS_TEST_BOOTCHECK_SETTLE_S=1 SRS_TEST_BOOTCHECK_SETTLE_STEP_S=0.2

# (4.3 final review, B1: srs-root's "not known" after a query that ran out of time is not final any more - SRS reads the journal
# as the user instead (here: no journal in the test, so still not known), and nothing is stored, so a later reading can answer.
# Was: "not known: boot data not collected." stored for the whole start-up)
echo "== srs-root's journal read ran out of time: the journal is read as the user instead; not known is never stored, nothing told"
fresh budget; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF
root $UNF; cp -r "$BEFIX/unfinished_frozen_pid1/boot-check/." "$R/boot-check/"; cp "$BEFIX/unfinished_frozen_pid1/dmesg.txt" "$R/"
sed -i 's/^prev-markers.json ok$/prev-markers.json skipped time budget/' "$R/boot-check/status.txt"
grep -qx 'prev-markers.json skipped time budget' "$R/boot-check/status.txt" || bad "the fixture's status.txt was not changed"
G0=$(gui_calls)
run; clean_err "budget"
[ $rc = 0 ] && has "How the last start-up ended is not known: journal not readable." && has "(from the system journal, read as you)" && ok "exit 0, srs-root's unfinished answer is not used: the journal is read as the user (none in this test: not known)" || bad "budget: exit $rc: $(printf '%s\n' "$out" | grep -A1 'How the last')"
run --notify; [ $rc = 0 ] && [ "$(gui_calls)" = "$G0" ] && ok "--notify: nothing told" || bad "budget --notify: exit $rc, srs-gui called $(( $(gui_calls) - G0 )) times"
ls "$C"/boots/*-$UNF.snap >/dev/null 2>&1 && ! grep -q '^end ' "$C"/boots/*-$UNF.snap && ok "the \"not known\" is not stored: a later reading can still answer" || bad "budget: stored end: $(grep '^end ' "$C"/boots/*-$UNF.snap)"
wait_late "budget"

# 4.3 final review (X6): the login step read the ending as the user (no srs-root data yet; as a user the firmware's pstore
# folder cannot be listed, so a crash reads "lost power or froze") and told it. srs-root's data then comes with the crash
# record: the late watch stores srs-root's ending in its place and tells it once more, because the class changed
echo "== srs-root's ending comes late and differs from the one read as the user: stored in its place, told once more"
fresh x6late; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF SRS_TEST_BOOTCHECK_LATE_S=14 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.5
JC=$TMP/x6jc; mkdir -p "$JC"; ln -s "$BEFIX/journalctl-standin.sh" "$JC/journalctl"; ln -s "$BEFIX/panic_pstore" "$JC/case"
export SRS_TEST_RESETS_JOURNALCTL=$JC/journalctl
G0=$(gui_calls)
run --notify; clean_err "x6late"
PF=$GUI_DIR/pending-$(gui_calls).txt
[ $rc = 0 ] && [ "$(gui_calls)" = $((G0 + 1)) ] && grep -q "^body .*lost power or froze" "$PF" && ok "the login step, no srs-root data: read as the user (lost power or froze), told" \
    || bad "x6late: exit $rc, srs-gui called $(( $(gui_calls) - G0 )) times: $(grep '^body' "$PF" 2>/dev/null)"
grep -q '^end no-shutdown ' "$C"/boots/*-$UNF.snap && grep -qx "end.class $UNF no-shutdown" "$DATA/notified.txt" && ok "stored as read (no-shutdown); notified.txt has the class told" \
    || bad "x6late: $(grep '^end' "$C"/boots/*-$UNF.snap "$DATA/notified.txt" 2>&1)"
# srs-root's data comes now (made aside, moved in whole)
mkdir -p "$TMP/x6root"; cp -r "$FIX/root-amd/." "$TMP/x6root/"; cp -r "$BEFIX/panic_pstore/boot-check/." "$TMP/x6root/boot-check/"; cp "$BEFIX/panic_pstore/dmesg.txt" "$TMP/x6root/"
rm -rf "$R"; mv "$TMP/x6root" "$R"
wait_late "x6late"
for t in $(seq 50); do [ "$(gui_calls)" -ge $((G0 + 2)) ] && break; sleep 0.1; done
PF=$GUI_DIR/pending-$(gui_calls).txt
[ "$(gui_calls)" = $((G0 + 2)) ] && grep -qx "end 1" "$PF" && grep -q "^body .*ended after a kernel error" "$PF" && ok "the late watch told srs-root's ending (a kernel error: the crash record only root can list)" \
    || bad "x6late: srs-gui called $(( $(gui_calls) - G0 )) times in all (want 2): $(grep '^body' "$PF" 2>/dev/null)"
grep -q '^end panic ' "$C"/boots/*-$UNF.snap && grep -qx "end.class $UNF panic" "$DATA/notified.txt" && ok "srs-root's ending is stored in its place; notified.txt has the new class" \
    || bad "x6late: $(grep '^end' "$C"/boots/*-$UNF.snap "$DATA/notified.txt" 2>&1)"
run --notify; wait_late "x6late again"
[ "$(gui_calls)" = $((G0 + 2)) ] && ok "not told a third time" || bad "x6late: told again ($(( $(gui_calls) - G0 )) calls)"
run; has "ended after a kernel error" && ok "the page shows srs-root's ending" || bad "x6late page: $(printf '%s\n' "$out" | grep -A1 'How the last')"
unset SRS_TEST_RESETS_JOURNALCTL
export SRS_TEST_BOOTCHECK_LATE_S=2 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.3

echo "== a shutdown that did not finish: the ending's title"
fresh unfinished; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF
root $UNF; cp -r "$BEFIX/unfinished_frozen_pid1/boot-check/." "$R/boot-check/"; cp "$BEFIX/unfinished_frozen_pid1/dmesg.txt" "$R/"
run; clean_err "unfinished"
[ $rc = 1 ] && has "did not finish" && ok "exit 1, \"did not finish\" (no good settings needed)" || bad "unfinished: exit $rc: $(printf '%s\n' "$out" | grep -A1 'How the last')"
G0=$(gui_calls)
run --notify
PF=$GUI_DIR/pending-$(gui_calls).txt
[ $rc = 0 ] && [ "$(gui_calls)" = $((G0 + 1)) ] && grep -qx "title The last start-up did not end normally" "$PF" && grep -qx "end 1" "$PF" \
    && ok "--notify: \"The last start-up did not end normally\", end 1" || bad "unfinished --notify: exit $rc: $(cat "$PF" 2>/dev/null)"
grep -q "^body .*did not finish" "$PF" && ok "its body: the ending's sentence" || bad "unfinished body: $(grep '^body' "$PF" 2>/dev/null)"
run --notify; [ "$(gui_calls)" = $((G0 + 1)) ] && ok "the ending is told once" || bad "the ending was told again"
wait_late "unfinished"

echo "== --accept with only an ending stored (no root data, the login step still settling): refused"
SNAPU=$(ls "$C"/boots/*-$UNF.snap | head -1)
fresh endonly; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF
root $ID1   # srs-root's data from another start-up: no boot items for this one
mkdir -p "$C/boots" "$DATA"
grep -v '^item ' "$SNAPU" | sed 's/^parts .*/parts 4/' >"$C/boots/$(basename "$SNAPU")"
exec {LFD}>"$DATA/login.lock"; flock -n $LFD   # a login step at work (still settling)
run --accept; clean_err "end-only --accept"
[ $rc = 2 ] && [ ! -e "$DATA/good.snap" ] && grep -q "nothing to mark as good" "$TMP/err" \
    && ok "end-only: --accept refused (exit 2, no good.snap): an ending alone is no settings" || bad "end-only --accept: exit $rc, good.snap $(ls "$DATA/good.snap" 2>/dev/null): $(cat "$TMP/err")"
exec {LFD}>&-
run --accept; clean_err "no root data --accept"
{ [ $rc = 0 ] || [ $rc = 1 ]; } && [ -e "$DATA/good.snap" ] && grep -qx "parts 2" "$DATA/good.snap" && has "srs-root's data for this start-up is not there yet (BIOS, memory): only the desktop settings were marked as good." \
    && ok "no root data, no login step: the desktop settings marked, and it says only those" || bad "no-root --accept: exit $rc: $out $(grep '^parts' "$DATA/good.snap" 2>/dev/null)"
has "The login step is still reading" && bad "no-root --accept: the login-step note without a login step" || ok "no login-step note when none runs"

echo "== a shutdown that waited on a service and did not finish (end to end, after the merge): exit 1, the title, the sentence names the service"
fresh unfinished85; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF
root $UNF; cp -r "$BEFIX/unfinished_85s/boot-check/." "$R/boot-check/"; cp "$BEFIX/unfinished_85s/dmesg.txt" "$R/"
run; clean_err "unfinished 85 s"
[ $rc = 1 ] && has "did not finish: the last thing it was waiting for was bootvine-kmscon.service" \
    && ok "exit 1, the sentence names the waited service (bootvine-kmscon.service)" || bad "unfinished 85 s: exit $rc: $(printf '%s\n' "$out" | grep -A1 'How the last')"
G0=$(gui_calls)
run --notify
PF=$GUI_DIR/pending-$(gui_calls).txt
[ $rc = 0 ] && [ "$(gui_calls)" = $((G0 + 1)) ] && grep -qx "title The last start-up did not end normally" "$PF" && grep -qx "end 1" "$PF" \
    && ok "--notify: \"The last start-up did not end normally\", end 1" || bad "unfinished 85 s --notify: exit $rc: $(cat "$PF" 2>/dev/null)"
grep -q "^body .*did not finish: the last thing it was waiting for was bootvine-kmscon.service" "$PF" \
    && ok "its body names the waited service" || bad "unfinished 85 s body: $(grep '^body' "$PF" 2>/dev/null)"
wait_late "unfinished 85 s"

echo "== 4.3 final review X3: the previous start-up's journal text hides IP addresses and the user's name too (as the Problems page does)"
# the 85 s fixture, its waited unit renamed to one that holds the user's name (MYUSER, made up) and one more warning with
# that name and a documentation-range IP address
x3root() {
    root $UNF; cp -r "$BEFIX/unfinished_85s/boot-check/." "$R/boot-check/"; cp "$BEFIX/unfinished_85s/dmesg.txt" "$R/"
    sed -i 's/bootvine-kmscon\.service/user@MYUSER.service/g' "$R/boot-check/prev-markers.json"
    printf '%s\n' '{"__REALTIME_TIMESTAMP":"1797669470000000","__MONOTONIC_TIMESTAMP":"62274000000","_BOOT_ID":"6d1f0a9e3b2c4d5e8f7a6b5c4d3e2f10","MESSAGE":"Failed password for MYUSER from 192.0.2.44 port 22 ssh2","SYSLOG_IDENTIFIER":"sshd","PRIORITY":"4"}' >>"$R/boot-check/prev-tail.json"
}
x3masked() {   # x3masked WHAT: $out names neither, and has the masked forms
    ! has MYUSER && ! has 192.0.2. && has 'waiting for was user@XXXXXX.service' && has 'Failed password for XXXXXX from XXX.X.X.XX port 22' \
        && ok "$1: no user name, no IP address; the lines are there, masked" || bad "$1: $(printf '%s\n' "$out" | grep -E 'waiting for|Failed password' | head -3)"
}
fresh x3; export SRS_TEST_BOOTCHECK_BOOT_ID=$UNF SRS_TEST_EXPLAIN_USER=MYUSER
x3root
run; clean_err "x3"
[ $rc = 1 ] || bad "x3: exit $rc"
x3masked "boot-check (no switch)"
run --json; clean_err "x3 json"
x3masked "boot-check --json"
timeout 60 "$SRS" '-save=[bootcheck]=STDOUT' >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); clean_err "x3 [bootcheck]"
x3masked "the [bootcheck] item of a saved report"
run --no-redact
has 'waiting for was user@MYUSER.service' && has 'Failed password for MYUSER from 192.0.2.44 port 22' && ok "boot-check --no-redact: readable" || bad "x3 --no-redact: $(printf '%s\n' "$out" | grep -E 'waiting for|Failed password' | head -3)"
run --json --no-redact
has '"waiting":"user@MYUSER.service"' && has 'Failed password for MYUSER from 192.0.2.44 port 22' && ok "boot-check --json --no-redact: readable" || bad "x3 --json --no-redact: $(printf '%s\n' "$out" | head -c 600)"
timeout 60 "$SRS" '-save=[bootcheck]=STDOUT' --no-redact >"$TMP/out" 2>"$TMP/err"; out=$(cat "$TMP/out")
has 'waiting for was user@MYUSER.service' && has 'Failed password for MYUSER from 192.0.2.44 port 22' && ok "[bootcheck] --no-redact: readable" || bad "x3 [bootcheck] --no-redact: $(printf '%s\n' "$out" | grep -E 'waiting for|Failed password' | head -3)"
G0=$(gui_calls)
run --notify
PF=$GUI_DIR/pending-$(gui_calls).txt
[ $rc = 0 ] && [ "$(gui_calls)" = $((G0 + 1)) ] && grep -q "^body .*waiting for was user@XXXXXX\.service" "$PF" && ! grep -qF MYUSER "$PF" \
    && ok "--notify: the notification's body has the user's name masked" || bad "x3 --notify: exit $rc: $(grep '^body' "$PF" 2>/dev/null)"
wait_late "x3"
fresh x3raw; x3root
G0=$(gui_calls)
run --notify --no-redact
PF=$GUI_DIR/pending-$(gui_calls).txt
[ $rc = 0 ] && [ "$(gui_calls)" = $((G0 + 1)) ] && grep -q "^body .*waiting for was user@MYUSER\.service" "$PF" \
    && ok "--notify --no-redact: the body is readable" || bad "x3 --notify --no-redact: exit $rc: $(grep '^body' "$PF" 2>/dev/null)"
wait_late "x3 raw"
unset SRS_TEST_EXPLAIN_USER

echo "== no service, Intel CPU: not readable here, never a change"
fresh intel; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1 SRS_TEST_BOOTCHECK_PROC=$FIX/proc-intel; root $ID1
run; clean_err "intel"
[ $rc = 0 ] && ok "Intel: exit 0" || bad "Intel: exit $rc"
has "not readable here (not an AMD CPU)" && has "Made-Up Intel Core Test CPU" && ok "Intel: FCLK, PBO, CO \"not readable here (not an AMD CPU)\"" || bad "Intel: $out"
run --accept; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2 SRS_TEST_BOOTCHECK_PROC=$FIX/proc-amd; root $ID2
run; clean_err "intel then amd"
G=$(section "Changed since your good settings" "Changed since the previous start-up")
case "$G" in *FCLK*|*Curve*|*PBO*) bad "items unreadable on the Intel start-up are listed as changes: $G";; *) ok "items not readable then are no change now";; esac
fresh nosvc; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1; root $ID1
run --accept; export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2; root $ID2
run; [ $rc = 0 ] && has "Nothing changed since your good settings." && has "not readable here (no srs-burnerd)" \
    && ok "no service: exit 0, CO not readable here, nothing changed" || bad "no service: exit $rc: $out"
run --notify; [ $rc = 0 ] && ok "no service: --notify exit 0" || bad "no service --notify: exit $rc"
wait_late "no service"

echo "== inside the AppImage: the hand-over goes to \$APPDIR/usr/bin/srs-gui, else to \$APPIMAGE, else to PATH's"
# AppRun runs the command line as $APPDIR/usr/bin/sysreport-search and leaves PATH alone, so PATH has no srs-gui here
# (an empty folder: never the real one). The stand-ins record which file ran, then do what the PATH stand-in does.
export SRS_TEST_BOOTCHECK_SETTLE_S=1 SRS_TEST_BOOTCHECK_SETTLE_STEP_S=0.2 SRS_TEST_BOOTCHECK_LATE_S=2 SRS_TEST_BOOTCHECK_LATE_STEP_S=0.3
AD=$TMP/appdir AD0=$TMP/appdir-nogui AI=$TMP/ai/SRS.AppImage
mkdir -p "$AD/usr/bin" "$AD0/usr/bin" "$TMP/ai"
for f in "$AD/usr/bin/srs-gui" "$AI"; do
    printf '#!/bin/sh\nPATH=/usr/bin:/bin; export PATH\nprintf "%%s\\n" "$0" >>"$GUI_DIR/ran"\nexec /bin/sh %s "$@"\n' "$TMP/bin/srs-gui" >"$f"
    chmod 755 "$f"
done
# appcase NAME VAR=VALUE...: good settings at BIOS 1817, then a start-up with BIOS 1818; --notify with only VAR=VALUE set
appcase() {
    local n=$1; shift
    fresh "$n"; export GUI_DIR=$TMP/gui-$n; mkdir -p "$GUI_DIR"
    export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1; root $ID1; run --accept
    export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2; root $ID2 1818 12/20/2026
    env "$@" PATH="$TMP/nogui" "$TIMEOUT" 60 "$SRS" boot-check --notify >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out")
    clean_err "$n"
    wait_late "$n"
}
ran() { cat "$GUI_DIR/ran" 2>/dev/null | head -1; }
handed() { [ "$(head -1 "$GUI_DIR/argv" 2>/dev/null)" = "--boot-check-notify $C/notify-pending.txt" ] && grep -qx "due bios.version" "$GUI_DIR/pending-1.txt" 2>/dev/null; }
appcase appdir APPDIR="$AD" APPIMAGE="$AI"
[ $rc = 0 ] && [ "$(ran)" = "$AD/usr/bin/srs-gui" ] && handed && ok "APPDIR and APPIMAGE: \$APPDIR/usr/bin/srs-gui --boot-check-notify <cache>/notify-pending.txt (exit 0)" \
    || bad "APPDIR: exit $rc, ran '$(ran)', argv '$(head -1 "$GUI_DIR/argv" 2>/dev/null)': $(cat "$TMP/err")"
[ "$(cat "$DATA/notified.txt" 2>/dev/null | grep -c '^v bios.version 1818')" = 1 ] && ok "APPDIR: the change marked as told by that srs-gui" || bad "APPDIR: notified.txt: $(cat "$DATA/notified.txt" 2>/dev/null)"
appcase appimage APPIMAGE="$AI"
[ $rc = 0 ] && [ "$(ran)" = "$AI" ] && handed && ok "APPIMAGE only: \$APPIMAGE --boot-check-notify <cache>/notify-pending.txt (exit 0)" \
    || bad "APPIMAGE: exit $rc, ran '$(ran)', argv '$(head -1 "$GUI_DIR/argv" 2>/dev/null)': $(cat "$TMP/err")"
appcase appdir0 APPDIR="$AD0" APPIMAGE="$AI"
[ $rc = 0 ] && [ "$(ran)" = "$AI" ] && handed && ok "APPDIR without srs-gui: the AppImage file instead" || bad "APPDIR without srs-gui: exit $rc, ran '$(ran)'"
cp "$AD/usr/bin/srs-gui" "$AD0/usr/bin/srs-gui"; chmod 644 "$AD0/usr/bin/srs-gui"
appcase appdirnx APPDIR="$AD0" APPIMAGE=relative/SRS.AppImage
[ $rc = 3 ] && [ -z "$(ran)" ] && has "BIOS version 1818 (was 1817)" && [ ! -e "$C/notify-pending.txt" ] \
    && ok "APPDIR's srs-gui not executable, APPIMAGE not absolute, none on PATH: exit 3, the text printed, no pending file" \
    || bad "no usable srs-gui: exit $rc, ran '$(ran)', pending $(ls "$C/notify-pending.txt" 2>&1): $out"
export GUI_DIR=$TMP/gui

echo "== X4: the srs-gui beside the command line's own file comes before PATH's (an install outside PATH, two versions)"
# the stand-in beside the copy records that it ran, then does what PATH's does; PATH's must not be the one started
mkdir -p "$TMP/bin2"
printf '#!/bin/sh\nPATH=/usr/bin:/bin; export PATH\nprintf "%%s\\n" "$0" >>"$GUI_DIR/ran"\nexec /bin/sh %s "$@"\n' "$TMP/bin/srs-gui" >"$TMP/prog/srs-gui"
printf '#!/bin/sh\nPATH=/usr/bin:/bin; export PATH\nprintf "PATH %%s\\n" "$0" >>"$GUI_DIR/ran"\nexec /bin/sh %s "$@"\n' "$TMP/bin/srs-gui" >"$TMP/bin2/srs-gui"
chmod 755 "$TMP/prog/srs-gui" "$TMP/bin2/srs-gui"
x4case() {   # x4case NAME PATH: good settings at BIOS 1817, then a start-up with BIOS 1818; --notify with that PATH
    local n=$1
    fresh "$n"; export GUI_DIR=$TMP/gui-$n; mkdir -p "$GUI_DIR"
    export SRS_TEST_BOOTCHECK_BOOT_ID=$ID1; root $ID1; run --accept
    export SRS_TEST_BOOTCHECK_BOOT_ID=$ID2; root $ID2 1818 12/20/2026
    PATH=$2 "$TIMEOUT" 60 "$SRS" boot-check --notify >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out")
    clean_err "$n"
    wait_late "$n"
}
x4case x4beside "$TMP/bin2:/usr/bin:/bin"
[ $rc = 0 ] && [ "$(cat "$GUI_DIR/ran" 2>/dev/null)" = "$TMP/prog/srs-gui" ] && handed     && ok "X4: another srs-gui on PATH: the one beside sysreport-search is started (exit 0, the pending file handed over)"     || bad "X4 beside: exit $rc, ran '$(cat "$GUI_DIR/ran" 2>/dev/null)': $(cat "$TMP/err")"
x4case x4nopath "$TMP/nogui"
[ $rc = 0 ] && [ "$(cat "$GUI_DIR/ran" 2>/dev/null)" = "$TMP/prog/srs-gui" ] && handed     && ok "X4: no srs-gui on PATH at all (an install outside the session's PATH): the one beside is started"     || bad "X4 no PATH: exit $rc, ran '$(cat "$GUI_DIR/ran" 2>/dev/null)': $out"
chmod 644 "$TMP/prog/srs-gui"
x4case x4notexec "$TMP/bin2:/usr/bin:/bin"
[ $rc = 0 ] && [ "$(cat "$GUI_DIR/ran" 2>/dev/null)" = "PATH $TMP/bin2/srs-gui" ] && handed     && ok "X4: the file beside is not a program: PATH's srs-gui as before" || bad "X4 not executable: exit $rc, ran '$(cat "$GUI_DIR/ran" 2>/dev/null)'"
rm -f "$TMP/prog/srs-gui"
export GUI_DIR=$TMP/gui

echo "== the [power-policy] report item: the PCIe power-saving line (4.3 Task 38)"
# A made-up /sys built here (git keeps no empty folders): 4 PCI devices, 3 power/control = auto, policy [default], an empty link/
# folder. SRS_TEST_SYSFS_ROOT points at it, so this PC's real /sys/bus/pci is never read for the line.
PS=$TMP/pcie-sys; mkdir -p "$PS/sys/module/pcie_aspm/parameters"
echo "[default] performance powersave powersupersave" >"$PS/sys/module/pcie_aspm/parameters/policy"
for d in 0000:00:00.0:on 0000:00:01.0:auto 0000:00:02.0:auto 0000:00:03.0:auto; do
    mkdir -p "$PS/sys/bus/pci/devices/${d%:*}/power"; echo "${d##*:}" >"$PS/sys/bus/pci/devices/${d%:*}/power/control"
done
mkdir -p "$PS/sys/bus/pci/devices/0000:00:01.0/link"
PCIE_LINE="PCIe devices allowed to power down when idle: 3 of 4 (runtime power management); kernel ASPM policy: default. The links show no ASPM files, which usually means the BIOS kept ASPM control."
fresh pcie
SRS_TEST_SYSFS_ROOT=$PS timeout 60 "$SRS" '-save=[power-policy]=STDOUT' >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); clean_err "[power-policy]"
[ $rc = 0 ] && has "$PCIE_LINE" && ok "-save=[power-policy]: the exact PCIe power-saving line (3 of 4 devices, policy default)" \
    || bad "-save=[power-policy]: exit $rc, no line '$PCIE_LINE': $(head -c 600 "$TMP/out")"
mkdir -p "$TMP/pcie-none/sys/bus/pci/devices"
SRS_TEST_SYSFS_ROOT=$TMP/pcie-none timeout 60 "$SRS" '-save=[power-policy]=STDOUT' >"$TMP/out" 2>"$TMP/err"; rc=$?; out=$(cat "$TMP/out"); clean_err "[power-policy] none"
[ $rc = 0 ] && ! has "allowed to power down when idle" && ok "-save=[power-policy]: no PCI devices, no PCIe line" || bad "-save=[power-policy] none: exit $rc: $(head -c 400 "$TMP/out")"

srs_rt_check || fail=1
echo "bootcheck-cli-test: $nok ok, $nbad FAIL"
[ $fail = 0 ] && echo "bootcheck-cli-test: ALL OK" || echo "bootcheck-cli-test: FAILED"
exit $fail
