#!/usr/bin/env bash
# tests/burnerd-write-test.sh - srs-burnerd's write path (SRS 3.0 phase 3): every check of design table 2.9 that lives
# in the service, each with a test that tries to break it, on a made-up amdgpu (tests/fake_sysfs.c) that records
# every write. Also the agreement gate, the limits file, --set-limit, and "burner plan" = the service's own plan.
#
#   tests/burnerd-write-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH] [SRS-BURNERD-RELEASE-BUILD]
#
# SAFETY: runs as the normal user. The service is its TEST build (-DSRS_BURNERD_TEST, SRS_TESTING=1) on a made-up
# /sys, /proc and /run in a scratch folder, with FAKE-SYSFS.SO preloaded: the two card files behave like the amdgpu
# driver and every write is logged; a write-open of a REAL /sys, /proc/sys or /dev path is refused and logged as
# BLOCKED, and the test fails if one ever shows up. Nothing real is read for a decision or written. Helper processes
# are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}; CLI=${3:-}; REL=${4:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH] [RELEASE-BUILD]"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
[ -n "$CLI" ] && CLI=$(abs "$CLI")
[ -n "$REL" ] && REL=$(abs "$REL")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsw.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsw.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
fail=0 rows=
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
row() { rows="$rows $1"; }   # a table 2.9 row this section tries to break
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text (eval of trusted
# test code, never of the service's answer)
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

R=$TMP/root
DRM=$R/sys/class/drm
D0=$DRM/card0/device
H0=$D0/hwmon/hwmon4
LOG=$TMP/writes.log
# the owner's card, read once (read-only) from the real /sys for the shape: OD_RANGE after OD_MCLK, the voltage offset
# last, LACT's -121 mV on it (below SRS's -110 mV floor), the power limit at the card's maximum
OD_REAL='OD_SCLK_OFFSET:
300Mhz
OD_MCLK:
0: 1375Mhz
1: 1375MHz
OD_RANGE:
SCLK_OFFSET:    -500Mhz       1000Mhz
MCLK:      97Mhz       1500Mhz
VDDGFX_OFFSET:    -200mv          0mv
OD_VDDGFX_OFFSET:
-121mV
'
OD_FACTORY='OD_SCLK_OFFSET:
0Mhz
OD_MCLK:
0: 97Mhz
1: 1258MHz
OD_VDDGFX_OFFSET:
0mV
'
mkcard() {   # mkcard N VENDOR DEVICE DRIVER PCI
    local d=$DRM/card$1/device
    mkdir -p "$d/power"
    printf '%s\n' "$2" >"$d/vendor"; printf '%s\n' "$3" >"$d/device"; printf '0x1eae\n' >"$d/subsystem_vendor"; printf '0x8811\n' >"$d/subsystem_device"
    printf '0xc0\n' >"$d/revision"; printf 'DRIVER=%s\nPCI_SLOT_NAME=%s\n' "$4" "$5" >"$d/uevent"; printf 'active\n' >"$d/power/runtime_status"
}
fixture() {   # fixture [VO]   the card as the owner's, optionally with another voltage offset
    rm -rf "$R"
    mkcard 0 0x1002 0x7550 amdgpu 0000:03:00.0
    printf '%s' "$OD_REAL" | sed "s/^-121mV$/${1:--121}mV/" >"$D0/pp_od_clk_voltage"
    printf '%s' "$OD_FACTORY" >"$D0/pp_od_clk_voltage.factory"
    mkdir -p "$H0"
    printf '374000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf 'edge\n' >"$H0/temp1_label"; printf '30000\n' >"$H0/temp1_input"
    mkcard 1 0x10de 0x2684 nvidia 0000:01:00.0
    mkcard 2 0x1002 0x744c amdgpu 0000:0b:00.0      # RDNA 3
    printf 'OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\nOD_RANGE:\nSCLK:     500Mhz       5000Mhz\nMCLK:     97Mhz       1500Mhz\nVDDGFX_OFFSET:    -450mv          0mv\n' >"$DRM/card2/device/pp_od_clk_voltage"
    mkdir -p "$DRM/card2/device/hwmon/hwmon7"
    mkdir -p "$R/proc/4242" "$R/run"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
}
od() { cat "$D0/pp_od_clk_voltage"; }
vo() { sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage"; }          # what the file shows: the STAGED table
cvo() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$f"; }   # the card's committed table
cap() { cat "$H0/power1_cap"; }
writes() { grep -v $'\tforeign' "$LOG" | cut -f2 | paste -sd'|'; }   # the service's texts, in order: "vo -100|c"
nwrites() { grep -v $'\tforeign' "$LOG" | grep -c .; }                # (another program's stage, FAKE_SYSFS_FOREIGN, is not counted)
cmclk() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n 's/^1: \([0-9]*\)MHz$/\1/p' "$f"; }   # committed highest memory clock
csclk() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$f"; }
lact_on()  { printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"; }
FAN=$D0/gpu_od/fan_ctrl
fans() {   # OverDrive fan settings on card0 (staged = committed at the start): a custom curve and minimum fan speed, as
           # LACT can set them, with the factory values next to them (what "r" puts back). The custom curve keeps SRS's fan
           # rules: one outside them makes the card fan-staged at the service's start (tests/burner-fan-test.sh)
    mkdir -p "$FAN"
    printf 'OD_FAN_CURVE:\n0: 30C 20%%\n1: 45C 30%%\n2: 60C 55%%\n3: 70C 75%%\n4: 80C 100%%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 110C\nFAN_CURVE(fan speed): 15%% 100%%\n' >"$FAN/fan_curve"
    printf 'OD_FAN_CURVE:\n0: 25C 15%%\n1: 45C 30%%\n2: 65C 50%%\n3: 85C 75%%\n4: 100C 100%%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 110C\nFAN_CURVE(fan speed): 15%% 100%%\n' >"$FAN/fan_curve.factory"
    printf 'FAN_MINIMUM_PWM:\n25\nOD_RANGE:\nMINIMUM_PWM: 0 100\n' >"$FAN/fan_minimum_pwm"
    printf 'FAN_MINIMUM_PWM:\n15\nOD_RANGE:\nMINIMUM_PWM: 0 100\n' >"$FAN/fan_minimum_pwm.factory"
    printf 'FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n' >"$FAN/fan_zero_rpm_enable"
    for f in fan_curve fan_minimum_pwm fan_zero_rpm_enable; do cp "$FAN/$f" "$FAN/$f.committed"; done
}
cfan() { f=$FAN/$1.committed; [ -f "$f" ] || f=$FAN/$1; sed -n "${2:-2}p" "$f"; }   # cfan NAME [LINE]: a committed fan setting

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
LIM=$TMP/etc/srs-burner/limits.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
conf() { printf 'allowed_uids = %s\n%s' "$ME" "${1:+$1
}" >| "$CONF"; chmod 644 "$CONF"; }
start() {   # start [ENV=VALUE...]   the test build with the made-up driver preloaded
    stop
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
ask() { $CL ask "$SOCK" "$@"; }
ID0='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
ID2='"pci":"0000:0b:00.0","vendor_id":"0x1002","device_id":"0x744c","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
w() { ask "{\"method\":\"$1\",$ID0${2:+,$2}}" >"$TMP/a.json"; }   # w METHOD 'FIELDS'   one write request for card0
refused() {   # refused CODE TEXT-IN-ERROR WHAT   the last answer is that refusal and nothing was written
    if js "$TMP/a.json" "d['ok'] is False and d.get('code') == '$1' and '''$2''' in d['error']" && [ "$(nwrites)" = 0 ]; then ok "$3"
    else bad "$3"; head -c 1200 "$TMP/a.json"; echo; cat "$LOG"; fi
}
wrote() {   # wrote 'TEXTS' WHAT   the last answer is ok and exactly these writes happened, in this order
    if js "$TMP/a.json" "d['ok'] is True" && [ "$(writes)" = "$1" ]; then ok "$2"
    else bad "$2 (writes: $(writes); wanted: $1)"; head -c 1200 "$TMP/a.json"; echo; fi
}

fixture
conf "agreement = 1"
start || exit 1

echo "== the agreement: changes are locked until it is accepted (phase 2 set-ups get no write access)"
conf ""
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["mode"] == "read-only" and d["result"]["writes_locked"]["code"] == "no-agreement" and d["result"]["agreement_accepted"] is False and d["result"]["agreement_version"] == 1' "a phase-2 settings file (no agreement line): status says read-only, locked: no-agreement"
for m in gpu_apply_voltage_offset gpu_apply_clock_offsets gpu_apply_memory_clock gpu_apply_power_limit gpu_apply_settings gpu_reset_defaults; do
    case $m in
        gpu_apply_voltage_offset) f='"voltage_offset_mv":-100' ;; gpu_apply_clock_offsets) f='"sclk_offset_mhz":100' ;;
        gpu_apply_memory_clock) f='"mclk_max_mhz":1400' ;; gpu_apply_power_limit) f='"power_limit_w":300' ;;
        gpu_apply_settings) f='"voltage_offset_mv":-100' ;; *) f= ;;
    esac
    w $m "$f"; js "$TMP/a.json" "d['ok'] is False and d['code'] == 'no-agreement' and '--accept-agreement=1' in d['error']" || { bad "$m without the agreement"; cat "$TMP/a.json"; }
done
[ "$(nwrites)" = 0 ] && ok "all six write requests refused without the agreement (no-agreement, with the command), nothing written" || bad "a write without the agreement"
conf "agreement = 2"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused no-agreement "version 2" "an agreement line of another version (2): refused, names both versions"
printf 'allowed_uids = %s\nagreement = 1\nagreement = 1\n' "$ME" >| "$CONF"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "bad-settings"' "the agreement line twice: the settings file is not trusted (everybody refused)"
printf 'allowed_uids = %s\nagreement = 01\n' "$ME" >| "$CONF"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "bad-settings"' "agreement = 01: not a version number, not trusted"
conf "agreement = 1"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["mode"] == "tuning" and d["result"]["writes_locked"] is None and d["result"]["agreement_accepted"] is True' "agreement = 1: status says tuning, nothing locked"
jsok "$TMP/s.json" 'all(c in d["result"]["capabilities"] for c in ["amd-tuning-v1", "amd-lact-gate-v1", "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1"])' "status lists the phase 3 abilities"
stop
"$BIN" --setup --user "$(id -un)" --accept-agreement=2 >"$TMP/su" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "version 1, not 2" "$TMP/su" && ok "--setup --accept-agreement=2: refused (this build shows version 1)" || { bad "--accept-agreement=2: exit $rc"; cat "$TMP/su"; }
conf ""
"$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "CHANGES STAY LOCKED" "$TMP/su" && grep -q "GPU TUNING IS AT YOUR OWN RISK" "$TMP/su" && grep -q "warranty" "$TMP/su" && ! grep -q '^agreement' "$CONF" \
    && ok "--setup without the flag: shows the agreement (risk, warranty), writes no agreement line" || { bad "--setup without the flag: exit $rc"; cat "$TMP/su"; cat "$CONF"; }
"$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "agreement = 1" "$CONF" && grep -q "is accepted" "$TMP/su" && ok "--setup --accept-agreement=1: the line agreement = 1 is written" || { bad "--accept-agreement=1: exit $rc"; cat "$TMP/su"; }
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
grep -qx "agreement = 1" "$CONF" && ok "a later --setup without the flag keeps the accepted agreement" || bad "agreement lost by --setup"
"$BIN" --agreement | grep -q "permanently damage" && ok "--agreement prints the text (power damage named)" || bad "--agreement"
"$BIN" --accept-agreement=1 >/dev/null 2>&1; rc=$?
[ $rc = 2 ] && ok "--accept-agreement without --setup: refused (usage)" || bad "--accept-agreement alone: exit $rc"
conf "agreement = 1"

echo "== the limits file and --set-limit (no socket request can change a limit)"
start || exit 1
ask '{"method":"gpu_capabilities","pci":"0000:03:00.0"}' >"$TMP/c.json"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["limits"]["voltage_floor_mv"] == -110 and d["result"]["gpus"][0]["limits"]["voltage_floor_source"] == "default" and d["result"]["gpus"][0]["limits"]["sclk_ceiling_mhz"] == 1000 and d["result"]["gpus"][0]["limits"]["suggested_floor_mv"] == -110 and d["result"]["gpus"][0]["limits"]["sclk_suggested_cap_mhz"] == 500' "defaults: floor -110 mV (owner's rule), ceiling +1000 MHz, suggested -110 mV / +500 MHz"
row 16
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["tuning"] == "writable" and d["result"]["gpus"][0]["can_change"] == ["voltage_offset", "sclk_offset", "mclk_max", "power_limit", "factory_reset"]' "the RDNA 4 card: writable, all four values and the factory reset"
"$BIN" --set-limit voltage-floor=-130 >"$TMP/sl" 2>&1; rc=$?
[ $rc = 1 ] && [ ! -e "$LIM" ] && grep -q "removing a safety limit" "$TMP/sl" && grep -q -i "warranty" "$TMP/sl" && ok "--set-limit voltage-floor=-130 without --i-accept-the-risk: warning shown, not changed" || { bad "floor -130 without risk: exit $rc"; cat "$TMP/sl"; }
"$BIN" --set-limit voltage-floor=-130 --i-accept-the-risk >"$TMP/sl" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "voltage_floor_mv = -130" "$LIM" && [ "$(stat -c %a "$LIM")" = 644 ] && ok "with --i-accept-the-risk: limits.conf voltage_floor_mv = -130 (mode 644)" || { bad "floor -130 with risk: exit $rc"; cat "$TMP/sl"; }
"$BIN" --set-limit sclk-ceiling=300 >"$TMP/sl" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "sclk_ceiling_mhz = 300" "$LIM" && grep -qx "voltage_floor_mv = -130" "$LIM" && ok "a stricter limit (ceiling +300) needs no risk flag, the other is kept" || { bad "ceiling 300: exit $rc"; cat "$TMP/sl"; }
"$BIN" --set-limit power-limit=400 >"$TMP/sl" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "power limit has no setting" "$TMP/sl" && ok "--set-limit power-limit=...: there is no such limit (never above the card's maximum)" || bad "power limit setting: exit $rc"
"$BIN" --set-limit voltage-floor=-600 --i-accept-the-risk >/dev/null 2>&1; [ $? = 2 ] && ok "voltage-floor=-600: out of bounds (-500 .. 0)" || bad "floor -600"
"$BIN" --set-limit voltage-floor=10 >/dev/null 2>&1; [ $? = 2 ] && ok "voltage-floor=+10: refused (a floor above 0 would allow an overvolt)" || bad "floor +10"
"$BIN" --limits >"$TMP/li"; grep -q "voltage-floor *-130 mV *(file)" "$TMP/li" && grep -q "sclk-ceiling *+300 MHz *(file)" "$TMP/li" && ok "--limits shows both, from the file" || { bad "--limits"; cat "$TMP/li"; }
ask '{"method":"gpu_capabilities","pci":"0000:03:00.0"}' >"$TMP/c.json"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["limits"]["voltage_floor_mv"] == -130 and d["result"]["gpus"][0]["limits"]["voltage_floor_source"] == "file" and d["result"]["gpus"][0]["limits"]["sclk_ceiling_mhz"] == 300 and d["result"]["gpus"][0]["limits"]["sclk_suggested_cap_mhz"] == 300' "the running service uses the new file at once (the suggested cap follows a lower ceiling)"
js "$TMP/c.json" 'd["result"]["gpus"][0]["limits"]["suggested_floor_mv"] == -130' && grep -q "suggested floor *-130 mV *(the floor)" "$TMP/li" &&
    ok "3.0 follow the moved floor: the service reports the suggested floor -130 mV (the floor moved below -110), and --limits says so" || bad "suggested floor after -130: $(grep 'suggested floor' "$TMP/li")"
for req in '{"method":"set_amd_vddgfx_floor","floor_mv":-200,"accept_risk":true}' '{"method":"set_amd_sclk_ceiling","ceiling_mhz":2000,"accept_risk":true}' '{"method":"set_limit","voltage-floor":-200}'; do
    ask "$req" >"$TMP/a.json"; js "$TMP/a.json" "d['ok'] is False and d['error'].startswith('unknown method')" || bad "a socket request changed a limit: $req"
done
grep -qx "voltage_floor_mv = -130" "$LIM" && ok "Tux Burner's set_amd_vddgfx_floor / set_amd_sclk_ceiling (and any other) are unknown methods: no socket request moves a limit" || bad "limits changed by a request"
chmod 664 "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused bad-limits "writable by root only" "a limits file others may change: every write refused (bad-limits)"
ask '{"method":"gpu_capabilities","pci":"0000:03:00.0"}' >"$TMP/c.json"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["limits"] is None and "root" in d["result"]["gpus"][0]["limits_error"]' "... and gpu_capabilities shows no limits (never a guess), with the reason"
chmod 644 "$LIM"
printf 'voltage_floor_mv = -130\npower_limit_w = 500\n' >| "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused bad-limits "does not know" "a limits file with an unknown name: every write refused"
printf 'voltage_floor_mv = -130mV\n' >| "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused bad-limits "whole number" "a limits file value with a unit: every write refused (Tux Burner fell back to the default)"
printf 'sclk_ceiling_mhz = 9000\n' >| "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused bad-limits "0 to 5000" "a ceiling out of bounds: every write refused"
mv "$LIM" "$LIM.x"; ln -s "$LIM.x" "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
refused bad-limits "symbolic link" "a limits file that is a symbolic link: every write refused"
rm -f "$LIM" "$LIM.x"
"$BIN" --set-limit voltage-floor=default >/dev/null 2>&1 && [ ! -e "$LIM" ] && ok "--set-limit voltage-floor=default with no other change: the file is removed (defaults)" || bad "set-limit default"
if [ -n "$REL" ] && [ "$(id -u)" != 0 ]; then
    "$REL" --set-limit voltage-floor=-90 >"$TMP/r" 2>&1; rc=$?
    [ $rc = 2 ] && grep -q "must run as root" "$TMP/r" && ok "the release build's --set-limit as a normal user: refused before anything" || bad "release --set-limit: exit $rc"
fi

echo "== row: inside the driver's own range (OD_RANGE, power1_cap_min / _max)"; row 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-250';   refused out-of-range "(-200 .. +0 mV)" "voltage offset -250 mV (range -200 .. 0): refused"
w gpu_apply_clock_offsets '"sclk_offset_mhz":1001,"past_suggested_cap":true'; refused out-of-range "-500 .. +1000" "core clock +1001 MHz (range -500 .. +1000): refused"
w gpu_apply_clock_offsets '"sclk_offset_mhz":-501';     refused out-of-range "-500" "core clock -501 MHz: refused"
w gpu_apply_memory_clock '"mclk_max_mhz":96';           refused out-of-range "97 .. 1500" "memory clock 96 MHz: refused"
w gpu_apply_power_limit '"power_limit_w":211';          refused out-of-range "212 .. 374" "power limit 211 W (range 212 .. 374): refused"
w gpu_apply_power_limit '"power_limit_w":375,"above_factory_power":true'; refused out-of-range "allows no more" "power limit 375 W, one above the card's maximum, even confirmed: refused"
w gpu_apply_settings '"voltage_offset_mv":-50,"power_limit_w":400,"above_factory_power":true'; refused out-of-range "374" "several values, one out of range: the whole request refused, nothing written"
mv "$H0/power1_cap_max" "$H0/x"; w gpu_apply_power_limit '"power_limit_w":300'; refused no-range "power1_cap_max" "no power1_cap_max: refused (fail closed; Tux Burner skipped the check)"; mv "$H0/x" "$H0/power1_cap_max"
mv "$H0/power1_cap_default" "$H0/x"; w gpu_apply_power_limit '"power_limit_w":300'; refused no-range "power1_cap_default" "no factory power limit: refused (cannot tell above / below factory)"; mv "$H0/x" "$H0/power1_cap_default"
sed -i '/^VDDGFX_OFFSET:/d' "$D0/pp_od_clk_voltage"; w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused no-range "voltage offset range" "no VDDGFX range in OD_RANGE: refused"; fixture
fixture -100

echo "== row: the undervolt floor (default -110 mV; the limits file can move it)"; row 2
w gpu_apply_voltage_offset '"voltage_offset_mv":-111'; refused below-floor "-110 mV, the default" "-111 mV: below the -110 mV floor, refused, with the command to move the floor"
w gpu_apply_voltage_offset '"voltage_offset_mv":-200'; refused below-floor "--i-accept-the-risk" "-200 mV (inside the driver's range): refused by the floor"
w gpu_apply_voltage_offset '"voltage_offset_mv":-111,"override_lact":true'; refused below-floor "floor" "override_lact does not open the floor"
w gpu_apply_voltage_offset '"voltage_offset_mv":-110'; wrote "vo -110|s 300|m 1 1375|c" "-110 mV exactly: written (vo -110, c)"
[ "$(vo)" = "-110mV" ] && ok "... and the card reads -110 mV" || bad "card reads $(vo)"
printf 'voltage_floor_mv = -130\n' >| "$LIM"; chmod 644 "$LIM"; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-125'; wrote "vo -125|s 300|m 1 1375|c" "limits file floor -130: -125 mV written"
: >"$LOG"; w gpu_apply_voltage_offset '"voltage_offset_mv":-131'; refused below-floor "set in /etc/srs-burner/limits.conf" "-131 mV: refused, the floor named as set in the limits file"
printf 'voltage_floor_mv = -90\n' >| "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'; refused below-floor "-90" "a stricter floor (-90): -100 mV refused"
rm -f "$LIM"; fixture

echo "== row: no positive voltage offset (not changeable)"; row 3
sed -i 's/^VDDGFX_OFFSET:.*/VDDGFX_OFFSET:    -200mv          50mv/' "$D0/pp_od_clk_voltage"
w gpu_apply_voltage_offset '"voltage_offset_mv":10'; refused overvolt "overvolt" "+10 mV on a card whose driver would allow +50: refused (overvolt)"
printf 'voltage_floor_mv = 0\n' >| "$LIM"; chmod 644 "$LIM"
w gpu_apply_voltage_offset '"voltage_offset_mv":1'; refused overvolt "overvolt" "+1 mV with the floor at 0: still refused"
rm -f "$LIM"; fixture

echo "== row: the core clock ceiling (default +1000 MHz) and the suggested cap (+500 MHz)"; row 4; row 15
fixture -100   # a voltage offset inside the limits: LACT's -121 mV would refuse every clock-only commit (see "the whole table")
w gpu_apply_clock_offsets '"sclk_offset_mhz":501'; refused needs-confirmation "past_suggested_cap" "+501 MHz without \"past_suggested_cap\": refused (a client that forgot to ask)"
w gpu_apply_clock_offsets '"sclk_offset_mhz":501,"past_suggested_cap":false'; refused needs-confirmation "suggested" "past_suggested_cap false: refused"
w gpu_apply_clock_offsets '"sclk_offset_mhz":501,"past_suggested_cap":null'; refused bad-request "true or false" "past_suggested_cap null: a request error, not \"no\" silently"
w gpu_apply_clock_offsets '"sclk_offset_mhz":500'; wrote "s 500|vo -100|m 1 1375|c" "+500 MHz (the suggested cap itself): written without the flag"
: >"$LOG"; w gpu_apply_clock_offsets '"sclk_offset_mhz":1000,"past_suggested_cap":true'; wrote "s 1000|vo -100|m 1 1375|c" "+1000 MHz with the flag: written (the ceiling itself)"
fixture -100
printf 'sclk_ceiling_mhz = 300\n' >| "$LIM"; chmod 644 "$LIM"
w gpu_apply_clock_offsets '"sclk_offset_mhz":350,"past_suggested_cap":true'; refused above-ceiling "+300 MHz" "limits file ceiling +300: +350 MHz refused even with the confirmation"
w gpu_apply_clock_offsets '"sclk_offset_mhz":-200'; wrote "s -200|vo -100|m 1 1375|c" "a negative offset is never limited by the ceiling: -200 MHz written"
rm -f "$LIM"; fixture
w gpu_apply_clock_offsets '"sclk_offset_mhz":"300"'; refused bad-request "whole number" "the clock as a string: refused"
w gpu_apply_clock_offsets '"sclk_offset_mhz":3e2'; refused bad-request "whole number" "the clock as 3e2: refused"
w gpu_apply_clock_offsets '"sclk_offset_mhz":300.0'; refused bad-request "whole number" "the clock as 300.0: refused"
w gpu_apply_clock_offsets '"gpc_clk_vf_offset_mhz":300'; refused bad-request "unknown request field" "Tux Burner's gpc_clk_vf_offset_mhz: unknown here"
ask "{\"method\":\"gpu_apply_clock_offsets\",$ID2,\"sclk_offset_mhz\":100}" >"$TMP/a.json"; refused not-supported "RDNA 3" "an RDNA 3 card (highest clock, no offset): refused, not guessed"

echo "== row: the memory clock inside the driver's range; its top is the ceiling; never below the card's lowest"; row 5
fixture -100
w gpu_apply_memory_clock '"mclk_max_mhz":1501'; refused out-of-range "97 .. 1500" "1501 MHz (driver maximum 1500): refused"
w gpu_apply_memory_clock '"mclk_max_mhz":1500'; wrote "m 1 1500|vo -100|s 300|c" "1500 MHz (the driver's maximum): written as m 1 1500, c"
grep -q "^1: 1500MHz" "$D0/pp_od_clk_voltage" && ok "... and the card reads 1500 MHz" || bad "mclk not read back"
fixture -100
w gpu_apply_memory_clock '"mclk_max_mhz":1374'; refused out-of-range "lowest memory clock (1375 MHz" "1374 MHz on the owner's card (OD_MCLK 0: 1375): refused before anything is written"
fixture -100; : >"$LOG"
LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" python3 -I -c 'import os, sys
fd = os.open(sys.argv[1], os.O_WRONLY)
try:
    os.write(fd, b"m 1 1300"); sys.exit(1)
except OSError as e:
    sys.exit(0 if e.errno == 22 else 1)' "$D0/pp_od_clk_voltage" \
    && grep -q "^1: 1300MHz" "$D0/pp_od_clk_voltage" && grep -q "^0: 1375Mhz" "$D0/pp_od_clk_voltage" && [ "$(cmclk)" = 1375 ] \
    && ok "the made-up driver as the kernel: m 1 1300 below the lowest 1375 is refused (EINVAL) AFTER it was assigned: the staged table shows 1: 1300, the committed one 1375" || { bad "fake assign-then-reject"; od; cat "$LOG"; }
fixture -100; start FAKE_SYSFS_FOREIGN="0:m 0 1450" || exit 1
w gpu_apply_memory_clock '"mclk_max_mhz":1400'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'refused \"m 1 1400\"' in d['error'] and 'set back' in d['error'] and 'a refused one' in d['error']" \
    && [ "$(writes)" = "m 1 1400|m 1 1375" ] && grep -q "^1: 1375MHz" "$D0/pp_od_clk_voltage" && [ "$(cmclk)" = 1375 ] \
    && ok "another program stages a lowest memory clock of 1450 first: the driver assigns SRS's 1400 and refuses it; SRS stages the earlier 1375 back (m 1 1400, m 1 1375), nothing committed" || { bad "refused m 1 staged back"; cat "$TMP/a.json"; cat "$LOG"; od; }
start || exit 1
fixture

echo "== row: the LACT gate (LACT forced on in the made-up /proc and /run)"; row 6
lact_on
for spec in 'gpu_apply_voltage_offset|"voltage_offset_mv":-100' 'gpu_apply_clock_offsets|"sclk_offset_mhz":100' 'gpu_apply_memory_clock|"mclk_max_mhz":1400' \
            'gpu_apply_power_limit|"power_limit_w":300' 'gpu_apply_settings|"voltage_offset_mv":-100,"power_limit_w":300' 'gpu_reset_defaults|'; do
    m=${spec%%|*}; f=${spec#*|}
    for sfx in "" '"override_lact":false'; do
        w $m "${f}${f:+${sfx:+,}}${sfx}"
        js "$TMP/a.json" "d['ok'] is False and d['code'] == 'lact-running' and '\"override_lact\": true' in d['error'] and 'Test anyway' in d['error']" || { bad "$m ($sfx) not refused by the LACT gate"; cat "$TMP/a.json"; }
    done
done
[ "$(nwrites)" = 0 ] && ok "LACT running: all six write requests refused without the override (absent or false), nothing written" || { bad "a write while LACT runs"; cat "$LOG"; }
w gpu_apply_voltage_offset '"voltage_offset_mv":-100,"override_lact":null'; refused bad-request "true or false" "override_lact null: a request error (not read as false or true)"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100,"override_lact":1'; refused bad-request "true or false" "override_lact 1: a request error"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100,"override_lact":true'; refused lact-running "switched off" "override_lact true, but the administrator has not allowed it: still refused, says how to allow it"
"$BIN" --set-limit allow-lact-override=1 >"$TMP/sl" 2>&1; rc=$?
[ $rc = 1 ] && [ ! -e "$LIM" ] && grep -q "TEST ANYWAY" "$TMP/sl" && ok "--set-limit allow-lact-override=1 without --i-accept-the-risk: warning, not changed" || { bad "allow without risk: exit $rc"; cat "$TMP/sl"; }
"$BIN" --set-limit allow-lact-override=1 --i-accept-the-risk >/dev/null 2>&1 && grep -qx "allow_lact_override = 1" "$LIM" && ok "with --i-accept-the-risk: allow_lact_override = 1 in limits.conf" || bad "allow with risk"
w gpu_apply_voltage_offset '"voltage_offset_mv":-150,"override_lact":true'; refused below-floor "floor" "override_lact true (allowed) still meets the floor"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100,"override_lact":true'; wrote "vo -100|s 300|m 1 1375|c" "override_lact true, allowed by the administrator: the test write goes through (vo -100, c)"
js "$TMP/a.json" "d['result']['lact_running'] is True and d['result']['override_lact'] is True" && ok "... and the answer says it was written while LACT runs" || bad "answer lacks lact_running"
grep -q "while LACT runs (override_lact)" "$TMP/daemon.log" && ok "... and the service's log says so" || bad "no log line for the override"
ask "{\"method\":\"gpu_apply_fan_curve\",$ID0,\"fan_curve\":\"35:30,47:34,60:58,72:81,85:100\",\"fan_full_c\":85,\"override_lact\":true}" >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is False and 'unknown request field: override_lact' in d['error']" && ok "a fan-curve write with override_lact: refused (the fan takes no \"test anyway\"; tests/burner-fan-test.sh)" || bad "fan curve"
ask "{\"method\":\"gpu_apply_fan_curve\",$ID0,\"fan_curve\":\"35:30,47:34,60:58,72:81,85:100\",\"fan_full_c\":85}" >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'lact-fan'" && ok "  ... and without it while LACT runs, even though the administrator allows tests: refused (lact-fan)" || { bad "fan curve lact"; cat "$TMP/a.json"; }
rm -f "$R/proc/4242/comm"; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'; refused lact-running "LACT is running" "LACT's socket alone (no lact process found) is enough to close the gate"
"$BIN" --set-limit allow-lact-override=default >/dev/null 2>&1 && [ ! -e "$LIM" ] && ok "allow-lact-override=default: back to not allowed (file removed)" || bad "allow default"
fixture
printf 'corectrl_helper\n' >"$R/proc/4242/comm"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'; refused other-service "CoreCtrl" "CoreCtrl's helper running: every change refused"
fixture

echo "== row: the card's identity (PCI address AND ids, compared before writing)"; row 7
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7551\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused wrong-card "7551" "the right PCI address, another device id: refused (wrong-card)"
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8812\",\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused wrong-card "8812" "another board (subsystem id): refused"
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:0b:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused wrong-card "744c" "card0's ids sent to another card's address: refused"
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:7f:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused no-card "0000:7f:00.0" "an address with no card: refused (no-card)"
ask '{"method":"gpu_apply_voltage_offset","pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","voltage_offset_mv":-100}' >"$TMP/a.json"
refused bad-request "subsystem_device_id is required" "one id missing: refused by name"
ask '{"method":"gpu_apply_voltage_offset","gpu_index":0,"voltage_offset_mv":-100}' >"$TMP/a.json"
refused bad-request "unknown request field: gpu_index" "Tux Burner's gpu_index: unknown (a card is named by address and ids)"
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:01:00.0\",\"vendor_id\":\"0x10de\",\"device_id\":\"0x2684\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused not-supported "no single voltage offset" "the NVIDIA card, correctly named: a voltage offset refused (NVIDIA has none; tests/burnerd-nvidia-test.sh)"
ask "{\"method\":\"gpu_apply_voltage_offset\",$ID0,\"voltage_offset_mv\":-100,\"path\":\"/sys/kernel/x\"}" >"$TMP/a.json"
refused bad-request "unknown request field: path" "a request cannot carry a path"

echo "== row: read back, and what reached the card (the driver shows its STAGED table; only the commit counts)"; row 8
fixture -50; start FAKE_SYSFS_FAULT=reject-commit || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'may have reached the card' in d['error'] and 'did not fully work' in d['error']" && [ "$(writes)" = "vo -100|s 300|m 1 1375|c|m 1 1375|s 300|vo -50|c" ] && [ "$(vo)" = "-50mV" ] && [ "$(cvo)" = "-50mV" ] \
    && ok "the driver refuses the commit after it was handed over (RTM review M29): handled as committed - -50 mV is staged AND committed again (vo -100 with the other lines, c, vo -50 with the other lines, c), the answer says the commit may have reached the card and that the put-back failed too" || { bad "rejected commit"; cat "$TMP/a.json"; cat "$LOG"; }
grep -q "FAILED" "$TMP/daemon.log" && ok "... and the service's log has the failure" || bad "no FAILED log line"
fixture; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and 'may have reached the card' in d['error'] and 'Not put back, because SRS never writes a value outside its limits' in d['error']" && [ "$(writes)" = "vo -100|s 300|m 1 1375|c|m 1 1375|s 300|vo -100|c" ] && [ "$(cvo)" = "-121mV" ] \
    && ok "LACT's -121 mV (below this test's floor) shown before: the failed commit may have reached the card, and -121 mV is NOT written back (SRS never writes a value outside its limits; the other lines are put back with -100 mV staged again as it is) - said" || { bad "stage back -121"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=commit-then-fails-once || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'may have reached the card' in d['error'] and 'The earlier values were put back (staged, committed and read back)' in d['error']" && [ "$(writes)" = "vo -100|s 300|m 1 1375|c|m 1 1375|s 300|vo -50|c" ] && [ "$(cvo)" = "-50mV" ] \
    && ok "RTM review M29: the commit REACHES the card and the driver still reports an error (amdgpu uploads first): -50 mV is put back with a commit and read back - the card does not stay on -100 mV" || { bad "M29 commit then error: $(writes) committed $(cvo)"; cat "$TMP/a.json"; }
ask "{\"method\":\"gpu_capabilities\"}" >"$TMP/c.json"
js "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"]["voltage_offset_mv"] == -50' && ok "  ... \"how it was\" (-50 mV) is kept: the change may have reached the card" || { bad "  ... M29 note"; cat "$TMP/c.json"; }
fixture; start FAKE_SYSFS_FAULT=reject-sclk || exit 1
w gpu_apply_settings '"mclk_max_mhz":1400,"sclk_offset_mhz":200,"voltage_offset_mv":-50'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'the driver refused \"s 200\"' in d['error']" && [ "$(writes)" = "m 1 1400|s 200|m 1 1375" ] && grep -q "^1: 1375MHz" "$D0/pp_od_clk_voltage" \
    && ok "a staging line fails mid-plan (s): nothing committed, the memory clock already staged is set back (m 1 1400, s 200 refused, m 1 1375)" || { bad "mid-plan stage failure"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=reject-commit,suspend-after-4 || exit 1   # (the 4th write is the commit: vo, s, m staged again, c)
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and 'may have reached the card' in d['error'] and 'were NOT put back' in d['error'] and 'is asleep' in d['error'] and 'outside the limits' not in d['error']" && [ "$(writes)" = "vo -100|s 300|m 1 1375|c" ] && [ "$(cvo)" = "-50mV" ] \
    && ok "the commit fails and the card then goes to sleep: nothing is written to it any more, and the answer says the change may have reached the card and was not put back" || { bad "stage-back impossible"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -100; start FAKE_SYSFS_FAULT=suspend-after-1 || exit 1
w gpu_apply_settings '"mclk_max_mhz":1400,"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and 'going to sleep' in d['error']" && [ "$(writes)" = "m 1 1400" ] && ok "the sleep state is checked before every write: the card goes to sleep after the first one, nothing more is written" || { bad "sleep re-check"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -100; start FAKE_SYSFS_FAULT=change-id-after-1 || exit 1
w gpu_apply_settings '"mclk_max_mhz":1400,"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and 'no longer reads as the card the request names' in d['error']" && [ "$(writes)" = "m 1 1400|s 200|vo -100|m 1 1375|s 300" ] \
    && ok "the ids are read again (through the card's held-open folder) right before the commit: another card there = no commit, staged values set back" || { bad "id re-check"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=ignore-cap || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'read-back' and 'power limit reads 374 W (written: 250 W)' in d['error']" && [ "$(writes)" = "vo -50|s 300|m 1 1375|250000000|c|m 1 1375|s 300|vo -50|c" ] && [ "$(cap)" = 374000000 ] && [ "$(cvo)" = "-50mV" ] \
    && ok "a power limit the driver does not keep: read-back error; it still reads 374 W, so no power limit is written back (4.2.1: the values staged again, the limit, the commit; then the earlier values committed again)" || { bad "power read-back"; cat "$TMP/a.json"; cat "$LOG"; }
fixture; start FAKE_SYSFS_FAULT=reject-cap || exit 1
w gpu_apply_settings '"voltage_offset_mv":-100,"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and 'Not put back, because SRS never writes a value outside its limits' in d['error'] and 'below the undervolt floor' in d['error']" && [ "$(writes)" = "vo -100|s 300|m 1 1375|250000000|m 1 1375|s 300|vo -100|c" ] && [ "$(cvo)" = "-100mV" ] \
    && ok "4.2.1: the power limit (written before the commit) fails, handled as committed: the earlier -121 mV (LACT's, below SRS's floor) is NOT written back, and the answer says so" || { bad "restore below the floor"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=reject-cap || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'still reads 374 W, as before' in d['error']" && [ "$(writes)" = "vo -50|s 300|m 1 1375|250000000" ] && [ "$(cap)" = 374000000 ] && [ "$(cvo)" = "-50mV" ] \
    && ok "a power limit alone, refused (the limit did not move; 4.2.1: the card's own values staged again before it): read again, it still reads 374 W, nothing written back, and the answer says so" || { bad "power alone refused"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=reject-cap,suspend-after-4 || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and 'cannot be read again, so SRS cannot say what the card runs now (it was 374 W before)' in d['error'] and 'runs what it ran before' not in d['error']" && [ "$(writes)" = "vo -50|s 300|m 1 1375|250000000" ] \
    && ok "... and when the card cannot be read after the refusal (it went to sleep): the answer says so, never 'runs what it ran before', nothing written back" || { bad "power refused, unreadable"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=cap-moves-then-fails-once || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'moved the power limit anyway: it read 304 W afterwards (it was 374 W)' in d['error'] and 'wrote the earlier 374 W back, and it reads 373 W again' in d['error']" \
    && [ "$(writes)" = "vo -50|s 300|m 1 1375|250000000|374000000" ] && [ "$(cap)" = 373000000 ] \
    && ok "a refused power limit that moved anyway (the driver sets the firmware's limit, 304 W, before the step that fails): read again, the earlier 374 W written back (it reads 373 W: whole percent)" || { bad "power moved, restored"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FAULT=cap-moves-then-fails || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and 'Writing the earlier 374 W back failed too' in d['error'] and 'now reads 304 W' in d['error'] and 'runs what it ran before' not in d['error']" \
    && [ "$(writes)" = "vo -50|s 300|m 1 1375|250000000|374000000" ] && [ "$(cap)" = 304000000 ] \
    && ok "... and when that write-back fails too: the answer says the card now reads 304 W (never 'runs what it ran before')" || { bad "power moved, not restored"; cat "$TMP/a.json"; cat "$LOG"; }
fixture; start FAKE_SYSFS_FAULT=commit-resets-cap || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
wrote "vo -100|s 300|m 1 1375|c|m 1 1375|s 300|vo -100|374000000|c|374000000" "a commit that resets the power limit (SMU 14): 4.2.1 first the repair that keeps the undervolt (the values staged again, the earlier 374 W, one more commit); this fault resets the limit at EVERY commit, so then the earlier 374 W alone"
js "$TMP/a.json" "'could only write the earlier limit again after it' in d['result']['note'] and '7.3.9' in d['result']['note']" && ok "... and the answer says the limit could only be written after the commit, which older kernels can drop the undervolt on" || { bad "cap repair note"; cat "$TMP/a.json"; }
[ "$(cap)" = 373000000 ] && ok "... and the card reads 373 W: above factory the driver keeps whole percent (304 W x 123 %), accepted as taken" || bad "cap reads $(cap)"
fixture; start FAKE_SYSFS_FAULT=commit-resets-cap,reject-cap || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and 'writing it back failed' in d['error']" && ok "... and when that write-back fails: an error, never ignored (Tux Burner only logged it)" || { bad "failed cap write-back"; cat "$TMP/a.json"; }
# RTM fix F1 M1: a commit that reached the card and was answered with an error (M29) AND moved the power limit (SMU 14): the
# put-back must bring the power limit back too, and "put back" is said only when it reads as before
fixture -50; printf '250000000\n' >"$H0/power1_cap"; start FAKE_SYSFS_FAULT=commit-then-fails-once,commit-resets-cap || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
js "$TMP/a.json" "d['ok'] is False and 'The earlier values were put back (staged, committed and read back)' in d['error'] and 'SRS wrote the earlier 250 W back' in d['error']" \
    && [ "$(writes)" = "vo -100|s 300|m 1 1375|c|m 1 1375|s 300|vo -50|c|250000000" ] && [ "$(cap)" = 250000000 ] && [ "$(cvo)" = "-50mV" ] \
    && ok "RTM fix F1 M1: M29 commit error + the commit moved the power limit 250 -> 304 W: -50 mV put back AND 250 W written back (vo -100, c, vo -50, c, 250 W); said" || { bad "F1 M1: $(writes) cap $(cap)"; cat "$TMP/a.json"; }
# RTM fix p1-F24: a voltage-only commit that moved the power limit, whose write-back fails: never "The earlier values were put back"
fixture -100; printf '290000000\n' >"$H0/power1_cap"; start FAKE_SYSFS_FAULT=commit-resets-cap,reject-cap || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-60'
js "$TMP/a.json" "d['ok'] is False and 'The earlier values were put back' not in d['error'] and 'power limit was NOT put back' in d['error'] and 'runs at 304 W now' in d['error'] and 'Another program' not in d['error']" \
    && [ "$(writes)" = "vo -60|s 300|m 1 1375|c|290000000|m 1 1375|s 300|vo -100|c|290000000" ] && [ "$(cvo)" = "-100mV" ] \
    && ok "RTM fix p1-F24: -100 mV put back, but the power limit stays at 304 W (its write-back fails twice, after the commit and after the put-back; 4.2.1: 290 W is below factory, so the limit alone - no repair commit): 'NOT put back' named, never 'The earlier values were put back', no 'another program'" || { bad "p1-F24: $(writes) cap $(cap)"; cat "$TMP/a.json"; }
# 4.2.1 (drm/amd 5935): the OverDrive upload of Linux before 7.3.9 / 7.4-rc1 (fake_sysfs.c, old-od-mask): a power-limit write
# above factory sends the STAGED table with the pending feature bits, and every feature whose bit is clear goes back to factory,
# so a power limit written after "vo", "c" silently drops the undervolt while the file still shows it. The fake first, then SRS.
echo "== drm/amd 5935: the power limit before the commit (the old kernel's OverDrive upload, made up)"
fixture -50
oldw() { env LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/old.log" FAKE_SYSFS_FAULT=old-od-mask python3 -I -c '
import os, sys
for a in sys.argv[1:]:
    p, t = a.split("=", 1)
    fd = os.open(p, os.O_WRONLY); os.write(fd, t.encode()); os.close(fd)' "$@"; }
oldw "$D0/pp_od_clk_voltage=vo -80" "$D0/pp_od_clk_voltage=c" "$H0/power1_cap=374000000"
[ "$(vo)" = "-80mV" ] && [ "$(cvo)" = "0mV" ] \
    && ok "the made-up old kernel shows the bug: vo -80, c, then the power limit - the file shows -80 mV, the card runs 0 mV" || bad "old-od-mask model (old order): file $(vo), card $(cvo)"
fixture -50
oldw "$D0/pp_od_clk_voltage=vo -80" "$H0/power1_cap=374000000" "$D0/pp_od_clk_voltage=c"
[ "$(cvo)" = "-80mV" ] && ok "... and in SRS's order (vo -80, the power limit, c) the card keeps -80 mV" || bad "old-od-mask model (new order): card $(cvo)"
fixture -50; start FAKE_SYSFS_FAULT=old-od-mask || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-80'
js "$TMP/a.json" "d['ok'] is True and 'staged the values again' in d['result']['note']" && [ "$(writes)" = "vo -80|s 300|m 1 1375|c|m 1 1375|s 300|vo -80|374000000|c" ] \
    && [ "$(cvo)" = "-80mV" ] && [ "$(csclk)" = "300Mhz" ] && [ "$(cap)" = 373000000 ] \
    && ok "old kernel, a voltage change on a card above its factory limit: the commit puts the limit back to factory, SRS stages the values again, writes 374 W and commits once more - the card runs -80 mV, +300 MHz, 373 W" || { bad "old kernel vo: $(writes) card $(cvo) $(csclk) cap $(cap)"; cat "$TMP/a.json"; }
fixture -50; start FAKE_SYSFS_FAULT=old-od-mask || exit 1
w gpu_apply_power_limit '"power_limit_w":300'
js "$TMP/a.json" "d['ok'] is True" && [ "$(writes)" = "vo -50|s 300|m 1 1375|300000000|c" ] && [ "$(cvo)" = "-50mV" ] && [ "$(csclk)" = "300Mhz" ] && [ "$(cap)" = 300000000 ] \
    && ok "old kernel, a power limit alone (374 -> 300 W) on an undervolted card: the re-commit keeps -50 mV and +300 MHz" || { bad "old kernel power: $(writes) card $(cvo) $(csclk) cap $(cap)"; cat "$TMP/a.json"; }
fixture -50; start FAKE_SYSFS_FAULT=old-od-mask || exit 1
w gpu_apply_settings '"voltage_offset_mv":-90,"power_limit_w":330,"above_factory_power":true'
js "$TMP/a.json" "d['ok'] is True" && [ "$(writes)" = "vo -90|s 300|m 1 1375|330000000|c" ] && [ "$(cvo)" = "-90mV" ] && [ "$(cap)" = 328000000 ] \
    && ok "old kernel, a voltage and a power limit in one request: lines, the power limit, then the commit - the card runs -90 mV at 328 W" || { bad "old kernel both: $(writes) card $(cvo) cap $(cap)"; cat "$TMP/a.json"; }
fixture -50; start FAKE_SYSFS_FAULT=old-od-mask || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is True" && [ "$(cvo)" = "-50mV" ] && [ "$(csclk)" = "200Mhz" ] && [ "$(cap)" = 373000000 ] \
    && ok "old kernel, a clock change on a card above its factory limit: the card keeps -50 mV and gets its limit back (373 W)" || { bad "old kernel clock: $(writes) card $(cvo) $(csclk) cap $(cap)"; cat "$TMP/a.json"; }
# Fable review of 4.2.1, finding 1: the old kernel's upload also serves the commit, so a change WITHOUT a power limit - with
# the limit at or below factory (304 W), where no power-limit repair runs - must stage the card's other lines again too, else
# they go back to factory while the file still shows them. What the card runs (the fake's committed table) is checked, never
# the file. Each case also runs on the 7.4 model (no fault): the same writes, the same card.
echo "== Fable finding 1: the old kernel's upload at the factory power limit (304 W): every commit carries every line"
fixture304() { fixture "$1"; sed -i "/^OD_SCLK_OFFSET:/{n;s/.*/$2Mhz/}; s/^1: 1375MHz$/1: $3MHz/" "$D0/pp_od_clk_voltage"; printf '304000000\n' >"$H0/power1_cap"; }
card() { echo "$(cvo) $(csclk) $(cmclk) $(cap)"; }
for F in old-od-mask ""; do
    k=${F:-7.4 model}
    oldok() {   # (the "was:" part - what the card ran before the fix - only on the old kernel's model)
        local m=$3; [ -z "$F" ] && m=${m% (was: *}
        js "$TMP/a.json" "d['ok'] is True" && [ "$(writes)" = "$1" ] && [ "$(card)" = "$2" ] && ok "$k: $m" || { bad "$k: $m (writes $(writes); card $(card))"; head -c 600 "$TMP/a.json"; echo; }; }
    fixture304 -50 300 1375; start ${F:+FAKE_SYSFS_FAULT=$F} || exit 1
    w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
    oldok "s 200|vo -50|m 1 1375|c" "-50mV 200Mhz 1375 304000000" "a clock change alone (s 200): -50 mV and 1375 MHz staged again, the card keeps them (was: 0 mV, 1258 MHz)"
    js "$TMP/a.json" "'staged again as they are before the commit, so the card keeps its other values' in d['result']['note'] and 'undervolt' not in d['result']['note']" \
        && ok "$k: ... the note says the other values were staged again so the card keeps them (no word of an undervolt)" || { bad "$k: clock-only note"; cat "$TMP/a.json"; }
    : >"$LOG"; w gpu_apply_memory_clock '"mclk_max_mhz":1400'
    oldok "m 1 1400|vo -50|s 200|c" "-50mV 200Mhz 1400 304000000" "... then a memory clock change alone (m 1 1400): the card keeps -50 mV and +200 MHz (the review's two-request case) (was: 0 mV, 0 MHz)"
    fixture304 -50 300 1375; start ${F:+FAKE_SYSFS_FAULT=$F} || exit 1
    w gpu_apply_voltage_offset '"voltage_offset_mv":-80'
    oldok "vo -80|s 300|m 1 1375|c" "-80mV 300Mhz 1375 304000000" "a voltage change alone (vo -80), as Find a safe undervolt's steps: +300 MHz and 1375 MHz kept (was: 0 MHz, 1258 MHz)"
    fixture304 -50 300 1375; start ${F:+FAKE_SYSFS_FAULT=$F} || exit 1
    w gpu_apply_memory_clock '"mclk_max_mhz":1400'
    oldok "m 1 1400|vo -50|s 300|c" "-50mV 300Mhz 1400 304000000" "a memory clock change alone (m 1 1400): -50 mV and +300 MHz kept (was: 0 mV, 0 MHz)"
    fixture304 0 0 1400; start ${F:+FAKE_SYSFS_FAULT=$F} || exit 1
    w gpu_apply_power_limit '"power_limit_w":374,"above_factory_power":true'
    oldok "vo 0|s 0|m 1 1400|374000000|c" "0mV 0Mhz 1400 373000000" "a power limit alone above factory (304 -> 374 W) on a card with only a memory clock set (1400 MHz): the lines staged again, the limit, a commit - the card keeps 1400 MHz (was: 1258 MHz)"
    js "$TMP/a.json" "d['result']['after']['mclk_max_mhz'] == 1400 and 'power limit written before the commit, so the card keeps its other values' in d['result']['note']" \
        && ok "$k: ... the answer reads 1400 MHz back and the note says why the lines were staged again" || { bad "$k: power-only note"; cat "$TMP/a.json"; }
    fixture304 0 0 1400; start ${F:+FAKE_SYSFS_FAULT=$F} || exit 1
    w gpu_apply_power_limit '"power_limit_w":280'
    oldok "vo 0|s 0|m 1 1400|280000000|c" "0mV 0Mhz 1400 280000000" "a power limit alone below factory (304 -> 280 W) with 1400 MHz: the same re-commit, 1400 MHz kept"
    fixture304 -50 300 1375; start FAKE_SYSFS_FAULT=${F:+$F,}commit-then-fails-once || exit 1
    w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
    js "$TMP/a.json" "d['ok'] is False and 'The earlier values were put back (staged, committed and read back)' in d['error']" \
        && [ "$(writes)" = "s 200|vo -50|m 1 1375|c|m 1 1375|s 300|vo -50|c" ] && [ "$(card)" = "-50mV 300Mhz 1375 304000000" ] \
        && ok "$k: a commit that reached the card and was answered with an error (M29): the put-back stages every line too - the card runs -50 mV, +300 MHz, 1375 MHz again" \
        || { bad "$k: put-back at 304 W (writes $(writes); card $(card))"; cat "$TMP/a.json"; }
done
fixture -50; start FAKE_SYSFS_FOREIGN="3:vo -150" || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'the voltage offset reads -150 mV, SRS staged -50 mV' in d['error'] and 'replaced what another program had staged there meanwhile (voltage offset -150 mV)' in d['error']" \
    && [ "$(writes)" = "s 200|vo -50|m 1 1375|s 300|vo -50" ] && [ "$(cvo)" = "-50mV" ] && [ "$(csclk)" = "300Mhz" ] \
    && ok "another program stages -150 mV right after SRS staged its -50 mV again: caught before the commit, nothing committed, both lines set back (and the answer says -150 mV was replaced)" || { bad "foreign after the line staged again"; cat "$TMP/a.json"; cat "$LOG"; }
fixture; start FAKE_SYSFS_FAULT=reject-commit || exit 1
w gpu_reset_defaults
js "$TMP/a.json" "d['ok'] is False and 'is not undone' in d['error'] and 'may or may not have reached the card' in d['error']" && [ "$(writes)" = "r" ] \
    && ok "back to factory fails at r: it is not undone (no tuned values written back), the answer says what the file shows" || { bad "failed reset"; cat "$TMP/a.json"; cat "$LOG"; }
# RTM review L41: an RDNA 3 card has no core clock offset (and here no power limit): "the card's file now shows" leaves out
# what the card does not report, never -2147483648
ask "{\"method\":\"gpu_reset_defaults\",$ID2}" >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is False and 'file now shows: voltage offset' in d['error'] and 'core clock offset' not in d['error'] and '2147483648' not in d['error']" \
    && ok "RTM review L41: back to factory fails on the RDNA 3 card: the file's values without the ones it does not report (no -2147483648)" || { bad "L41 values text"; cat "$TMP/a.json"; }
# RTM review L91: back to factory without a power write (the factory value outside min .. max): no power write-back after its commit
fixture; printf '380000000\n' >"$H0/power1_cap_default"; start FAKE_SYSFS_FAULT=commit-resets-cap || exit 1
w gpu_reset_defaults
js "$TMP/a.json" "d['ok'] is True and 'the reset moved the power limit from 374 W to 380 W' in d['result']['note']" && [ "$(writes)" = "r|c" ] \
    && ok "back to factory whose factory power limit is outside the range: the limit the reset set (380 W) is not overwritten with the earlier 374 W, and the note says it moved" || { bad "L91: $(writes)"; cat "$TMP/a.json"; }
fixture; start FAKE_SYSFS_FAULT=reject-cap || exit 1
w gpu_reset_defaults
js "$TMP/a.json" "d['ok'] is False and 'is not undone' in d['error']" && [ "$(writes)" = "r|c|304000000" ] && [ "$(cvo)" = "0mV" ] \
    && ok "back to factory: the power limit fails after the reset: the reset stays (0 mV), nothing tuned is written back" || { bad "failed reset power"; cat "$TMP/a.json"; cat "$LOG"; }
fixture; start || exit 1

echo "== row: the write order (memory clock, core clock, voltage, commit, power limit last)"; row 9
w gpu_apply_settings '"power_limit_w":330,"voltage_offset_mv":-50,"sclk_offset_mhz":200,"mclk_max_mhz":1400,"above_factory_power":true'
wrote "m 1 1400|s 200|vo -50|330000000|c" "four values in one request, given in another order: m 1 1400, s 200, vo -50, then 330 W, then c (4.2.1: the power limit before the commit, drm/amd 5935)"
js "$TMP/a.json" "d['result']['after'] == {'voltage_offset_mv': -50, 'sclk_offset_mhz': 200, 'mclk_max_mhz': 1400, 'power_limit_w': 328} and d['result']['before']['voltage_offset_mv'] == -121" && ok "... all four read back (330 W reads 328 W: the driver's one-percent step above factory, taken); the answer has before and after" || { bad "before/after"; cat "$TMP/a.json"; }
[ "$(cvo)" = "-50mV" ] && ok "... and the committed table holds -50 mV" || bad "committed $(cvo)"
: >"$LOG"; w gpu_apply_settings '"voltage_offset_mv":-50,"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is True and d['result']['changed'] is True" && [ "$(writes)" = "s 200|vo -50|m 1 1400|c" ] && ok "values the file already shows are staged and committed again (the file shows the staged table, not the card)" || { bad "OverDrive values skipped"; cat "$LOG"; }
: >"$LOG"; w gpu_apply_power_limit '"power_limit_w":328,"above_factory_power":true'
js "$TMP/a.json" "d['ok'] is True and d['result']['changed'] is False" && [ "$(nwrites)" = 0 ] && ok "a power limit the card already reads (the firmware's own value): nothing written" || { bad "equal power written"; cat "$LOG"; }
: >"$LOG"; w gpu_apply_power_limit '"power_limit_w":304'
wrote "vo -50|s 200|m 1 1400|304000000|c" "4.2.1: a power limit alone while the card has an undervolt: the card's values staged again, the power limit, a commit (the re-commit that keeps the undervolt on older kernels)"
[ "$(cvo)" = "-50mV" ] && [ "$(csclk)" = "200Mhz" ] && ok "... the card keeps -50 mV and +200 MHz" || bad "re-commit kept $(cvo) $(csclk)"
fixture; w gpu_reset_defaults
wrote "r|c|304000000" "back to factory: r (the driver resets and commits at once; it also resets OverDrive fan settings), c, then the factory power limit (304 W)"
js "$TMP/a.json" "d['result']['after']['voltage_offset_mv'] == 0 and d['result']['after']['sclk_offset_mhz'] == 0 and d['result']['after']['power_limit_w'] == 304" && ok "... and the card reads 0 mV, +0 MHz, 304 W" || { bad "reset read-back"; cat "$TMP/a.json"; }
ask "{\"method\":\"gpu_apply_voltage_offset\",$ID2,\"voltage_offset_mv\":-100}" >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is True" && grep -q "card2/device/pp_od_clk_voltage"$'\t'"vo -100"$'\t'"ok" "$LOG" && ok "the RDNA 3 card: its voltage offset can be changed (its own range -450 .. 0, the same floor)" || { bad "RDNA 3 voltage"; cat "$TMP/a.json"; }
ask "{\"method\":\"gpu_apply_power_limit\",$ID2,\"power_limit_w\":200}" >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'no-range'" && ok "... its power limit (no power1_cap files) is refused" || { bad "RDNA 3 power"; cat "$TMP/a.json"; }

echo "== row: factory power limit: above it the request must say the user confirmed it"
fixture -50
w gpu_apply_power_limit '"power_limit_w":305'; refused needs-confirmation "above_factory_power" "305 W (factory 304) without the confirmation: refused, the damage named"
js "$TMP/a.json" "'power cables and connectors' in d['error'] and 'power supply' in d['error']" && ok "... the refusal names the cables, connectors and power supply" || bad "power refusal text"
w gpu_apply_power_limit '"power_limit_w":305,"above_factory_power":true'; wrote "vo -50|s 300|m 1 1375|305000000|c" "with the confirmation: written (it reads 304 W: one percent step, taken)"
: >"$LOG"; w gpu_apply_power_limit '"power_limit_w":250'; wrote "vo -50|s 300|m 1 1375|250000000|c" "lowering (250 W, below factory): no confirmation needed"
fixture; start || exit 1; w gpu_reset_defaults; : >"$LOG"
w gpu_apply_power_limit '"power_limit_w":250'; wrote "vo 0|s 0|m 1 1258|250000000|c" "a power limit alone on a card with no voltage or clock offset: its lines (and the memory clock) staged again too, the limit, a commit (Fable review finding 1: an old kernel's upload resets the memory clock too)"

echo "== the whole table: a commit sends every value the driver holds, so every value must be inside SRS's limits"; row 1; row 2
fixture   # the owner's card: LACT's -121 mV in the table, below the -110 mV floor
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'; refused foreign-value "voltage offset -121 mV (below SRS's undervolt floor of -110 mV)" "a clock-only change while LACT's -121 mV sits in the table: refused (foreign-value), the value and the rule named, nothing written"
js "$TMP/a.json" "'does not commit it' in d['error'] and 'a power-limit change is refused too' in d['error']" && ok "... the answer says SRS will not commit it, and that a power-limit change is refused too while it is there" || { bad "foreign-value text"; cat "$TMP/a.json"; }
w gpu_apply_memory_clock '"mclk_max_mhz":1400'; refused foreign-value "-121 mV" "a memory clock change: refused the same way"
# RTM review M30 / L46 (the owner's decision of 2026-11-28): a power limit alone is refused too while such a value is in the table - lowering
# from above factory (374 W -> 250 W, factory 304 W) and raising alike; with nothing outside the limits it is written as before
w gpu_apply_power_limit '"power_limit_w":250'; refused foreign-value "power-limit write may also send" "M30: lowering the power limit from above factory (374 -> 250 W) while -121 mV is in the table: refused (foreign-value), nothing written"
js "$TMP/a.json" "'LACT' in d['error'] and 'Go back to factory settings' in d['error']" && ok "  ... the answer names the reason and what to do (fix it in the program that set it, or factory settings)" || { bad "  ... M30 words"; cat "$TMP/a.json"; }
printf '290000000\n' >"$H0/power1_cap"; : >"$LOG"
w gpu_apply_power_limit '"power_limit_w":300'; refused foreign-value "power-limit write may also send" "M30: raising the power limit (290 -> 300 W) while -121 mV is in the table: refused too"
printf '374000000\n' >"$H0/power1_cap"; : >"$LOG"
: >"$LOG"; w gpu_apply_settings '"voltage_offset_mv":-100,"sclk_offset_mhz":200'; wrote "s 200|vo -100|m 1 1375|c" "a request that sets the voltage offset inside the limits too: written (the -121 mV is replaced, not committed)"
fixture -50; : >"$LOG"
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'; wrote "s 200|vo -50|m 1 1375|c" "the voltage offset inside the limits (-50 mV): a clock-only change is written"
js "$TMP/a.json" "d['result']['also_committed'] == {'mclk_min_mhz': 1375} and 'also sent' in d['result']['note'] and 'memory clock (lowest) 1375 MHz' in d['result']['note'] and 'staged again as they are before the commit, so the card keeps its other values' in d['result']['note'] and 'undervolt' not in d['result']['note']" \
    && ok "... and the answer lists what the commit sent along (also_committed: the lowest memory clock 1375 MHz; -50 mV and the highest memory clock are staged again, said in the note - no word of an undervolt)" || { bad "also_committed"; cat "$TMP/a.json"; }
: >"$LOG"; w gpu_apply_power_limit '"power_limit_w":250'; wrote "vo -50|s 200|m 1 1375|250000000|c" "M30: nothing outside the limits in the table: a power limit alone (lowered from above factory, 374 -> 250 W) is written (4.2.1: with the re-commit)"
: >"$LOG"; w gpu_apply_power_limit '"power_limit_w":260'
js "$TMP/a.json" "d['ok'] is True and 'voltage_offset_mv' not in d['result']['also_committed'] and 'staged again' in d['result']['note']" && ok "... the values staged again are the card's own (said in the note, not listed as sent along)" || { bad "also_committed power"; cat "$TMP/a.json"; }
# RTM fix F1 L5 / p1-F11: the OverDrive table cannot be read for a moment (EIO) at ANY of the request's reads - a power limit
# alone is then never written after that failed read (it fails closed, as the fan commit does since L90). Every read is
# tried in turn, so the test does not depend on how many reads the service makes
hit=0 badn=
for N in $(seq 1 14); do
    fixture -50; start FAKE_SYSFS_FAULT=od-read-fails-on-$N || exit 1
    w gpu_apply_power_limit '"power_limit_w":250'
    if grep -q "read-fault" "$LOG"; then
        hit=$((hit + 1))
        # the read right before a power1_cap write must have worked (the re-check right before it is the last read)
        awk -F'\t' '$2 == "(read)" { last = $3 } $1 ~ /power1_cap$/ && last ~ /^read-fault/ { bad = 1 } END { exit !bad }' "$LOG" && badn="$badn $N"
    fi
done
[ "$hit" -ge 3 ] && [ -z "$badn" ] && ok "RTM fix F1 L5: the table unreadable at each of the request's $hit reads in turn: never a power-limit write right after a failed read" \
    || { bad "F1 L5: reads hit $hit, a power write after the failed read at:$badn"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FOREIGN="1:vo -150" || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'voltage offset -150 mV' in d['error'] and 'SRS did not commit' in d['error'] and 'on other lines, or in the fan settings, were left as they are' in d['error'] and 'replaced what another program' not in d['error']" \
    && js "$TMP/a.json" "'right before staging the voltage offset again' in d['error']" \
    && [ "$(writes)" = "s 200|s 300" ] && [ "$(cvo)" = "-50mV" ] && [ "$(csclk)" = "300Mhz" ] && [ "$(vo)" = "-150mV" ] \
    && ok "another program stages -150 mV while SRS writes: SRS reads the table right before it stages the voltage line again (Fable finding 1: else it would overwrite -150 mV unseen), does not commit, stages its own line back (s 200, s 300); the card still runs -50 mV / +300 MHz" || { bad "foreign value at the commit"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; start FAKE_SYSFS_FOREIGN="1:s 250" || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'another program changed the table' in d['error'] and 'replaced what another program had staged there meanwhile (core clock offset +250 MHz)' in d['error']" \
    && [ "$(writes)" = "s 200|vo -50|m 1 1375|s 300" ] && [ "$(csclk)" = "300Mhz" ] && [ "$(sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage")" = "300Mhz" ] \
    && ok "another program changes SRS's own staged line (s 250): not committed, the earlier +300 MHz staged back, and the answer says that replaced the other program's +250 MHz" || { bad "changed own line"; cat "$TMP/a.json"; cat "$LOG"; }

echo "== the OverDrive fan settings: the commit sends them too, SRS never sets them, so they must not change during a change"
fixture -50; fans; start || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'; wrote "s 200|vo -50|m 1 1375|c" "a custom fan curve and minimum fan speed that stay as they are: a clock change is staged and committed"
[ "$(cfan fan_minimum_pwm)" = 25 ] && [ "$(cfan fan_curve)" = "0: 30C 20%" ] && [ "$(csclk)" = "200Mhz" ] && ok "... the card runs +200 MHz, its fan settings committed as they were" || { bad "fan unchanged commit"; cat "$LOG"; }
fixture -50; fans; start FAKE_SYSFS_FOREIGN="1:fan fan_minimum_pwm 40" || exit 1
w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'OverDrive fan settings differ' in d['error'] and 'fan_minimum_pwm (was 25, now 40)' in d['error'] and 'SRS did not commit' in d['error']" \
    && [ "$(writes)" = "s 200|vo -50|m 1 1375|s 300" ] && [ "$(cfan fan_minimum_pwm)" = 25 ] && [ "$(sed -n 2p "$FAN/fan_minimum_pwm")" = 40 ] && [ "$(csclk)" = "300Mhz" ] \
    && ok "another program stages a fan value while SRS writes: no commit (foreign-value, the file named with both values), SRS's line staged back, the fan value not committed (and not touched)" || { bad "foreign fan value"; cat "$TMP/a.json"; cat "$LOG"; }
fixture -50; fans; start FAKE_SYSFS_FOREIGN="1:fan fan_curve 2 65 80" || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-60'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'fan_curve (was 0: 30C 20%' in d['error'] and '2: 65C 80%' in d['error']" && [ "$(writes)" = "vo -60|s 300|m 1 1375|vo -50" ] && [ "$(cfan fan_curve 4)" = "2: 60C 55%" ] \
    && ok "... the same for a fan curve point (fan_curve named, old and new points shown)" || { bad "foreign fan curve"; cat "$TMP/a.json"; cat "$LOG"; }
if [ "$(id -u)" != 0 ]; then
    fixture -50; fans; chmod 000 "$FAN/fan_zero_rpm_enable"; start || exit 1
    w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
    js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'fan_zero_rpm_enable (cannot be read' in d['error']" && [ "$(writes)" = "s 200|vo -50|m 1 1375|s 300" ] && [ "$(csclk)" = "300Mhz" ] \
        && ok "a fan file that cannot be read: SRS cannot tell whether it changed, so it does not commit (fail closed)" || { bad "unreadable fan file"; cat "$TMP/a.json"; cat "$LOG"; }
    chmod 644 "$FAN/fan_zero_rpm_enable"
fi
fixture -50; fans; start || exit 1
w gpu_reset_defaults; wrote "r|c|304000000" "back to factory with a custom fan curve: r puts the factory fan settings in place and commits them (read afresh after r, so c is not refused), then c and the power limit"
[ "$(cfan fan_minimum_pwm)" = 15 ] && [ "$(cfan fan_curve)" = "0: 25C 15%" ] && [ "$(cfan fan_zero_rpm_enable)" = 1 ] && ok "... and the card's fan settings are the factory ones (a file without a factory copy kept)" || { bad "reset fans"; cat "$LOG"; }
fixture -50; fans; start FAKE_SYSFS_FOREIGN="0:fan fan_minimum_pwm 40" || exit 1
w gpu_apply_power_limit '"power_limit_w":250'
js "$TMP/a.json" "d['ok'] is False and 'fan_minimum_pwm' in d['error']" && ! writes | grep -q 250000000 \
    && ok "4.2.1: a power limit (with the re-commit) while another program staged a fan value: not written - on older kernels the power-limit write sends the staged table, so it is checked like a commit" || { bad "power with foreign fan"; cat "$TMP/a.json"; cat "$LOG"; }
[ "$(cfan fan_minimum_pwm)" = 25 ] && ok "... the staged fan value is not committed" || bad "power alone committed fans"
start || exit 1

echo "== row: one writer at a time"; row 10
fixture; start FAKE_SYSFS_DELAY_MS=40 || exit 1
A="{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1400,\"sclk_offset_mhz\":100,\"voltage_offset_mv\":-60}"
B="{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1450,\"sclk_offset_mhz\":200,\"voltage_offset_mv\":-70}"
$CL par "$SOCK" "$A" "$B" "$A" >"$TMP/par"
w1=$(writes)
python3 -I -c 'import sys
seq = sys.argv[1].split("|")
groups = [seq[i:i + 4] for i in range(0, len(seq), 4)]
ok = len(seq) % 4 == 0 and len(seq) >= 8 and all(g[3] == "c" and g[0].startswith("m 1 ") and g[1].startswith("s ") and g[2].startswith("vo ") for g in groups)
sys.exit(0 if ok else 1)' "$w1" && [ "$(grep -c '"ok":true' "$TMP/par")" = 3 ] \
    && ok "three requests at the same moment (writes slowed to 40 ms): each one's writes in one piece, never mixed ($w1)" || { bad "interleaved writes: $w1"; cat "$TMP/par"; }
start || exit 1

echo "== SIGTERM in the middle of a change: the change is finished first"
fixture; start FAKE_SYSFS_DELAY_MS=300 || exit 1
$CL ask "$SOCK" "{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1400,\"sclk_offset_mhz\":100,\"voltage_offset_mv\":-60}" >"$TMP/term.json" 2>&1 &
APID=$!
sleep 0.5
kill -TERM "$DPID"; wait "$DPID" 2>/dev/null; DPID=
wait "$APID" 2>/dev/null
[ "$(writes)" = "m 1 1400|s 100|vo -60|c" ] && [ "$(cvo)" = "-60mV" ] && ok "SIGTERM during the second write: all four writes and the commit happened before the service ended" || { bad "SIGTERM mid-plan: $(writes)"; cat "$TMP/daemon.log"; }
start || exit 1

echo "== SIGHUP in the middle of a change: ignored, the change goes on and the service keeps running (RTM review M28)"
fixture; start FAKE_SYSFS_DELAY_MS=300 || exit 1
$CL ask "$SOCK" "{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1400,\"sclk_offset_mhz\":100,\"voltage_offset_mv\":-60}" >"$TMP/hup.json" 2>&1 &
APID=$!
sleep 0.5
kill -HUP "$DPID"
wait "$APID" 2>/dev/null
sleep 0.2
if kill -0 "$DPID" 2>/dev/null && js "$TMP/hup.json" 'd["ok"] is True' && [ "$(writes)" = "m 1 1400|s 100|vo -60|c" ] && grep -q "SIGHUP: ignored" "$TMP/daemon.log" && $CL ask "$SOCK" '{"method":"status"}' | grep -q '"ok":true'
then ok "SIGHUP during the second write: the change ended as asked, the service still runs and answers (before: SIGHUP ended it at once)"
else bad "SIGHUP mid-plan: $(writes)"; head -c 600 "$TMP/hup.json"; echo; tail -3 "$TMP/daemon.log"; fi
stop; start || exit 1

echo "== another GPU tool that starts in the middle of a change: nothing committed (3.0 phase 11 triple check)"
for tool in lact tux; do
    fixture; start FAKE_SYSFS_DELAY_MS=300 || exit 1
    $CL ask "$SOCK" "{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1400,\"sclk_offset_mhz\":100,\"voltage_offset_mv\":-60}" >"$TMP/mid.json" 2>&1 &
    APID=$!
    sleep 0.45
    if [ $tool = lact ]; then : >"$R/run/lactd.sock"; else : >"$R/run/tux-burnerd.sock"; fi
    wait "$APID" 2>/dev/null
    js "$TMP/mid.json" 'd["ok"] is False and "started during the change" in d["error"] and "Nothing was committed" in d["error"]' && ! writes | tr '|' '\n' | grep -qx c && [ "$(cvo)" = "-121mV" ] \
        && ok "$tool's socket appears while the values are staged: the commit is not written, the card keeps what it ran ($(writes))" || { bad "$tool mid-change: $(writes)"; head -c 800 "$TMP/mid.json"; echo; }
    rm -f "$R/run/lactd.sock" "$R/run/tux-burnerd.sock"
done
start || exit 1

echo "== a sleeping card is never woken to be changed"
fixture; printf 'suspended\n' >"$DRM/card2/device/power/runtime_status"
ask "{\"method\":\"gpu_apply_voltage_offset\",$ID2,\"voltage_offset_mv\":-100}" >"$TMP/a.json"
refused asleep "does not wake" "a change to a card the kernel powered down: refused (asleep), nothing written"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'; wrote "vo -100|s 300|m 1 1375|c" "a change to the awake card beside it goes through (the sleeping one is not read)"
for st in "" error unsupported on; do
    fixture
    if [ -z "$st" ]; then rm -f "$D0/power/runtime_status"; else printf '%s\n' "$st" >"$D0/power/runtime_status"; fi
    w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
    refused asleep "not \"active\"" "runtime_status ${st:-missing (cannot be read)}: the kernel does not say the card is awake, so it counts as asleep: refused, nothing written"
done
fixture

echo "== another GPU service"
fixture; : >"$R/run/tux-burnerd.sock"
w gpu_apply_voltage_offset '"voltage_offset_mv":-100'; refused other-service "tux-burnerd" "Tux Burner's service running: every change refused (two services must not write one card)"
fixture

echo "== rows of later phases: not claimed by this build"
for m in apply_profile stop_profile gpu_apply_vf_offsets; do
    ask "{\"method\":\"$m\"}" >"$TMP/a.json"; js "$TMP/a.json" "d['ok'] is False and d['error'].startswith('unknown method')" || bad "$m is not refused"
done
ask '{"method":"status"}' >"$TMP/s.json"
js "$TMP/s.json" 'all(c in d["result"]["capabilities"] for c in ["nvidia-tuning-v1", "tuning-session-v1", "gpu-reset-events-v1", "boot-profile-v1", "fan-curve-v1"])' \
    && ok "the curve write (gpu_apply_vf_offsets) is unknown; NVIDIA (nvidia-tuning-v1, tests/burnerd-nvidia-test.sh), the session, the reset watch, the start-up profile and the fan are listed (tests/burnerd-session-test.sh, tests/burner-profile-test.sh, tests/burner-fan-test.sh)" || bad "an ability is missing"
ask '{"method":"set_boot_profile","pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811","name":"x","voltage_offset_mv":-50}' >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is False and d['code'] in ('state-unwritable', 'no-agreement')" && ok "set_boot_profile without a state folder (or the agreement): refused, nothing kept" || { bad "set_boot_profile"; cat "$TMP/a.json"; }

if [ -n "$CLI" ]; then
    echo "== burner plan (command line) shows exactly what the service writes, and writes nothing"
    fixture; : >"$LOG"
    FP=$(cd "$R" && find . -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum)
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --mclk 1400 --sclk-offset 650 --past-suggested-cap --voltage-offset -60 --power-limit 330 --above-factory-power --json >"$TMP/plan.json" 2>"$TMP/plan.err"; rc=$?
    [ $rc = 0 ] && [ "$(nwrites)" = 0 ] && [ "$FP" = "$(cd "$R" && find . -type f -print0 | sort -z | xargs -0 sha256sum | sha256sum)" ] && ok "burner plan: exit 0, the made-up card byte for byte as before" || { bad "burner plan: exit $rc"; cat "$TMP/plan.err"; }
    PW=$(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print("|".join(w["text"] for w in d["writes"]))' "$TMP/plan.json" 2>/dev/null)
    w gpu_apply_settings '"mclk_max_mhz":1400,"sclk_offset_mhz":650,"past_suggested_cap":true,"voltage_offset_mv":-60,"power_limit_w":330,"above_factory_power":true'
    [ -n "$PW" ] && [ "$PW" = "$(writes)" ] && ok "the same values sent to the service: it writes exactly the plan ($PW)" || bad "plan ($PW) is not what the service wrote ($(writes))"
    fixture; lact_on
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --voltage-offset -100 >"$TMP/plan.txt" 2>&1; rc=$?
    w gpu_apply_voltage_offset '"voltage_offset_mv":-100'
    [ $rc = 1 ] && grep -q "LACT is running" "$TMP/plan.txt" && js "$TMP/a.json" "d['code'] == 'lact-running'" && ok "LACT running: the plan says the service would refuse (exit 1), and the service does" || { bad "plan with LACT: exit $rc"; cat "$TMP/plan.txt"; }
    fixture
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --sclk-offset 200 --json >"$TMP/plan.json" 2>&1; rc=$?
    w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
    [ $rc = 1 ] && js "$TMP/plan.json" "d['refused']['code'] == 'foreign-value' and '-121 mV' in d['refused']['error']" && js "$TMP/a.json" "d['code'] == 'foreign-value'" \
        && ok "LACT's -121 mV in the table: the plan says foreign-value for a clock-only change (exit 1), and the service refuses it too" || { bad "plan foreign-value: exit $rc"; cat "$TMP/plan.json"; }
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --power-limit 250 --json >"$TMP/plan.json" 2>&1; rc=$?
    w gpu_apply_power_limit '"power_limit_w":250'
    [ $rc = 1 ] && js "$TMP/plan.json" "d['refused']['code'] == 'foreign-value' and 'power-limit write may also send' in d['refused']['error']" && js "$TMP/a.json" "d['code'] == 'foreign-value'" \
        && ok "RTM review M30: the plan says foreign-value for a power limit alone too (exit 1), as the service does" || { bad "plan M30: exit $rc"; cat "$TMP/plan.json"; }
    fixture -50
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --sclk-offset 200 --json >"$TMP/plan.json" 2>&1; rc=$?
    [ $rc = 0 ] && js "$TMP/plan.json" "d['also_committed'] == {'mclk_min_mhz': 1375}" \
        && ok "... with -50 mV the plan lists what the commit would send along (also_committed: the lowest memory clock; the other lines are staged again)" || { bad "plan also_committed: exit $rc"; cat "$TMP/plan.json"; }
    fixture -50; rm -f "$D0/power/runtime_status"
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --voltage-offset -60 --json >"$TMP/plan.json" 2>&1; rc=$?
    w gpu_apply_voltage_offset '"voltage_offset_mv":-60'
    [ $rc = 1 ] && js "$TMP/plan.json" "d['refused']['code'] == 'asleep'" && js "$TMP/a.json" "d['code'] == 'asleep'" \
        && ok "a card whose power state cannot be read: the plan says asleep (exit 1), as the service does" || { bad "plan asleep: exit $rc"; cat "$TMP/plan.json"; }
    fixture; : >"$R/run/tux-burnerd.sock"
    SRS_BURNERD_SOCKET=$SOCK "$CLI" burner plan --pci 0000:03:00.0 --voltage-offset -100 --json >"$TMP/plan.json" 2>&1; rc=$?
    [ $rc = 1 ] && js "$TMP/plan.json" "d['refused']['code'] == 'other-service'" && ok "Tux Burner's service running: the plan says other-service (exit 1), as the service would" || { bad "plan with tux-burnerd: exit $rc"; cat "$TMP/plan.json"; }
    fixture
fi

echo "== safety net"
fixture -50; start || exit 1
w gpu_apply_voltage_offset '"voltage_offset_mv":-60'
cat "$LOG" >>"$TMP/all-writes.log"
grep -q . "$TMP/all-writes.log" && ! grep -q -e BLOCKED -e DENIED "$TMP/all-writes.log" && ok "no write was ever tried on a real /sys, /proc/sys or /dev path, nor on another file of the made-up card" || { bad "a BLOCKED / DENIED write"; grep -h -e BLOCKED -e DENIED "$TMP/all-writes.log"; }
stop

echo "== the CPU's Curve Optimizer read (3.2: tests/burnerd-co-test.sh)"
"$HERE/burnerd-co-test.sh" "$BIN" "$SHIM" || fail=1

echo "== the CPU's Curve Optimizer session (4.0: tests/burnerd-co-write-test.sh)"
"$HERE/burnerd-co-write-test.sh" "$BIN" "$SHIM" || fail=1
echo "== the CPU hardware reads (4.0 chain C: tests/burnerd-hwread-test.sh)"; "$HERE/burnerd-hwread-test.sh" "$BIN" "$SHIM" "$CLI" || fail=1
"$HERE/burnerd-cpu-write-test.sh" "${BIN%/*}/srs-burnerd-dtest" "$SHIM" "${BIN%/*}/fake-cpufreq" || fail=1   # (4.0 chain D Task 6) boost / EPP / highest clock in the same CPU session

rows=$(echo $rows | tr ' ' '\n' | sort -n | uniq | paste -sd' ')
echo "table 2.9 rows (service) tried here: $rows"
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
