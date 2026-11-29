#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-nvidia-gui-test.sh - the SRS Burner tab's NVIDIA panel (SRS 3.0; NVIDIA support is UNTESTED on real cards)
# under Xvfb on a made-up NVIDIA card served by srs-burnerd's TEST build with the scripted stand-in NVML / NVAPI
# (tests/nvml_stub.c): the yellow "untested" line, the rows (core and memory clock offsets, the power limit up to factory,
# no voltage offset), the NVIDIA limits, the warnings (the typed number past +150 MHz), the clock lock dialog, the
# read-only curve, Go back to factory settings. SRS_SHOT_DIR=docs/images also saves the guide's screenshots (made-up card).
#
#   tests/burner-nvidia-gui-test.sh SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: the service's TEST build on a scratch socket with the made-up /sys (FAKE-SYSFS.SO preloaded: a write-open of a
# real /sys, /proc/sys or /dev path is refused and logged), NVML ONLY as the stand-in built here, Xvfb on its own display,
# a PRIVATE D-Bus bus that activates nothing, a private runtime folder, throw-away HOME and XDG folders, no portal, no
# Wayland; the leak watch before and after every window; the window's memory map is checked for a real NVIDIA library.
# No GPU load. Never the real /sys, service, NVML or LACT.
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
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsn.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsn.XXXXXX) || exit 2; }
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
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 (found '$2')"; sed 's/^/        /' "$1" | head -30; } || ok "$3"; }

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
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-26\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

CC=${CC:-/usr/bin/gcc}
STUB=$TMP/libnvml_stub.so
"$CC" -std=c11 -Wall -Wextra -Wno-format-truncation -Werror -shared -fPIC -O1 -o "$STUB" "$HERE/nvml_stub.c" -pthread || { echo "FAIL: build the NVML stand-in"; exit 1; }
chmod 755 "$STUB"   # (the service trusts only a library file and folder its owner alone may change)
. "$HERE/nvidia-maps.sh"   # nv_maps_check: no real NVIDIA / CUDA library in the window's memory (the real files, links resolved)
R=$TMP/root
D1=$R/sys/class/drm/card0/device
LOG=$TMP/writes.log
NV=$TMP/nvml.state NVLOG=$TMP/nvml.log
nvstate() {
    {
        printf 'pci = 0000:01:00.0\npci_device_id = 0x268410de\npci_subsys_id = 0x88111eae\nname = NVIDIA GeForce RTX 4090 (stub)\n'
        printf 'core_off = 0\ncore_min = -1000\ncore_max = 1000\nmem_off = 0\nmem_min = -2000\nmem_max = 3000\n'
        printf 'power_mw = 450000\npower_min_mw = 150000\npower_max_mw = 600000\npower_default_mw = 450000\n'
        printf 'graphics_clocks = 210,1000,2000,2520,3105\nmax_graphics_mhz = 3105\nlocked = none\nmem_locked = none\ncurve = flat\ncurve_points = 12\n'
        for kv in "$@"; do printf '%s = %s\n' "${kv%%=*}" "${kv#*=}"; done
    } >| "$NV"
}
nvget() { sed -n "s/^$1 = //p" "$NV" | tail -1; }
fixture() {
    rm -rf "$R"
    mkdir -p "$D1/power" "$R/proc/sys/kernel/random" "$R/run" "$R/etc/systemd/system" "$R/sys/module/nvidia"
    printf '999.99\n' >"$R/sys/module/nvidia/version"   # the stand-in's driver version: NVML must be the loaded driver's own
    printf '0x10de\n' >"$D1/vendor"; printf '0x2684\n' >"$D1/device"; printf '0x1eae\n' >"$D1/subsystem_vendor"; printf '0x8811\n' >"$D1/subsystem_device"
    printf '0xa1\n' >"$D1/revision"; printf 'DRIVER=nvidia\nPCI_SLOT_NAME=0000:01:00.0\n' >"$D1/uevent"; printf 'active\n' >"$D1/power/runtime_status"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    nvstate "$@"; : >"$NVLOG"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
}
SOCK=$TMP/bd.sock CONF=$TMP/etc/srs-burnerd.conf STATE=$TMP/state UEV=$TMP/uevents
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export FAKE_SYSFS_ROOT=$R NVML_STUB_STATE=$NV NVML_STUB_LOG=$NVLOG
# the window's own NVIDIA reader (GPU Top) may only ever see the made-up tree and the stand-in, never a real library
export SRS_TEST_GPU_ROOT=$R SRS_TEST_NVML_LIB=$STUB
start() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    : >| "$UEV"; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
    env SRS_BURNERD_TEST_NVML_LIB="$STUB" SRS_BURNERD_TEST_NVAPI_LIB="$STUB" SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 \
        LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon.log" && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
fixture; start

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"
gui() {
    local tag=$1 p
    leakcheck "before the window ($tag)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d "SRS_TEST_BURNER_SCRIPT=$TMP/script-$tag" "SRS_TEST_BURNER_LOG=$TMP/gui-$tag.log" \
        timeout 180 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    # the window's own process (under timeout): its memory map must never hold a real NVIDIA library
    for i in $(seq 1 80); do grep -q "^page:" "$TMP/gui-$tag.log" 2>/dev/null && break; sleep 0.25; done
    for p in $(ps -o pid= --ppid "$GPID" 2>/dev/null); do
        nv_maps_check "$p" "$TMP/maps.bad"
        ps -o args= -p "$p" >>"$TMP/gui-args.txt" 2>/dev/null
    done
    wait "$GPID" 2>/dev/null; GPID=
    grep -q "script: end\|script: quit\|script: done" "$TMP/gui-$tag.log" 2>/dev/null || { bad "$tag: the script did not finish"; tail -20 "$TMP/gui-$tag.out"; tail -20 "$TMP/gui-$tag.log"; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    leakcheck "after the window ($tag)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
widthok() {
    local w m
    w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    m=$(sed -n 's/^window width: [0-9]* (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    [ -n "$w" ] && [ "$w" -gt 0 ] && [ "$w" -le 1600 ] && [ -n "$m" ] && [ "$m" -le 1600 ] && ok "$2: the window is $w pixels wide (smallest $m), at most 1600" || bad "$2: window width '$w', smallest '$m'"
}

echo "== the NVIDIA panel: untested said, the rows, the limits, a change past the suggested cap"
printf '%s\n' dump "shot-page $SHOTS/burner-nvidia.png" "set clock 200" "click apply" dialog "shot $SHOTS/burner-nvidia-clock.png" \
    "dialog-type 0 200" "dialog-press Apply" dialog "dialog-press Close" dump quit >"$TMP/script-page"
gui page
L=$TMP/gui-page.log
has "$L" "tab: opened on tune" "the SRS Burner tab opens on Try a setting with an NVIDIA card (Quick tune is for AMD cards: third Fable check L11)"
sect "$L" 1 >"$TMP/p1"
has "$TMP/p1" "card: NVIDIA GeForce RTX 4090 (stub)  (card0, PCI 0000:01:00.0)" "the card: NVML's name, as the service read it"
has "$TMP/p1" "nvidia-line: NVIDIA tuning in this version has not been tested on real hardware - untested: no NVIDIA card was ever used" "the yellow line: untested, no NVIDIA card was ever used"
has "$TMP/p1" "row voltage: ok=0" "no voltage offset row (NVIDIA has none)"
has "$TMP/p1" "row clock: ok=1 sensitive=1 range=-1000..300" "the core clock offset: NVML's lowest .. SRS's NVIDIA ceiling (+300)"
has "$TMP/p1" "row memory: ok=1 sensitive=1 range=-2000..1000" "the memory clock offset: NVML's lowest .. SRS's limit (+1000)"
has "$TMP/p1" "row power: ok=1 sensitive=1 range=150..450" "the power limit: NVML's lowest .. factory (never above)"
has "$TMP/p1" "row-title 2: Video memory speed (memory clock offset)" "the memory row says offset"
has "$TMP/p1" "limit: Power, highest: 450 W (factory - SRS never sets more on NVIDIA)" "the limits box: NVIDIA's"
has "$TMP/p1" "limit: Voltage / clock curve: shown only, never changed" "  ... the curve: shown only"
has "$TMP/p1" "nvidia-buttons: lock=1 unlock=1 curve=1" "the lock, unlock and curve buttons"
has "$TMP/p1" "fan-box: hidden" "the AMD fan box is not shown for the NVIDIA card"
has "$TMP/p1" "amd-only-line: hidden" "  ... nor the AMD-only line (exact clock floor / ceiling, memory fast timings)"
has "$TMP/p1" "Factory settings (core and memory clock offsets 0, factory power limit, no clock lock of SRS)" "the badge: factory, in NVIDIA's terms"
widthok "$TMP/p1" "the NVIDIA panel"
sect "$L" 5 >"$TMP/p2"
has "$TMP/p2" "default: _Cancel" "the warning: Cancel is the default"
has "$TMP/p2" "+200 MHz is above the suggested limit for NVIDIA cards (+150 MHz)." "  ... +200 MHz: above the suggested limit"
has "$TMP/p2" "UNTESTED on real cards" "  ... says untested"
has "$TMP/p2" "Warranty" "  ... warranty"
has "$TMP/p2" "your decision and your responsibility" "  ... responsibility"
[ "$(nvget core_off)" = 200 ] && ok "the typed 200 and Apply: the stand-in card has +200 MHz" || { bad "core after apply: $(nvget core_off)"; tail -40 "$L"; }
grep -q "SERIAL-ASKED" "$NVLOG" && bad "the serial number was asked for" || ok "NVML's serial number is never asked for"

echo "== RTM review L59: Show what would change with only the memory clock offset staged"
printf '%s\n' "set memory 100" dump "click show" dialog "dialog-press Close" quit >"$TMP/script-show"
gui show
L=$TMP/gui-show.log
sect "$L" 2 >"$TMP/s1"; sect "$L" 4 >"$TMP/s2"
has "$TMP/s1" "pending: * 1 change not applied" "the memory clock offset alone staged: 1 change not applied"
hasnt "$TMP/s2" "Nothing would change" "  ... Show what would change does not say that nothing would change"
has "$TMP/s2" "What SRS's GPU service would do (nothing is written now)" "  ... it shows what the service would do"

echo "== the clock lock, the curve, back to factory"
printf '%s\n' "click nv-lock" dialog "dialog-press Next" dialog "shot $SHOTS/burner-nvidia-lock.png" "dialog-press Apply" dialog "dialog-press Close" dump \
    "click nv-curve" dialog "shot $SHOTS/burner-nvidia-curve.png" "dialog-press Close" "click factory" dialog "dialog-press Go back" dialog "dialog-press Close" dump quit >"$TMP/script-lock"
gui lock
L=$TMP/gui-lock.log
grep -q "Lock the core clock between 210 and 3105 MHz?" "$L" && ok "the lock's warning names both clocks" || { bad "lock warning"; grep -n "Lock\|dialog" "$L" | head; }
grep -q "nvidia: Core clock lock: 210 .. 3105 MHz (set by SRS" "$L" && ok "after Apply the page shows SRS's lock" || { bad "lock line"; grep nvidia: "$L"; }
grep -q "The card's voltage / clock curve (read only)" "$L" && ok "the curve dialog: read only" || bad "curve dialog"
[ "$(nvget core_off)" = 0 ] && [ "$(nvget locked)" = none ] && [ "$(nvget power_mw)" = 450000 ] && ok "Go back to factory settings: offsets 0, the lock removed, 450 W" || bad "factory: $(cat "$NV")"
grep -q "NVAPI-UNKNOWN 0x0733e009" "$NVLOG" && bad "the curve write was asked for" || ok "the curve's write interface was never asked for"
[ "$NV_MAPS_CHECKED" -ge 2 ] && [ ! -s "$TMP/maps.bad" ] && ok "no real NVIDIA / CUDA library in the window's memory ($NV_MAPS_CHECKED windows checked; the real files, links resolved, and any nvidia / nvml / nvcuda / libcuda name)" || { bad "a real NVIDIA or CUDA library was mapped, or no window was checked ($NV_MAPS_CHECKED)"; cat "$TMP/maps.bad" 2>/dev/null; }
grep -q -- "--gui-open=gputune" "$TMP/gui-args.txt" 2>/dev/null && ok "(ps -o args: the window was this test's own)" || bad "the window's process was not seen"
cat "$LOG" >>"$TMP/all-writes.log" 2>/dev/null
grep -q BLOCKED "$TMP/all-writes.log" 2>/dev/null && bad "a write to a real /sys or /dev path was tried" || ok "no write to a real /sys or /dev path"

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=
n=0; for f in burner-nvidia burner-nvidia-clock burner-nvidia-lock burner-nvidia-curve; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 4 ] && ok "4 screenshots drawn"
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
