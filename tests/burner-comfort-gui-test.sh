#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-comfort-gui-test.sh - the SRS Burner tab's comfort features (SRS 3.0) under Xvfb on the made-up RX 9070 XT:
# Try a setting's Fan section (the fan curve dialog with its large warning and the typed full-speed temperature, zero
# RPM, back to automatic; all greyed with the reason while LACT or CoolerControl run), the live strip under every page
# (live values, "limited by"), its chart fold (keep a sample set, compare with it, export CSV), and the Profiles page's
# Launch options... dialog. Only fan files are ever written (the made-up driver's record); the read-only parts write
# nothing to the card. SRS_SHOT_DIR=docs/images also saves the guide's screenshots (from the made-up card only).
#
#   tests/burner-comfort-gui-test.sh SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-search-gui-test.sh - the service's TEST build on a scratch socket with the recording fake
# amdgpu on a made-up /sys, /proc, /run and /etc (LACT and CoolerControl only as made-up files there), Xvfb on its own
# display, a PRIVATE D-Bus bus that activates nothing, a private runtime folder, throw-away HOME and XDG folders, no
# portal, no Wayland; the leak watch before and after every window. No GPU load. Never the real /sys, service, LACT,
# CoolerControl or Steam.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
SRS=${1:-}; GUI=${2:-}; BIN=${3:-${BURNERD_TEST_BIN:-}}; SHIM=${4:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$GUI" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); GUI=$(abs "$GUI"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsc.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsc.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= XPID= GPID= RPID= HPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$RPID" ] && kill -9 "$RPID" 2>/dev/null
    [ -n "$HPID" ] && kill -9 "$HPID" 2>/dev/null
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${RPID:-} ${HPID:-} ${DPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null   # (3.0 triple check: the helpers it ended are gone before it exits)
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }

# ---------------------------------------------------------------- leak watch: the real desktop's helpers and mounts
ME=$(id -u)
# (3.0 triple check: the program's name from its command line - "comm" is cut to 15 characters, so xdg-desktop-portal
#  read "xdg-desktop-por" and the old pattern never matched a portal)
helpers() { ps -u "$ME" -o pid=,args= | awk '{ n = $2; sub(".*/", "", n) } n ~ /^(gvfsd|xdg-[a-z-]*portal|xdg-permission-store|kwalletd|gnome-keyring)/ { print $1, n }' | sort; }
mounts() { awk -v p="/run/user/$ME" '$5 ~ "^"p { print $5 }' /proc/self/mountinfo | sort; }
helpers >"$TMP/helpers.before"; mounts >"$TMP/mounts.before"
leakcheck() {
    helpers >"$TMP/helpers.now"; mounts >"$TMP/mounts.now"
    local nh; nh=$(comm -13 "$TMP/helpers.before" "$TMP/helpers.now")
    if [ -n "$nh" ] || ! cmp -s "$TMP/mounts.before" "$TMP/mounts.now"; then
        bad "$1: a desktop helper started or a mount changed - STOP and fix the isolation first: ${nh:-} $(diff "$TMP/mounts.before" "$TMP/mounts.now" | tail -3)"
        exit 1
    fi
    ok "$1: no new gvfsd / portal / kwalletd / gnome-keyring process, /run/user/$ME mounts unchanged"
}


export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$ME" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon4
F0=$D0/gpu_od/fan_ctrl
LOG=$TMP/writes.log
UEV=$TMP/uevents
KMSG=$TMP/kmsg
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
mkdir -p "$R/usr/share/libdrm"
writes() { grep -v $'\tforeign' "$LOG" | cut -f1,2 | sed 's|^sys/class/drm/card0/device/||' | paste -sd'|'; }
SOCK=$TMP/bd.sock CONF=$TMP/etc/srs-burnerd.conf STATE=$TMP/state
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV SRS_TEST_KMSG=$KMSG
start() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    : >| "$UEV"; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
    env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon.log" && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
mkcard() { fixture "$@"; mkdir -p "$R/usr/share/libdrm"; printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"; }
mkcard; start

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"
# gui KIND TAG: the window with $TMP/script-TAG for the Try page (try), the live strip (live) or the Profiles page (prof)
gui() {
    local var=SRS_TEST_BURNER kind=$1 tag=$2
    [ "$kind" = live ] && var=SRS_TEST_LIVE
    [ "$kind" = prof ] && var=SRS_TEST_PROFILE
    leakcheck "before the window ($tag)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d "${var}_SCRIPT=$TMP/script-$tag" "${var}_LOG=$TMP/gui-$tag.log" \
        timeout 180 nice -n 19 ${GUIWRAP:-} "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$tag.out" 2>&1
    grep -q "script: end\|script: quit\|script: done" "$TMP/gui-$tag.log" 2>/dev/null || { bad "$tag: the script did not finish"; tail -20 "$TMP/gui-$tag.out"; tail -20 "$TMP/gui-$tag.log"; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    leakcheck "after the window ($tag)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
# shotok TAG NAME...: right after the window TAG, its screenshots must be there (RTM review L52: one run of two missed
# burner-fan-lact.png and the log that could say why was gone); when one is missing, say what the window logged
shotok() {
    local tag=$1 f; shift
    for f in "$@"; do
        [ -s "$SHOTS/$f.png" ] && continue
        bad "screenshot $f.png missing right after the window '$tag'; its log said:"
        grep -n "^shot\|^> shot" "$TMP/gui-$tag.log" 2>/dev/null | sed 's/^/        /'
        tail -15 "$TMP/gui-$tag.log" 2>/dev/null | sed 's/^/        | /'
    done
}
widthok() {
    local w m
    w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    m=$(sed -n 's/^window width: [0-9]* (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    [ -n "$w" ] && [ "$w" -gt 0 ] && [ "$w" -le 1600 ] && [ -n "$m" ] && [ "$m" -le 1600 ] && ok "$2: the window is $w pixels wide (smallest $m), at most 1600" || bad "$2: window width '$w', smallest '$m'"
}

echo "== Try a setting: the Fan section and its fan curve dialog"
: >"$LOG"
cat >"$TMP/script-fan" <<EOF
dump
click fan-curve
dialog
dialog-type 0 79
dialog
dialog-type 0 80
dialog
dialog-scroll-end
shot $SHOTS/burner-fan-curve.png
dialog-press Set this fan curve
dialog
dialog-press Close
dump
shot-page $SHOTS/burner-fan.png
click fan-zero
dialog
dialog-tick 0
dialog-press Set it
dialog-press Close
click fan-auto
dialog
dialog-press Back to automatic
dialog-press Close
dump
quit
EOF
gui try fan
shotok fan burner-fan-curve burner-fan
L=$TMP/gui-fan.log
sect "$L" 1 >"$TMP/f1"; sect "$L" 3 >"$TMP/f2"; sect "$L" 5 >"$TMP/f3"; sect "$L" 7 >"$TMP/f4"; sect "$L" 13 >"$TMP/f5"; sect "$L" 16 >"$TMP/f6"; sect "$L" 24 >"$TMP/f7"; sect "$L" 11 >"$TMP/f5d"
has "$TMP/f1" "fan: fan curve (hotspot): 25 C 15 %, 39 C 19 %, 56 C 60 %, 70 C 85 %, 80 C 100 %; fans may stop when cool: on (below 30 C); now 1840 RPM, 30 %" "the Fan section shows the card's curve, zero RPM and the fan now"
has "$TMP/f1" "fan-buttons: curve=1 zero=1 auto=1" "  ... its three buttons are on (no LACT, no CoolerControl)"
widthok "$TMP/f1" "Try a setting with its Fan section and the live strip"
has "$TMP/f2" "default: _Cancel" "the fan curve dialog: Cancel is the default"
has "$TMP/f2" "A fan curve that is too slow can overheat the graphics card." "  ... the large warning first"
has "$TMP/f2" "Warranty." "  ... warranty"
has "$TMP/f2" "This is your decision and your responsibility." "  ... responsibility"
has "$TMP/f2" "LACT and CoolerControl." "  ... LACT and CoolerControl"
has "$TMP/f2" "This curve keeps SRS's fan rules. From 80 C (hotspot) up the curve asks for full speed (not checked on a real card)." "  ... it starts from the curve the card's file shows (it keeps the rules)"
has "$TMP/f2" "button: _Set this fan curve (greyed)" "  ... Set is greyed until the number is typed"
has "$TMP/f3" "button: _Set this fan curve (greyed)" "  ... 79 typed (the curve reaches full speed at 80 C): still greyed"
grep -q "button: _Set this fan curve$" "$TMP/f4" && ok "  ... 80 typed: Set can be pressed" || { bad "  ... 80 typed"; cat "$TMP/f4"; }
has "$TMP/f5" "fan: fan curve (hotspot): 25 C 15 %" "after Set: the page shows the curve"
grep -q "Last change: done (the fan)" "$TMP/f5" && grep -q "The fan curve was set" "$TMP/f5d" && ok "  ... and says the change was made" || { bad "  ... msg"; grep msg "$TMP/f5"; cat "$TMP/f5d"; }
has "$TMP/f6" "Fans may stop when cool (zero RPM)." "the zero-RPM dialog has its warning"
has "$TMP/f7" "fan: fan curve (hotspot): 25 C 15 %, 39 C 19 %, 56 C 60 %, 70 C 85 %, 80 C 100 %; fans may stop when cool: on (below 30 C)" "back to automatic: the card's own settings"
FC=gpu_od/fan_ctrl/fan_curve FZ=gpu_od/fan_ctrl/fan_zero_rpm_enable FS=gpu_od/fan_ctrl/fan_zero_rpm_stop_temperature
WANT="$FC	0 25 15|$FC	1 39 19|$FC	2 56 60|$FC	3 70 85|$FC	4 80 100|$FC	c|$FZ	0|$FZ	c|$FC	r|$FS	r|$FZ	r"
[ "$(writes)" = "$WANT" ] && ok "the made-up driver's record: the five points and c, zero RPM 0 and c, then r r r - only fan files" || bad "writes: $(writes)"
! grep -qE 'DENIED|BLOCKED|pwm1|pp_od_clk_voltage|power1_cap' "$LOG" && ok "  ... no other file opened for writing (never pwm1, no OverDrive line, no power limit)" || bad "  ... $(grep -E 'DENIED|BLOCKED|pwm1|pp_od|power1' "$LOG" | head -3)"

echo "== LACT or CoolerControl: the fan buttons are greyed, with the reason"
mkcard; : >"$R/run/lactd.sock"; start
printf 'dump\nshot-page %s/burner-fan-lact.png\nclick fan-curve\nquit\n' "$SHOTS" >"$TMP/script-lact"
gui try lact
shotok lact burner-fan-lact
sect "$TMP/gui-lact.log" 1 >"$TMP/l1"; sect "$TMP/gui-lact.log" 3 >"$TMP/l2"
has "$TMP/l1" "fan-buttons: curve=0 zero=0 auto=0" "LACT running: the three fan buttons are greyed"
has "$TMP/l1" "fan-why: The fan buttons are greyed: LACT is running: LACT controls this card's fan" "  ... and the page says why"
has "$TMP/l2" "click: fan-curve is greyed or hidden" "  ... (a click does nothing)"
mkcard; mkdir -p "$R/proc/77"; printf 'coolercontrold\n' >"$R/proc/77/comm"; start
printf 'dump\nquit\n' >"$TMP/script-cc"
gui try cc
has "$TMP/gui-cc.log" "fan-why: The fan buttons are greyed: CoolerControl is running, and SRS could not read CoolerControl's settings" "CoolerControl running, no settings file SRS can read: greyed, said (owner F6: as before)"
[ -z "$(writes)" ] && ok "nothing was written while LACT or CoolerControl ran" || bad "writes: $(writes)"
# owner F6: the window takes the service's word (only it can read CoolerControl's settings)
ccconf() {   # ccconf [GPU-SETTING-LINE]   a made-up /etc/coolercontrol/config.toml (mode 600) under the made-up root
    mkdir -p "$R/etc/coolercontrol"
    printf '[devices]\n"9f3c0a1e5b" = "amdgpu"\n"a7e2d4c6b8" = "nct6798"\n\n[device-settings."a7e2d4c6b8"]\nfan1 = { speed_fixed = 40 }\n%s\n[[profiles]]\nuid = "5c8e"\ntemp_source = { temp_name = "temp2", device_uid = "9f3c0a1e5b" }\n' \
        "${1:+[device-settings.\"9f3c0a1e5b\"]
$1
}" >"$R/etc/coolercontrol/config.toml"
    chmod 600 "$R/etc/coolercontrol/config.toml"
}
mkcard; mkdir -p "$R/proc/77"; printf 'coolercontrold\n' >"$R/proc/77/comm"; ccconf; start
printf 'dump\nquit\n' >"$TMP/script-ccread"; gui try ccread
has "$TMP/gui-ccread.log" "fan-buttons: curve=1 zero=1 auto=1" "owner F6: CoolerControl runs but its settings only drive a case-fan chip and read the card's temperature: the fan buttons are on"
mkcard; mkdir -p "$R/proc/77"; printf 'coolercontrold\n' >"$R/proc/77/comm"; ccconf 'fan1 = { profile_uid = "5c8e" }'; start
printf 'dump\nquit\n' >"$TMP/script-ccown"; gui try ccown
has "$TMP/gui-ccown.log" "fan-buttons: curve=0 zero=0 auto=0" "owner F6: its settings set the amdgpu device's fan1: the fan buttons are greyed"
has "$TMP/gui-ccown.log" "controls a graphics card's fan (device settings for amdgpu" "  ... and the page says CoolerControl controls a graphics card's fan (device settings for amdgpu)"
[ -z "$(writes)" ] && ok "  ... nothing was written" || bad "writes: $(writes)"
rm -rf "$R/etc/coolercontrol"

echo "== zero RPM above 50 C on the card: the dialog sets 50 C with it, the curve is greyed (phase 10 triple check)"
mkcard; printf 'FAN_ZERO_RPM_STOP_TEMPERATURE:\n70\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 30 80\n' >"$F0/fan_zero_rpm_stop_temperature"; start; : >"$LOG"
printf 'dump\nclick fan-zero\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/script-z70"
gui try z70
sect "$TMP/gui-z70.log" 1 >"$TMP/z1"; sect "$TMP/gui-z70.log" 3 >"$TMP/z2"
has "$TMP/z1" "fan-buttons: curve=0 zero=1 auto=1" "the card's zero RPM is on below 70 C: the curve button is greyed, zero RPM and auto are not"
has "$TMP/z1" "fan-why: Fan curve is greyed: zero RPM is on with a stop temperature of 70 C" "  ... and the page says why"
has "$TMP/z2" "tick: Set the stop temperature (C): [x]" "the zero-RPM dialog ticks \"Set the stop temperature\" by itself"
has "$TMP/z2" "entry: '50'" "  ... and shows 50 C (the highest SRS sets), not the card's 70"
has "$TMP/z2" "The card's own stop temperature is 70 C, above the highest SRS sets (50 C)" "  ... and says so"
[ -z "$(writes)" ] && ok "  ... Cancel: nothing written" || bad "writes: $(writes)"
echo "== RTM review L50: a driver whose lowest stop temperature is above 50 C"
mkcard; printf 'FAN_ZERO_RPM_STOP_TEMPERATURE:\n70\nOD_RANGE:\nZERO_RPM_STOP_TEMPERATURE: 55 80\n' >"$F0/fan_zero_rpm_stop_temperature"; start; : >"$LOG"
printf 'dump\nclick fan-zero\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/script-z55"
gui try z55
sect "$TMP/gui-z55.log" 3 >"$TMP/z55"
has "$TMP/z55" "allows no zero-RPM stop temperature of 50 C or lower (its lowest is 55 C), so SRS does not turn zero RPM on" "the zero-RPM dialog says the driver allows no stop temperature SRS sets (no empty spin button)"
has "$TMP/z55" "tick: Fans may stop when the card is cool (zero RPM) [ ] (greyed)" "  ... \"on\" is greyed (off works)"
! grep -q "entry: " "$TMP/z55" && ok "  ... no stop-temperature entry" || bad "  ... an entry is shown"
! grep -qE "Gtk-CRITICAL|Gtk-WARNING|GLib-CRITICAL" "$TMP/gui-z55.out" 2>/dev/null && ok "  ... no GTK criticals" || bad "  ... GTK criticals"
[ -z "$(writes)" ] && ok "  ... Cancel: nothing written" || bad "writes: $(writes)"

echo "== the live strip, its chart, a kept set, the CSV (read only)"
mkcard; start; : >"$LOG"
mkdir -p "$XDG_DATA_HOME/srs"
# the made-up card's clock and voltage move while the window samples (a chart with a spread of dots); once a set is
# kept, the voltage is 40 mV lower (as after an undervolt), so the kept set and the live samples differ
KEPT="$XDG_DATA_HOME/srs/burner-samples/before (stock).csv"
( i=0; while [ -d "$R" ] && [ $i -lt 600 ]; do
      off=0; [ -f "$KEPT" ] && off=40
      mhz=$((2450 + (i * 37) % 500)); mv=$((830 + (mhz - 2450) * 160 / 500 + (i * 13) % 14 - off))
      printf '%s\n' "$((mhz * 1000000))" >"$H0/freq1_input.t" && mv -f "$H0/freq1_input.t" "$H0/freq1_input"
      printf '%s\n' "$mv" >"$H0/in0_input.t" && mv -f "$H0/in0_input.t" "$H0/in0_input"
      i=$((i + 1)); sleep 0.13
  done ) & VPID=$!
{
    printf 'sample\ndump\nshot-strip %s/burner-live-strip.png\nopen\n' "$SHOTS"
    for i in $(seq 1 24); do echo sample; done
    echo "keep before (stock)"
    for i in $(seq 1 24); do echo sample; done
    printf 'compare before (stock)\ndump\nexport %s/live.csv\nshot %s/burner-live.png\nexport %s/live.csv\nshow-tab search\ndump\nquit\n' "$TMP" "$SHOTS" "$TMP"
} >"$TMP/script-live"
gui live live
shotok live burner-live-strip burner-live
kill "$VPID" 2>/dev/null; wait "$VPID" 2>/dev/null
L=$TMP/gui-live.log
dumpn() { awk -v n="$2" '/^> dump/{k++; p=1; next} /^> /{p=0} p && k==n' "$1"; }
dumpn "$L" 1 >"$TMP/v1"; dumpn "$L" 2 >"$TMP/v2"; dumpn "$L" 3 >"$TMP/v3"
grep -qE "^now: Now:  [0-9]+ MHz  [0-9]+ mV  95 C hotspot  72 C memory  231 W  1840 RPM  fan 30 %   limited by: power, temperature" "$TMP/v1" && ok "the strip: clock, voltage, hotspot, memory, power, fan and what limits the card" || { bad "strip"; cat "$TMP/v1"; }
has "$TMP/v2" "fold: open" "the chart fold opens"
has "$TMP/v2" "compare: before (stock)" "  ... a kept set is shown beside the live samples"
n2=$(sed -n 's/^samples: //p' "$TMP/v2"); [ -n "$n2" ] && [ "$n2" -ge 40 ] && ok "  ... the chart has $n2 samples (a spread of dots)" || bad "  ... samples: $n2"
grep -q "^note: Kept [0-9]* samples as \"before (stock)\"" "$L" && [ -f "$KEPT" ] && ok "Keep these samples as...: a new file of the user's own" || { bad "keep"; grep note "$L"; }
grep -q "^note: Exported [0-9]* samples to $TMP/live.csv" "$L" && grep -q "never written over" "$L" && head -1 "$TMP/live.csv" | grep -q '^seconds,clock_mhz,voltage_mv' && ok "Export CSV: the samples in a new file; the same file again is not written over" || { bad "export"; grep note "$L"; }
has "$TMP/v3" "now: Now:" "the strip stays under another page of the tab (Undervolt)"
widthok "$TMP/v2" "the tab with the live strip and the open chart"
widthok "$TMP/v3" "the Undervolt page with the live strip"
[ -z "$(writes)" ] && [ ! -s "$LOG" ] && ok "the live strip, the chart, the kept set and the CSV wrote nothing to the card" || bad "writes: $(writes)"

echo "== the live strip lets a card sleep, and reads nothing while the window is hidden (phase 10 triple check)"
mkcard; printf 'auto\n' >"$D0/power/control"; printf '2000\n' >"$D0/power/autosuspend_delay_ms"
mkdir -p "$R/sys/class/drm/card0-DP-1"; printf 'disconnected\n' >"$R/sys/class/drm/card0-DP-1/status"; start
printf 'sample\nsample\nsample\ndump\nquit\n' >"$TMP/script-sleepy"
gui live sleepy
dumpn "$TMP/gui-sleepy.log" 1 >"$TMP/s1"
has "$TMP/s1" "now: Now: paused so the card can sleep (no screen on it): read once every 3 s" "a card that may sleep (power control auto, no screen): the strip pauses between readings, said"
has "$TMP/s1" "samples: 1" "  ... one reading in its first 3 s, not one a second"
mkcard; start
printf 'sample\ndump\nhide-for 3500\ndump\nquit\n' >"$TMP/script-hidden"
gui live hidden
a=$(sed -n 's/^samples before: //p' "$TMP/gui-hidden.log"); b=$(dumpn "$TMP/gui-hidden.log" 2 | sed -n 's/^samples: //p')
[ -n "$a" ] && [ -n "$b" ] && [ $((b - a)) -le 1 ] && ok "the window hidden for 3.5 s: no reading meanwhile ($a before, $b after it is shown again)" || bad "hidden: before '$a' after '$b'"
if command -v strace >/dev/null; then
    mkcard; printf 'suspended\n' >"$D0/power/runtime_status"; start
    printf 'sample\nsample\ndump\nquit\n' >"$TMP/script-asleep"
    GUIWRAP="strace -f -qq -e trace=openat,open -o $TMP/strace.out" gui live asleep
    dumpn "$TMP/gui-asleep.log" 1 >"$TMP/as1"
    has "$TMP/as1" "the card is asleep (powered down to save energy) - not read, not woken" "a card that is asleep: the strip says so"
    if grep -qF "$R/sys/class/drm/card0/device/" "$TMP/strace.out" && grep -F "$R/sys/class/drm/card0/device/" "$TMP/strace.out" | grep -qE "device/(hwmon|pp_od_clk_voltage|gpu_metrics|gpu_od)"; then
        bad "  ... the window opened an asleep card's sensor or OverDrive file: $(grep -F "$R/sys/class/drm/card0/device/" "$TMP/strace.out" | grep -E 'device/(hwmon|pp_od|gpu_metrics|gpu_od)' | head -3)"
    else ok "  ... the whole window (strace) opened none of its hwmon, pp_od_clk_voltage, gpu_metrics or gpu_od files"; fi
else echo "  skip  the asleep card under strace (no strace)"; fi

echo "== RTM review L61: a card the strip cannot read for a moment is said so and read again (not given up)"
mkcard; start
rm -f "$TMP/l61-gone" "$TMP/l61-back"
printf '%s\n' sample dump "wait-file $TMP/l61-gone" sample dump "wait-file $TMP/l61-back" sample dump quit >"$TMP/script-l61"
(   # the card "drops off" (its PCI address is not found) after the first dump and is back after the second
    for i in $(seq 1 900); do
        c=$(grep -c '^now:' "$TMP/gui-l61.log" 2>/dev/null)
        if [ "${c:-0}" -ge 1 ] && [ ! -e "$TMP/l61-gone" ]; then sed -i 's/^PCI_SLOT_NAME=.*/PCI_SLOT_NAME=0000:09:00.0/' "$D0/uevent"; : >"$TMP/l61-gone"; fi
        if [ "${c:-0}" -ge 2 ] && [ ! -e "$TMP/l61-back" ]; then sed -i 's/^PCI_SLOT_NAME=.*/PCI_SLOT_NAME=0000:03:00.0/' "$D0/uevent"; : >"$TMP/l61-back"; break; fi
        sleep 0.1
    done ) & CPID=$!
gui live l61
kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null
dumpn "$TMP/gui-l61.log" 1 >"$TMP/l1"; dumpn "$TMP/gui-l61.log" 2 >"$TMP/l2"; dumpn "$TMP/gui-l61.log" 3 >"$TMP/l3"
grep -qE "^now: Now:  [0-9]+ MHz" "$TMP/l1" && ok "the strip reads the card" || { bad "l61 first reading"; cat "$TMP/l1"; }
has "$TMP/l2" "now: Now: the card cannot be read at the moment (PCI 0000:03:00.0) - SRS tries again" "the card not found at its PCI address: said so, not \"no graphics card\""
grep -qE "^now: Now:  [0-9]+ MHz" "$TMP/l3" && ok "  ... and read again once it is back (the strip did not give it up)" || { bad "l61: not read again"; cat "$TMP/l3"; }

# gone KIND TAG WHAT EXPECT: (RTM review M7 / M14) the main window destroyed under a dialog (as the tray's Quit SRS does it):
# the run ends by itself (exit 0), the log says EXPECT. Freed memory is filled (MALLOC_PERTURB_) and a GLib critical aborts
# (G_DEBUG=fatal-criticals), so a touch of the freed dialog, its fields or the freed page shows (GSETTINGS_BACKEND=memory:
# the file chooser keeps its own settings, and the private bus has no dconf)
gone() {
    local var=SRS_TEST_BURNER kind=$1 tag=$2 rc
    [ "$kind" = live ] && var=SRS_TEST_LIVE
    [ "$kind" = prof ] && var=SRS_TEST_PROFILE
    leakcheck "before the window ($tag)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d G_DEBUG=fatal-criticals MALLOC_PERTURB_=165 GSETTINGS_BACKEND=memory "${var}_SCRIPT=$TMP/script-$tag" "${var}_LOG=$TMP/gui-$tag.log" \
        timeout 60 nice -n 19 ${GUIWRAP:-} "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$tag.out" 2>&1; rc=$?
    grep -q "^destroy-window: the window goes" "$TMP/gui-$tag.log" && grep -qF -- "$4" "$TMP/gui-$tag.log" && [ $rc = 0 ] && ok "$3" ||
        { bad "$3 (exit $rc)"; tail -5 "$TMP/gui-$tag.log" | sed 's/^/        /'; tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag (G_DEBUG=fatal-criticals)" || fail=1
    leakcheck "after the window ($tag)"
}
echo "== RTM review M7 / M14: the window goes away under the live strip's dialogs - Cancel, nothing touched afterwards"
mkcard; start
printf '%s\n' open "click keep" wait-dialog dialog destroy-window >"$TMP/script-gonekeep"
gone live gonekeep "Keep these samples as...: the window destroyed under the dialog - nothing kept, no crash" "keep: closed with the window, nothing kept"
printf '%s\n' open "click csv" wait-dialog dialog destroy-window >"$TMP/script-gonecsv"
gone live gonecsv "Export CSV...: the file chooser goes with the window - nothing exported, no crash" "csv: closed with the window, nothing exported"
[ -z "$(command ls "$HOME"/srs-live-*.csv 2>/dev/null)" ] && ok "  ... no CSV file was made" || bad "a CSV appeared: $(command ls "$HOME"/srs-live-*.csv)"
grep -q "^dialog: Export the live values as CSV" "$TMP/gui-gonecsv.log" && ok "  ... (the file chooser was up when the window went)" || bad "no file chooser: $(cat "$TMP/gui-gonecsv.log")"

echo "== Profiles: Launch options... (it only shows the text)"
mkcard; start
nice -n 19 "$SRS" burner profile save 'Game 1' --voltage-offset -50 --yes </dev/null >"$TMP/ps" 2>&1 || { bad "profile save"; cat "$TMP/ps"; }
cat >"$TMP/script-launch" <<EOF
show
refresh
select Game 1
click launch
dialog
shot $SHOTS/burner-launch.png
dialog-press cancel
quit
EOF
gui prof launch
shotok launch burner-launch
has "$TMP/gui-launch.log" "sysreport-search burner profile apply 'Game 1' --until-exit --yes -- %command%" "the dialog shows the Steam line"
has "$TMP/gui-launch.log" "sysreport-search burner profile apply 'Game 1' --until-exit --yes --" "  ... and the wrapper line"
has "$TMP/gui-launch.log" "It never edits Steam's or any launcher's files" "  ... and says it edits nothing"
[ -z "$(writes)" ] && ok "  ... nothing was written to the card" || bad "writes: $(writes)"
[ ! -e "$HOME/.steam" ] && [ ! -e "$HOME/.local/share/Steam" ] && ok "  ... and no Steam folder was made" || bad "a Steam folder appeared"

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=
n=0; for f in burner-fan-curve burner-fan burner-fan-lact burner-live burner-live-strip burner-launch; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)); done
[ $n = 6 ] && ok "6 screenshots drawn" || bad "$((6 - n)) of 6 screenshots missing (each is named above, with its window's log)"
if command -v tesseract >/dev/null; then
    hn=$(cat /proc/sys/kernel/hostname)
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
    [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
leakcheck "at the end"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
