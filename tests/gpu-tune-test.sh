#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's (the GUI part)
# tests/gpu-tune-test.sh - GPU Tuning, the read-only part (2.6.0; 3.0: through SRS's own GPU service srs-burnerd):
# "gpu-tune status [--json]", the [gpu-tuning] item and the GPU Tuning tab, on made-up data only.
#
#   tests/gpu-tune-test.sh SYSREPORT-SEARCH [SRS-GUI]      (make test-bench passes the first path)
#   BURNERD_TEST_BIN=dist/test/srs-burnerd-test            srs-burnerd's TEST build, for the "service runs" checks
#                                                          (make test-bench and test-asan pass it; without it they are skipped)
#
# SAFETY: no GPU, no real service, no LACT is touched.
#   SRS_TEST_SYSFS_ROOT = a made-up /sys, /proc, /run, /etc and /usr built here (an AMD card with an OverDrive table, an
#                         NVIDIA card, an older AMD card, a sleeping card, a fake LACT settings file);
#   SRS_BURNERD_SOCKET  = the socket of srs-burnerd's TEST build on that made-up /sys, or of tests/fake-srs-burnerd.py,
#                         both in this test's scratch folder (or a path that does not exist). The real
#                         /run/srs-burnerd.sock is never used: the first check below proves SRS refuses it in a test.
# The fake service logs every request; the test FAILS if SRS ever sends anything but "status" and "gpu_capabilities".
# The made-up tree is fingerprinted before and after: the test FAILS if SRS changed a single file in it.
# Helper processes are ended by their own PID only. Throw-away HOME and XDG folders; the GUI part runs on its own Xvfb
# display with no portal, no Wayland and a private runtime folder (tests/private-runtime.sh; the whole test uses it).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
[ -z "$GUI" ] && [ -x "$(dirname "$BIN")/srs-gui" ] && GUI=$(dirname "$BIN")/srs-gui   # make test-bench passes one path: the GUI beside it
[ -n "$GUI" ] && GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
BD=${BURNERD_TEST_BIN:-}
[ -n "$BD" ] && BD=$(cd "$(dirname "$BD")" && pwd)/$(basename "$BD")
HERE=$(cd "$(dirname "$0")" && pwd)
VER=$(sed -n 's/^#define SRS_VERSION "\([^"]*\)".*/\1/p' "$HERE/../srs.h")   # this tree's version (srs.h), so the test follows the release bump
[ -n "$VER" ] || { echo "cannot read SRS_VERSION from $HERE/../srs.h"; exit 2; }
VERRE=${VER//./\\.}   # the same for grep -E
TMP=$(mktemp -d)
chmod 700 "$TMP"
DPID= XPID=
cleanup() {
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${RPID:-} ${HPID:-} ${DPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null   # (3.0 triple check: the helpers it ended are gone before it exits)
    rm -rf "$TMP"
}
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -60; }; }
hasnt() { grep -qF -- "$2" "$1" && bad "$3 (found '$2')" || ok "$3"; }
# js FILE EXPR   a Python expression over d (the file as JSON); true = ok. The expressions are this test's own text.
js() { python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1]))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

# ---------------------------------------------------------------- the made-up machine
R=$TMP/root
DRM=$R/sys/class/drm
mkcard() {   # mkcard N VENDOR DEVICE DRIVER PCI
    local d=$DRM/card$1/device
    mkdir -p "$d/power" "$DRM/card$1-DP-1"
    printf '%s\n' "$2" >"$d/vendor"; printf '%s\n' "$3" >"$d/device"; printf '0x1eae\n' >"$d/subsystem_vendor"; printf '0x8811\n' >"$d/subsystem_device"
    printf '0xc0\n' >"$d/revision"; printf 'DRIVER=%s\nPCI_SLOT_NAME=%s\n' "$4" "$5" >"$d/uevent"; printf 'active\n' >"$d/power/runtime_status"
}
OD='OD_SCLK_OFFSET:\n220Mhz\nOD_MCLK:\n0: 600Mhz\n1: 1350MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-95mV\n'
mkcard 0 0x1002 0x7550 amdgpu 0000:03:00.0
printf "$OD" >"$DRM/card0/device/pp_od_clk_voltage"
H=$DRM/card0/device/hwmon/hwmon4
mkdir -p "$H"
printf 'amdgpu\n' >"$H/name"
printf '374000000\n' >"$H/power1_cap"; printf '212000000\n' >"$H/power1_cap_min"; printf '374000000\n' >"$H/power1_cap_max"; printf '304000000\n' >"$H/power1_cap_default"
printf '33000000\n' >"$H/power1_average"; printf 'edge\n' >"$H/temp1_label"; printf '27000\n' >"$H/temp1_input"; printf 'junction\n' >"$H/temp2_label"; printf '31000\n' >"$H/temp2_input"
printf '700\n' >"$H/in0_input"; printf '63000000\n' >"$H/freq1_input"; printf '589\n' >"$H/fan1_input"
mkcard 1 0x10de 0x2684 nvidia 0000:01:00.0
mkcard 2 0x1002 0x73bf amdgpu 0000:0a:00.0      # an older card: clock and voltage points, not offsets
printf 'OD_SCLK:\n0: 500Mhz\n1: 2575Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1000Mhz\nOD_VDDC_CURVE:\n0: 700Mhz 800mV\nOD_RANGE:\nSCLK:     500Mhz       2800Mhz\n' >"$DRM/card2/device/pp_od_clk_voltage"
mkcard 3 0x8086 0x7d55 i915 0000:00:02.0
mkcard 4 0x1002 0x744c amdgpu 0000:0b:00.0      # RDNA 3: a voltage offset, and lowest / highest core clock instead of a clock offset
printf 'OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\nOD_RANGE:\nSCLK:     500Mhz       5000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -450mv          0mv\n' >"$DRM/card4/device/pp_od_clk_voltage"
mkdir -p "$DRM/card9/device"                    # a firmware framebuffer: no PCI device, must be skipped
mkdir -p "$R/usr/share/libdrm"
printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
mkdir -p "$R/proc/4242" "$R/proc/77" "$R/run" "$R/etc/lact"
printf 'bash\n' >"$R/proc/77/comm"
lact_on()  { printf 'lact\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"; }
lact_off() { rm -f "$R/proc/4242/comm" "$R/run/lactd.sock"; }
lact_cfg() {   # lact_cfg CURRENT_PROFILE_LINE
    cat >"$R/etc/lact/config.yaml" <<EOF
version: 5
daemon:
  log_level: info
  admin_group: wheel
apply_settings_timer: 5
gpus:
  1002:7550-1EAE:8811-0000:03:00.0:
    fan_control_enabled: true
    power_cap: 304.0
    performance_level: manual
    max_memory_clock: 1258
    voltage_offset: -130
profiles:
  quiet:
    gpus:
      1002:7550-1EAE:8811-0000:03:00.0:
        power_cap: 250.0
        voltage_offset: -60
  '456':
    gpus:
      1002:7550-1EAE:8811-0000:03:00.0:
        fan_control_enabled: true
        power_cap: 374.0
        performance_level: manual
        max_memory_clock: 1350
        voltage_offset: -95
        gpu_clock_offsets:
          0: 220
  empty:
    gpus: {}
$1
EOF
}
installed()   { mkdir -p "$R/usr/lib/srs"; printf '#!/bin/sh\necho "fake srs-burnerd was RUN" >>"%s/burnerd-run.log"\n' "$TMP" >"$R/usr/lib/srs/srs-burnerd"; chmod +x "$R/usr/lib/srs/srs-burnerd"; }
uninstalled() { rm -rf "$R/usr/lib/srs"; rmdir "$R/usr/lib" 2>/dev/null; }
SOCK=$TMP/bd.sock
LOG=$TMP/requests.log
BDCONF=$TMP/bdconf/srs-burnerd.conf
export SRS_TEST_SYSFS_ROOT=$R SRS_TESTING=1   # SRS_BURNERD_SOCKET counts only with SRS_TESTING=1
T() { "$BIN" gpu-tune "$@"; }             # the caller sets SRS_BURNERD_SOCKET
fake() {   # fake MODE: start the fake service, wait until it listens
    svc_stop
    : >"$LOG"
    python3 -I "$HERE/fake-srs-burnerd.py" "$SOCK" "$LOG" "$@" >"$TMP/daemon.out" 2>&1 &
    DPID=$!
    for i in $(seq 1 50); do grep -q ready "$TMP/daemon.out" 2>/dev/null && return 0; sleep 0.1; done
    bad "the fake service did not start"; cat "$TMP/daemon.out"; return 1
}
allow() { mkdir -p "$(dirname "$BDCONF")"; printf 'allowed_uids = %s\n' "$1" >| "$BDCONF"; chmod 644 "$BDCONF"; }
real() {   # real: srs-burnerd's TEST build on the made-up /sys, this user allowed; 1 = not available
    svc_stop
    [ -n "$BD" ] && [ -x "$BD" ] || return 1
    allow "$(id -u)"
    SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$BDCONF "$BD" >"$TMP/burnerd.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "srs-burnerd's test build did not start"; cat "$TMP/burnerd.log"; return 1
}
svc_stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; rm -f "$SOCK"; }
only_reads() {   # only_reads WHAT: the fake service's log holds nothing but status and gpu_capabilities
    if [ -s "$LOG" ] && ! grep -v -x -e '{"method":"status"}' -e '{"method":"gpu_capabilities"}' -e '{"method":"gpu_capabilities","wake":true}' -e '{"method":"gpu_capabilities","wake":true,"pci":"[0-9a-f:.]*"}' "$LOG" | grep -q .; then ok "$1 sent only status and gpu_capabilities ($(wc -l <"$LOG") requests)"
    else bad "$1 sent something else to the service:"; grep -v -x -e '{"method":"status"}' -e '{"method":"gpu_capabilities"}' -e '{"method":"gpu_capabilities","wake":true}' -e '{"method":"gpu_capabilities","wake":true,"pci":"[0-9a-f:.]*"}' "$LOG" | head -5; fi
}
fingerprint() { (cd "$R" && find . -type f -print0 | sort -z | xargs -0 sha256sum; find . | sort) | sha256sum; }
FP0=$(fingerprint)

echo "== guard: in a test with no socket named, the real service is not asked"
env -u SRS_BURNERD_SOCKET "$BIN" gpu-tune status --json >"$TMP/g.json" 2>"$TMP/g.err"; rc=$?
[ $rc = 0 ] && ok "exit 0" || { bad "exit $rc"; cat "$TMP/g.err"; }
jsok "$TMP/g.json" 'd["service"]["state"] == "not-checked" and "real service is not asked" in d["service"]["message"]' "a made-up /sys: the service state is not-checked, and it says why"
env -u SRS_TEST_SYSFS_ROOT -u SRS_BURNERD_SOCKET SRS_TEST_PRIVATE_BUS=1 "$BIN" gpu-tune status >"$TMP/g2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "test mode without a made-up /sys" "$TMP/g2" && ok "a GUI-test environment with no made-up /sys: nothing real is read (card, service, LACT)" || { bad "test mode without a root: exit $rc"; head -3 "$TMP/g2"; }
# a comma-decimal locale must not change how numbers are read (the GUI runs in the user's locale)
if locale -a 2>/dev/null | grep -qi '^de_DE\.utf-\?8$'; then
    lact_on; lact_cfg "current_profile: null"
    LC_ALL=de_DE.UTF-8 "$BIN" gpu-tune status --json >"$TMP/loc.json" 2>&1
    jsok "$TMP/loc.json" 'd["lact"]["active_values"]["power_cap_w"] == 304 and d["now"]["voltage_offset_mv"] == -95' "numbers read the same under a comma-decimal locale"
    lact_off; rm -f "$R/etc/lact/config.yaml"
fi
env -u SRS_TESTING SRS_BURNERD_SOCKET=$SOCK "$BIN" gpu-tune status --json >"$TMP/g3.json" 2>&1
jsok "$TMP/g3.json" 'd["service"]["state"] == "not-checked"' "SRS_BURNERD_SOCKET without SRS_TESTING=1 is ignored (and in a test the real socket is not asked either)"
export SRS_BURNERD_SOCKET=$SOCK

echo "== no GPU service: the card's own values"
lact_off; rm -f "$R/etc/lact/config.yaml"
T status >"$TMP/s1" 2>&1; rc=$?
[ $rc = 0 ] && ok "status exits 0" || bad "status exit $rc"
has "$TMP/s1" "Made-Up Radeon RX Test" "the card's name from amdgpu.ids"
has "$TMP/s1" "card0, PCI 0000:03:00.0, driver amdgpu" "card, PCI address, driver"
grep -Eq "Voltage Offset +-95 mV" "$TMP/s1" && ok "voltage offset -95 mV" || bad "voltage offset"
grep -Eq "Core Clock Offset +\+220 MHz" "$TMP/s1" && ok "core clock offset +220 MHz" || bad "core clock offset"
grep -Eq "Memory Clock \(Highest\) +1350 MHz" "$TMP/s1" && ok "highest memory clock 1350 MHz" || bad "memory clock"
grep -Eq "Power Limit +374 W" "$TMP/s1" && ok "power limit 374 W" || bad "power limit"
grep -Eq "Driver Range, Voltage Offset +-200 \.\. 0 mV" "$TMP/s1" && ok "driver range, voltage" || bad "driver range voltage"
grep -Eq "Driver Range, Core Clock Offset +-500 \.\. \+1000 MHz" "$TMP/s1" && ok "driver range, core clock" || bad "driver range clock"
grep -Eq "Driver Range, Memory Clock +97 \.\. 1500 MHz" "$TMP/s1" && ok "driver range, memory clock" || bad "driver range memory"
grep -Eq "Driver Range, Power Limit +212 \.\. 374 W \(factory setting 304 W\)" "$TMP/s1" && ok "driver range, power limit and factory setting" || bad "driver range power"
grep -Eq "Temperature +27 C edge, 31 C hotspot" "$TMP/s1" && ok "live temperature" || bad "live temperature"
grep -Eq "GPU Service +not installed" "$TMP/s1" && ok "GPU service: not installed" || bad "GPU Service line: $(grep 'GPU Service' "$TMP/s1" | head -1)"
has "$TMP/s1" "SRS's GPU service (srs-burnerd) is not on this system." "says the service is not there"
has "$TMP/s1" "Reading works without it." "and that reading works without it"
has "$TMP/s1" "kept by SRS's GPU service (not known without it)" "the voltage floor is not guessed"
has "$TMP/s1" "4 more graphics cards" "says there are more cards"
hasnt "$TMP/s1" "card9" "a framebuffer with no PCI device is not a card"
hasnt "$TMP/s1" "Tux Burner" "Tux Burner is not named any more"
T status --json >"$TMP/s1.json" 2>&1
jsok "$TMP/s1.json" 'd["gpu"]["pci"] == "0000:03:00.0" and d["gpu"]["driver"] == "amdgpu" and d["gpu"]["vendor"] == "amd" and d["gpu"]["overdrive"] == "offsets" and d["gpu"]["backend"] is None' "JSON: the card"
jsok "$TMP/s1.json" 'd["now"] == {"voltage_offset_mv": -95, "sclk_offset_mhz": 220, "sclk_max_mhz": None, "mclk_max_mhz": 1350, "power_cap_w": 374}' "JSON: now"
jsok "$TMP/s1.json" 'd["ranges"]["voltage_offset_mv"] == [-200, 0] and d["ranges"]["sclk_offset_mhz"] == [-500, 1000] and d["ranges"]["power_cap_w"] == [212, 374] and d["ranges"]["mclk_mhz"] == [97, 1500]' "JSON: ranges"
jsok "$TMP/s1.json" 'd["limits"] == {"voltage_floor_mv": None, "voltage_floor_source": None, "suggest_floor_mv": None, "sclk_ceiling_mhz": None, "sclk_ceiling_source": None, "sclk_suggested_cap_mhz": None}' "JSON: limits without the service are null, not guessed"
jsok "$TMP/s1.json" 'd["service"]["installed"] is False and d["service"]["state"] == "not-running" and d["service"]["version"] is None and d["service"]["program"] == "/usr/lib/srs/srs-burnerd"' "JSON: service absent"
jsok "$TMP/s1.json" 'd["lact"] == {"running": False, "active_profile": None, "active_values": None, "matches_card": None, "config_sha256": None, "changed_since_srs_change": False, "backup": None}' "JSON: no LACT"
jsok "$TMP/s1.json" 'd["can_write"] is False and "not installed" in d["why_not"]' "JSON: can_write false, and why"
jsok "$TMP/s1.json" 'd["live"] == {"edge_c": 27, "junction_c": 31, "power_w": 33, "clock_mhz": 63, "vddgfx_mv": 700, "fan_rpm": 589}' "JSON: live readings"
jsok "$TMP/s1.json" '"tux_burner" not in d' "JSON: no tux_burner part any more"

echo "== power limits with a fraction of a watt (3.0 RTM final fixes, triage #13): the range is never wider than the driver's"
cp "$H/power1_cap_min" "$H/power1_cap_max" "$H/power1_cap_default" "$TMP/"
printf '212400000\n' >"$H/power1_cap_min"; printf '374600000\n' >"$H/power1_cap_max"; printf '304600000\n' >"$H/power1_cap_default"
T status --json >"$TMP/frac.json" 2>&1
jsok "$TMP/frac.json" 'd["ranges"]["power_cap_w"] == [213, 374]' "212.4 .. 374.6 W reads as 213 .. 374 W (the lowest rounded up, the highest down)"
T status >"$TMP/frac" 2>&1
grep -Eq "Driver Range, Power Limit +213 \.\. 374 W \(factory setting 304 W\)" "$TMP/frac" && ok "  ... and the factory setting 304.6 W reads as 304 W (down: never above factory)" || bad "factory rounding: $(grep 'Driver Range, Power' "$TMP/frac")"
cp "$TMP/power1_cap_min" "$TMP/power1_cap_max" "$TMP/power1_cap_default" "$H/"

echo "== the other cards"
T status --all >"$TMP/all" 2>&1
has "$TMP/all" "NVIDIA cards are tuned only through SRS's GPU service" "NVIDIA: says so (tuned only through the GPU service)"; has "$TMP/all" "For tuning, SRS's window and command line never load NVML" "  ... for tuning the window and the command line never load NVML (the Big Top reads through it, said)"; has "$TMP/all" "UNTESTED" "NVIDIA: untested, said"
has "$TMP/all" "older OverDrive table" "an older AMD card: not supported yet"
has "$TMP/all" "Tuning this kind of card is not supported yet" "another vendor: not supported yet"
T status --all --json >"$TMP/all.json" 2>&1
jsok "$TMP/all.json" '[x["gpu"]["card"] for x in d] == ["card0", "card1", "card2", "card3", "card4"] and [x["gpu"]["overdrive"] for x in d] == ["offsets", "none", "older-table", "none", "offsets"]' "JSON --all: five cards in order"
T status --pci 0000:0b:00.0 --json >"$TMP/r3.json" 2>&1
jsok "$TMP/r3.json" 'd["now"]["voltage_offset_mv"] == 0 and d["now"]["sclk_max_mhz"] == 2900 and d["now"]["sclk_offset_mhz"] is None and d["now"]["mclk_max_mhz"] == 1249 and d["ranges"]["voltage_offset_mv"] == [-450, 0] and d["ranges"]["sclk_mhz"] == [500, 5000] and d["ranges"]["sclk_offset_mhz"] is None' "an RDNA 3 table: voltage offset, highest core clock and their ranges"
T status --pci 0000:0b:00.0 >"$TMP/r3" 2>&1
grep -Eq "Core Clock \(Highest\) +2900 MHz" "$TMP/r3" && grep -Eq "Driver Range, Core Clock +500 \.\. 5000 MHz" "$TMP/r3" && ok "RDNA 3 text: highest core clock and its range" || bad "RDNA 3 text"
T status --pci 0000:0A:00.0 --json >"$TMP/p.json" 2>&1
jsok "$TMP/p.json" 'd["gpu"]["card"] == "card2" and d["now"]["voltage_offset_mv"] is None' "--pci picks a card (upper case accepted)"
printf 'suspended\n' >"$DRM/card3/device/power/runtime_status"
: >"$DRM/card3/device/pp_od_clk_voltage"
T status --pci 0000:00:02.0 >"$TMP/sl" 2>&1
has "$TMP/sl" "This card is asleep" "a sleeping card is not read"
T status --pci 0000:00:02.0 --json >"$TMP/sl.json" 2>&1
jsok "$TMP/sl.json" 'd["gpu"]["asleep"] is True and "asleep" in d["why_not"]' "JSON: asleep"
T status --pci 0000:00:02.0 --wake --json >"$TMP/sl2.json" 2>&1
jsok "$TMP/sl2.json" 'd["gpu"]["asleep"] is False' "--wake reads it"
# 3.0 RTM final fixes (p1-F12 / p2-F15): --pci ADDR --wake wakes THAT card only. Two sleeping cards (card2 with an OverDrive
# table, card3); --pci names card2 in capitals: card2's table is opened (the positive control), card3's never
if command -v strace >/dev/null; then
    printf 'suspended\n' >"$DRM/card2/device/power/runtime_status"
    strace -f -qq -e trace=openat,open -o "$TMP/wk1.strace" "$BIN" gpu-tune status --pci 0000:0A:00.0 --wake --json >"$TMP/wk1.json" 2>&1
    w2=$(grep -cF "$DRM/card2/device/pp_od_clk_voltage" "$TMP/wk1.strace"); w3=$(grep -cF "$DRM/card3/device/pp_od_clk_voltage" "$TMP/wk1.strace")
    js "$TMP/wk1.json" 'd["gpu"]["card"] == "card2" and d["gpu"]["asleep"] is False' && [ "$w2" -ge 1 ] && [ "$w3" = 0 ] \
        && ok "--pci 0000:0A:00.0 --wake with two sleeping cards: the named card is read (woken), the other sleeping card's files are never opened" \
        || { bad "--pci --wake scope: card2 table opened $w2, card3 table opened $w3"; head -c 400 "$TMP/wk1.json"; echo; }
    strace -f -qq -e trace=openat,open -o "$TMP/wk2.strace" "$BIN" gpu-tune status --all --wake --json >/dev/null 2>&1
    [ "$(grep -cF "$DRM/card3/device/pp_od_clk_voltage" "$TMP/wk2.strace")" -ge 1 ] && [ "$(grep -cF "$DRM/card2/device/pp_od_clk_voltage" "$TMP/wk2.strace")" -ge 1 ] \
        && ok "  ... --all --wake still wakes every sleeping card (as documented)" || bad "  ... --all --wake did not read both sleeping cards"
    printf 'active\n' >"$DRM/card2/device/power/runtime_status"
else echo "  skip  --pci --wake scope (no strace)"; fi
fake amd || exit 1
T status --json >/dev/null 2>&1
grep -qx '{"method":"gpu_capabilities"}' "$LOG" && ok "with a sleeping card the service is still asked (it leaves sleeping cards alone itself)" || bad "requests: $(sort -u "$LOG" | tr '\n' ' ')"
: >"$LOG"; T status --wake --json >/dev/null 2>&1
grep -qx '{"method":"gpu_capabilities","wake":true}' "$LOG" && ok "--wake asks the service to wake it too" || bad "--wake request: $(sort -u "$LOG" | tr '\n' ' ')"
: >"$LOG"; T status --pci 0000:00:02.0 --wake --json >/dev/null 2>&1
grep -qx '{"method":"gpu_capabilities","wake":true,"pci":"0000:00:02.0"}' "$LOG" && ! grep -qx '{"method":"gpu_capabilities","wake":true}' "$LOG" \
    && ok "--pci ADDR --wake asks the service to wake that card only (the request names it)" || bad "--pci --wake request: $(sort -u "$LOG" | tr '\n' ' ')"
# RTM review H1: a command that can send a change never takes --wake (SRS never wakes a card to change it): exit 2 at the
# option, before anything is read or asked, nothing sent
for c in "apply --pci 0000:00:02.0 --voltage-offset -50 --yes --wake" "restore start --pci 0000:00:02.0 --yes --wake" "restore stock --wake --yes" "profile apply some-name --wake --yes"; do
    : >"$LOG"; T $c >"$TMP/wk" 2>&1; r=$?
    if [ $r -eq 2 ] && grep -qF -- "--wake is not taken: SRS never wakes a card to change it" "$TMP/wk" && [ ! -s "$LOG" ]; then ok "burner $c: refused (exit 2, nothing asked or sent)"
    else bad "burner $c: exit $r, $(head -c 300 "$TMP/wk"), requests: $(sort -u "$LOG" | tr '\n' ' ')"; fi
done
svc_stop
printf 'active\n' >"$DRM/card3/device/power/runtime_status"; rm -f "$DRM/card3/device/pp_od_clk_voltage"

echo "== srs-burnerd's test build: gpu_capabilities with wake and a pci wakes that card only (3.0 RTM final fixes p1-F12)"
if [ -n "$BD" ] && [ -x "$BD" ] && command -v strace >/dev/null; then
    svc_stop; allow "$(id -u)"
    printf 'suspended\n' >"$DRM/card2/device/power/runtime_status"; printf 'suspended\n' >"$DRM/card3/device/power/runtime_status"; : >"$DRM/card3/device/pp_od_clk_voltage"
    SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$BDCONF strace -f -qq -e trace=openat,open -o "$TMP/svc.strace" "$BD" >"$TMP/burnerd.log" 2>&1 &
    SPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
    python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"gpu_capabilities","wake":true,"pci":"0000:0a:00.0"}' >"$TMP/svcwk.json" 2>&1
    pkill -TERM -P "$SPID" 2>/dev/null; wait "$SPID" 2>/dev/null; rm -f "$SOCK"
    s2=$(grep -cF "$DRM/card2/device/pp_od_clk_voltage" "$TMP/svc.strace"); s3=$(grep -cF "$DRM/card3/device/pp_od_clk_voltage" "$TMP/svc.strace")
    js "$TMP/svcwk.json" 'd["ok"] and [g["card"] for g in d["result"]["gpus"]] == ["card2"] and d["result"]["gpus"][0]["asleep"] is False' && [ "$s2" -ge 1 ] && [ "$s3" = 0 ] \
        && ok "the service, wake + pci 0000:0a:00.0, two sleeping cards: that card is read, the other sleeping card's files are never opened" \
        || { bad "service wake scope: card2 table opened $s2, card3 table opened $s3"; head -c 400 "$TMP/svcwk.json"; echo; }
    printf 'active\n' >"$DRM/card2/device/power/runtime_status"; printf 'active\n' >"$DRM/card3/device/power/runtime_status"; rm -f "$DRM/card3/device/pp_od_clk_voltage"
else echo "  skip  the service's wake scope (no srs-burnerd test build or no strace)"; fi

echo "== the service is installed but not set up"
installed
T status >"$TMP/s2" 2>&1
grep -Eq "GPU Service +installed, not set up \(or not running\)" "$TMP/s2" && ok "says installed, not set up" || bad "service line: $(grep 'GPU Service' "$TMP/s2")"
has "$TMP/s2" "pkexec /usr/lib/srs/srs-burnerd --setup" "the command that sets it up"
has "$TMP/s2" "Installing SRS never switches it on." "says installing never switches it on"
T status --json >"$TMP/s2.json" 2>&1
jsok "$TMP/s2.json" 'd["service"]["installed"] is True and d["service"]["state"] == "not-running" and "not set up" in d["why_not"]' "JSON: installed, not set up"
: >"$SOCK.plain"
SRS_BURNERD_SOCKET=$SOCK.plain T status --json >"$TMP/s2b.json" 2>&1
jsok "$TMP/s2b.json" 'd["service"]["state"] == "not-running"' "a plain file where the socket should be is not a service"

echo "== the service runs (srs-burnerd's test build on the made-up /sys)"
if real; then
    T status >"$TMP/s3" 2>&1
    grep -Eq "GPU Service +srs-burnerd $VERRE running \(changes locked: the agreement is not accepted, TEST BUILD\)" "$TMP/s3" && ok "version, changes locked (no agreement), test build" || bad "service line: $(grep 'GPU Service' "$TMP/s3" | head -1)"
    grep -Eq "Settings Back End +SRS's GPU service \(srs-burnerd\), AMD OverDrive, changes locked" "$TMP/s3" && ok "back end: SRS's GPU service" || bad "back end line"
    grep -Eq "Lowest Allowed Voltage Offset +-110 mV \(the GPU service's floor, its default\)" "$TMP/s3" && ok "the voltage floor from the service" || bad "floor line"
    grep -Eq "Deepest Suggested Voltage Offset +-110 mV" "$TMP/s3" && ok "the suggested floor from the service" || bad "suggested floor"
    grep -Eq "Highest Allowed Core Clock Offset +\+1000 MHz" "$TMP/s3" && grep -Eq "Suggested Core Clock Offset Cap +\+500 MHz" "$TMP/s3" && ok "the clock ceiling and suggested cap" || bad "clock limits"
    has "$TMP/s3" "not accepted yet: Unlock GPU tuning... on the SRS Burner tab, or sysreport-search burner agree" "says how this user unlocks the controls (3.0 phase 4)"
    has "$TMP/s3" "MODIFIED FROM STOCK: voltage -95 mV, clock +220 MHz, power 374 W (factory 304 W)" "the Modified From Stock line (design 4.5)"
    has "$TMP/s3" "--accept-agreement=1" "says how changes are unlocked"
    hasnt "$TMP/s3" "The GPU service is from SRS" "same SRS version: no version warning"
    T status --json >"$TMP/s3.json" 2>&1
    jsok "$TMP/s3.json" 'd["service"]["state"] == "running" and d["service"]["version"] == "'"$VER"'" and tuple(int(x) for x in d["service"]["protocol"].split(".")) >= (1, 8) and d["service"]["mode"] == "read-only" and d["service"]["test_build"] is True and d["service"]["serves_this_card"] is True' "JSON: running, version, protocol (1.8 or newer), read-only"
    jsok "$TMP/s3.json" 'd["service"]["missing_capabilities"] == []' "JSON: every ability is there (the AMD tuning of phase 3, the reset watch and the session of phase 5)"
    jsok "$TMP/s3.json" 'd["how_it_was"] is None and d["session"] is None and d["last_return"] is None and d["reset_watch"]["listening"] is False and d["reset_watch"]["why_not"]' "JSON: no \"how it was\" yet, no session, no return; the test build without a feed of kernel events says its reset watch is off, and why"
    jsok "$TMP/s3.json" 'd["limits"] == {"voltage_floor_mv": -110, "voltage_floor_source": "default", "suggest_floor_mv": -110, "sclk_ceiling_mhz": 1000, "sclk_ceiling_source": "default", "sclk_suggested_cap_mhz": 500} and d["gpu"]["backend"] == "srs-burnerd-amd"' "JSON: the limits from the service"
    jsok "$TMP/s3.json" 'd["can_write"] is False and "changes locked" in d["why_not"] and "agreement" in d["why_not"]' "JSON: can_write false: the service has changes locked (no agreement)"
    T status --pci 0000:01:00.0 --json >"$TMP/nv.json" 2>&1
    jsok "$TMP/nv.json" 'd["service"]["serves_this_card"] is True and d["service"]["missing_capabilities"] == [] and d["limits"]["voltage_floor_mv"] is None and d["gpu"]["backend"] is None' "an NVIDIA card: listed by the service, no AMD limits, no AMD-only abilities"
    allow 4242
    T status >"$TMP/dn" 2>&1
    grep -Eq "GPU Service +running, but it does not serve this user" "$TMP/dn" && ok "another user allowed: does not serve this user" || bad "denied line: $(grep 'GPU Service' "$TMP/dn")"
    has "$TMP/dn" "is not allowed to use srs-burnerd" "the service's own words are shown"
    has "$TMP/dn" "pkexec /usr/lib/srs/srs-burnerd --setup" "with the fix"
    T status --json >"$TMP/dn.json" 2>&1
    jsok "$TMP/dn.json" 'd["service"]["state"] == "not-allowed" and d["service"]["code"] == "not-allowed" and d["can_write"] is False and d["limits"]["voltage_floor_mv"] is None' "JSON: not-allowed, no limits"
    printf 'allowed_uids =\n' >| "$BDCONF"
    T status >"$TMP/dn2" 2>&1
    grep -Eq "GPU Service +running, but not set up for any user" "$TMP/dn2" && ok "an empty list: not set up for any user" || bad "empty list line: $(grep 'GPU Service' "$TMP/dn2")"
    chmod 666 "$BDCONF"
    T status --json >"$TMP/dn3.json" 2>&1
    jsok "$TMP/dn3.json" 'd["service"]["code"] == "bad-settings"' "a settings file anybody may change: bad-settings"
    svc_stop
else echo "  skip  (BURNERD_TEST_BIN not given: make test-burnerd tests the service itself)"; fi

echo "== the fake service: other versions, silence, nonsense"
fake amd || exit 1
T status --all --json >/dev/null 2>&1; T status >/dev/null 2>&1
only_reads "SRS"
fake otherver || exit 1
T status >"$TMP/ov" 2>&1
has "$TMP/ov" "The GPU service is from SRS 2.98.0; this window is SRS $VER." "another SRS version: says so, with the restart command"
fake nocard || exit 1
T status --json >"$TMP/nc.json" 2>&1
jsok "$TMP/nc.json" 'd["service"]["state"] == "running" and d["service"]["serves_this_card"] is False and "no controls for this card" in d["why_not"]' "a service with no card: said plainly"
fake denied || exit 1
T status --json >"$TMP/fd.json" 2>&1
jsok "$TMP/fd.json" 'd["service"]["state"] == "not-allowed"' "a refusal by code: not-allowed"
fake old || exit 1
T status >"$TMP/old" 2>&1
has "$TMP/old" "the service speaks protocol 2.0; this SRS knows protocol 1" "another protocol version: said plainly"
T status --json >"$TMP/old.json" 2>&1
jsok "$TMP/old.json" 'd["service"]["state"] == "unusable-version" and d["service"]["protocol"] == "2.0"' "JSON: unusable-version"
fake foreign || exit 1
T status --json >"$TMP/fo.json" 2>&1
jsok "$TMP/fo.json" 'd["service"]["state"] == "unusable-version" and "not srs-burnerd" in d["service"]["message"]' "something else on the socket: not used"
fake silent || exit 1
t0=$(date +%s.%N)
T status --json >"$TMP/si.json" 2>&1
t1=$(date +%s.%N)
jsok "$TMP/si.json" 'd["service"]["state"] == "no-answer" and "did not answer" in d["service"]["message"] and d["now"]["voltage_offset_mv"] == -95' "a service that never answers: no-answer, the card's values still shown"
python3 -I -c "import sys; sys.exit(0 if $t1 - $t0 < 3 else 1)" && ok "and SRS does not wait long ($(python3 -I -c "print(round($t1 - $t0, 1))") s)" || bad "waited too long for a silent service"
fake garbage || exit 1
T status --json >"$TMP/ga.json" 2>&1
jsok "$TMP/ga.json" 'd["service"]["state"] == "no-answer"' "an answer that is not JSON: no usable answer"
svc_stop

echo "== LACT"
lact_on; lact_cfg "current_profile: '456'"
T status >"$TMP/l1" 2>&1
grep -Eq 'LACT +running, active profile "456"' "$TMP/l1" && ok "LACT running, active profile named" || bad "LACT line: $(grep LACT "$TMP/l1" | head -1)"
grep -Eq 'Set By +LACT profile "456" \(the card is at LACT'"'"'s saved values\)' "$TMP/l1" && ok "set by LACT profile 456" || bad "Set By line"
has "$TMP/l1" "LACT is running and owns this card's settings. SRS will not change LACT's saved settings." "the LACT line"
has "$TMP/l1" 'LACT'"'"'s Saved Values (profile "456")' "LACT's saved values are shown"
T status --json >"$TMP/l1.json" 2>&1
jsok "$TMP/l1.json" 'd["lact"]["running"] is True and d["lact"]["active_profile"] == "456" and d["lact"]["active_values"] == {"voltage_offset_mv": -95, "sclk_offset_mhz": 220, "mclk_max_mhz": 1350, "power_cap_w": 374} and d["lact"]["matches_card"] is True' "JSON: active profile values, matches the card"
jsok "$TMP/l1.json" 'd["lact"]["config_sha256"] == "'"$(sha256sum "$R/etc/lact/config.yaml" | cut -d' ' -f1)"'"' "JSON: the settings file's SHA-256"
sed -i 's/^-95mV$/-90mV/' "$DRM/card0/device/pp_od_clk_voltage"
T status >"$TMP/l2" 2>&1
has "$TMP/l2" "The card is not at these values right now" "the card differs from LACT's saved values: said in orange"
T status --json >"$TMP/l2.json" 2>&1
jsok "$TMP/l2.json" 'd["now"]["voltage_offset_mv"] == -90 and d["lact"]["matches_card"] is False' "JSON: matches_card false"
printf "$OD" >"$DRM/card0/device/pp_od_clk_voltage"
lact_cfg "current_profile: quiet"
T status --json >"$TMP/l3.json" 2>&1
jsok "$TMP/l3.json" 'd["lact"]["active_profile"] == "quiet" and d["lact"]["active_values"] == {"voltage_offset_mv": -60, "sclk_offset_mhz": None, "mclk_max_mhz": None, "power_cap_w": 250} and d["lact"]["matches_card"] is False' "an unquoted profile name; only its own values"
lact_cfg "current_profile: null"
T status --json >"$TMP/l4.json" 2>&1
jsok "$TMP/l4.json" 'd["lact"]["active_profile"] is None and d["lact"]["active_values"]["voltage_offset_mv"] == -130 and d["lact"]["active_values"]["power_cap_w"] == 304' "no profile selected: the base settings"
lact_cfg "current_profile: empty"
T status --json >"$TMP/l5.json" 2>&1
jsok "$TMP/l5.json" 'd["lact"]["active_profile"] == "empty" and d["lact"]["active_values"] is None and d["lact"]["matches_card"] is None' "a profile with nothing for this card: the base values are not shown as if in force"
lact_off
T status >"$TMP/l6" 2>&1
grep -Eq "LACT +not running \(settings file found\)" "$TMP/l6" && ok "LACT not running, its file still read" || bad "LACT off line"
hasnt "$TMP/l6" "LACT is running and owns" "no LACT line when it is not running"
rm -f "$R/etc/lact/config.yaml"

echo "== the [gpu-tuning] item (what the tab shows)"
"$BIN" '-save=[gpu-tuning]=STDOUT' --no-redact >"$TMP/item" 2>&1
has "$TMP/item" "SRS Burner (GPU Tuning) - status" "the item renders"
has "$TMP/item" "Made-Up Radeon RX Test" "with the AMD card"
has "$TMP/item" "NVIDIA cards are tuned only through SRS's GPU service" "and every other card"
"$BIN" --list 2>/dev/null | grep -q "^gpu-tuning" && ok "listed by --list" || bad "not in --list"

echo "== command line"
T >"$TMP/u0" 2>&1;                       [ $? = 2 ] && grep -q "usage:" "$TMP/u0" && ok "no sub-command: usage, exit 2" || bad "no sub-command"
T status --bogus >"$TMP/u1" 2>&1;        [ $? = 2 ] && ok "unknown option: exit 2" || bad "unknown option"
T status --pci 0000:7f:00.0 >"$TMP/u2" 2>&1; [ $? = 2 ] && grep -q "no graphics card at" "$TMP/u2" && ok "--pci with no such card: exit 2" || bad "--pci no such card"
T status --pci nonsense >"$TMP/u3" 2>&1;  [ $? = 2 ] && ok "--pci with a wrong address: exit 2" || bad "--pci wrong address"
T status --all --pci 0000:03:00.0 >"$TMP/u4" 2>&1; [ $? = 2 ] && ok "--all with --pci: exit 2" || bad "--all + --pci"
for sub in auto-uv auto-oc efficiency export-lact; do
    T $sub --yes >"$TMP/u5" 2>&1; rc=$?
    [ $rc = 2 ] && grep -q "is not a command of SRS" "$TMP/u5" || { bad "gpu-tune $sub: exit $rc"; continue; }
done
ok "auto-uv, auto-oc, efficiency, export-lact: not a command, exit 2, nothing run (agree, apply, restore: tests/burner-try-test.sh; profiles: tests/burner-profile-test.sh)"
grep -q "overclock | efficiency | vram" "$TMP/u5" && grep -q "'fan', 'live', 'csv', 'launch-options'" "$TMP/u5" && grep -q "'profile', 'startup', 'expert' and 'vrm'" "$TMP/u5" \
    && ok "  ... the message lists every burner command (RTM review L67)" || { bad "old-command list"; cat "$TMP/u5"; }
T export-lact >"$TMP/u6" 2>&1; grep -q "burner profile save-for-lact" "$TMP/u6" && ok "export-lact names its replacement (burner profile save-for-lact)" || bad "export-lact hint"
T plan --yes >"$TMP/u5" 2>&1; [ $? = 2 ] && grep -q "unknown option '--yes'" "$TMP/u5" && ok "plan --yes: there is nothing to say yes to (exit 2)" || bad "plan --yes"
T plan >"$TMP/u5" 2>&1; [ $? = 2 ] && grep -q "name a value" "$TMP/u5" && ok "plan without a value: exit 2" || bad "plan without a value"
T plan --factory --voltage-offset -50 >"$TMP/u5" 2>&1; [ $? = 2 ] && ok "plan --factory with a value: exit 2" || bad "plan --factory with a value"
# 3.0 RTM final fixes (p1-F7, the service's rule): while CoolerControl (or LACT) controls the fan, back to factory resets line
# by line - no "r" - and the fan and the memory clock are not written (4.2.1: an older kernel's commit can still reset the
# memory clock); the plan and the confirmation say so
T plan --pci 0000:03:00.0 --factory --json >"$TMP/f0.json" 2>&1
jsok "$TMP/f0.json" '[x["text"] for x in d["writes"]][0] == "r" and d["fan_left_as_is"] is None' "plan --factory, no fan owner: the driver's own reset (r)"
mkdir -p "$DRM/card0/device/gpu_od/fan_ctrl" "$R/proc/4250"; printf 'coolercontrold\n' >"$R/proc/4250/comm"
T plan --pci 0000:03:00.0 --factory --json >"$TMP/f1.json" 2>&1
jsok "$TMP/f1.json" '[x["text"] for x in d["writes"]] == ["vo 0", "s 0", "c", "304000000"] and "CoolerControl controls this card" in d["fan_left_as_is"] and "memory" in d["fan_left_as_is"] and "before 7.3.9" in d["fan_left_as_is"]' \
    "plan --factory while CoolerControl controls the fan: vo 0, s 0, c, the factory power limit - no r; says the fan and the memory clock are not written (and the older-kernel limit)"
T plan --pci 0000:03:00.0 --factory >"$TMP/f1" 2>&1
has "$TMP/f1" "The fan and the memory clock" "  ... the text plan says so too"
! grep -q "echo 'r'" "$TMP/f1" && ok "  ... and shows no 'r'" || bad "  ... the text plan still shows r"
rm -rf "$DRM/card0/device/gpu_od" "$R/proc/4250"   # (the confirmation of restore stock: tests/burner-try-test.sh)
T plan --voltage-offset 1e2 >"$TMP/u5" 2>&1; [ $? = 2 ] && grep -q "whole number" "$TMP/u5" && ok "plan --voltage-offset 1e2: not a whole number (exit 2)" || bad "plan 1e2"
T plan --voltage-offset -60 >"$TMP/u5" 2>&1; rc=$?
{ [ $rc = 0 ] || [ $rc = 1 ]; } && grep -q "NOTHING IS WRITTEN" "$TMP/u5" && grep -q "changes nothing" "$TMP/u5" && ok "plan --voltage-offset -60: shown (exit $rc), says nothing is written" || { bad "plan: exit $rc"; cat "$TMP/u5"; }
# RTM review L35: a card that does not report its factory power limit - the plan says so, never -2147483648 W
mv "$H/power1_cap_default" "$TMP/cap_default.keep"
T plan --pci 0000:03:00.0 --power-limit 250 >"$TMP/u5d" 2>&1; rc=$?
{ [ $rc = 0 ] || [ $rc = 1 ]; } && grep -q "factory not reported" "$TMP/u5d" && ! grep -q -- "-2147483648" "$TMP/u5d" && ok "plan --power-limit 250 on a card without power1_cap_default: \"factory not reported\", no -2147483648" || { bad "plan without a factory limit: exit $rc"; cat "$TMP/u5d"; }
mv "$TMP/cap_default.keep" "$H/power1_cap_default"
"$BIN" burner status >"$TMP/u5b" 2>&1 && T status >"$TMP/u5c" 2>&1 && diff -q "$TMP/u5b" "$TMP/u5c" >/dev/null && ok "burner status = gpu-tune status" || bad "burner status differs from gpu-tune status"
T --help >"$TMP/u6" 2>&1;                [ $? = 0 ] && grep -q "never changes" "$TMP/u6" && grep -q "srs-burnerd" "$TMP/u6" && ok "--help" || bad "--help"
# RTM review L34: the top-level help names the profiles and the start-up profile
"$BIN" --help >"$TMP/u6t" 2>&1; grep -q "^  burner profile list | show NAME" "$TMP/u6t" && grep -q "^  burner startup status | on NAME \[--yes\] | off | run" "$TMP/u6t" && ok "the top-level --help has burner profile and burner startup" || { bad "top-level help: no profile / startup"; grep -n "burner" "$TMP/u6t" | head -30; }
E=$TMP/empty; mkdir -p "$E/sys/class/drm"
SRS_TEST_SYSFS_ROOT=$E T status >"$TMP/u7" 2>&1; [ $? = 1 ] && grep -q "no graphics card found" "$TMP/u7" && ok "no graphics card: exit 1, says so" || bad "no graphics card"

echo "== a PC with no AMD card and the service running (2.6.0: SRS read the service's answer after freeing it)"
# One NVIDIA card, no amdgpu.ids: nothing large is read before the service's answer, which is the case that crashed.
# GLIBC_TUNABLES makes glibc hand every larger block back to the system on free(), so a read after free() is a crash
# on any machine and with any earlier allocations, not only on this layout.
NV=$TMP/nvroot
mkdir -p "$NV/sys/class/drm/card0/device/power" "$NV/proc" "$NV/run" "$NV/etc"
printf '0x10de\n' >"$NV/sys/class/drm/card0/device/vendor"; printf '0x2684\n' >"$NV/sys/class/drm/card0/device/device"
printf '0x10de\n' >"$NV/sys/class/drm/card0/device/subsystem_vendor"; printf '0x0001\n' >"$NV/sys/class/drm/card0/device/subsystem_device"
printf '0xa1\n' >"$NV/sys/class/drm/card0/device/revision"; printf 'DRIVER=nvidia\nPCI_SLOT_NAME=0000:01:00.0\n' >"$NV/sys/class/drm/card0/device/uevent"
printf 'active\n' >"$NV/sys/class/drm/card0/device/power/runtime_status"
fake nvidia || exit 1
for tun in "" glibc.malloc.mmap_threshold=65536; do
    SRS_TEST_SYSFS_ROOT=$NV env ${tun:+GLIBC_TUNABLES=$tun} "$BIN" gpu-tune status --json >"$TMP/nvonly.json" 2>"$TMP/nvonly.err"; rc=$?
    [ $rc = 0 ] && ok "NVIDIA-only PC, service running${tun:+, $tun}: exit 0" || { bad "NVIDIA-only PC${tun:+, $tun}: exit $rc"; head -5 "$TMP/nvonly.err"; }
    jsok "$TMP/nvonly.json" 'd["gpu"]["vendor"] == "nvidia" and d["service"]["state"] == "running" and d["service"]["serves_this_card"] is True' "and the JSON is whole: the NVIDIA card, listed by the service"
    SRS_TEST_SYSFS_ROOT=$NV env ${tun:+GLIBC_TUNABLES=$tun} "$BIN" gpu-tune status >"$TMP/nvonly.txt" 2>&1; rc=$?
    [ $rc = 0 ] && grep -Eq "GPU Service +srs-burnerd $VERRE running" "$TMP/nvonly.txt" && ok "the text form too" || bad "NVIDIA-only text: exit $rc"
    SRS_TEST_SYSFS_ROOT=$NV env ${tun:+GLIBC_TUNABLES=$tun} "$BIN" '-save=[gpu-tuning]=STDOUT' --no-redact >"$TMP/nvonly.item" 2>&1; rc=$?
    [ $rc = 0 ] && grep -qF "srs-burnerd $VER running" "$TMP/nvonly.item" && ok "the [gpu-tuning] item too" || bad "NVIDIA-only item: exit $rc"
done
# 3.0: hostile NVIDIA answers (the "nvidia" block and the curve): the reader keeps every number and text inside its fields
fake nvhostile || exit 1
SRS_TEST_SYSFS_ROOT=$NV "$BIN" burner status --json >"$TMP/nvh.json" 2>"$TMP/nvh.err"; rc=$?
[ $rc = 0 ] && jsok "$TMP/nvh.json" 'd["nvidia"]["nvml"] == "ok" and d["nvidia"]["core_offset_range_mhz"] is None and d["nvidia"]["memory_offset_range_mhz"] is None and len(d["nvidia"]["why"] or "") < 300' "hostile NVIDIA block: whole JSON, no range from a non-list, texts cut" || { bad "hostile NVIDIA status: exit $rc"; head -5 "$TMP/nvh.err"; }
SRS_TEST_SYSFS_ROOT=$NV "$BIN" burner status >"$TMP/nvh.txt" 2>&1; rc=$?
[ $rc = 0 ] && ok "  ... and the text form" || { bad "hostile NVIDIA text: exit $rc"; tail -3 "$TMP/nvh.txt"; }
SRS_TEST_SYSFS_ROOT=$NV "$BIN" burner plan --memory-offset 100 --json >"$TMP/nvh.plan" 2>&1; rc=$?
[ $rc = 1 ] && js "$TMP/nvh.plan" 'd["refused"] is not None' && ok "  ... burner plan on it: refused (no range), whole JSON" || { bad "hostile plan: exit $rc"; head -c 600 "$TMP/nvh.plan"; }
SRS_TEST_SYSFS_ROOT=$NV "$BIN" burner curve --json >"$TMP/nvh.curve" 2>&1; rc=$?
[ $rc = 0 ] && jsok "$TMP/nvh.curve" 'len(d["points"]) <= 255 and all(p["voltage_mv"] > 0 and 0 < p["clock_mhz"] < 1e9 for p in d["points"]) and d["shaped"] is None' "  ... burner curve: at most 255 points, only real numbers, an odd \"shaped\" is not known" || { bad "hostile curve: exit $rc"; head -c 400 "$TMP/nvh.curve"; }
SRS_TEST_SYSFS_ROOT=$NV "$BIN" burner curve >"$TMP/nvh.ct" 2>&1; rc=$?
[ $rc = 0 ] && ok "  ... and its text form" || bad "hostile curve text: exit $rc"
fake old || exit 1
SRS_TEST_SYSFS_ROOT=$NV env GLIBC_TUNABLES=glibc.malloc.mmap_threshold=65536 "$BIN" gpu-tune status --json >"$TMP/nvold.json" 2>&1; rc=$?
[ $rc = 0 ] && js "$TMP/nvold.json" 'd["service"]["state"] == "unusable-version"' && ok "an old service on the NVIDIA-only PC: exit 0, unusable-version" || bad "old service, NVIDIA-only: exit $rc"
svc_stop

echo "== the JSON stays valid whatever the service and LACT hand over"
# strict: the bytes must be UTF-8 and the text must parse (python's json.load(open()) could be lenient about bytes)
jstrict() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict"))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>"$TMP/jstrict.err"; }
fake hostile || exit 1
T status --json >"$TMP/h.json" 2>&1; rc=$?
[ $rc = 0 ] && ok "a service with quotes, backslashes, control characters and non-UTF-8 bytes in its words: exit 0" || bad "hostile service: exit $rc"
jstrict "$TMP/h.json" 'd["service"]["mode"] == "a\"b\\c d�e�"' && ok "the mode word is escaped (the tab was already made a space), bad bytes become U+FFFD" || { bad "hostile mode word"; cat "$TMP/jstrict.err"; head -c 600 "$TMP/h.json"; echo; }
jstrict "$TMP/h.json" 'd["service"]["version"] == "'"$VER"'x�"' && ok "a letter cut in the middle becomes U+FFFD" || { bad "cut letter"; cat "$TMP/jstrict.err"; }
T status --all --json >"$TMP/h2.json" 2>&1
jstrict "$TMP/h2.json" 'len(d) == 5' && ok "--all --json is valid too" || { bad "hostile --all"; cat "$TMP/jstrict.err"; }
only_reads "SRS (hostile service)"
svc_stop
# a LACT profile name of 40 two-byte letters: SRS keeps 63 bytes, which cuts the 32nd letter in half
lact_on; lact_cfg "current_profile: $(printf 'é%.0s' $(seq 1 40))"
T status --json >"$TMP/h3.json" 2>&1
jstrict "$TMP/h3.json" 'd["lact"]["active_profile"].startswith("ééé") and "�" in d["lact"]["active_profile"]' && ok "a LACT profile name cut in mid-letter: valid JSON, the half letter is U+FFFD" || { bad "cut LACT profile name"; cat "$TMP/jstrict.err"; head -c 400 "$TMP/h3.json"; echo; }
printf 'current_profile: "a\\"b\xff"\n' >"$TMP/lact-tail"; lact_cfg "$(cat "$TMP/lact-tail")"
T status --json >"$TMP/h4.json" 2>&1
jstrict "$TMP/h4.json" 'isinstance(d["lact"], dict)' && ok "a LACT profile name with a quote and a non-UTF-8 byte: valid JSON" || { bad "hostile LACT profile name"; cat "$TMP/jstrict.err"; head -c 400 "$TMP/h4.json"; echo; }
lact_off; rm -f "$R/etc/lact/config.yaml"

echo "== nothing was written"
uninstalled
[ "$(fingerprint)" = "$FP0" ] && ok "the made-up /sys, /proc, /run and /etc are byte for byte as before" || bad "SRS changed the made-up tree"
[ ! -s "$TMP/burnerd-run.log" ] && ok "the service's program was never run by SRS (status only looks for it)" || bad "srs-burnerd was run: $(cat "$TMP/burnerd-run.log")"

# ---------------------------------------------------------------- the tab, under Xvfb
if [ -n "$GUI" ] && [ -x "$GUI" ] && command -v Xvfb >/dev/null; then
    echo "== GUI: the GPU Tuning tab (Xvfb, private bus)"
    case "${DBUS_SESSION_BUS_ADDRESS:-}" in *"$TMP"*|*nonexistent*|*/srs-bus-rt.*|unix:path=/tmp/dbus-*|unix:abstract=*) ok "the session bus is a private one" ;; *) echo "  note  bus address: ${DBUS_SESSION_BUS_ADDRESS:-unset}" ;; esac
    mkdir -p "$XDG_CONFIG_HOME/srs"
    lact_on; lact_cfg "current_profile: '456'"
    if real; then svc_words="srs-burnerd $VER running (changes locked: the agreement is not accepted, TEST BUILD)"; else fake amd || exit 1; svc_words="srs-burnerd $VER running (read-only)"; fi
    # its own free display (-displayfd; 3.0 triple check: no longer a random fixed number that could be taken)
    Xvfb -displayfd 3 -screen 0 1500x1100x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
    for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
    d=:$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
    [ "$d" != ":" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
    gui() {   # gui TAG THEME-DARK(0/1) -> the tab's text in $TMP/gui-TAG.txt
        local tag=$1 dark=$2
        rm -f "$TMP/gui-$tag.txt"
        printf '[SRSDEF]\nTheme=%s\n[Tabs]\nLineup=Expert\n' "$([ "$dark" = 1 ] && echo Dark || echo Light)" >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # the theme; no first-start question
        env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d \
            ${SRS_SHOT_DIR:+SRS_TEST_TAB_HOLD=1} SRS_TEST_TAB_DUMP="$TMP/gui-$tag.txt" "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$tag.log" 2>&1 &
        local G=$!
        for i in $(seq 1 80); do [ -s "$TMP/gui-$tag.txt" ] && break; sleep 0.25; done
        sleep 0.3
        [ -n "${SRS_SHOT_DIR:-}" ] && command -v import >/dev/null && import -display "$d" -window root "$SRS_SHOT_DIR/gpu-tuning-$tag.png" 2>/dev/null
        kill $G 2>/dev/null; wait $G 2>/dev/null
        srs_glib_check "$TMP/gui-$tag.log" "the window ($tag)" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    }
    for th in light dark; do
        gui $th $([ $th = dark ] && echo 1 || echo 0)
        if [ ! -s "$TMP/gui-$th.txt" ]; then bad "$th: the tab did not open"; tail -5 "$TMP/gui-$th.log"; continue; fi
        has "$TMP/gui-$th.txt" "page=Benchmarks & Stress" "$th: it is on the Benchmarks & Stress page"
        has "$TMP/gui-$th.txt" "tab=SRS Burner (GPU Tuning)" "$th: the tab is called SRS Burner (GPU Tuning)"
        has "$TMP/gui-$th.txt" "after=Stress & Burnin" "$th: placed right after Stress & Burnin"
        has "$TMP/gui-$th.txt" "Made-Up Radeon RX Test" "$th: shows the card"
        has "$TMP/gui-$th.txt" "$svc_words" "$th: shows the GPU service's state"
        has "$TMP/gui-$th.txt" "the GPU service's floor" "$th: shows the service's limits"
        has "$TMP/gui-$th.txt" "LACT is running and owns this card's settings" "$th: the LACT line"
        has "$TMP/gui-$th.txt" "buttons=?,?,?,?,?,?,?,?,?,?,?,!resetview,!refresh,!copy,!guide,!pop,?,?,?,!quick-fix,!quick-fix-power,!quick-find-power,!quick-test-power,!quick-change-power,!quick-fix-mclk,!quick-find-mclk,!quick-test-mclk,!quick-change-mclk,!quick-fix-sclk,!quick-find-sclk,!quick-test-sclk,!quick-change-sclk,!quick-fix-vo,!quick-find-vo,!quick-test-vo,!quick-change-vo,!quick-deep,!quick-lact,!quick-saved,!quick-limits,!quick-preview,!quick-apply,!quick-stress,!quick-save,!quick-export,!quick-lact-apply,!quick-load,!quick-start,!quick-factory,!quick-stop,!quick-use,!quick-apply-now,!quick-lact-save,!quick-save-result,?,?,?,?,!burner-conflicts-off,!burner-unlock,!burner-fix,!burner-fix,!burner-include,!burner-fix,!burner-include,!burner-fix,!burner-include,!burner-limits,!burner-show,!burner-cancel,!burner-apply,!burner-start,!burner-factory,!burner-lact," "$th: the report's buttons (Reset view, Refresh, Copy, Guide, Open in window; eight pages: Quick tune, Try a setting, Undervolt, Overclock, Efficiency, VRAM speed, Profiles, Report, and (3.0) the three hidden buttons of the expert pages on the first row and the hidden second row's three: tests/burner-expert-gui-test.sh checks what is shown) and Try a setting's (owner F4: Switch them off..., owner F1: Limits and LACT...; Apply this value on the voltage, clock and memory rows; each sends nothing without the agreement and a confirmed dialog: tests/burner-try-test.sh)"
        has "$TMP/gui-$th.txt" "!profile-apply,!profile-save,!profile-result,!profile-rename,?,!profile-delete,!profile-lact,!profile-start,!profile-stop,!profile-launch,!profile-tux,!profile-refresh" "$th: the Profiles page's buttons (the tier list between Rename and Delete; each sends nothing without its dialog: tests/burner-profile-gui-test.sh)"
        grep -o 'buttons=.*' "$TMP/gui-$th.txt" | grep -q '!search-forget,?,!search-lact,!search-saved,!search-start,!search-stop,.*!search-history' && ok "$th: and Find a safe undervolt's (Forget this step, Test anyway while LACT runs - owner F7 -, the tick, Start, Stop, History Refresh: tests/burner-search-gui-test.sh)" || bad "$th: Find a safe undervolt's buttons: $(grep -o 'buttons=.*' "$TMP/gui-$th.txt")"
        grep -o 'buttons=.*' "$TMP/gui-$th.txt" | grep -q '!vram-forget,!vram-lact,!vram-saved,!vram-start,!vram-stop,.*!vram-history' && ok "$th: and Find best VRAM speed's (the same buttons on its own page)" || bad "$th: Find best VRAM speed's buttons: $(grep -o 'buttons=.*' "$TMP/gui-$th.txt")"
    done
    svc_stop
    printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Basic\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # the smallest lineup: the tab is there too
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d ${SRS_SHOT_DIR:+SRS_TEST_TAB_HOLD=1} SRS_TEST_TAB_DUMP="$TMP/gui-absent.txt" "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-absent.log" 2>&1 &
    G=$!
    for i in $(seq 1 80); do [ -s "$TMP/gui-absent.txt" ] && break; sleep 0.25; done
    sleep 0.3
    [ -n "${SRS_SHOT_DIR:-}" ] && command -v import >/dev/null && import -display "$d" -window root "$SRS_SHOT_DIR/gpu-tuning-absent.png" 2>/dev/null
    kill $G 2>/dev/null; wait $G 2>/dev/null
    [ -s "$TMP/gui-absent.txt" ] || { echo "        (the tab did not open; the GUI's last lines:)"; tail -5 "$TMP/gui-absent.log" | sed 's/^/        /'; }
    srs_glib_check "$TMP/gui-absent.log" "the window (no GPU service)" || fail=1
    has "$TMP/gui-absent.txt" "SRS's GPU service (srs-burnerd) is not on this system." "no GPU service: the tab says so (as in 2.6/2.7, reading works)"
    has "$TMP/gui-absent.txt" "Voltage Offset" "and still shows the card's values"
    has "$TMP/gui-absent.txt" "after=Stress & Burnin" "the Basic lineup has the tab too, right after Stress & Burnin"
    # the columns line up (tests/columns-test.py reads the x position of every cell)
    fake amd || exit 1
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_ALIGN_DUMP="$TMP/align.tsv" SRS_TEST_ALIGN_IDS=gpu-tuning \
        timeout 60 "$GUI" --gui-new >"$TMP/gui-align.log" 2>&1
    srs_glib_check "$TMP/gui-align.log" "the window (columns)" || fail=1
    if python3 -I "$HERE/columns-test.py" "$TMP/align.tsv" >"$TMP/align.out" 2>&1 && grep -q "^OK  *gpu-tuning" "$TMP/align.out"; then ok "every column of the page lines up ($(tail -1 "$TMP/align.out"))"
    else bad "columns"; cat "$TMP/align.out" | head -5; fi
    svc_stop
    only_reads "the GUI"
    [ "$(lact_off; rm -f "$R/etc/lact/config.yaml"; fingerprint)" = "$FP0" ] && ok "the GUI wrote nothing into the made-up tree" || bad "the GUI changed the made-up tree"
    kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=   # (waited for: 3.0 triple check)
else echo "  skip  GUI part (pass SRS-GUI as the second argument; needs Xvfb)"; fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
