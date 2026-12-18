#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2034,SC2086
# tests/burner-fan-test.sh - SRS Burner's comfort features (SRS 3.0) on a made-up card: the fan (srs-burnerd's
# gpu_apply_fan_curve / gpu_apply_zero_rpm / gpu_reset_fan and "burner fan ..."), and the read-only ones - the live
# values and "limited by" ("burner live", its CSV), the CSV of a search's run ("burner csv"), the launch-option helper
# ("burner launch-options") and the line it builds ("burner profile apply NAME --until-exit --yes -- COMMAND").
#
#   tests/burner-fan-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# The made-up card is an RX 9070 XT as amdgpu shows it (Linux 7.4, smu_v14_0_2; the fan files' texts and ranges as one
# real card shows them): gpu_od/fan_ctrl/fan_curve (five points, 25 .. 100 C, 15 .. 100 %), fan_zero_rpm_enable (0 .. 1),
# fan_zero_rpm_stop_temperature (30 .. 80 C), fan_minimum_pwm, fan_target_temperature, the acoustic thresholds, hwmon
# pwm1 (read only on RDNA 4) and pwm1_enable (an RDNA 3 card has it; here too, to prove SRS never writes it), fan1_input,
# and a made-up gpu_metrics (v1.3). FAKE-SYSFS.SO makes the fan files behave like the driver ("P T S" / "N" staged,
# "c" commits the whole table, "r" restores the boot values and commits) and records every write; a write-open of any
# other file under the made-up /sys is DENIED, of a REAL /sys, /proc/sys or /dev path BLOCKED - the test fails on both.
#
# SAFETY: srs-burnerd's TEST build on a made-up /sys, /proc, /run and /etc in a scratch folder, its own socket; LACT and
# CoolerControl are made-up files there (a socket file, a process name, a "set to start" link) - the real LACT, the real
# CoolerControl and their settings are never read or touched, nor the real /sys, the real service or Steam's files.
# Throw-away HOME and XDG folders and a private runtime folder. No GPU and no CPU load. Helper processes are ended by
# their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsf.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsf.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() {
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null && wait "$DPID" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict"))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-11-25\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon4
F0=$D0/gpu_od/fan_ctrl
LOG=$TMP/writes.log
UEV=$TMP/uevents
KMSG=$TMP/kmsg
# the curve one real RX 9070 XT showed (read only; LACT owns that fan, so it is not known to be the factory curve)
FACTORY_CURVE='0: 25C 15%\n1: 39C 19%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\n'
curvefile() { printf 'OD_FAN_CURVE:\n%bOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15%% 100%%\n' "$1"; }
# fixture [METRICS]   the card at 0 mV / 0 MHz / 1375 MHz / 290 W, its fan as the driver starts it; METRICS = the
# gpu_metrics blob to use (power-hot | none | nothing | unknown; default power-hot)
fixture() {
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$F0" "$R/proc/sys/kernel/random" "$R/run" "$R/etc/systemd/system"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage"
    printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '231000000\n' >"$H0/power1_average"; printf '2805000000\n' >"$H0/freq1_input"; printf '912\n' >"$H0/in0_input"
    printf 'edge\n' >"$H0/temp1_label"; printf '61000\n' >"$H0/temp1_input"; printf 'junction\n' >"$H0/temp2_label"; printf '95000\n' >"$H0/temp2_input"
    printf 'mem\n' >"$H0/temp3_label"; printf '72000\n' >"$H0/temp3_input"
    printf '1840\n' >"$H0/fan1_input"; printf '79\n' >"$H0/pwm1"; printf '255\n' >"$H0/pwm1_max"; printf '2\n' >"$H0/pwm1_enable"
    curvefile "$FACTORY_CURVE" >"$F0/fan_curve"; cp "$F0/fan_curve" "$F0/fan_curve.factory"
    printf 'FAN_ZERO_RPM_ENABLE:\n1\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n' >"$F0/fan_zero_rpm_enable"; cp "$F0/fan_zero_rpm_enable" "$F0/fan_zero_rpm_enable.factory"
    printf 'FAN_ZERO_RPM_STOP_TEMPERATURE:\n30\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n' >"$F0/fan_zero_rpm_stop_temperature"; cp "$F0/fan_zero_rpm_stop_temperature" "$F0/fan_zero_rpm_stop_temperature.factory"
    printf 'FAN_MINIMUM_PWM:\n15\nOD_RANGE:\nMINIMUM_PWM: 15 100\n' >"$F0/fan_minimum_pwm"
    printf 'FAN_TARGET_TEMPERATURE:\n80\nOD_RANGE:\nTARGET_TEMPERATURE: 25 105\n' >"$F0/fan_target_temperature"
    printf 'OD_ACOUSTIC_LIMIT:\n3200\nOD_RANGE:\nACOUSTIC_LIMIT: 500 3200\n' >"$F0/acoustic_limit_rpm_threshold"
    printf 'OD_ACOUSTIC_TARGET:\n1600\nOD_RANGE:\nACOUSTIC_TARGET: 500 3200\n' >"$F0/acoustic_target_rpm_threshold"
    python3 -I - "$D0/gpu_metrics" "${1:-power-hot}" <<'PY'
import struct, sys
path, kind = sys.argv[1], sys.argv[2]
if kind == "none": sys.exit(0)
b = bytearray(b"\xff" * 120)
struct.pack_into("<HBB", b, 0, 120, 9 if kind == "unknown" else 1, 3)
struct.pack_into("<H", b, 6, 95)                                      # temperature_hotspot (v1.3: whole C)
bits = 0 if kind == "nothing" else (1 << 0) | (1 << 36)               # PPT0 (power) and TEMP_HOTSPOT (temperature)
struct.pack_into("<Q", b, 112, bits)                                  # indep_throttle_status
open(path, "wb").write(bytes(b))
PY
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"; : >|"$KMSG"
}
curve() { sed -n '/^OD_FAN_CURVE:/,/^OD_RANGE:/p' "${1:-$F0/fan_curve}" | grep -v ':$' | paste -sd'|'; }
writes() { grep -v $'\tforeign' "$LOG" | cut -f1,2 | sed 's|^sys/class/drm/card0/device/||' | paste -sd'|'; }
nodeny() { ! grep -qE 'DENIED|BLOCKED' "$LOG" && ok "  ... no other file was opened for writing (no DENIED, no BLOCKED)" || bad "  ... $(grep -E 'DENIED|BLOCKED' "$LOG" | head -3)"; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
STATE=$TMP/state
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV SRS_TEST_KMSG=$KMSG
start() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    : >| "$UEV"
    rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"   # (a new made-up boot: no session of an earlier part)
    run_service
}
# restart: the service again WITHOUT wiping its state folder (the same made-up boot: a restart, not a reboot)
restart() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    DPID=
    run_service
}
run_service() {
    env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" ${FAULT:+"FAKE_SYSFS_FAULT=$FAULT"} ${FOREIGN:+"FAKE_SYSFS_FOREIGN=$FOREIGN"} ${DELAY:+"FAKE_SYSFS_DELAY_MS=$DELAY"} ${CREATE:+"FAKE_SYSFS_CREATE=$CREATE"} "$BIN" >>"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
ask() { python3 -I "$HERE/burnerd-client.py" ask "$SOCK" "$@"; }
ID0='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
w() { ask "{\"method\":\"$1\",$ID0${2:+,$2}}" >"$TMP/a.json"; }   # w METHOD 'FIELDS'
refused() {   # refused CODE WHAT   the last answer refused with CODE and nothing was written
    if js "$TMP/a.json" "d['ok'] is False and d['code'] == '$1'" && [ -z "$(writes)" ]; then ok "$2"
    else bad "$2"; cat "$TMP/a.json"; echo; writes; fi
}
GOOD='35:30,47:34,60:58,72:81,85:100'
FC=gpu_od/fan_ctrl/fan_curve
FIRST="$FC	0 35 30|$FC	1 47 34|$FC	2 60 58|$FC	3 72 81|$FC	4 85 100|$FC	c"

fixture; start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && ok "made-up card, test socket, throw-away HOME" || { bad "seams"; exit 1; }

echo "== srs-burnerd: the fan methods, their checks and their writes"
ask '{"method":"status"}' >"$TMP/a.json"
js "$TMP/a.json" '"fan-curve-v1" in d["result"]["capabilities"] and d["result"]["protocol_minor"] >= 4' && ok "status lists fan-curve-v1 (protocol 1.4 or later)" || { bad "capability"; cat "$TMP/a.json"; }
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"override_lact\":true"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'bad-request' and 'unknown request field: override_lact' in d['error']" && [ -z "$(writes)" ] && ok "override_lact is not a field of the fan (no \"test anyway\" for the fan): refused" || { bad "override_lact taken"; cat "$TMP/a.json"; }
w gpu_apply_zero_rpm '"zero_rpm":true,"override_lact":true'; js "$TMP/a.json" "d['code'] == 'bad-request'" && ok "  ... nor of zero RPM" || bad "zero rpm override"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\""; js "$TMP/a.json" "d['code'] == 'bad-request' and 'fan_full_c' in d['error']" && ok "a curve without fan_full_c (the typed confirmation): refused by the parser" || { bad "no fan_full_c"; cat "$TMP/a.json"; }
w gpu_apply_fan_curve '"fan_curve":"35:30, 47:34","fan_full_c":85'; js "$TMP/a.json" "d['code'] == 'bad-request'" && ok "a curve with spaces is not read (strict TEMP:SPEED,...)" || bad "spaces"
for c in "35:30,47:34,60:58,72:81:85:100" "35:30,,47:34" "x:1" "35:300,47:34,60:58,72:81,85:100" ""; do
    w gpu_apply_fan_curve "\"fan_curve\":\"$c\",\"fan_full_c\":85"; js "$TMP/a.json" "d['code'] == 'bad-request'" || { bad "curve '$c' was read"; cat "$TMP/a.json"; }
done; ok "broken curve texts are refused by the parser (5 kinds)"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":80"; refused not-confirmed "fan_full_c 80 for a curve that reaches 100 % at 85 C: refused (not-confirmed), nothing written"
while IFS='|' read -r c what; do
    full=$(echo "$c" | tr ',' '\n' | awk -F: '$2 >= 100 { print $1; exit }'); [ -z "$full" ] && full=90
    w gpu_apply_fan_curve "\"fan_curve\":\"$c\",\"fan_full_c\":$full"
    if js "$TMP/a.json" "d['ok'] is False and d['code'] == 'fan-unsafe'" && [ -z "$(writes)" ]; then ok "fan-unsafe, nothing written: $what"
    else bad "not refused: $what"; cat "$TMP/a.json"; echo; fi
done <<'EOF'
25:10,47:34,60:58,72:81,85:100|a point below the safe minimum (10 % at 25 C)
35:30,47:34,70:40,72:81,85:100|a point under the floor line (40 % at 70 C; the line asks 72 %)
35:30,47:34,60:58,72:81,85:95|the last point not at full speed (95 %)
35:30,47:34,60:58,75:85,90:100|full speed only at 90 C (above 85 C)
35:30,47:34,60:58,72:50,85:100|a slower point after a faster one (72 C 50 % after 60 C 58 %)
35:30,47:34,47:58,72:81,85:100|two points at the same temperature
35:30,60:58,72:81,85:100|4 points for a curve of 5
20:30,47:34,60:58,72:81,85:100|20 C: below the driver's range (25 .. 100 C)
EOF
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
if js "$TMP/a.json" "d['ok'] is True and d['result']['fan_after']['fan_curve'] == '$GOOD' and d['result']['fan_before']['fan_curve'] == '25:15,39:19,56:60,70:85,80:100'"; then ok "a curve inside SRS's rules: set, read back (before and after in the answer)"; else bad "the good curve"; cat "$TMP/a.json"; fi
[ "$(writes)" = "$FIRST" ] && ok "  ... the writes: all five points, then one commit, in fan_curve only" || bad "  ... writes: $(writes)"
[ "$(curve "$F0/fan_curve.committed")" = "0: 35C 30%|1: 47C 34%|2: 60C 58%|3: 72C 81%|4: 85C 100%" ] && ok "  ... the made-up driver committed exactly that curve" || bad "  ... committed: $(curve "$F0/fan_curve.committed")"
grep -q 'pp_od_clk_voltage\|power1_cap\|pwm1' "$LOG" && bad "  ... another file was written: $(cut -f1,2 "$LOG")" || ok "  ... no OverDrive clock / voltage line, no power limit, never pwm1 or pwm1_enable"
# (R2 review N1, 4.2.1) a fan commit does not stage the card's other lines again: the note never says they were sent, and
# says that on older kernels they can go back to factory
js "$TMP/a.json" "'also sent' not in d['result']['note'] and 'on older kernels it can put them back to factory' in d['result']['note'] and 'set them again after this fan change' in d['result']['note']" \
    && ok "  ... the note: on Linux before 7.3.9 this fan commit can put the voltage / clock / memory values back to factory (set them again), never \"also sent\"" || { bad "  ... fan note (N1)"; cat "$TMP/a.json"; }
nodeny
grep -q 'gpu_apply_fan_curve on' "$TMP/daemon.log" && ok "  ... the service's log names the change and its writes" || bad "  ... daemon log"
fixture; start
w gpu_apply_zero_rpm '"zero_rpm":false'
js "$TMP/a.json" "d['ok'] is True and d['result']['fan_after']['zero_rpm'] is False" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_zero_rpm_enable	0|gpu_od/fan_ctrl/fan_zero_rpm_enable	c" ] && ok "zero RPM off: \"0\" and the commit, in fan_zero_rpm_enable only" || { bad "zero rpm off: $(writes)"; cat "$TMP/a.json"; }
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'
js "$TMP/a.json" "d['ok'] is True and d['result']['fan_after']['zero_rpm'] is True and d['result']['fan_after']['zero_rpm_stop_c'] == 45" && ok "zero RPM on with a stop temperature of 45 C: set and read back" || { bad "zero rpm on 45"; cat "$TMP/a.json"; }
: >"$LOG"
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":60'; refused fan-unsafe "a stop temperature of 60 C (above SRS's 50 C): fan-unsafe, nothing written"
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":20'; refused out-of-range "a stop temperature of 20 C (below the driver's 30 C): out-of-range, nothing written"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; : >"$LOG"
w gpu_reset_fan
js "$TMP/a.json" "d['ok'] is True and d['result']['fan_after']['fan_curve'] == '25:15,39:19,56:60,70:85,80:100' and d['result']['fan_after']['zero_rpm'] is True and d['result']['fan_after']['zero_rpm_stop_c'] == 30" \
    && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	r|gpu_od/fan_ctrl/fan_zero_rpm_enable	r" ] \
    && ok "gpu_reset_fan: \"r\" in the three files - the card's own curve and zero-RPM setting are back" || { bad "reset fan: $(writes)"; cat "$TMP/a.json"; }
nodeny

echo "== srs-burnerd: LACT and CoolerControl own the fan - no fan write, no override"
fixture; : >"$R/run/lactd.sock"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "LACT running: the curve is refused (lact-fan), nothing written"
w gpu_apply_zero_rpm '"zero_rpm":false'; refused lact-fan "  ... zero RPM too"
w gpu_reset_fan; refused lact-fan "  ... and \"back to automatic\" too"
printf 'allow_lact_override = 1\n' >| "$TMP/etc/srs-burner/limits.conf"; chmod 644 "$TMP/etc/srs-burner/limits.conf"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "  ... also when the administrator allows tests while LACT runs (allow_lact_override = 1)"
rm -f "$TMP/etc/srs-burner/limits.conf"
fixture; mkdir -p "$R/etc/systemd/system/multi-user.target.wants"; ln -s /usr/lib/systemd/system/lactd.service "$R/etc/systemd/system/multi-user.target.wants/lactd.service"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "LACT set to start with the PC (not running): refused too"
js "$TMP/a.json" "'set to start' in d['error']" && ok "  ... and the answer says why" || bad "  ... wording"
fixture; mkdir -p "$R/proc/4242"; printf 'coolercontrold\n' >"$R/proc/4242/comm"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused other-service "CoolerControl running (coolercontrold): refused (other-service), nothing written"
js "$TMP/a.json" "'CoolerControl' in d['error']" && ok "  ... named" || bad "  ... name"
fixture; mkdir -p "$R/etc/systemd/system/multi-user.target.wants"; ln -s /usr/lib/systemd/system/coolercontrold.service "$R/etc/systemd/system/multi-user.target.wants/coolercontrold.service"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "CoolerControl set to start: refused too"
fixture; mkdir -p "$R/proc/4243"; printf 'lactd\n' >"$R/proc/4243/comm"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "a process named lactd without LACT's socket or link: counted as LACT for the fan (fail closed; phase 10 triple check)"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... the voltage gate still goes by LACT's socket alone (its \"test anyway\" is unchanged)" || { bad "lact name voltage"; cat "$TMP/a.json"; }
fixture; mkdir -p "$R/proc/4244"; printf 'Lact\n' >"$R/proc/4244/comm"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused lact-fan "  ... also named Lact (any case)"
fixture; mkdir -p "$R/proc/4245"; printf 'CoolerControl\n' >"$R/proc/4245/comm"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused other-service "a process named CoolerControl (its window, any case): refused"
fixture; mkdir -p "$R/run/systemd/system/multi-user.target.wants"; ln -s /usr/lib/systemd/system/lactd.service "$R/run/systemd/system/multi-user.target.wants/lactd.service"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "LACT enabled for this boot only (a link under /run/systemd/system/*.wants): refused"
fixture; mkdir -p "$R/usr/lib/systemd/system/multi-user.target.wants"; ln -s ../coolercontrold.service "$R/usr/lib/systemd/system/multi-user.target.wants/coolercontrold.service"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused other-service "CoolerControl enabled by its package (a link under /usr/lib/systemd/system/*.wants): refused"
fixture; mkdir -p "$R/usr/lib/systemd/system"; : >"$R/usr/lib/systemd/system/coolercontrold.service"; : >"$R/usr/lib/systemd/system/lactd.service"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; js "$TMP/a.json" "d['ok'] is True" && ok "  ... their unit files merely installed (no *.wants link): not \"set to start\"" || { bad "unit file only"; cat "$TMP/a.json"; }

echo "== srs-burnerd (owner F6): CoolerControl blocks the fan only when its own settings set a graphics card's fan"
# a made-up /etc/coolercontrol/config.toml under the made-up root (the real one is never read): two GPU uids named
# "amdgpu", a case-fan chip whose fans CoolerControl drives, a profile that only READS the card's temperature
ccconf() {   # ccconf [GPU-SETTING-LINES]   the settings file, mode 600; the lines are added as a GPU device's settings
    mkdir -p "$R/etc/coolercontrol"
    cat >"$R/etc/coolercontrol/config.toml" <<EOF
# CoolerControl configuration (made up for SRS's tests)
[devices]
"9f3c0a1e5b" = "amdgpu"
4b9cd1bc5f = "amdgpu"   # (a second card's uid)
"a7e2d4c6b8" = "nct6798"
'c1d2e3f4a5' = "k10temp"

[legacy690]

[device-settings]

[device-settings."a7e2d4c6b8"]
fan1 = { profile_uid = "5c8e" }
fan2 = { speed_fixed = 40 }
${1:+
[device-settings.4b9cd1bc5f]
$1}
[[profiles]]
uid = "5c8e"
name = "Case fans [quiet]"
p_type = "Graph"
speed_profile = [
    [20.0, 30],
    [60.0, 70], # a comment inside the list
]
temp_source = { temp_name = "temp2", device_uid = "9f3c0a1e5b" }

[settings]
apply_on_boot = true
EOF
    chmod 600 "$R/etc/coolercontrol/config.toml"
}
ccstate() { ask '{"method":"status"}' >"$TMP/s.json"; js "$TMP/s.json" "d['result']['coolercontrol']['state'] == '$1'"; }
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is True" && [ "$(writes)" = "$FIRST" ] && ccstate reads-only &&
    ok "CoolerControl running, its settings set only a case-fan chip and read the card's temperature: the curve is set; status says reads-only" || { bad "cc reads only: $(writes)"; cat "$TMP/a.json" "$TMP/s.json"; }
js "$TMP/s.json" "'does not control this card' in d['result']['coolercontrol']['text']" && ok "  ... in plain words" || { bad "  ... reads-only text"; cat "$TMP/s.json"; }
nice -n 19 "$SRS" burner status </dev/null >"$TMP/o" 2>&1; nice -n 19 "$SRS" burner fan </dev/null >"$TMP/o2" 2>&1
grep -q "CoolerControl.*running, does not control this card's fan (it only reads its temperature)" "$TMP/o" && grep -q "SRS may change it now: yes" "$TMP/o2" &&
    ok "  ... burner status: \"CoolerControl: running, does not control this card's fan\"; burner fan: SRS may change it" || { bad "  ... status line"; grep -i cooler "$TMP/o" "$TMP/o2"; }
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf 'fan1 = { profile_uid = "5c8e" }'; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused other-service "an amdgpu device's settings set fan1: refused (other-service), nothing written"
js "$TMP/a.json" "'controls a graphics card' in d['error'] and 'device settings for amdgpu' in d['error'] and 'no graphics card in this PC' in d['error']" && ccstate controls &&
    ok "  ... the answer names the amdgpu device settings and that no card's fan is changed; status says controls" || { bad "  ... controls text"; cat "$TMP/a.json"; }
w gpu_reset_fan; refused other-service "  ... \"back to automatic\" too"
nice -n 19 "$SRS" burner status </dev/null >"$TMP/o" 2>&1; nice -n 19 "$SRS" burner fan </dev/null >"$TMP/o2" 2>&1
grep -q "CoolerControl.*running, controls a graphics card's fan (device settings for amdgpu)" "$TMP/o" && grep -q "SRS may change it now: no - CoolerControl is running and controls a graphics card's fan" "$TMP/o2" &&
    ok "  ... burner status: \"running, controls a graphics card's fan (device settings for amdgpu)\"; burner fan says no, with the service's words" || { bad "  ... controls line"; grep -i cooler "$TMP/o" "$TMP/o2"; }
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf; chmod 000 "$R/etc/coolercontrol/config.toml"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "its settings cannot be read (mode 000): refused, as before"
js "$TMP/a.json" "'could not read CoolerControl' in d['error']" && ccstate unknown && ok "  ... \"SRS could not read CoolerControl's settings\", status unknown" || { bad "  ... unreadable text"; cat "$TMP/a.json"; }
chmod 600 "$R/etc/coolercontrol/config.toml"
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "no settings file at all while CoolerControl runs: refused, as before"
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf; printf 'speed = """\nmany lines\n"""\n' >>"$R/etc/coolercontrol/config.toml"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "a settings file SRS's reader does not take (a multi-line string): refused"
js "$TMP/a.json" "'line ' in d['error']" && ok "  ... with the line named" || { bad "  ... parse text"; cat "$TMP/a.json"; }
fixture; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf; chmod 666 "$R/etc/coolercontrol/config.toml"; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "a settings file other users may change: not trusted, refused"
fixture; ccconf 'fan1 = { profile_uid = "5c8e" }'; start
w gpu_apply_zero_rpm '"zero_rpm":false'; js "$TMP/a.json" "d['ok'] is True" && ccstate none && ok "the same settings while CoolerControl neither runs nor is set to start: allowed (status none)" || { bad "cc off"; cat "$TMP/a.json"; }
# two cards: SRS cannot tell which card a CoolerControl uid is, so one GPU device setting blocks the fan of both
fixture; cp -r "$D0" "$TMP/dev1"; mkdir -p "$R/sys/class/drm/card1"; mv "$TMP/dev1" "$R/sys/class/drm/card1/device"
printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:0c:00.0\n' >"$R/sys/class/drm/card1/device/uevent"
mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf 'fan1 = { speed_fixed = 55 }'; start
w gpu_apply_zero_rpm '"zero_rpm":false'; refused other-service "two cards, one amdgpu device setting: the first card's fan is refused"
ask "{\"method\":\"gpu_apply_zero_rpm\",${ID0/0000:03:00.0/0000:0c:00.0},\"zero_rpm\":false}" >"$TMP/a.json"; refused other-service "  ... and the second card's too"
ccconf; start
w gpu_apply_zero_rpm '"zero_rpm":false'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... with no GPU device setting: allowed again" || { bad "two cards none"; cat "$TMP/a.json"; }
fixture; : >"$R/run/lactd.sock"; mkdir -p "$R/proc/4246"; printf 'coolercontrold\n' >"$R/proc/4246/comm"; ccconf; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused lact-fan "LACT's rule is unchanged: LACT running beside a reads-only CoolerControl still blocks the fan (lact-fan)"
[ -f "$R/etc/coolercontrol/config.toml" ] && [ "$(stat -c %a "$R/etc/coolercontrol/config.toml")" = 600 ] && ok "CoolerControl's settings file is only read (still there, mode 600)" || bad "the settings file changed"

echo "== srs-burnerd: zero RPM's stop temperature, the first point, a fixed fan speed (phase 10 triple check)"
setstop() { printf 'FAN_ZERO_RPM_STOP_TEMPERATURE:\n%s\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n' "$1" >"$F0/fan_zero_rpm_stop_temperature"; cp "$F0/fan_zero_rpm_stop_temperature" "$F0/fan_zero_rpm_stop_temperature.committed" 2>/dev/null; }
fixture; start; setstop 70
w gpu_apply_zero_rpm '"zero_rpm":true'; refused fan-unsafe "the card's stop temperature is 70 C (left by another program): zero RPM on without a stop temperature is refused (fan-unsafe), nothing written"
js "$TMP/a.json" "'70 C' in d['error']" && ok "  ... and the answer names the card's 70 C" || { bad "  ... 70 wording"; cat "$TMP/a.json"; }
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'; js "$TMP/a.json" "d['ok'] is True and d['result']['fan_after']['zero_rpm_stop_c'] == 45" && ok "  ... with a stop temperature of 45 C: set" || { bad "zero 45 over 70"; cat "$TMP/a.json"; }
fixture; start; setstop 70; : >"$LOG"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused fan-unsafe "a curve while zero RPM is on below 70 C: refused (the fans could stand still under the curve's minimum)"
w gpu_apply_zero_rpm '"zero_rpm":false'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... zero RPM off works" || { bad "zero off at 70"; cat "$TMP/a.json"; }
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; js "$TMP/a.json" "d['ok'] is True" && ok "  ... then the curve is set" || { bad "curve after zero off"; cat "$TMP/a.json"; }
fixture; rm -f "$F0/fan_zero_rpm_stop_temperature"*; start
w gpu_apply_zero_rpm '"zero_rpm":true'; refused fan-unsafe "no stop temperature file: zero RPM on is refused (the stop temperature is not known)"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused fan-unsafe "  ... and a curve while zero RPM is on with no stop temperature: refused"
w gpu_apply_zero_rpm '"zero_rpm":false'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... zero RPM off still works" || { bad "zero off no stop"; cat "$TMP/a.json"; }
fixture; start
w gpu_apply_fan_curve '"fan_curve":"45:30,60:58,70:75,80:95,85:100","fan_full_c":85'; refused fan-unsafe "a first point at 45 C (above 40 C): refused (the curve must cover the card from idle up)"
fixture; printf '1\n' >"$H0/pwm1_enable"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused other-service "hwmon pwm1_enable = 1 (a fan program's fixed speed, RDNA 3): no curve (its firmware would not follow it)"
js "$TMP/a.json" "'pwm1_enable = 1' in d['error']" && ok "  ... said, with the file" || { bad "  ... pwm wording"; cat "$TMP/a.json"; }
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic still works" || { bad "reset with pwm manual"; cat "$TMP/a.json"; }
grep -q 'pwm1' "$LOG" && bad "  ... pwm1_enable was written" || ok "  ... pwm1_enable was only read, never written"
fixture; start
python3 -I - "$F0/fan_curve" <<'PY2'
import sys; p = sys.argv[1]; open(p, "w").write("OD_FAN_CURVE:\n" + "".join("%d: %dC %d%%\n" % (i, 25 + i, 30) for i in range(20)) + "OD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n")
PY2
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && writes | grep -q "fan_curve	r" && ok "a fan curve file SRS cannot read (20 points): Fans back to automatic (\"r\", no numbers) still works" || { bad "reset unparsable"; cat "$TMP/a.json"; writes; }
fixture; FAULT=reject-write-3 start; FAULT=
w gpu_reset_fan
js "$TMP/a.json" "d['ok'] is False and 'put the card\'s own automatic fan control back' in d['error']" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	r|gpu_od/fan_ctrl/fan_zero_rpm_enable	r|gpu_od/fan_ctrl/fan_curve	r" ] \
    && ok "a reset whose third \"r\" fails: its recovery \"r\" is not stopped by the zero-RPM file it already put back (BDM_RESET_FAN)" || { bad "reset recovery: $(writes)"; cat "$TMP/a.json"; }
fixture; FAULT=reject-fan,commit-resets-cap start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and '290 W back' in d['error']" && [ "$(cat "$H0/power1_cap")" = 290000000 ] && ok "a refused point, then the \"r\" that puts the fan back moves the power limit: SRS writes 290 W back (power_back after it)" || { bad "r power back"; cat "$TMP/a.json"; writes; }

echo "== srs-burnerd: the whole table, other programs, faults"
fixture; FOREIGN="1:vo -150" start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'could not put the card' in d['error']" && ! writes | tr '|' '\n' | grep -qP '\t(c|r)$' \
    && ok "another program stages -150 mV (below SRS's floor) while SRS stages the curve: no commit, and no \"r\" (it would commit -150 mV too); said" || { bad "foreign vo during the curve"; cat "$TMP/a.json"; writes; }
FOREIGN=
fixture; start
python3 -I - "$D0/pp_od_clk_voltage" <<'PY'
import sys; p = sys.argv[1]; t = open(p).read(); open(p, "w").write(t.replace("OD_VDDGFX_OFFSET:\n0mV", "OD_VDDGFX_OFFSET:\n-150mV"))
PY
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused foreign-value "-150 mV (below SRS's -110 mV floor) in the driver's table: the fan curve is not committed with it (foreign-value), nothing written"
fixture; FOREIGN="2:fan fan_zero_rpm_enable 0" start; FOREIGN=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value'" && ! writes | tr '|' '\n' | grep -qP '\tc$' && ok "another program stages a zero-RPM value while SRS stages the curve: no commit (foreign-value)" || { bad "foreign fan during the curve"; cat "$TMP/a.json"; writes; }
js "$TMP/a.json" "'could not put the card' in d['error']" && ok "  ... and SRS does not commit \"r\" over the other program's value either; the answer says what to do" || { bad "  ... recovery wording"; cat "$TMP/a.json"; }
fixture; FAULT=reject-fan start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'automatic fan control back' in d['error']" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	0 35 30|gpu_od/fan_ctrl/fan_curve	r" ] \
    && ok "the driver refuses a point: no commit of a half curve; \"r\" puts the card's own automatic fan back" || { bad "reject-fan: $(writes)"; cat "$TMP/a.json"; }
js "$TMP/a.json" "'On Linux 7.3.9 and newer this commit keeps' in d['error'] and 'set them again after this fan change' in d['error']" \
    && ok "  ... (R3 N1) that \"r\" commits: the answer says that on older kernels it can put the voltage / clock / memory values back to factory" || { bad "  ... R3 N1 r sentence"; cat "$TMP/a.json"; }
# (R4) the same, but the put-back "r" is answered with an error after the driver took it (it may have reached the card): the
# old-kernel sentence too, once (the stage-back of the earlier points then stops at its first point: reject-fan)
fixture; FAULT=reject-fan,commit-then-fails start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['error'].count('On Linux 7.3.9 and newer this commit keeps') == 1" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	0 35 30|gpu_od/fan_ctrl/fan_curve	r|gpu_od/fan_ctrl/fan_curve	0 25 15" ] \
    && ok "  ... (R4) a put-back \"r\" the driver answers with an error (it may have reached the card): the old-kernel sentence, once" || { bad "  ... R4 r error: $(writes)"; cat "$TMP/a.json"; }
js "$TMP/a.json" "d['error'].count('The failed commit may have reached the card, so the card may run what SRS asked for.') == 1" \
    && ok "  ... (4.2.2, R4 minor) the put-back-only \"r\" error names that the values may have reached the card (same sentence as the other commit errors), once" || { bad "  ... 4.2.2 put-back r error sentence"; cat "$TMP/a.json"; }
[ "$(curve "$F0/fan_curve.committed")" = "0: 25C 15%|1: 39C 19%|2: 56C 60%|3: 70C 85%|4: 80C 100%" ] && ok "  ... the card runs its own curve" || bad "  ... committed: $(curve "$F0/fan_curve.committed")"
fixture; FAULT=reject-commit start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed' and 'could not put the card' in d['error'] and 'restore stock' in d['error']" && ok "the commit fails and so does \"r\": said loudly, with the way back (factory settings, power off)" || { bad "reject-commit"; cat "$TMP/a.json"; }
fixture; FAULT=commit-resets-cap start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is True" && [ "$(cat "$H0/power1_cap")" = 290000000 ] && grep -q 'power1_cap	290000000' "$LOG" && ok "a fan commit that puts the power limit back to its default: SRS writes the 290 W back" || { bad "cap reset"; cat "$TMP/a.json"; writes; }
fixture; start; printf 'suspended\n' >"$D0/power/runtime_status"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused asleep "a card that is asleep: refused, not woken"
fixture; rm -rf "$F0"; start
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused unsupported "a card without OverDrive fan files: refused (unsupported)"
fixture; start
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; refused session-active "another program's tuning session is open on the card: a fan change without it is refused"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""; js "$TMP/a.json" "d['ok'] is True" && ok "  ... with the session's name: set" || { bad "fan in session"; cat "$TMP/a.json"; }
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/se.json"
sleep 0.3
[ "$(curve "$F0/fan_curve.committed")" = "0: 35C 30%|1: 47C 34%|2: 60C 58%|3: 72C 81%|4: 85C 100%" ] && ok "  ... the session's return does not touch the fan (the curve stays: it passed SRS's rules)" || bad "  ... fan after return: $(curve "$F0/fan_curve.committed")"

echo "== srs-burnerd: a curve left staged when \"r\" cannot be written - no commit sends it"
fixture; FAULT=suspend-after-2 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and 'fan-staged' in d['error']" && ok "the card goes to sleep after two points: no commit, no \"r\" (asleep); the card is marked (fan-staged)" || { bad "suspend mid-curve"; cat "$TMP/a.json"; writes; }
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "  ... awake again: a voltage change (whose commit would send the staged points) is refused, nothing written"
w gpu_apply_power_limit '"power_limit_w":280'; refused fan-staged "  ... RTM review M30 / L46 (owner's decision): a power limit alone, lowered (290 -> 280 W), is refused too, nothing written"
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic (\"r\") works and clears the mark" || { bad "reset while staged"; cat "$TMP/a.json"; }
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... after it, the voltage change goes through" || { bad "voltage after reset"; cat "$TMP/a.json"; }
fixture; FAULT=suspend-after-2 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; printf 'active\n' >"$D0/power/runtime_status"
w gpu_reset_defaults; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Go back to factory settings also clears it" || { bad "factory while staged"; cat "$TMP/a.json"; }
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... (then a voltage change works)" || { bad "voltage after factory"; cat "$TMP/a.json"; }
# (4.2.1: a voltage or power change on this card is three (voltage) or four (power limit) writes and a commit - its other lines are staged again - so the
#  card falls asleep later in the count than before: suspend-after-N counts those writes too)
fixture; FAULT=suspend-after-6 start; FAULT=
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_voltage_offset "\"voltage_offset_mv\":-50,\"session\":\"$TOK\""
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""
js "$TMP/a.json" "d['ok'] is False and 'fan-staged' in d['error']" && ok "in a session: -50 mV, then a curve the card's sleep cuts off after two points (marked fan-staged)" || { bad "session fan-staged setup"; cat "$TMP/a.json"; }
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/se.json"
for i in $(seq 1 60); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None' && break; sleep 0.2; done
[ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|pp_od_clk_voltage	vo 0|pp_od_clk_voltage	s 0|pp_od_clk_voltage	m 1 1375|pp_od_clk_voltage	c" ] && js "$TMP/st.json" 'd["result"]["last_return"]["ok"] is True' \
    && ok "  ... the session's return first puts the card's own fan back (\"r\"), then 0 mV: no staged curve is ever committed by it" || { bad "return with fan-staged: $(writes)"; cat "$TMP/st.json"; }
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... and the mark is gone (a voltage change works)" || { bad "after return"; cat "$TMP/a.json"; }
echo "== srs-burnerd: fan-staged kept across a restart, found at the start (phase 10 triple check)"
fixture; FAULT=suspend-after-2 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
printf 'active\n' >"$D0/power/runtime_status"
[ -f "$STATE/fan-staged" ] && grep -q '^card = 0000:03:00.0 1$' "$STATE/fan-staged" && ok "a curve cut off by sleep: the mark is in the state folder (fan-staged, with the boot's id)" || { bad "fan-staged file"; ls -la "$STATE"; cat "$STATE/fan-staged" 2>/dev/null; }
restart; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "  ... after a RESTART of the service, a voltage change is still refused (the half-old, half-new curve is never committed)"
grep -q 'marked fan-staged (kept from before' "$TMP/daemon.log" && ok "  ... the service's log says the mark was kept" || bad "  ... log"
w gpu_apply_power_limit '"power_limit_w":310'; refused fan-staged "  ... a power limit ABOVE the factory 304 W is refused too"
w gpu_apply_power_limit '"power_limit_w":300'; refused fan-staged "  ... and one at or below it too (M30 / L46: every power-limit write counts)"
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && [ ! -f "$STATE/fan-staged" ] && ok "  ... Fans back to automatic clears it, on disk too" || { bad "reset clears file"; cat "$TMP/a.json"; ls "$STATE"; }
restart
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... and after another restart the voltage change goes through" || { bad "voltage after clear+restart"; cat "$TMP/a.json"; }
fixture; FAULT=suspend-after-2 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; printf 'active\n' >"$D0/power/runtime_status"
printf '99999999-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
python3 -I - "$F0/fan_curve" "$F0/fan_curve.factory" <<'PY2'
import sys, shutil; shutil.copy(sys.argv[2], sys.argv[1])
PY2
restart
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && [ ! -f "$STATE/fan-staged" ] && ok "a record of an EARLIER boot is dropped (a reboot clears the driver's staged table)" || { bad "old boot record"; cat "$TMP/a.json"; }
fixture; FAULT=suspend-after-2 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; printf 'active\n' >"$D0/power/runtime_status"
w gpu_reset_fan; : >"$LOG"
python3 -I - "$F0/fan_curve" "$F0/fan_curve.committed" <<'PY2'
import sys
t = "OD_FAN_CURVE:\n0: 45C 30%\n1: 60C 58%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n"
open(sys.argv[1], "w").write(t)
PY2
restart
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "a staged curve outside SRS's rules (45 C 30 %, 60 C, then 56 C) found at the service's start: a voltage change is refused"
js "$TMP/a.json" "'outside SRS' in d['error'] and 'did not finish' not in d['error']" && ok "  ... in its own words (not \"an SRS change did not finish\")" || { bad "  ... found wording"; cat "$TMP/a.json"; }
w gpu_reset_fan; w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic clears it" || { bad "found cleared"; cat "$TMP/a.json"; }
fixture; start
python3 -I - "$F0/fan_curve" <<'PY2'
import sys
open(sys.argv[1], "w").write("OD_FAN_CURVE:\n" + "".join("%d: 0C 0%%\n" % i for i in range(5)) + "OD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n")
PY2
restart
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... the all-zero curve RDNA 3 shows before any is set: not marked" || { bad "all zero marked"; cat "$TMP/a.json"; }
fixture; printf 'suspended\n' >"$D0/power/runtime_status"; start
python3 -I - "$F0/fan_curve" <<'PY2'
import sys
open(sys.argv[1], "w").write("OD_FAN_CURVE:\n0: 45C 30%\n1: 60C 58%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n")
PY2
printf 'active\n' >"$D0/power/runtime_status"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "  ... a card asleep at the start (not woken for the check) is checked at its first change"
# RTM review M6 / L47: the same card whose first change is a FAN change (zero RPM: its "c" sends the whole table)
fixture; printf 'suspended\n' >"$D0/power/runtime_status"; start
python3 -I - "$F0/fan_curve" <<'PY2'
import sys
open(sys.argv[1], "w").write("OD_FAN_CURVE:\n0: 45C 30%\n1: 60C 58%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n")
PY2
printf 'active\n' >"$D0/power/runtime_status"
w gpu_apply_zero_rpm '"zero_rpm":false'; refused fan-staged "  ... and when its first change is zero RPM (whose commit sends the whole table): checked too, refused (fan-staged), nothing written"
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic still works on it and clears it" || { bad "  ... reset after zero-rpm first check"; cat "$TMP/a.json"; }

# the card's OWN curve (seen right after SRS's "r") outside the rules: marked once, cleared for good by Fans back to automatic
OUTSIDE='0: 25C 15%\n1: 45C 30%\n2: 65C 50%\n3: 85C 75%\n4: 100C 100%\n'
fixture; curvefile "$OUTSIDE" >"$F0/fan_curve"; cp "$F0/fan_curve" "$F0/fan_curve.factory"; start
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "a card whose own (factory) curve is outside SRS's rules (100 % only at 100 C): marked at the first start"
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && [ -f "$STATE/fan-own" ] && grep -q '^card = 0000:03:00.0 1002:7550:1eae:8811 25:15,45:30,65:50,85:75,100:100$' "$STATE/fan-own" \
    && ok "  ... Fans back to automatic clears it and notes that curve as the card's own (state folder, fan-own)" || { bad "own noted"; cat "$TMP/a.json"; cat "$STATE/fan-own" 2>/dev/null; }
restart; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... after a restart the card's own curve no longer marks it (cleared for good)" || { bad "own after restart"; cat "$TMP/a.json"; }
printf '99999999-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"; restart
w gpu_apply_voltage_offset '"voltage_offset_mv":-60'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... also after a reboot (the own curve is kept across boots)" || { bad "own after reboot"; cat "$TMP/a.json"; }
fixture; printf 'OD_FAN_CURVE:\n0: 25C 15%%\n1: 45C 30%%\n2: 65C 50%%\n3: 85C 75%%\n4: 100C 100%%\n' >"$F0/fan_curve"; start
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "a curve SRS cannot judge (no OD_RANGE): not marked by the start check" || { bad "no range marked"; cat "$TMP/a.json"; }
# a start-up profile on a card marked at the start: skipped this time (fan-staged passes), never turned off
fixture; curvefile "$OUTSIDE" >"$F0/fan_curve"; cp "$F0/fan_curve" "$F0/fan_curve.factory"; start
ask "{\"method\":\"set_boot_profile\",$ID0,\"name\":\"uv\",\"voltage_offset_mv\":-50}" >"$TMP/bp.json"
printf '22222222-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"; restart; : >"$LOG"   # (the next start of the PC)
ask '{"method":"apply_boot_profile"}' >"$TMP/a.json"
js "$TMP/a.json" "d['ok'] is True and d['result']['outcome'] == 'skipped' and d['result']['code'] == 'fan-staged'" && [ -z "$(writes)" ] && ok "a start-up profile on a card marked at the start: skipped this time (fan-staged), nothing written" || { bad "boot fan-staged"; cat "$TMP/bp.json" "$TMP/a.json"; }
w gpu_reset_fan; ask '{"method":"apply_boot_profile"}' >"$TMP/a.json"
js "$TMP/a.json" "d['result']['outcome'] == 'applied'" && ok "  ... still on: after Fans back to automatic it is applied" || { bad "boot after reset"; cat "$TMP/a.json"; }
# fail closed: a fan-staged record that cannot be trusted marks every card; Fans back to automatic clears that card only
fixture; start
printf 'boot = 11111111-2222-3333-4444-555555555555\ncard = 0000:03:00.0 1\n' >"$STATE/fan-staged"; chmod 644 "$STATE/fan-staged"
restart; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "a fan-staged record others may write (mode 0644): not trusted, every card counts as marked"
grep -q 'cannot be trusted' "$TMP/daemon.log" && ok "  ... said in the service's log" || bad "  ... log"
w gpu_reset_fan; w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic clears this card" || { bad "untrusted cleared"; cat "$TMP/a.json"; }
# the mark cannot be written: the curve is refused before a point is written
fixture; start; chmod 500 "$STATE"; : >"$LOG"
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; chmod 700 "$STATE"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'state-unwritable'" && [ -z "$(writes)" ] && ok "the state folder cannot be written: a curve is refused (state-unwritable) before any point, the answer one whole JSON line" || { bad "pre-mark unwritable: $(writes)"; cat "$TMP/a.json"; }
# RTM review L41: the card falls asleep right after the fan's last write, so its power limit cannot be read after the commit:
# the answer says "not reported", never -2147483648 W
fixture; FAULT=suspend-after-3 start; FAULT=
w gpu_reset_fan
python3 -I -c 'import sys; t=open(sys.argv[1]).read(); sys.exit(0 if "2147483648" not in t and "not reported" in t else 1)' "$TMP/a.json" \
    && ok "RTM review L41: Fans back to automatic on a card that falls asleep after its last write: the power limit is \"not reported\" (no -2147483648 W)" || { bad "L41 asleep power text"; cat "$TMP/a.json"; }
printf 'active\n' >"$D0/power/runtime_status"
# the return of a session whose start had a power limit above factory, on a card SRS left fan-staged: the fan back first
# (4.2.1: once "r" has put the fan back the card is no longer fan-staged, so the power limit is a re-commit: the card's
# own lines staged again as they are, the power limit, "c")
fixture; FAULT=suspend-after-11 start; FAULT=
w gpu_apply_power_limit '"power_limit_w":310,"above_factory_power":true'
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_power_limit "\"power_limit_w\":290,\"session\":\"$TOK\""
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/se.json"
for i in $(seq 1 60); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None' && break; sleep 0.2; done
writes | grep -qE '^gpu_od/fan_ctrl/fan_curve	r\|pp_od_clk_voltage	vo 0\|pp_od_clk_voltage	s 0\|pp_od_clk_voltage	m 1 1375\|hwmon/hwmon4/power1_cap	3(0[5-9]|1[0-9])[0-9]{6}\|pp_od_clk_voltage	c$' && js "$TMP/st.json" 'd["result"]["last_return"]["ok"] is True' \
    && ok "a return that only puts back a power limit ABOVE factory on a fan-staged card: the fan back first (\"r\"), then 310 W (one rule for both)" || { bad "power-only return: $(writes)"; cat "$TMP/st.json"; }
# M30 / L46: the same for a return that LOWERS the power limit (its start 280 W, below factory; the session raised it to 300 W)
fixture; printf '280000000\n' >"$H0/power1_cap"; FAULT=suspend-after-6 start; FAULT=
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_power_limit "\"power_limit_w\":300,\"session\":\"$TOK\""
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/se.json"
for i in $(seq 1 60); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None' && break; sleep 0.2; done
[ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|pp_od_clk_voltage	vo 0|pp_od_clk_voltage	s 0|pp_od_clk_voltage	m 1 1375|hwmon/hwmon4/power1_cap	280000000|pp_od_clk_voltage	c" ] && js "$TMP/st.json" 'd["result"]["last_return"]["ok"] is True' \
    && ok "  ... and a return that LOWERS the power limit (300 -> 280 W) on a fan-staged card: the fan back first too (M30 / L46)" || { bad "lowering return: $(writes)"; cat "$TMP/st.json"; }
# burner live reads the chosen card alone: an awake second card's files are never opened
if command -v strace >/dev/null; then
    fixture; D1=$R/sys/class/drm/card1/device; H1=$D1/hwmon/hwmon5
    mkdir -p "$D1/power" "$H1"; cp "$D0"/vendor "$D0"/device "$D0"/subsystem_vendor "$D0"/subsystem_device "$D0"/revision "$D1"/
    printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:0c:00.0\n' >"$D1/uevent"; printf 'active\n' >"$D1/power/runtime_status"; cp "$D0/pp_od_clk_voltage" "$D0/gpu_metrics" "$D1/"
    for f in temp1_label temp1_input temp2_label temp2_input power1_average freq1_input in0_input fan1_input pwm1 pwm1_max; do cp "$H0/$f" "$H1/$f"; done
    start
    strace -f -qq -e trace=openat,open -o "$TMP/live.strace" nice -n 19 "$SRS" burner live --pci 0000:03:00.0 --seconds 3 --interval-ms 500 </dev/null >"$TMP/o" 2>&1
    c1=$(grep -F "$R/sys/class/drm/card1/device/hwmon/hwmon5/temp1_input" "$TMP/live.strace" | grep -c .)
    c1m=$(grep -F "$R/sys/class/drm/card1/device/gpu_metrics" "$TMP/live.strace" | grep -c .)
    od=$(grep -F "$R/sys/class/drm/card0/device/pp_od_clk_voltage" "$TMP/live.strace" | grep -c .)
    s0=$(grep -F "$R/sys/class/drm/card0/device/hwmon/hwmon4/freq1_input" "$TMP/live.strace" | grep -c .)
    [ "$(grep -c 'MHz' "$TMP/o")" = 6 ] && [ "$s0" -ge 6 ] && [ "$c1" -le 1 ] && [ "$c1m" = 0 ] && [ "$od" -le 1 ] \
        && ok "burner live --pci card0 with an awake card1 (strace, 6 samples): card1's sensors read once (finding the card at the start), never per sample; no OverDrive table per sample" || { bad "live two cards: card1 temp $c1, card1 metrics $c1m, card0 od $od, card0 clock $s0"; cat "$TMP/o"; }
else echo "  skip  burner live with two cards under strace (no strace)"; fi

echo "== srs-burnerd: a GPU reset, LACT or CoolerControl in the middle of a fan change (phase 10 triple check)"
reset_ev() { printf 'change@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm|WEDGED=none|PID=4242|TASK=kwin_wayland|SEQNUM=%s\n' "$1" >>"$UEV"; }
fixture; DELAY=300 start; DELAY=
( sleep 0.75; reset_ev 77 ) & BG=$!
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"; wait $BG
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'write-failed'" && ! writes | tr '|' '\n' | grep -qP '\t(c|r)$' && ok "a GPU reset reported while the points are written: no commit, no \"r\" (the quiet wait)" || { bad "reset mid fan: $(writes)"; cat "$TMP/a.json"; }
sleep 1.2; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "  ... the card is marked: a voltage change after the quiet wait is refused"
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic works and clears it" || { bad "reset after reset"; cat "$TMP/a.json"; }
# (3.0 RTM final fixes F2 M4: the other program appears after the service's first write, by the fake driver - no sleep margin)
fixture; CREATE="1:run/lactd.sock" start; CREATE=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'lact-fan'" && ! writes | tr '|' '\n' | grep -qP 'fan_curve\tc$' && ok "LACT starts while the points are written: checked again right before the commit - no commit (lact-fan)" || { bad "lact mid fan: $(writes)"; cat "$TMP/a.json"; }
fixture; CREATE="1:proc/4250/comm=coolercontrold" start; CREATE=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'other-service'" && ! writes | tr '|' '\n' | grep -qP 'fan_curve\tc$' && ok "  ... CoolerControl starting then: no commit either (other-service)" || { bad "cc mid fan: $(writes)"; cat "$TMP/a.json"; }

fixture; FAULT=change-id-after-3 start; FAULT=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and 'no longer reads as the card' in d['error']" && ! writes | tr '|' '\n' | grep -qP 'fan_curve\tc$' && ok "another card at the same address before the commit: no commit" || { bad "change-id"; cat "$TMP/a.json"; writes; }
fixture; FOREIGN="1:fan fan_zero_rpm_stop_temperature 70" start; FOREIGN=
w gpu_apply_zero_rpm '"zero_rpm":false'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value'" && ok "zero RPM off while another program stages a stop temperature (70 C): not committed (the stop file is not SRS's here)" || { bad "zero foreign stop"; cat "$TMP/a.json"; writes; }

echo "== RTM review: zero RPM marked and ordered (M9), re-read before its commit (L93), LACT mid-change (L48), Tux Burner / CoreCtrl (L40, L94)"
# M9: the card shows zero RPM OFF with a stop temperature of 80 C (allowed: off); "on, stop 45" - the service killed after its first write
fixture; printf 'FAN_ZERO_RPM_ENABLE:\n0\nOD_RANGE:\nZERO_RPM_ENABLE: 0 1\n' >"$F0/fan_zero_rpm_enable"; printf 'FAN_ZERO_RPM_STOP_TEMPERATURE:\n80\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n' >"$F0/fan_zero_rpm_stop_temperature"
DELAY=400 start; DELAY=
( w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45' ) & BG=$!
for i in $(seq 1 100); do [ -s "$LOG" ] && break; sleep 0.02; done
kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=; wait $BG 2>/dev/null
[ "$(writes)" = "gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	45" ] && [ "$(sed -n 2p "$F0/fan_zero_rpm_enable")" = 0 ] \
    && ok "zero RPM on with stop 45 over a stop of 80 C: the stop temperature is staged FIRST, so a service killed after one write leaves \"off\" beside it, never \"on\" beside 80 C" || { bad "M9 order: $(writes)"; cat "$F0/fan_zero_rpm_enable"; }
grep -q '^card = 0000:03:00.0 1$' "$STATE/fan-staged" 2>/dev/null && ok "  ... the card was marked fan-staged before that first write (on disk)" || { bad "  ... M9 mark"; cat "$STATE/fan-staged" 2>/dev/null; }
restart; : >"$LOG"
w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; refused fan-staged "  ... after the restart a voltage change (whose commit would send the staged zero-RPM value) is refused"
js "$TMP/a.json" "'fan curve or zero RPM' in d['error']" && ok "  ... in words that name zero RPM too" || { bad "  ... M9 words"; cat "$TMP/a.json"; }
w gpu_reset_fan; w gpu_apply_voltage_offset '"voltage_offset_mv":-50'; js "$TMP/a.json" "d['ok'] is True" && ok "  ... Fans back to automatic clears it" || { bad "  ... M9 clear"; cat "$TMP/a.json"; }
fixture; start
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'; js "$TMP/a.json" "d['ok'] is True" && [ ! -f "$STATE/fan-staged" ] && ok "  ... a zero-RPM change that worked leaves no mark" || { bad "  ... M9 no mark"; cat "$TMP/a.json"; ls "$STATE"; }
# L93: another program stages 80 C on the stop temperature between SRS's last write and its commit
fixture; FOREIGN="2:fan fan_zero_rpm_stop_temperature 80" start; FOREIGN=
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'foreign-value' and 'do not show what SRS staged' in d['error']" && ! writes | tr '|' '\n' | grep -qP 'fan_zero_rpm_enable\tc$' \
    && ok "a stop temperature of 80 C staged by another program right before the commit: SRS reads its values again first - not committed (foreign-value)" || { bad "L93: $(writes)"; cat "$TMP/a.json"; }
[ ! -f "$STATE/fan-staged" ] && ok "  ... its own lines were staged back, so no mark is left" || { bad "  ... L93 mark"; cat "$STATE/fan-staged"; }
# L48: LACT starts while zero RPM is written: no set-back write to the fan after that
fixture; CREATE="1:run/lactd.sock" start; CREATE=
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'lact-fan' and 'writes nothing more to the fan' in d['error']" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	45|gpu_od/fan_ctrl/fan_zero_rpm_enable	1" ] \
    && ok "LACT starts while zero RPM is written: no commit and no set-back either - nothing more is written to the fan" || { bad "L48: $(writes)"; cat "$TMP/a.json"; }
grep -q '^card = 0000:03:00.0 1$' "$STATE/fan-staged" 2>/dev/null && ok "  ... and the card stays marked (fan-staged): SRS's values wait in the driver" || { bad "  ... L48 mark"; ls "$STATE"; }
# L40 / L94: Tux Burner's service or CoreCtrl's helper starting in the middle of a fan change: no commit
fixture; CREATE="1:run/tux-burnerd.sock" start; CREATE=
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85"
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'other-service' and 'Tux Burner' in d['error']" && ! writes | tr '|' '\n' | grep -qP 'fan_curve\tc$' \
    && ok "Tux Burner's service starts while the points are written: checked again right before the commit - no commit (other-service)" || { bad "L40 tux: $(writes)"; cat "$TMP/a.json"; }
writes | tr '|' '\n' | grep -qP 'fan_curve\tr$' && ok "  ... the set-back (the card's own automatic fan, \"r\") is not blocked by it" || { bad "  ... L40 set-back: $(writes)"; cat "$TMP/a.json"; }
fixture; CREATE="1:proc/4251/comm=corectrl_helper" start; CREATE=
w gpu_apply_zero_rpm '"zero_rpm":true,"zero_rpm_stop_c":45'
js "$TMP/a.json" "d['ok'] is False and d['code'] == 'other-service' and 'CoreCtrl' in d['error']" && ! writes | tr '|' '\n' | grep -qP 'fan_zero_rpm_enable\tc$' && [ -n "$(writes)" ] \
    && ok "  ... CoreCtrl's helper starting while zero RPM is written: no commit either (other-service)" || { bad "L94 corectrl: $(writes)"; cat "$TMP/a.json"; }
rm -rf "$R/proc/4251"
# M29: the zero-RPM commit reaches the card and the driver still reports an error: put back WITH a commit
fixture; FAULT=commit-then-fails-once start; FAULT=
w gpu_apply_zero_rpm '"zero_rpm":false'
js "$TMP/a.json" "d['ok'] is False and 'may have reached the card' in d['error'] and 'and committed' in d['error']" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_zero_rpm_enable	0|gpu_od/fan_ctrl/fan_zero_rpm_enable	c|gpu_od/fan_ctrl/fan_zero_rpm_enable	1|gpu_od/fan_ctrl/fan_zero_rpm_enable	c" ] && [ "$(sed -n 2p "$F0/fan_zero_rpm_enable.committed")" = 1 ] \
    && ok "RTM review M29: a zero-RPM commit that reached the card and still reported an error: the earlier \"on\" is put back with a commit (the card does not stay on \"off\")" || { bad "M29 fan: $(writes)"; cat "$TMP/a.json"; cat "$F0/fan_zero_rpm_enable.committed"; }
# RTM fix F1 M1 (the fan path): that commit also moved the power limit (SMU 14), and so does the put-back's own commit: 290 W is
# written back after each
fixture; FAULT=commit-then-fails-once,commit-resets-cap start; FAULT=
w gpu_apply_zero_rpm '"zero_rpm":false'
ZE=gpu_od/fan_ctrl/fan_zero_rpm_enable PC=hwmon/hwmon4/power1_cap
js "$TMP/a.json" "d['ok'] is False and 'earlier zero-RPM setting was put back' in d['error'] and 'SRS wrote the earlier 290 W back' in d['error']" \
    && [ "$(writes)" = "$ZE	0|$ZE	c|$PC	290000000|$ZE	1|$ZE	c|$PC	290000000" ] && [ "$(cat "$H0/power1_cap")" = 290000000 ] \
    && ok "RTM fix F1 M1: a zero-RPM commit error that moved the power limit 290 -> 304 W: 290 W written back after it and after the put-back's commit; said" || { bad "F1 M1 fan: $(writes) cap $(cat "$H0/power1_cap")"; cat "$TMP/a.json"; }
js "$TMP/a.json" "d['error'].count('On Linux 7.3.9 and newer this commit keeps') == 1" \
    && ok "  ... (R3 N1) the put-back commits: the old-kernel sentence, once" || { bad "  ... R3 N1 zero-RPM sentence"; cat "$TMP/a.json"; }
# RTM fix F1 L6: Fans back to automatic - the first "r" moves the power limit, the next "r" is refused, and writing the power limit
# back fails too: the moved power limit is said even though the request had already failed
fixture; FAULT=commit-resets-cap,reject-cap,reject-write-2,reject-write-4 start; FAULT=
w gpu_reset_fan
js "$TMP/a.json" "d['ok'] is False and 'changed the power limit from 290 W to 304 W and it could not be put back' in d['error']" \
    && ok "RTM fix F1 L6: Fans back to automatic fails part way and the power limit the first \"r\" moved cannot be written back: said, not dropped" || { bad "F1 L6: $(writes)"; cat "$TMP/a.json"; }
# RTM fix p1-F22: Fans back to automatic when a fan file is there but cannot be read: never "the card's own fan settings are back"
fixture; chmod 000 "$F0/fan_zero_rpm_enable"; start
w gpu_reset_fan
js "$TMP/a.json" "d['ok'] is False and 'fan_zero_rpm_enable cannot be read' in d['error'] and 'own fan settings are back' not in json.dumps(d)" \
    && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	r" ] \
    && ok "RTM fix p1-F22: fan_zero_rpm_enable unreadable: the two readable files are reset, the answer names the one that is not (no full-success note)" || { bad "p1-F22: $(writes)"; cat "$TMP/a.json"; }
chmod 644 "$F0/fan_zero_rpm_enable"
# RTM fix p1-F7 (the decision of 2026-11-28): Go back to factory settings while CoolerControl controls the fan: the fan is left
# alone - no "r" (it resets the fan too) - the offsets go back line by line, and the answer says so
fixture; printf 'OD_SCLK_OFFSET:\n150Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-60mV\n' >"$D0/pp_od_clk_voltage"
mkdir -p "$R/proc/4245"; printf 'coolercontrold\n' >"$R/proc/4245/comm"; curvefile '0: 30C 20%\n1: 45C 35%\n2: 60C 60%\n3: 70C 80%\n4: 80C 100%\n' >"$F0/fan_curve"; start
w gpu_reset_defaults
js "$TMP/a.json" "d['ok'] is True and 'NOT reset: the fan, the memory clock. CoolerControl controls' in d['result']['note'] and 'On Linux before 7.3.9 that commit can also put the memory clock back to factory' in d['result']['note'] and 'To reset the rest too: quit CoolerControl (and turn its service off), then use Go back to factory settings (sysreport-search burner restore stock) again' in d['result']['note']" \
    && [ "$(writes)" = "pp_od_clk_voltage	vo 0|pp_od_clk_voltage	s 0|pp_od_clk_voltage	c|hwmon/hwmon4/power1_cap	304000000" ] \
    && [ "$(curve "$F0/fan_curve.committed")" = "0: 30C 20%|1: 45C 35%|2: 60C 60%|3: 70C 80%|4: 80C 100%" ] \
    && ok "RTM fix p1-F7: back to factory while CoolerControl runs: vo 0, s 0, c, factory power - no \"r\", CoolerControl's fan curve stays; the answer names what was NOT reset (fan, memory clock) and how to reset it (quit CoolerControl, then back to factory again)" || { bad "p1-F7: $(writes)"; cat "$TMP/a.json"; curve "$F0/fan_curve.committed"; }
# owner F6: the same rule - CoolerControl runs, but its settings set no graphics card's fan: the driver's own reset ("r")
fixture; printf 'OD_SCLK_OFFSET:\n150Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-60mV\n' >"$D0/pp_od_clk_voltage"
mkdir -p "$R/proc/4245"; printf 'coolercontrold\n' >"$R/proc/4245/comm"; ccconf; start
w gpu_reset_defaults
js "$TMP/a.json" "d['ok'] is True and 'CoolerControl controls' not in json.dumps(d)" && writes | tr '|' '\n' | grep -qP '^pp_od_clk_voltage\tr$' && ! writes | grep -q 'vo 0' \
    && ok "owner F6: back to factory while CoolerControl only reads the card's temperature: the driver's own reset (r), as without CoolerControl" || { bad "F6 factory reads-only: $(writes)"; cat "$TMP/a.json"; }
rm -rf "$R/proc/4245"
# L90: the OverDrive table opens but cannot be read (here: a folder, read gives EISDIR): a fan commit is not judged "inside the limits"
fixture; mv "$D0/pp_od_clk_voltage" "$TMP/od.keep"; mkdir "$D0/pp_od_clk_voltage"; start
w gpu_apply_zero_rpm '"zero_rpm":false'
js "$TMP/a.json" "d['ok'] is False and 'cannot be read as SRS knows it' in d['error']" && [ -z "$(writes)" ] && ok "RTM review L90: an OverDrive table that opens but cannot be read: no fan commit (never judged as an empty table), nothing written" || { bad "L90: $(writes)"; cat "$TMP/a.json"; }
rmdir "$D0/pp_od_clk_voltage"; mv "$TMP/od.keep" "$D0/pp_od_clk_voltage"
# L92: the return's "r" on a fan-staged card commits the table; a commit that moves the power limit (SMU 14) is written back right then
fixture; FAULT=suspend-after-7,commit-resets-cap start; FAULT=
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_voltage_offset "\"voltage_offset_mv\":-50,\"session\":\"$TOK\""
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/se.json"
for i in $(seq 1 60); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None' && break; sleep 0.2; done
[ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|hwmon/hwmon4/power1_cap	290000000|pp_od_clk_voltage	vo 0|pp_od_clk_voltage	s 0|pp_od_clk_voltage	m 1 1375|pp_od_clk_voltage	c|hwmon/hwmon4/power1_cap	290000000" ] && [ "$(cat "$H0/power1_cap")" = 290000000 ] \
    && ok "RTM review L92: the return's fan \"r\" moved the power limit (304 W): written back to 290 W at once, then 0 mV (and its commit checked the same way)" || { bad "L92: $(writes)"; cat "$TMP/st.json"; }
js "$TMP/st.json" 'd["result"]["last_return"]["message"].startswith("the card\x27s own automatic fan was put back first")' && ok "  ... and the return's outcome names that fan commit" || { bad "  ... L92 outcome"; cat "$TMP/st.json"; }
# RTM fix F1 L3: the return's fan "r" is answered with an error after it was handed over (it may have reached the card): the
# attempt is spent and said - no second "r" after every quiet wait
fixture; FAULT=suspend-after-5 start; FAULT=
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_voltage_offset "\"voltage_offset_mv\":-50,\"session\":\"$TOK\""
w gpu_apply_fan_curve "\"fan_curve\":\"$GOOD\",\"fan_full_c\":85,\"session\":\"$TOK\""
printf 'active\n' >"$D0/power/runtime_status"; : >"$LOG"
FAULT=reject-commit restart; FAULT=
for i in $(seq 1 120); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && break; sleep 0.2; done
sleep 2.5   # (two more quiet waits: a waiting return would write "r" again)
n=$(writes | tr '|' '\n' | grep -cP 'fan_curve\tr$')
[ "$n" = 1 ] && js "$TMP/st.json" 'd["result"]["last_return"]["ok"] is False and d["result"]["last_return"]["message"].startswith("the GPU service first wrote") and "may or may not have reached the card" in d["result"]["last_return"]["message"]' \
    && ok "RTM fix F1 L3: the return's fan \"r\" errors after it was handed over: one \"r\" only, the attempt is spent, and the outcome says it may have reached the card" \
    || { bad "F1 L3: $n x r, $(writes)"; cat "$TMP/st.json"; }
# the owner's answer of 2026-11-29: the automatic return of a power-limit-only change is not refused on a fan-staged card either
fixture; start
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/sb.json"
TOK=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["result"]["session"])' "$TMP/sb.json")
w gpu_apply_power_limit "\"power_limit_w\":280,\"session\":\"$TOK\""
python3 -I - "$F0/fan_curve" <<'PY2'
import sys
open(sys.argv[1], "w").write("OD_FAN_CURVE:\n0: 45C 30%\n1: 60C 58%\n2: 56C 60%\n3: 70C 85%\n4: 80C 100%\nOD_RANGE:\nFAN_CURVE(hotspot temp): 25C 100C\nFAN_CURVE(fan speed): 15% 100%\n")
PY2
: >"$LOG"; restart   # (the same boot: the session is taken up again, and the curve outside the rules marks the card fan-staged)
for i in $(seq 1 120); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && break; sleep 0.2; done
js "$TMP/st.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(writes)" = "hwmon/hwmon4/power1_cap	290000000" ] && [ "$(cat "$H0/power1_cap")" = 290000000 ] && grep -q "is marked fan-staged\|outside SRS's fan rules" "$TMP/daemon.log" \
    && ok "a power-limit-only return on a card marked fan-staged (a curve outside the rules found at the start): the start 290 W is put back, not refused" \
    || { bad "fan-staged power-only return: $(writes)"; cat "$TMP/st.json"; }
# L49: Fans back to automatic while a start-up profile is on and its note cannot be written
fixture; start
ask "{\"method\":\"set_boot_profile\",$ID0,\"name\":\"uv\",\"voltage_offset_mv\":-50}" >"$TMP/bp.json"
printf '33333333-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"; restart; chmod 500 "$STATE"; : >"$LOG"
w gpu_apply_zero_rpm '"zero_rpm":false'; js "$TMP/a.json" "d['ok'] is False and d['code'] == 'state-unwritable'" && [ -z "$(writes)" ] && ok "a start-up profile on and its note cannot be written: zero RPM is refused (state-unwritable)" || { bad "L49 zero: $(writes)"; cat "$TMP/bp.json" "$TMP/a.json"; }
w gpu_reset_fan; js "$TMP/a.json" "d['ok'] is True" && writes | grep -qP 'fan_curve\tr' && ok "  ... Fans back to automatic still works (the way out the fan-staged message names)" || { bad "L49 reset: $(writes)"; cat "$TMP/a.json"; }
chmod 700 "$STATE"

echo "== burner fan (command line)"
fixture; start
P() { nice -n 19 "$SRS" burner "$@" </dev/null; }
P fan status >"$TMP/o" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "fan curve (hotspot): 25 C 15 %, 39 C 19 %, 56 C 60 %, 70 C 85 %, 80 C 100 %" "$TMP/o" && grep -q "fans may stop when cool: on (below 30 C)" "$TMP/o" && grep -q "1840 RPM, 30 %" "$TMP/o" \
    && grep -q "SRS may change it now: yes" "$TMP/o" && grep -q "does not say whether the card's firmware runs it" "$TMP/o" && ok "fan status: the curve, zero RPM, the fan now, the rules, may change: yes" || { bad "fan status: $rc"; cat "$TMP/o"; }
P fan status --json >"$TMP/o.json" 2>&1; js "$TMP/o.json" 'd["fan_curve"] == "25:15,39:19,56:60,70:85,80:100" and d["zero_rpm"] is True and d["zero_rpm_stop_c"] == 30 and d["fan_rpm"] == 1840 and d["fan_percent"] == 30 and d["srs_may_change"] is True and d["rules"]["full_by_c"] == 85' && ok "fan status --json" || { bad "fan status json"; cat "$TMP/o.json"; }
P fan curve --suggest >"$TMP/o" 2>&1; rc=$?
SUG=$(head -1 "$TMP/o")
[ $rc = 0 ] && [ "$SUG" = "35:30,47:34,60:58,72:81,85:100" ] && grep -q "Nothing was changed" "$TMP/o" && [ -z "$(writes)" ] && ok "curve --suggest: $SUG, nothing written" || { bad "suggest: $rc"; cat "$TMP/o"; }
P fan curve "$GOOD" --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "needs --confirm fan=85" "$TMP/o" && [ -z "$(writes)" ] && ok "curve without a terminal and without --confirm fan=85: not sent" || { bad "curve no confirm"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=80 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "does not match" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... --confirm fan=80 (the curve reaches full speed at 85): not sent" || { bad "curve wrong confirm"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "pass --yes" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... without --yes and no terminal: not sent" || { bad "curve no yes"; cat "$TMP/o"; }
P fan curve "35:30,47:34,70:40,72:81,85:100" --confirm fan=85 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "40 % at 70 C is too slow" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... a curve outside SRS's rules: refused before anything is sent" || { bad "cli unsafe"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 --yes >"$TMP/o" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "A fan curve that is too slow can overheat the graphics card" "$TMP/o" && grep -q "Warranty" "$TMP/o" && grep -q "your responsibility" "$TMP/o" && grep -q "To undo" "$TMP/o" && grep -q "^Done. The card's fan: fan curve (hotspot): 35 C 30 %" "$TMP/o" \
    && [ "$(writes)" = "$FIRST" ] && ok "curve with --confirm fan=85 --yes: the warning (damage, warranty, responsibility, undo), then set - only fan_curve written" || { bad "cli curve: $rc"; cat "$TMP/o"; writes; }
: >"$LOG"
P fan zero-rpm off --yes >"$TMP/o" 2>&1; [ $? = 0 ] && grep -q "Fans may stop when cool (zero RPM)" "$TMP/o" && [ "$(writes)" = "gpu_od/fan_ctrl/fan_zero_rpm_enable	0|gpu_od/fan_ctrl/fan_zero_rpm_enable	c" ] && ok "zero-rpm off --yes" || { bad "cli zero off"; cat "$TMP/o"; }
P fan zero-rpm on --stop 60 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "above the highest zero-RPM stop temperature" "$TMP/o" && ok "zero-rpm on --stop 60: refused before sending" || { bad "cli zero 60"; cat "$TMP/o"; }
: >"$LOG"
P fan auto --yes >"$TMP/o" 2>&1; [ $? = 0 ] && [ "$(writes)" = "gpu_od/fan_ctrl/fan_curve	r|gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature	r|gpu_od/fan_ctrl/fan_zero_rpm_enable	r" ] && ok "fan auto --yes: the card's own settings back" || { bad "cli auto"; cat "$TMP/o"; writes; }
nodeny
fixture; : >"$R/run/lactd.sock"; start
P fan status >"$TMP/o" 2>&1; grep -q "SRS may change it now: no - LACT is running" "$TMP/o" && ok "LACT running: fan status says SRS may not change it, and why" || { bad "status lact"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "LACT controls this card's fan" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... burner fan curve: not sent" || { bad "cli lact"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 --yes --override-lact >"$TMP/o" 2>&1; [ $? = 2 ] && [ -z "$(writes)" ] && ok "  ... --override-lact is not an option of burner fan" || { bad "cli lact override"; cat "$TMP/o"; }
fixture; printf 'suspended\n' >"$D0/power/runtime_status"; start
P fan status >"$TMP/o" 2>&1; grep -q "asleep" "$TMP/o" && ! grep -q "fan curve (hotspot)" "$TMP/o" && ok "a card that is asleep: its fan files are not read (not woken)" || { bad "asleep status"; cat "$TMP/o"; }
grep -q "the card is asleep (powered down to save energy): its fan files were not read" "$TMP/o" && ! grep -q "offers no OverDrive fan curve" "$TMP/o" && ok "  ... and it says asleep - not \"the driver offers no OverDrive fan curve\" (phase 10 triple check)" || { bad "  ... asleep words"; cat "$TMP/o"; }
fixture; printf 'OD_FAN_CURVE:\n0: 25C 15%%\n1: 39C 19%%\n2: 56C 60%%\n3: 70C 85%%\n4: 80C 100%%\n' >"$F0/fan_curve"; start
P fan status >"$TMP/o" 2>&1; grep -q "the driver shows no range for its fan curve" "$TMP/o" && ! grep -q -- "-2147483648" "$TMP/o" && ok "a fan curve without OD_RANGE: \"the driver shows no range\", never the internal number" || { bad "no range words"; cat "$TMP/o"; }
P fan status --json >"$TMP/o.json" 2>&1; js "$TMP/o.json" 'd["range"] is None and d["srs_may_change"] is True' && ok "  ... --json: range null" || { bad "  ... json range"; cat "$TMP/o.json"; }
fixture; start; setstop 70
P fan zero-rpm on --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "stop temperature is 70 C" "$TMP/o" && [ -z "$(writes)" ] && ok "zero-rpm on (the card's own stop temperature 70 C): refused before sending, says 70 C" || { bad "cli zero 70"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "zero RPM is on with a stop temperature of 70 C" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... a curve then: refused before sending" || { bad "cli curve zero 70"; cat "$TMP/o"; }
fixture; printf '1\n' >"$H0/pwm1_enable"; start
P fan status >"$TMP/o" 2>&1; grep -q "pwm1_enable = 1" "$TMP/o" && ok "pwm1_enable = 1 (manual): fan status says the firmware does not follow a curve" || { bad "status pwm manual"; cat "$TMP/o"; }
P fan curve "$GOOD" --confirm fan=85 --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "fixed speed" "$TMP/o" && [ -z "$(writes)" ] && ok "  ... a curve: refused before sending" || { bad "cli pwm manual"; cat "$TMP/o"; }

P search vram --step 0 >"$TMP/o" 2>&1; [ $? = 2 ] && grep -qF -- "--step 0 is not a step" "$TMP/o" && ok "burner search vram --step 0: refused in plain words (not the default step)" || { bad "step 0"; cat "$TMP/o"; }

echo "== burner live: the live values and \"limited by\" (read only)"
fixture; start
DL0=$(wc -l < "$TMP/daemon.log")
P live >"$TMP/o" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "2805 MHz  912 mV  95 C hotspot  72 C memory  231 W  1840 RPM  fan 30 %  limited by: power, temperature (PPT0, TEMP_HOTSPOT)" "$TMP/o" && ok "one line: clock, voltage, hotspot, memory, power, fan, limited by: power, temperature" || { bad "live: $rc"; cat "$TMP/o"; }
P live --seconds 2 --interval-ms 500 --csv "$TMP/live.csv" >"$TMP/o" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(head -1 "$TMP/live.csv")" = "seconds,clock_mhz,voltage_mv,hotspot_c,edge_c,memory_c,power_w,fan_rpm,fan_percent,limited_by,firmware_reasons" ] \
    && [ "$(wc -l < "$TMP/live.csv")" = 5 ] && sed -n 2p "$TMP/live.csv" | grep -qE '^0\.[0-9],2805,912,95\.0,61\.0,72\.0,231\.0,1840,30,"power, temperature","PPT0, TEMP_HOTSPOT"$' \
    && ok "--csv: a header and 4 samples (2 s every 500 ms) with every value" || { bad "live csv: $rc"; cat "$TMP/o"; cat "$TMP/live.csv"; }
P live --csv "$TMP/live.csv" >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "never written over" "$TMP/o" && ok "  ... an existing file is never written over" || { bad "csv overwrite"; cat "$TMP/o"; }
ln -s "$TMP/elsewhere" "$TMP/link.csv"; P live --csv "$TMP/link.csv" >"$TMP/o" 2>&1; [ $? = 2 ] && [ ! -e "$TMP/elsewhere" ] && ok "  ... nor a link followed" || bad "csv link"
fixture nothing; start; P live >"$TMP/o" 2>&1; grep -q "limited by: nothing holds it back" "$TMP/o" && ok "no throttler bit on: \"nothing holds it back\"" || { bad "nothing"; cat "$TMP/o"; }
fixture none; start; P live >"$TMP/o" 2>&1; grep -q "limited by: not reported" "$TMP/o" && ok "no gpu_metrics file: \"not reported\" (never \"nothing\")" || { bad "none"; cat "$TMP/o"; }
fixture unknown; start; P live >"$TMP/o" 2>&1; grep -q "limited by: not reported" "$TMP/o" && ok "a gpu_metrics layout SRS does not know: \"not reported\"" || { bad "unknown"; cat "$TMP/o"; }
fixture; printf 'suspended\n' >"$D0/power/runtime_status"; start; P live >"$TMP/o" 2>&1; grep -q "asleep (not read, not woken)" "$TMP/o" && ok "a card that is asleep: not read, not woken" || { bad "live asleep"; cat "$TMP/o"; }
fixture; printf '99999999999999999999\n' >"$H0/temp3_input"; start; P live >"$TMP/o" 2>&1; grep -q "C hotspot" "$TMP/o" && ! grep -q "C memory" "$TMP/o" && ok "a memory temperature a sensor cannot mean (99999999999999999999): not shown (phase 10 triple check)" || { bad "live bound"; cat "$TMP/o"; }
fixture; python3 -I - "$D0/gpu_metrics" <<'PY2'
import sys; p = sys.argv[1]; b = bytearray(open(p, "rb").read()); b[0] = 0xff; b[1] = 0xff; open(p, "wb").write(bytes(b))
PY2
start; P live >"$TMP/o" 2>&1; grep -q "limited by: not reported" "$TMP/o" && ok "a gpu_metrics whose header size (65535) is not the bytes read (120): \"not reported\"" || { bad "metrics size"; cat "$TMP/o"; }
fixture; start; P live --seconds 2 --interval-ms 500 >/dev/full 2>"$TMP/e"; [ $? = 2 ] && grep -q "could not be written" "$TMP/e" && ok "burner live to a full disk (/dev/full): exit 2, said" || { bad "live dev full"; cat "$TMP/e"; }
P live --csv - >/dev/full 2>"$TMP/e"; [ $? = 2 ] && ok "  ... --csv - to /dev/full: exit 2" || { bad "live csv dev full"; cat "$TMP/e"; }
fixture; printf 'auto\n' >"$D0/power/control"; printf '2000\n' >"$D0/power/autosuspend_delay_ms"; start
mkdir -p "$R/sys/class/drm/card0-DP-1"; printf 'disconnected\n' >"$R/sys/class/drm/card0-DP-1/status"
P live --seconds 6 --interval-ms 1000 --csv "$TMP/sleep.csv" >"$TMP/o" 2>"$TMP/e"; rc=$?
[ $rc = 0 ] && grep -q "paused so the card can sleep - one reading every 3.0 s" "$TMP/e" && [ "$(wc -l < "$TMP/sleep.csv")" = 3 ] && ok "a card that may sleep (power control auto, no screen): one reading every autosuspend delay + 1 s (2 in 6 s), said" || { bad "live sleep gap: $rc $(wc -l < "$TMP/sleep.csv")"; cat "$TMP/e"; }
printf 'connected\n' >"$R/sys/class/drm/card0-DP-1/status"
P live --seconds 2 --interval-ms 500 --csv "$TMP/sleep2.csv" >"$TMP/o" 2>"$TMP/e"; [ "$(wc -l < "$TMP/sleep2.csv")" = 5 ] && ! grep -q paused "$TMP/e" && ok "  ... with a screen connected: every 500 ms as asked" || { bad "live connected"; cat "$TMP/e"; }
[ -z "$(writes)" ] && [ ! -s "$LOG" ] && ok "burner live wrote nothing to the card (the made-up driver's log is empty)" || bad "live wrote: $(writes)"
tail -n +$((DL0 + 1)) "$TMP/daemon.log" | grep -q 'gpu_apply\|gpu_reset\|tuning_session' && bad "a write request reached the service during the read-only part" || ok "  ... and asked SRS's GPU service for no change (its log has none)"

echo "== burner csv: a search's run as CSV (read only)"
RUNS=$XDG_STATE_HOME/srs/burner-runs; mkdir -p "$RUNS"
cat >"$RUNS/undervolt-20261126-120000-c1.json" <<'EOF'
{"format":"srs-burner-run","kind":"undervolt","run":"undervolt-20261126-120000-c1","steps":[{"value":0,"final":false,"verdict":"pass","failure":"","detail":"","seconds":60,"planned_seconds":60,"gflops":7012.5,"errors":0,"hot_c":81,"power_w":288,"clock_mhz":2950},{"value":-10,"final":false,"verdict":"fail","failure":"wrong-results","detail":"=HYPERLINK(\"x\"), 3 wrong","seconds":12,"planned_seconds":60,"gflops":7020.1,"errors":3,"hot_c":80,"power_w":287,"clock_mhz":2960},{"value":20,"final":true,"verdict":"pass","failure":"","detail":"","seconds":60,"planned_seconds":60,"gflops":7000.0,"errors":0,"hot_c":79,"power_w":286,"clock_mhz":2945}]}
EOF
P csv undervolt-20261126-120000-c1 >"$TMP/run.csv" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(head -1 "$TMP/run.csv")" = "run,search,value_mv,final_check,verdict,failure,seconds,gflops,errors,hottest_c,power_w,clock_mhz,watts,bandwidth_gbs,detail" ] && [ "$(wc -l < "$TMP/run.csv")" = 4 ] \
    && sed -n 3p "$TMP/run.csv" | grep -qF "undervolt-20261126-120000-c1,undervolt,-10,no,fail,wrong-results,12,7020.1,3,80,287,2960,,,\"'=HYPERLINK(\"\"x\"\"), 3 wrong\"" \
    && ok "a run's steps as CSV (value, verdict, failure, seconds, speed, errors, hottest, power, clock); a detail starting with = is not a formula" || { bad "csv run: $rc"; cat "$TMP/run.csv"; }
P csv undervolt-20261126-120000-c1 --out "$TMP/run2.csv" >"$TMP/o" 2>&1; [ $? = 0 ] && cmp -s "$TMP/run.csv" "$TMP/run2.csv" && ok "  ... --out FILE: the same, in a new file" || { bad "csv out"; cat "$TMP/o"; }
P csv ../../etc/passwd >"$TMP/o" 2>&1; [ $? = 1 ] && ok "  ... a path that is not a run record: refused" || { bad "csv path"; cat "$TMP/o"; }
P csv 'bad name' >"$TMP/o" 2>&1; [ $? = 2 ] && ok "  ... a run name with a space: refused" || bad "csv name"
# 3.0 phase 10 triple check (M1): a stray } in the steps never loops; nothing is written for a broken record
printf '%s' '{"format":"srs-burner-run","kind":"undervolt","run":"u2","steps":[{"value":0,"seconds":60},{"value":-10,"seconds":1},"gflops":7020.1,"errors":3}]}' >"$RUNS/u2.json"
timeout 10 nice -n 19 "$SRS" burner csv u2 --out "$TMP/u2.csv" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 1 ] && [ ! -e "$TMP/u2.csv" ] && grep -q "not a search's run record\|broken" "$TMP/o" && ok "a run record with a stray } in its steps: refused at once (exit 1), no file left (it looped and filled the disk before)" || { bad "csv stray brace: $rc"; cat "$TMP/o"; ls -la "$TMP/u2.csv" 2>/dev/null; }
timeout 10 nice -n 19 "$SRS" burner csv u2 </dev/null >"$TMP/o" 2>&1; [ $? = 1 ] && [ "$(wc -l < "$TMP/o")" -le 2 ] && ok "  ... to standard output too (no endless lines)" || { bad "csv stray stdout"; head -3 "$TMP/o"; }
printf '%s' '{"kind":"=1+2,x","run":"r3","steps":[{"value":-10,"verdict":"pass"}]}' >"$RUNS/r3.json"
P csv r3 >"$TMP/o" 2>&1; sed -n 2p "$TMP/o" | grep -qF "r3,\"'=1+2,x\",-10," && ok "a kind of =1+2,x: quoted with a ' in front (no formula, no extra column)" || { bad "csv kind"; cat "$TMP/o"; }
P csv undervolt-20261126-120000-c1 >/dev/full 2>"$TMP/e"; [ $? = 2 ] && grep -q "could not be written" "$TMP/e" && ok "burner csv to a full disk (/dev/full): exit 2" || { bad "csv dev full"; cat "$TMP/e"; }
mkfifo "$RUNS/pipe.json"; timeout 5 nice -n 19 "$SRS" burner csv pipe </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "not a plain file" "$TMP/o" && ok "a pipe (FIFO) in place of a run record: refused at once (it hung before)" || { bad "csv fifo: $rc"; cat "$TMP/o"; }
rm -f "$RUNS/pipe.json"

echo "== the launch-option helper and the line it builds"
fixture; start
PROFD=$XDG_CONFIG_HOME/srs/gpu-profiles
P profile save 'Game (quiet) 1' --voltage-offset -50 --yes >"$TMP/o" 2>&1 || { bad "profile save"; cat "$TMP/o"; }
P launch-options 'Game (quiet) 1' >"$TMP/o" 2>&1; rc=$?
LINE=$(sed -n '2p' "$TMP/o" | sed 's/^  //')
WRAP=$(sed -n '5p' "$TMP/o" | sed 's/^  //')
[ $rc = 0 ] && [ "$LINE" = "sysreport-search burner profile apply 'Game (quiet) 1' --until-exit --yes -- %command%" ] && [ "$WRAP" = "sysreport-search burner profile apply 'Game (quiet) 1' --until-exit --yes --" ] \
    && grep -q "never edits Steam's or a launcher's files" "$TMP/o" && [ -z "$(writes)" ] && ok "launch-options: the Steam line and the wrapper line, quoted; nothing changed" || { bad "launch text: $rc"; cat "$TMP/o"; }
P launch-options 'no such' >"$TMP/o" 2>&1; [ $? = 2 ] && ok "  ... a profile that does not exist: refused" || bad "launch no such"
APPIMAGE=/nonexistent/SRS.AppImage P launch-options 'Game (quiet) 1' >"$TMP/o" 2>&1; grep -q "^  sysreport-search burner profile apply" "$TMP/o" && ok "  ... an \$APPIMAGE that is not a file is not used" || bad "appimage"
cp "$SRS" "$TMP/SRS-x86_64.AppImage"; APPIMAGE=$TMP/SRS-x86_64.AppImage APPDIR=$(dirname "$SRS") P launch-options 'Game (quiet) 1' >"$TMP/o" 2>&1; grep -q "^  $TMP/SRS-x86_64.AppImage burner profile apply" "$TMP/o" && ok "  ... an AppImage's line starts the AppImage itself (this program runs from inside its \$APPDIR)" || { bad "appimage path"; cat "$TMP/o"; }
APPIMAGE=$TMP/SRS-x86_64.AppImage APPDIR=$TMP/home P launch-options 'Game (quiet) 1' >"$TMP/o" 2>&1; grep -q "^  sysreport-search burner profile apply" "$TMP/o" && ok "  ... \$APPIMAGE of ANOTHER AppImage (this program is not inside its \$APPDIR): not used (phase 10 triple check)" || { bad "other appimage"; cat "$TMP/o"; }
mkdir -p "$TMP/R&D (x)"; cp "$SRS" "$TMP/R&D (x)/SRS.AppImage"
APPIMAGE="$TMP/R&D (x)/SRS.AppImage" APPDIR=$(dirname "$SRS") P launch-options 'Game (quiet) 1' >"$TMP/o" 2>&1
QLINE=$(sed -n '2p' "$TMP/o" | sed 's/^  //')
[ "$QLINE" = "'$TMP/R&D (x)/SRS.AppImage' burner profile apply 'Game (quiet) 1' --until-exit --yes -- %command%" ] && ok "  ... an AppImage in a folder named \"R&D (x)\": its path single-quoted" || { bad "quoted exe: $QLINE"; cat "$TMP/o"; }
# the line itself, as a launcher runs it (sh -c, the game a stand-in that reports the card's voltage while it runs)
GAME="$TMP/game.sh"
printf '#!/bin/sh\nsed -n "/^OD_VDDGFX_OFFSET:/{n;p}" "%s/pp_od_clk_voltage.committed" >"%s/during"\nexit 7\n' "$D0" "$TMP" >"$GAME"; chmod +x "$GAME"
CMDLINE=$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$GAME|")
: >"$LOG"
sh -c "$CMDLINE" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 7 ] && [ "$(cat "$TMP/during" 2>/dev/null)" = "-50mV" ] && [ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0mV" ] \
    && ok "the line run by a shell: -50 mV while the game ran, back to 0 mV after it, the game's exit code (7) passed on" || { bad "until-exit: rc $rc during $(cat "$TMP/during" 2>/dev/null)"; cat "$TMP/o"; writes; }
[ "$(writes)" = "pp_od_clk_voltage	vo -50|pp_od_clk_voltage	s 0|pp_od_clk_voltage	m 1 1375|pp_od_clk_voltage	c|pp_od_clk_voltage	vo 0|pp_od_clk_voltage	s 0|pp_od_clk_voltage	m 1 1375|pp_od_clk_voltage	c" ] && ok "  ... the writes: the profile, then the session's return - nothing else" || bad "  ... writes: $(writes)"
grep -q "is on the card while" "$TMP/o" && grep -q "the card is back on what it had before" "$TMP/o" && ok "  ... and it says so (on standard error)" || { bad "  ... words"; cat "$TMP/o"; }
# 3.0 phase 10 triple check: the quoted line from the "R&D (x)" folder, run by a shell - the game starts
fixture; start; rm -f "$TMP/during"
sh -c "$(printf '%s' "$QLINE" | sed "s|%command%|$GAME|")" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 7 ] && [ "$(cat "$TMP/during" 2>/dev/null)" = "-50mV" ] && ok "  ... that quoted line, run by a shell: the game starts with the profile on (-50 mV), exit 7" || { bad "quoted line run: $rc"; cat "$TMP/o"; }
# the game's standard output is its own: nothing of SRS's goes there (also when the profile is NOT applied)
OUTG="$TMP/outgame.sh"; printf '#!/bin/sh\necho GAME-OUT\nexit 0\n' >"$OUTG"; chmod +x "$OUTG"
fixture; start
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$OUTG|")" </dev/null >"$TMP/so" 2>"$TMP/se"; rc=$?
[ $rc = 0 ] && [ "$(cat "$TMP/so")" = "GAME-OUT" ] && grep -q "is on the card while" "$TMP/se" && ok "the game's standard output holds only the game's own output (SRS's words on standard error)" || { bad "stdout clean: $(cat "$TMP/so")"; cat "$TMP/se"; }
fixture; : >"$R/run/lactd.sock"; start
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$OUTG|")" </dev/null >"$TMP/so" 2>"$TMP/se"; rc=$?
[ $rc = 0 ] && [ "$(cat "$TMP/so")" = "GAME-OUT" ] && grep -q "Not sent\|NOT applied" "$TMP/se" && ok "  ... also when nothing is applied (LACT): the reason goes to standard error" || { bad "stdout clean lact: $(cat "$TMP/so")"; cat "$TMP/se"; }
# a second game while the first runs: NOT applied (one tuning session at a time), and it still starts
SLOW2="$TMP/slow2.sh"; printf '#!/bin/sh\nsleep 3\nexit 0\n' >"$SLOW2"; chmod +x "$SLOW2"
fixture; start
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$SLOW2|")" </dev/null >"$TMP/o1" 2>&1 & G1=$!
for i in $(seq 1 50); do grep -q "is on the card while" "$TMP/o1" 2>/dev/null && break; sleep 0.1; done
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$OUTG|")" </dev/null >"$TMP/so" 2>"$TMP/se"; rc=$?
wait $G1
[ $rc = 0 ] && [ "$(cat "$TMP/so")" = "GAME-OUT" ] && grep -q "was NOT applied" "$TMP/se" && grep -q "the card is back on what it had before" "$TMP/o1" \
    && ok "a second game while the first runs: NOT applied (one session at a time), it still starts; the first ends normally" || { bad "second game: $rc"; cat "$TMP/se"; cat "$TMP/o1"; }
# the wrapper killed (SIGKILL) while the game runs: the game goes on; the service puts the card back after the heartbeat limit and the quiet wait
SLOW3="$TMP/slow3.sh"; printf '#!/bin/sh\nsleep 14\nexit 0\n' >"$SLOW3"; chmod +x "$SLOW3"
fixture; start
python3 -I - "$SRS" "$SLOW3" "$TMP/o" "$TMP/gamepid" <<'PY2'
import os, signal, subprocess, sys, time
srs, game, log, gp = sys.argv[1:5]
with open(log, "wb") as lf:
    p = subprocess.Popen([srs, "burner", "profile", "apply", "Game (quiet) 1", "--until-exit", "--yes", "--", game], stdin=subprocess.DEVNULL, stdout=lf, stderr=lf)
    for i in range(80):
        time.sleep(0.1)
        if b"is on the card while" in open(log, "rb").read(): break
    time.sleep(0.5)
    kids = [int(x) for x in open("/proc/%d/task/%d/children" % (p.pid, p.pid)).read().split()]
    p.send_signal(signal.SIGKILL); p.wait()
    open(gp, "w").write(str(kids[0]) if kids else "")
PY2
GP=$(cat "$TMP/gamepid"); sleep 1
[ -n "$GP" ] && kill -0 "$GP" 2>/dev/null && [ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "-50mV" ] && ok "the wrapper killed (SIGKILL): the game goes on, the profile still on (-50 mV)" || bad "sigkill wrapper: game $GP"
for i in $(seq 1 100); do [ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0mV" ] && break; sleep 0.2; done
[ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0mV" ] && ok "  ... the service puts the card back by itself (0 mV) after its heartbeat limit and quiet wait" || bad "  ... not put back"
[ -n "$GP" ] && kill "$GP" 2>/dev/null

# the service gone while the game runs: the wrapper does not claim the card goes back by itself
SLOW="$TMP/slow.sh"; printf '#!/bin/sh\nsleep 2\nexit 0\n' >"$SLOW"; chmod +x "$SLOW"
fixture; start
KP=$DPID; ( sleep 1; kill "$KP" 2>/dev/null ) & BG=$!
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$SLOW|")" </dev/null >"$TMP/o" 2>&1; rc=$?; wait $BG; wait "$KP" 2>/dev/null
DPID=
[ $rc = 0 ] && grep -q "did not answer" "$TMP/o" && grep -q "within 10 minutes" "$TMP/o" && ! grep -q "puts the card back by itself after its quiet wait\.$" "$TMP/o" && ok "the service gone while the game runs: it says the card may still run the profile, and when it goes back" || { bad "service gone words: $rc"; cat "$TMP/o"; }
# Ctrl-C on a terminal reaches the game once (the terminal sends it to both; SRS does not send it again)
# (3.0 RTM final fixes F2 M1: a test started with SIGINT ignored - any "cmd &" from a script - passed that on to the game,
# whose trap then cannot be set, so the checks failed in background runs. Python puts SIGINT back to default first; the
# game writes int-ready once its trap is set, and the signal is sent only then - no sleep margin)
INTG="$TMP/intgame.sh"; printf '#!/bin/sh\nn=0\ntrap '"'"'n=$((n+1))'"'"' INT\necho ready >"%s/int-ready"\ni=0\nwhile [ $i -lt 30 ]; do sleep 0.1; i=$((i+1)); done\necho $n >"%s/ints"\nexit 0\n' "$TMP" "$TMP" >"$INTG"; chmod +x "$INTG"
fixture; start; rm -f "$TMP/ints" "$TMP/int-ready"
python3 -I - "$SRS" "$INTG" "$TMP/int-ready" <<'PY2' >"$TMP/o" 2>&1
import os, pty, signal, sys, time, select
srs, game, ready = sys.argv[1], sys.argv[2], sys.argv[3]
signal.signal(signal.SIGINT, signal.SIG_DFL)
pid, fd = pty.fork()
if pid == 0:
    os.execv(srs, [srs, "burner", "profile", "apply", "Game (quiet) 1", "--until-exit", "--yes", "--", game])
end = time.time() + 30; sent = False; out = b""
while time.time() < end:
    r, _, _ = select.select([fd], [], [], 0.1)
    if r:
        try: out += os.read(fd, 4096)
        except OSError: break
    if not sent and os.path.exists(ready): os.write(fd, b"\x03"); sent = True
    p, st = os.waitpid(pid, os.WNOHANG)
    if p: break
print(out.decode("utf-8", "replace"))
PY2
[ "$(cat "$TMP/ints" 2>/dev/null)" = 1 ] && ok "Ctrl-C on a terminal: the game gets SIGINT once, not twice" || { bad "ctrl-c count: $(cat "$TMP/ints" 2>/dev/null)"; cat "$TMP/o"; }
fixture; start; rm -f "$TMP/ints" "$TMP/int-ready"
python3 -I - "$SRS" "$INTG" "$TMP/o" "$TMP/int-ready" <<'PY2'
import os, signal, subprocess, sys, time
srs, game, log, ready = sys.argv[1:5]
signal.signal(signal.SIGINT, signal.SIG_DFL)
with open(log, "wb") as lf:
    p = subprocess.Popen([srs, "burner", "profile", "apply", "Game (quiet) 1", "--until-exit", "--yes", "--", game], stdin=subprocess.DEVNULL, stdout=lf, stderr=lf)
    for i in range(300):
        if os.path.exists(ready): break
        time.sleep(0.05)
    p.send_signal(signal.SIGINT)   # (kill(): SI_USER - to the wrapper alone)
    p.wait(timeout=30)
PY2
[ "$(cat "$TMP/ints" 2>/dev/null)" = 1 ] && ok "  ... a SIGINT sent to the wrapper alone is passed on to the game (once)" || { bad "forward int: $(cat "$TMP/ints" 2>/dev/null)"; cat "$TMP/o"; }
fixture; : >"$R/run/lactd.sock"; start
sh -c "$CMDLINE" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 7 ] && [ -z "$(writes)" ] && grep -q "was NOT applied" "$TMP/o" && ok "LACT running: nothing is applied, the game still runs (exit 7), and it says why" || { bad "until-exit lact: $rc"; cat "$TMP/o"; writes; }
LONG="$TMP/long.sh"
printf '#!/bin/sh\nsleep 12\nsed -n "/^OD_VDDGFX_OFFSET:/{n;p}" "%s/pp_od_clk_voltage.committed" >"%s/during-long"\nexit 3\n' "$D0" "$TMP" >"$LONG"; chmod +x "$LONG"
fixture; start
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|$LONG|")" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 3 ] && [ "$(cat "$TMP/during-long" 2>/dev/null)" = "-50mV" ] && [ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0mV" ] && ! grep -q "ended the tuning session while the program ran" "$TMP/o" \
    && ok "a game that runs 12 s (longer than the service's 8 s heartbeat limit here): the heartbeat keeps the session, -50 mV until its end, then 0 mV" || { bad "long game: rc $rc during $(cat "$TMP/during-long" 2>/dev/null)"; cat "$TMP/o"; }
fixture; FAULT=reject-vo start; FAULT=
sh -c "$CMDLINE" </dev/null >"$TMP/o" 2>&1; rc=$?
for i in $(seq 1 50); do ask '{"method":"status"}' >"$TMP/st.json"; js "$TMP/st.json" 'd["result"]["session"] is None' && break; sleep 0.1; done
[ $rc = 7 ] && grep -q "was NOT applied" "$TMP/o" && js "$TMP/st.json" 'd["result"]["session"] is None' && ok "the driver refuses the profile's value: the game still runs (exit 7), and the tuning session the line began is ended at once (none open within 5 s)" || { bad "until-exit reject: $rc"; cat "$TMP/o"; cat "$TMP/st.json"; }
fixture; start
P profile apply 'Game (quiet) 1' --until-exit --yes --confirm voltage=-50 -- "$GAME" >"$TMP/o" 2>&1; [ $? = 2 ] && [ ! -e "$TMP/during2" ] && ok "--until-exit refuses --confirm (a launch line is for a profile inside the rated limits)" || { bad "until confirm"; cat "$TMP/o"; }
P profile apply 'Game (quiet) 1' --until-exit --yes >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "name the program after --" "$TMP/o" && ok "--until-exit without a program: refused" || { bad "until no prog"; cat "$TMP/o"; }
P profile apply 'Game (quiet) 1' --yes -- "$GAME" >"$TMP/o" 2>&1; [ $? = 2 ] && grep -q "only with --until-exit" "$TMP/o" && ok "a program after -- without --until-exit: refused" || { bad "prog without until"; cat "$TMP/o"; }
fixture; start
sh -c "$(printf '%s' "$LINE" | sed "s|^sysreport-search|$SRS|; s|%command%|/nonexistent/game|")" </dev/null >"$TMP/o" 2>&1; rc=$?
[ $rc = 127 ] && [ "$(sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0mV" ] && ok "a game that cannot be started: exit 127, and the card is back on 0 mV" || { bad "until 127: $rc"; cat "$TMP/o"; }
nodeny

[ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
! grep -qE 'BLOCKED' "$TMP/all-writes.log" && ok "no write reached a real file (no BLOCKED in the whole test)" || bad "BLOCKED: $(grep BLOCKED "$TMP/all-writes.log" | head -3)"
! grep -qE 'pwm1|fan_minimum_pwm|fan_target_temperature|acoustic' "$TMP/all-writes.log" && ok "pwm1, pwm1_enable, fan_minimum_pwm, fan_target_temperature and the acoustic thresholds were never written" || bad "a forbidden fan file: $(grep -E 'pwm1|fan_minimum|fan_target|acoustic' "$TMP/all-writes.log" | head -3)"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "burner-fan-test: all ok" || echo "burner-fan-test: SOME FAILED"
exit $fail

