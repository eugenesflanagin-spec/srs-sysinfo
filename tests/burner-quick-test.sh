#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-quick-test.sh - the SRS Burner tab's "Quick tune" page (SRS 3.0, the owner's request after the RTM build)
# under Xvfb, on a made-up card with srs-burnerd's TEST build and the scripted step test (tests/fake-step.sh: nothing is
# loaded): the page builds and shows the card now; each row's Test... and Find best... open the right search page's own
# Start dialog with the right numbers, and a whole one-click Find best runs through the runner (its argv, its put-back);
# Preview sends nothing; the deep tick needs the typed floor; the LACT tick appears only while LACT runs AND the
# administrator allows it, and the one-click path then runs with it; Apply goes through Try a setting's own Apply dialog
# (the same warnings and typed confirmations); a reason with its fix button next to a search that cannot start; and
# "Apply through LACT" against a STAND-IN lactd on a scratch socket (tests/fake-lactd.py, made-up values): the change,
# then confirm only after the click, revert when not kept, a refused change, LACT not reachable, another LACT version,
# SRS's limits first, LACT's own power limit set on the card (its own tick above factory), SRS's GPU service's refusals
# (a GPU reset, another user's session, a pending automatic return, Try a setting busy). SRS_SHOT_DIR=docs/images also saves the guide's screenshot (made-up card only).
#
#   tests/burner-quick-test.sh SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-search-gui-test.sh: made-up /sys and kernel log, the service's test build on a scratch socket
# with the recording fake amdgpu, the step stand-in that loads nothing, Xvfb on its own display, a PRIVATE D-Bus bus, a
# private runtime folder, a throw-away HOME. LACT's real socket is never used (SRS_TEST_LACTD_SOCKET names a scratch one;
# without it SRS refuses in test mode); LACT itself is never run.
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
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsq.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsq.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= XPID= LPID=
cleanup() {
    [ -n "${SRS_TEST_KEEP_LOGS:-}" ] && mkdir -p "$SRS_TEST_KEEP_LOGS" && cp "$TMP"/gui-*.log "$TMP"/gui-*.out "$TMP"/lactd.log "$TMP"/step.log "$TMP"/ocr.txt "$TMP"/shots/*.png "$SRS_TEST_KEEP_LOGS"/ 2>/dev/null
    [ -n "$LPID" ] && kill "$LPID" 2>/dev/null
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${LPID:-} ${DPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -50; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -30; } || ok "$3"; }

# ---------------------------------------------------------------- leak watch: the real desktop's helpers and mounts
ME=$(id -u)
helpers() { ps -u "$ME" -o pid=,args= | awk '{ n = $2; sub(".*/", "", n) } n ~ /^(gvfsd|xdg-[a-z-]*portal|xdg-permission-store|kwalletd|gnome-keyring)/ { print $1, n }' | sort; }
mounts() { awk -v p="/run/user/$ME" '$5 ~ "^"p { print $5 }' /proc/self/mountinfo | sort; }
helpers >"$TMP/helpers.before"; mounts >"$TMP/mounts.before"
leakcheck() {
    helpers >"$TMP/helpers.now"; mounts >"$TMP/mounts.now"
    local nh; nh=$(comm -13 "$TMP/helpers.before" "$TMP/helpers.now")
    if [ -n "$nh" ] || ! cmp -s "$TMP/mounts.before" "$TMP/mounts.now"; then
        bad "$1: a desktop helper started or a mount changed - STOP and fix the isolation first: ${nh:-}"
        exit 1
    fi
}

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$ME" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

# ---------------------------------------------------------------- the made-up card and the service's test build
R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon3
PCI=0000:0c:00.0
LOG=$TMP/writes.log
mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run" "$R/usr/share/libdrm"
printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1234\n' >"$D0/subsystem_vendor"; printf '0x5678\n' >"$D0/subsystem_device"
printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=%s\n' "$PCI" >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
od() { printf 'OD_SCLK_OFFSET:\n%sMhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n%smV\n' "$2" "$1" >"$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"; }
od -40 100
printf 'amdgpu\n' >"$H0/name"
printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
printf 'edge\n' >"$H0/temp1_label"; printf '41000\n' >"$H0/temp1_input"
printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
printf '22222222-3333-4444-5555-666666666666\n' >"$R/proc/sys/kernel/random/boot_id"
: >"$LOG"
SOCK=$TMP/bd.sock CONF=$TMP/etc/srs-burner/srs-burnerd.conf LIM=$TMP/etc/srs-burner/limits.conf STATE=$TMP/state UEV=$TMP/uevents KMSG=$TMP/kmsg
mkdir -p "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"; : >"$UEV"; : >"$KMSG"
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
limits() { printf '%s' "$1" >| "$LIM"; chmod 644 "$LIM"; }
limits ''
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_TEST_STEP_CMD=$HERE/fake-step.sh FAKE_STEP_PLAN=$TMP/plan FAKE_STEP_LOG=$TMP/step.log FAKE_STEP_PIDS=$TMP/step.pids FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV
export SRS_TEST_KMSG=$KMSG SRS_TEST_SEARCH_QUIET_MS=1200 SRS_TEST_SEARCH_GRACE_S=3
export SRS_TEST_LACTD_SOCKET=$TMP/lactd.sock
: >"$TMP/plan"
env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 & DPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon.log" && break; sleep 0.05; done
[ -S "$SOCK" ] && ok "srs-burnerd's test build on a scratch socket, the made-up card" || { bad "the service did not start"; cat "$TMP/daemon.log"; exit 1; }
sleep 1.1
vo() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$f"; }
# LACT "runs" for SRS: its socket file and a process named lactd under the made-up root (LACT itself never runs)
lact_on() {
    mkdir -p "$R/proc/4242" "$R/etc/lact"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
    printf 'version: 7\ndaemon:\n  admin_group: wheel\napply_settings_timer: 5\ngpus:\n  1002:7550-1234:5678-%s:\n    power_cap: 290.0\n    voltage_offset: -40\nprofiles:\n  Made-Up Quiet:\n    gpus:\n      1002:7550-1234:5678-%s:\n        power_cap: 290.0\n        voltage_offset: -40\ncurrent_profile: Made-Up Quiet\n' "$PCI" "$PCI" >"$R/etc/lact/config.yaml"
}
lact_off() { rm -rf "$R/proc/4242" "$R/run/lactd.sock" "$R/etc/lact"; }
# the stand-in lactd on a scratch socket (made-up values); FAKE LACT's request log in $TMP/lactd.log
lactd() { lactd_stop; : >"$TMP/lactd.log"; python3 -I "$HERE/fake-lactd.py" "$TMP/lactd.sock" "$TMP/lactd.log" --card "$D0" "$@" >"$TMP/lactd.out" 2>&1 & LPID=$!
          for i in $(seq 1 100); do [ -S "$TMP/lactd.sock" ] && break; sleep 0.05; done; }
lactd_stop() { [ -n "$LPID" ] && { kill "$LPID" 2>/dev/null; wait "$LPID" 2>/dev/null; }; LPID=; rm -f "$TMP/lactd.sock"; }

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
SHOTS=$TMP/shots; mkdir -p "$SHOTS"
gui() {   # gui TAG: the window with $TMP/script-TAG; its log in $TMP/gui-TAG.log
    leakcheck "before the window ($1)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_QUICK_SCRIPT="$TMP/script-$1" SRS_TEST_QUICK_LOG="$TMP/gui-$1.log" \
        timeout 240 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$1.out" 2>&1
    grep -q "script: end\|script: quit" "$TMP/gui-$1.log" 2>/dev/null || { bad "$1: the script did not finish"; tail -20 "$TMP/gui-$1.out"; tail -30 "$TMP/gui-$1.log"; }
    srs_glib_check "$TMP/gui-$1.out" "$1" || fail=1
    leakcheck "after the window ($1)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
# blk FILE CMD N: what the Nth script line "CMD" printed (up to the next script line)
blk() { awk -v c="> $2" -v n="$3" '/^> /{on = ($0 == c && ++k == n); if (on) next} on' "$1"; }
widthok() {
    local w m
    w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    m=$(sed -n 's/^window width: [0-9]* (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    [ -n "$w" ] && [ "$w" -gt 0 ] && [ "$w" -le 1600 ] && [ -n "$m" ] && [ "$m" -le 1600 ] && ok "$2: the window is $w pixels wide (smallest $m), at most 1600" || bad "$2: window width '$w', smallest '$m'"
}
nreq() { grep -c '"request"' "$TMP/lactd.log" 2>/dev/null || true; }
# every line SRS sent was read by the strict stand-in (LACT 0.10.1's serde shapes): none refused
lact_clean() { if grep -q '"refused"' "$TMP/lactd.log"; then bad "$1: the stand-in (as LACT 0.10.1) could not read a request of SRS: $(grep '"refused"' "$TMP/lactd.log")"; else ok "$1: every request of SRS was read as LACT 0.10.1 reads it"; fi; }

echo "== the page builds with the made-up card; Preview sends nothing"
printf '%s\n' dump "tick vo" "set vo -60" "tick power" "set power 280" "click preview" wait-dialog dialog "dialog-press cancel" wait-no-dialog dump "tick saved" sleep "shot-page $SHOTS/burner-quick.png" quit >"$TMP/script-page"
gui page
L=$TMP/gui-page.log
blk "$L" dump 1 >"$TMP/p1"
has "$TMP/p1" "card: Made-Up Radeon RX Test  (card0, PCI 0000:0c:00.0)" "the page names the made-up card"
has "$TMP/p1" "now: Voltage offset: -40 mV" "card now: the voltage offset"
has "$TMP/p1" "now: Core clock offset: +100 MHz" "card now: the core clock offset"
has "$TMP/p1" "now: Memory clock (highest): 1258 MHz" "card now: the memory clock"
has "$TMP/p1" "now: Power limit: 290 W (factory 304 W, the card's maximum 374 W)" "card now: the power limit with factory and maximum"
has "$TMP/p1" "now: GPU service: running" "card now: the GPU service line"
has "$TMP/p1" "now: LACT: not running" "card now: the LACT line"
has "$TMP/p1" "now: CoolerControl:" "card now: the CoolerControl line"
has "$TMP/p1" "now: Conflicting programs: none" "card now: the conflicting programs line"
has "$TMP/p1" "now: SRS's limits: undervolt floor -110 mV (suggested -110 mV), clock ceiling +1000 MHz" "card now: SRS's limits"
has "$TMP/p1" "row vo: -40 (-110 .. 0)" "the voltage row: the card's value, ranged to the floor"
has "$TMP/p1" "row sclk: 100 (-500 .. 1000)" "the clock row: the driver's range up to the ceiling"
has "$TMP/p1" "row mclk: 1258 (97 .. 1500)" "the memory clock row"
has "$TMP/p1" "row power: 290 (212 .. 374)" "the power row: up to the card's maximum"
has "$TMP/p1" "Tick \"I have saved my work and closed other programs\" first. [fix: Tick \"I have saved my work\"]" "a search that cannot start says why, with its fix next to it (the button says which box it ticks)"
has "$TMP/p1" "lact tick: hidden" "no LACT: no LACT tick"
has "$TMP/p1" "durations: stress 60 s, step 60 s, final 10 min" "the durations: the search pages' defaults"
has "$TMP/p1" "limit: box 95, remembered 95, range 70..100" "3.1: the temperature limit row: 95 C, 70 to 100 C (the made-up card reports no critical temperature)"
widthok "$TMP/p1" "the Quick tune page"
blk "$L" dialog 1 >"$TMP/p2"
has "$TMP/p2" "dialog: Preview (nothing is written)" "Preview: its own dialog"
has "$TMP/p2" "Voltage Offset  -60 mV (now -40 mV)" "  ... what the service would write: the voltage offset"
has "$TMP/p2" "Power Limit  280 W (now 290 W, factory 304 W)" "  ... and the power limit"
has "$L" "output: Preview: SRS showed what would be written. Nothing was sent." "  ... and it says nothing was sent"
[ ! -s "$LOG" ] && ok "Preview wrote nothing to the card (the fake amdgpu's log is empty)" || { bad "Preview wrote: $(cut -f2 "$LOG" | paste -sd' ')"; }
grep -q "tuning_session_begin\|gpu_apply" "$TMP/daemon.log" && bad "Preview sent a change or a session to the service" || ok "  ... and asked SRS's GPU service for no change or session"

[ "${SRS_QUICK_ONLY:-}" = page ] && { [ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"; exit $fail; }   # (a quick look at the page alone)
echo "== each row's Test... and Find best... open the right search page's own Start dialog, with the right numbers"
printf '%s\n' "tick saved" "set vo -50" "click test-vo" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "click find-vo" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "click find-sclk" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "set mclk 1308" "click test-mclk" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "click find-mclk" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "set power 280" "click find-power" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "set mclk 1201" dump "click find-mclk" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "set power 300" "click test-power" sleep dump quit >"$TMP/script-rows"
gui rows
L=$TMP/gui-rows.log
blk "$L" dialog 1 >"$TMP/r1"
has "$TMP/r1" "dialog: Find a safe undervolt" "Test... of the voltage: Find a safe undervolt's own Start dialog"
has "$TMP/r1" "Values: -50 mV to -50 mV" "  ... one value: -50 mV"
has "$TMP/r1" "button: Cancel (default)" "  ... its default button is Cancel"
blk "$L" dialog 2 >"$TMP/r2"
has "$TMP/r2" "Values: -50 mV to -110 mV in 10 mV steps" "Find best voltage: from the row's value to the suggested floor"
blk "$L" dialog 3 >"$TMP/r3"
has "$TMP/r3" "dialog: Find a safe overclock" "Find best clock: Find a safe overclock"
has "$TMP/r3" "+100 MHz to +500 MHz" "  ... from the card's offset up to the suggested cap"
blk "$L" dialog 4 >"$TMP/r4"
has "$TMP/r4" "dialog: Find best VRAM speed" "Test... of the memory clock: Find best VRAM speed"
has "$TMP/r4" "1258 MHz to 1308 MHz" "  ... from the card's memory clock now up to the typed one"
blk "$L" dialog 5 >"$TMP/r5"
has "$TMP/r5" "Memory clocks: 1258 MHz to 1483 MHz in 25 MHz steps" "Find best VRAM speed: up to the driver's highest (in whole steps)"
blk "$L" dialog 6 >"$TMP/r6"
has "$TMP/r6" "dialog: Find best efficiency" "Find best power: Find best efficiency"
has "$TMP/r6" "Power limits: 280 W down to 215 W" "  ... from the row's value down to about half of factory (the card's lowest here)"
has "$L" "Tests and searches of the power limit run only at or below 290 W" "Test... of more power than now / factory: refused next to the row, with why"
# 3.1.0 (the owner's hands-on test, 2026-12-01): a memory clock BELOW the card's in the box never becomes the start of
# Find best VRAM speed (3.0.99 searched from it, and its first write lowered the memory clock and froze the PC)
blk "$L" dump 1 >"$TMP/r7d"
has "$TMP/r7d" "Find best: 1258 MHz to 1500 MHz" "Find best... of the memory clock with 1201 MHz in the box: the row says it searches from the card's 1258 MHz up to 1500 MHz"
blk "$L" dialog 7 >"$TMP/r7"
has "$TMP/r7" "Memory clocks: 1258 MHz to 1483 MHz in 25 MHz steps" "  ... and the search page's Start dialog shows the same: from the card's 1258 MHz, never from 1201 MHz"
hasnt "$TMP/r7" "1201 MHz" "  ... 1201 MHz appears nowhere in it"
[ ! -s "$TMP/step.log" ] && ok "no step test ran" || bad "a step ran: $(cat "$TMP/step.log")"
[ ! -s "$LOG" ] && ok "  ... and nothing was written" || bad "  ... writes: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== the deep tick needs the typed floor"
limits 'voltage_floor_mv = -150
'
printf '%s\n' refresh dump "tick deep" wait-dialog dialog "dialog-press ok" "dialog-type -140" "dialog-press ok" "dialog-type -150" "dialog-press ok" wait-no-dialog dump \
    "tick deep" dump quit >"$TMP/script-deep"
gui deep
L=$TMP/gui-deep.log
blk "$L" dump 1 >"$TMP/d1"
has "$TMP/d1" "deep: Allow values past the suggested floor (your floor: -150 mV) [ ]" "the deep tick names the administrator's floor"
has "$TMP/d1" "row vo: -40 (-110 .. 0)" "  ... without it the plan stops at -110 mV"
blk "$L" dialog 1 >"$TMP/d2"
has "$TMP/d2" "Type -150 to allow values down to it:" "ticking it asks for the floor, typed"
has "$TMP/d2" "button: _Cancel (default)" "  ... Cancel is the default"
has "$L" "dialog-press: ok is greyed" "  ... OK is greyed until the floor is typed"
blk "$L" dump 2 >"$TMP/d3"
has "$TMP/d3" "row vo: -40 (-150 .. 0)" "typed: the plan goes down to the floor"
blk "$L" dump 3 >"$TMP/d4"
has "$TMP/d4" "row vo: -40 (-110 .. 0)" "untick: back to -110 mV"
limits ''

echo "== the LACT tick appears only while LACT runs and the administrator allows Test anyway"
lact_on
printf '%s\n' "tick saved" dump quit >"$TMP/script-lact1"
gui lact1
has "$TMP/gui-lact1.log" "lact tick: hidden" "LACT runs, not allowed: no LACT tick"
has "$TMP/gui-lact1.log" "does not allow \"Test anyway\" while it runs" "  ... the reason next to Find best..."
has "$TMP/gui-lact1.log" "[fix: Limits and LACT...]" "  ... with Limits and LACT... as its fix"
has "$TMP/gui-lact1.log" "apply through lact: shown" "  ... Apply through LACT... is offered"
limits 'allow_lact_override = 1
'
printf '%s\n' "tick saved" dump "click fix" sleep dump quit >"$TMP/script-lact2"
gui lact2
blk "$TMP/gui-lact2.log" dump 1 >"$TMP/l1"
has "$TMP/l1" "lact tick: shown, not ticked" "LACT runs and it is allowed: the tick is shown"
has "$TMP/l1" "LACT is running: tick \"Test anyway while LACT runs\" first. [fix: Tick \"Test anyway while LACT runs\"]" "  ... a search says so, with the fix (named by the box it ticks)"
blk "$TMP/gui-lact2.log" dump 2 >"$TMP/l2"
has "$TMP/l2" "lact tick: shown, ticked" "  ... the fix ticks it"

# one_click TAG [lact]: Find best voltage in one click and one confirmation, to its end (-70 passes, -80 fails: -50 mV)
one_click() {
    : >"$LOG"; : >"$TMP/step.log"; printf -- '-80 exit 11\n' >| "$TMP/plan"
    od -40 100
    export SRS_TEST_QUICK_FINAL_S=2
    # (lact: then SRS's floor moves to -45 mV - floor_watch - and Save into LACT... must refuse the -50 mV: fourth Fable check L6 / L8)
    if [ "${2:-}" = lact ]; then printf '%s\n' "tick saved" "tick lact" "set step 1" "click find-vo" wait-dialog dialog "dialog-press ok" wait-run dump wait-end dump \
        sleep sleep sleep sleep refresh "click lactsave" sleep sleep dump quit >"$TMP/script-$1"
    else printf '%s\n' "tick saved" "set step 1" "click find-vo" wait-dialog dialog "dialog-press ok" wait-run dump wait-end dump "click use" sleep dump quit >"$TMP/script-$1"; fi
    gui "$1"
    unset SRS_TEST_QUICK_FINAL_S
    L=$TMP/gui-$1.log
    has "$L" "dialog: Find a safe undervolt" "$1: one click opens the search's own Start dialog"
    blk "$L" dump 1 >"$TMP/o1"
    has "$TMP/o1" "progress: running:" "$1: while it runs, the progress line"
    has "$TMP/o1" "the values below were read before this run began" "$1: while it runs, the card's values are named as read before it (never a stale \"now\": 3.1.0)"
    hasnt "$TMP/o2" "read before this run began" "$1:   ... after the end they are read again"
    blk "$L" dump 2 >"$TMP/o2"
    has "$TMP/o2" "Find a safe undervolt suggests -50 mV" "$1: at the end, the result in one sentence (-70 passed, -80 failed: -50 mV)"
    has "$TMP/o2" "[use: on]" "$1:   ... with Use in plan"
    grep -q -- "-40 .*-50 .*-60 .*-70 .*-80" <(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ') && ok "$1: the runner stepped -50, -60, -70, -80 (and the final check)" || bad "$1: steps: $(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')"
    [ "$(vo)" = "-40mV" ] && ok "$1: the card is back on its start value (-40 mV)" || bad "$1: the card is on $(vo)"
}
lact_off; limits ''
echo "== the window destroyed under a search page's Start dialog that Quick tune opened (third Fable check L9)"
: >"$TMP/step.log"
printf '%s\n' "tick saved" "click find-vo" wait-dialog dialog "destroy" >"$TMP/script-gone2"
gui gone2
has "$TMP/gui-gone2.log" "script: quit (the window destroyed under Find a safe undervolt" "the window went under the Start dialog"
grep -q "Gtk-CRITICAL\|Gtk-WARNING\|GLib-GObject-CRITICAL" "$TMP/gui-gone2.out" && bad "  ... GTK warnings after it: $(grep -m3 'CRITICAL\|WARNING' "$TMP/gui-gone2.out")" || ok "  ... no GTK warning, no crash: Quick tune and the search page leave their gone widgets alone"
[ ! -s "$TMP/step.log" ] && ok "  ... and no search started" || bad "  ... a search ran: $(cat "$TMP/step.log")"

echo "== the one-click path: Find best voltage, to its end"
one_click one
blk "$TMP/gui-one.log" dump 3 >"$TMP/o3"
has "$TMP/o3" "row vo: -50 (-110 .. 0) change [x]" "one: Use in plan puts -50 mV into the plan, ticked"
echo "== Test... and Stress test the plan... to their end; the history tells them from searches"
: >"$LOG"; : >"$TMP/step.log"; : >| "$TMP/plan"
od -40 100
printf '%s\n' "tick saved" "set stress 5" "set vo -50" "click test-vo" wait-dialog "dialog-press ok" wait-run wait-end dump \
    "set vo -40" "tick vo" "click stress" wait-dialog "dialog-press ok" wait-run wait-end dump \
    "history-use 0" sleep "history-use 1" wait-dialog dialog "dialog-press ok" wait-no-dialog dump quit >"$TMP/script-runs"
gui runs
L=$TMP/gui-runs.log
blk "$L" dump 1 >"$TMP/t1"
has "$TMP/t1" "result: Test of -50 mV: passed. The card is back on the values it had before. [use: on]" "Test...: one value under load, passed, the card back, Use in plan offered"
has "$TMP/t1" "history 0: Test (voltage offset) | -50 mV passed" "  ... the history calls it a test, with the tested value (not a search's suggestion)"
[ "$(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')" = "-50 -40" ] && ok "  ... the runner tested -50 mV only (no final check), then -40 mV for the plan" || bad "  ... steps: $(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')"
blk "$L" dump 2 >"$TMP/t2"
has "$TMP/t2" "result: The plan's stress test at -40 mV: passed." "Stress test the plan...: the card as it is, passed"
has "$TMP/t2" "[use: hidden]" "  ... it suggests nothing: no Use in plan"
has "$TMP/t2" "history 0: Stress test of the plan (voltage offset)" "  ... the history calls it the plan's stress test"
has "$L" "output: This run has no suggestion to use." "the history: the plan's stress test has nothing to put into the plan"
has "$L" "the value that passed its test - into the plan?" "  ... a passed test offers its own value"
blk "$L" dump 3 >"$TMP/t3"
has "$TMP/t3" "row vo: -50 (-110 .. 0) change [x]" "  ... and puts it into the plan, ticked"
[ "$(vo)" = "-40mV" ] && ok "the card is back on -40 mV" || bad "the card is on $(vo)"

echo "== 3.1.0 (the owner's hands-on test): the card at 374 W, factory 304 W - the power row's Test... and Find best... above factory, typed"
: >"$LOG"; : >"$TMP/step.log"; printf '340 speed 100 330\n' >| "$TMP/plan"
od -40 100; printf '374000000\n' >"$H0/power1_cap"; printf '330000000\n' >"$H0/power1_average"   # (a power draw: work per watt)
printf '%s\n' "tick saved" "set power 374" "click find-power" wait-dialog dialog "dialog-press cancel" wait-no-dialog \
    "set power 380" dump "set power 340" "click test-power" wait-dialog dialog "dialog-press ok" "dialog-type 340" "dialog-press ok" wait-run wait-end dump quit >"$TMP/script-pabove"
gui pabove
L=$TMP/gui-pabove.log
blk "$L" dialog 1 >"$TMP/pa1"
has "$TMP/pa1" "dialog: Find best efficiency" "Find best... of the power row at 374 W: Find best efficiency's own Start dialog (before 3.1.0: refused next to the row)"
has "$TMP/pa1" "Power limits: 374 W down to" "  ... from 374 W down"
has "$TMP/pa1" "Above the factory power limit." "  ... the above-factory warning"
has "$TMP/pa1" "Type 374 to confirm:" "  ... and the typed number"
blk "$L" dump 1 >"$TMP/pa2"
has "$TMP/pa2" "row power: 374 (212 .. 374)" "the power row cannot go above the card's maximum (380 typed: 374)"
blk "$L" dialog 2 >"$TMP/pa3"
has "$TMP/pa3" "Test of one power limit: 340 W" "Test... of 340 W: the Start dialog says it is a Test of one power limit"
has "$TMP/pa3" "Type 340 to confirm:" "  ... and asks for 340 typed"
has "$L" "dialog-press: ok is greyed" "  ... Start is greyed until it is typed"
blk "$L" dump 2 >"$TMP/pa4"
has "$TMP/pa4" "result: Test of 340 W: passed. The card is back on the values it had before." "  ... typed: the Test of ONE power limit ran (before 3.1.0 it never could) and passed, the card back"
[ "$(grep power1_cap "$LOG" | cut -f2 | awk '{ printf "%d ", $1 / 1000000 }')" = "340 374 " ] && ! grep -q BLOCKED "$LOG" \
    && ok "  ... written: 340 W (above factory: the service writes it only with above_factory_power), then back to 374 W" || bad "  ... writes: $(cut -f1,2 "$LOG" | paste -sd' ')"
[ "$(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')" = "340" ] && ok "  ... one step at 340 W, no final check" || bad "  ... steps: $(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')"
printf '290000000\n' >"$H0/power1_cap"; rm -f "$H0/power1_average"

echo "== (owner) a Test... is never offered as a search result or a profile"
tr=$(ls "$XDG_DATA_HOME/srs/burner-results" 2>/dev/null | grep -- '^undervolt-test-' | head -1)
[ -n "$tr" ] && ok "the runner keeps a test's result record ($tr)" || bad "no test result record: $(ls "$XDG_DATA_HOME/srs/burner-results" 2>&1)"
"$SRS" burner profile import-result "${tr%.json}" --yes >"$TMP/imp.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "is a Quick tune test, not a search: it has no suggestion" "$TMP/imp.out" && ! ls "$XDG_CONFIG_HOME/srs/gpu-profiles" 2>/dev/null | grep -q . \
    && ok "burner profile import-result refuses it (exit 2), no profile made" || { bad "import-result of a test: exit $rc"; cat "$TMP/imp.out"; }
"$SRS" burner history >"$TMP/hist.out" 2>&1
grep -q "test .*Quick tune test at -50 mV: passed (not a search: no suggestion)" "$TMP/hist.out" && ok "burner history lists it as a Quick tune test, with no suggestion" || { bad "burner history"; cat "$TMP/hist.out"; }
"$SRS" burner history --json >"$TMP/hist.json" 2>&1
python3 -I - "$TMP/hist.json" <<'PY' && ok "  ... and in --json: quick_tune \"test\", suggestion null" || bad "  ... --json: $(head -c 600 "$TMP/hist.json")"
import json, sys
h = json.load(open(sys.argv[1]))
t = [r for r in h if r["run"].startswith("undervolt-test-")]
assert t and all(r["quick_tune"] == "test" and r["suggestion"] is None for r in t), t
assert all(r["quick_tune"] is None for r in h if r["run"].startswith("undervolt-2")), h
PY
printf '%s\n' show "click result" dialog "dialog-press cancel" quit >"$TMP/script-imp"
leakcheck "before the window (imp)"
env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_PROFILE_SCRIPT="$TMP/script-imp" SRS_TEST_PROFILE_LOG="$TMP/gui-imp.log" \
    timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-imp.out" 2>&1
leakcheck "after the window (imp)"
grep -q "It sets: voltage offset -50 mV" "$TMP/gui-imp.log" && ! grep -q "It sets: voltage offset -30 mV" "$TMP/gui-imp.log" \
    && ok "Profiles > Import a search result: the search's result first, the test's (which would read -30 mV) is not offered" \
    || { bad "the Import dialog offered the test"; grep -n "It sets\|Checked" "$TMP/gui-imp.log"; }
printf '%s\n' show dump quit >"$TMP/script-shist"
env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_SEARCH_SCRIPT="$TMP/script-shist" SRS_TEST_SEARCH_LOG="$TMP/gui-shist.log" \
    timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-shist.out" 2>&1
grep -q "history rows: 1$" "$TMP/gui-shist.log" && grep -q "history first: suggested -50 mV" "$TMP/gui-shist.log" \
    && ok "Find a safe undervolt's own history leaves the test and the plan's stress test out (one search listed)" || { bad "the search page's history"; grep -n "history" "$TMP/gui-shist.log"; }

echo "== the one-click path with LACT running and the administrator allowing Test anyway"
lact_on; limits 'allow_lact_override = 1
'
lactd   # (the stand-in LACT: Save into LACT... below must not ask it anything)
n0=$(wc -l <"$TMP/daemon.log")
# (once the search has said its result: SRS's floor moves to -45 mV, so its -50 mV no longer fits the voltage row)
( for i in $(seq 1 1200); do grep -q "Find a safe undervolt suggests -50 mV" "$TMP/gui-onelact.log" 2>/dev/null && break; sleep 0.1; done
  limits 'allow_lact_override = 1
voltage_floor_mv = -45
' ) & FWPID=$!
one_click onelact lact
kill "$FWPID" 2>/dev/null; wait "$FWPID" 2>/dev/null
limits 'allow_lact_override = 1
'
has "$TMP/o1" "lact tick: shown, not ticked" "onelact: \"Test anyway while LACT runs\" counts for this one run: unticked once it started (third Fable check M3)"
# (fourth Fable check L6: a real check) the service changed the card for this run as "test anyway" (override_lact) - the
# runner sends that only with --override-lact, and the run without the LACT tick above never does
tail -n +"$((n0 + 1))" "$TMP/daemon.log" | grep -q "while LACT runs (override_lact)" && ! head -n "$n0" "$TMP/daemon.log" | grep -q "(override_lact)" \
    && ok "onelact: the run got --override-lact from the search page's own Start: the service's log shows its changes made while LACT runs (override_lact), none before" \
    || { bad "onelact: no change made with override_lact in the service's log"; tail -n +"$((n0 + 1))" "$TMP/daemon.log" | tail -8; }
blk "$TMP/gui-onelact.log" dump 3 >"$TMP/o3"
has "$TMP/gui-onelact.log" "output: -50 mV is outside what the plan allows for this row now." "Save into LACT... with a value that no longer fits its row (SRS's floor moved to -45 mV): refused (third Fable check L8; its test: fourth Fable check L6)"
has "$TMP/gui-onelact.log" "output: Save into LACT: nothing was sent (the value could not be put into the plan)." "  ... said plainly"
hasnt "$TMP/gui-onelact.log" "dialog: Apply through LACT" "  ... no Apply through LACT dialog"
hasnt "$TMP/gui-onelact.log" "Apply through LACT:" "  ... and Apply through LACT did not start"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked anything" || bad "  ... requests to LACT: $(cat "$TMP/lactd.log")"
lactd_stop
printf '%s\n' "tick saved" "tick lact" "click find-vo" wait-dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-lactcancel"
gui lactcancel
has "$TMP/gui-lactcancel.log" "lact tick: shown, not ticked" "  ... and after a cancelled Start too: never remembered"
lact_off; limits ''

echo "== Apply goes through Try a setting's own Apply dialog (the same warnings and typed confirmations)"
lact_off; limits ''
: >"$LOG"
printf '%s\n' "tick power" "set power 350" "click apply" wait-dialog dialog "dialog-press cancel" wait-no-dialog sleep sleep sleep quit >"$TMP/script-apply"
gui apply
L=$TMP/gui-apply.log
has "$L" "350" "the Apply dialog names the new power limit"
has "$L" "Type 350" "  ... above factory: the typed confirmation, as on Try a setting"
has "$L" "Cancel (default)" "  ... Cancel is the default"
[ ! -s "$LOG" ] && ok "  ... Cancel: nothing was written" || bad "  ... writes: $(cut -f2 "$LOG" | paste -sd' ')"
has "$L" "output: Try a setting's Apply: cancelled in its dialog: nothing was sent." "  ... and Quick tune's output says how it ended (third Fable check L11)"

echo "== the stand-in lactd reads every request as LACT 0.10.1's serde does (third Fable check H1)"
lactd --timer 2
python3 -I - "$TMP/lactd.sock" "$TMP/lactd.log" <<'PY' && ok "the stand-in refuses the old confirm shape (args \"confirm\") with LACT's own answer, takes {\"command\":\"confirm\"}, and refuses other wrong shapes" || bad "the stand-in is not strict: see above"
import json, socket, sys, time
sock, logp = sys.argv[1], sys.argv[2]
def call(line):
    c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); c.settimeout(5); c.connect(sock); c.sendall(line.encode() + b"\n")
    b = b""
    while not b.endswith(b"\n"):
        d = c.recv(65536)
        assert d, ("no newline", line, b)
        b += d
    c.close()
    assert b.count(b"\n") == 1 and b" " not in b.split(b'"description"')[0], ("one compact line", b)
    return json.loads(b)
def refused(line, words):
    a = call(line)
    assert a["status"] == "error" and a["data"]["description"] == "Failed to deserialize", (line, a)
    assert words in a["data"]["source"]["description"] and a["data"]["source"]["source"] is None, (line, a)
cfg = call('{"command":"get_gpu_config","args":{"id":"1002:7550-1234:5678-0000:0c:00.0"}}')["data"]
cfg["voltage_offset"] = -50
assert call(json.dumps({"command": "set_gpu_config", "args": {"id": "1002:7550-1234:5678-0000:0c:00.0", "config": cfg}}, separators=(",", ":"))) == {"status": "ok", "data": 2}
# SRS 3.0's old line (before the fix): LACT 0.10.1 cannot read it - nothing is confirmed, its timer puts the old values back
refused('{"command":"confirm_pending_config","args":"confirm"}', 'invalid type: string "confirm", expected internally tagged enum ConfirmCommand')
refused('{"command":"confirm_pending_config","args":"revert"}', 'expected internally tagged enum ConfirmCommand')
time.sleep(2.6)
log = [json.loads(l) for l in open(logp)]
assert {"timer": "reverted"} in log and not any(r.get("saved") for r in log), log
assert call('{"command":"get_gpu_config","args":{"id":"1002:7550-1234:5678-0000:0c:00.0"}}')["data"]["voltage_offset"] == -40
# the right line is taken
assert call(json.dumps({"command": "set_gpu_config", "args": {"id": "1002:7550-1234:5678-0000:0c:00.0", "config": cfg}}, separators=(",", ":")))["status"] == "ok"
assert call('{"command":"confirm_pending_config","args":{"command":"confirm"}}') == {"status": "ok", "data": None}
assert call('{"command":"confirm_pending_config","args":{"command":"confirm"}}') == {"status": "error", "data": {"description": "No pending config changes", "source": None}}
# other shapes LACT's serde refuses
refused('{"command":"confirm_pending_config","args":{"command":"keep"}}', "unknown variant `keep`")
refused('{"command":"confirm_pending_config"}', "missing field `args`")
refused('{"command":"get_gpu_config","args":"1002:7550-1234:5678-0000:0c:00.0"}', "expected struct variant")
refused('{"command":"get_gpu_config"}', "missing field `args`")
refused('{"command":"get_gpu_config","args":{}}', "missing field `id`")
refused('{"command":"system_info","args":{}}', "expected unit")
refused('{"command":"list_profiles","args":{"include_state":"no"}}', "expected a boolean")
refused('{"args":{}}', "missing field `command`")
refused('{"command":"set_gpu_config_now","args":{}}', "unknown variant `set_gpu_config_now`")
refused('not json', "at line 1 column")
for k, v in (("voltage_offset", -60.0), ("voltage_offset", True), ("max_memory_clock", "1258"), ("power_cap", "290")):
    bad = dict(cfg); bad[k] = v
    refused(json.dumps({"command": "set_gpu_config", "args": {"id": "1002:7550-1234:5678-0000:0c:00.0", "config": bad}}), "invalid type")
bad = dict(cfg); bad["gpu_clock_offsets"] = {"zero": 100}
refused(json.dumps({"command": "set_gpu_config", "args": {"id": "1002:7550-1234:5678-0000:0c:00.0", "config": bad}}), "Invalid key")
# LACT's own answers: an unknown card, nothing pending
assert call('{"command":"get_gpu_config","args":{"id":"1002:0000-0000:0000-0000:00:00.0"}}') == {"status": "ok", "data": None}
a = call(json.dumps({"command": "set_gpu_config", "args": {"id": "1002:0000-0000:0000-0000:00:00.0", "config": cfg}}, separators=(",", ":")))
assert a["data"]["description"] == "Controller '1002:0000-0000:0000-0000:00:00.0' not found", a
PY
lactd --pending
python3 -I - "$TMP/lactd.sock" <<'PY' && ok "  ... and, as LACT, refuses a change while another program's change waits for its confirmation" || bad "  ... the pending refusal"
import json, socket, sys
c = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); c.settimeout(5); c.connect(sys.argv[1])
c.sendall(b'{"command":"set_gpu_config","args":{"id":"1002:7550-1234:5678-0000:0c:00.0","config":{"voltage_offset":-50}}}\n')
b = b""
while not b.endswith(b"\n"): b += c.recv(65536)
assert json.loads(b) == {"status": "error", "data": {"description": "There is an unconfirmed configuration change pending", "source": None}}, b
PY
lactd_stop

echo "== Apply through LACT (a stand-in lactd, made-up values)"
lact_on
lactd --timer 30
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog dialog "dialog-press ok" wait-dialog dialog sleep sleep "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-keep"
gui keep
lact_clean keep
L=$TMP/gui-keep.log
has "$L" "Voltage offset: -40 mV -> -60 mV" "the dialog shows LACT's value now -> new"
has "$L" "its profile \"Made-Up Quiet\" (the one in force)" "  ... in the profile LACT has in force"
has "$L" "Core clock offset: +100 MHz -> +100 MHz (unchanged, LACT re-applies it)" "  ... and all four values LACT applies, the unticked ones too (third Fable check M2)"
has "$L" "Memory clock (highest): 1258 MHz -> 1258 MHz (unchanged, LACT re-applies it)" "  ... the memory clock"
has "$L" "Power limit: 290 W -> 290 W (unchanged, LACT re-applies it)" "  ... the power limit"
has "$L" "LACT then applies all four values below to the card again, also the ones you did not tick." "  ... and says so"
has "$L" "dialog: Keep these settings?" "after Apply: Keep these settings?"
has "$L" "LACT puts the old values back in" "  ... with LACT's countdown"
has "$L" "output: Kept: LACT keeps the new values in its profile \"Made-Up Quiet\"" "Keep: LACT keeps them"
python3 -I - "$TMP/lactd.log" <<'PY' && ok "lactd got: system_info, list_devices, list_profiles, get_gpu_config, set_gpu_config (only voltage_offset changed, the fan block kept), then confirm" || bad "the request sequence: $(cat "$TMP/lactd.log")"
import json, sys
rq = [json.loads(l) for l in open(sys.argv[1])]
cmds = [r["request"]["command"] for r in rq if "request" in r]
i = cmds.index("set_gpu_config")
assert cmds[:4] == ["system_info", "list_devices", "list_profiles", "get_gpu_config"], cmds
assert cmds[i + 1] == "confirm_pending_config", cmds
conf = [r["request"] for r in rq if "request" in r and r["request"]["command"] == "confirm_pending_config"][0]
assert conf["args"] == {"command": "confirm"}, conf
new = [r["request"]["args"]["config"] for r in rq if "request" in r and r["request"]["command"] == "set_gpu_config"][0]
assert new["voltage_offset"] == -60 and new["gpu_clock_offsets"] == {"0": 100} and new["power_cap"] == 290.0, new
assert new["fan_control_settings"]["curve"] == {"30": 0.2, "50": 0.35, "70": 0.6, "85": 1.0} and new["pmfw_options"]["acoustic_target"] == 1500, new
assert not any("timer" in r for r in rq), rq
PY
has "$L" "output: LACT now: voltage offset -60 mV" "read back from LACT"
has "$L" "output: The card now: voltage offset -60 mV" "  ... and from the card (the stand-in wrote the made-up card as LACT would)"
hasnt "$L" "does NOT show" "  ... LACT and the card show the new values: no mismatch"
[ ! -s "$LOG" ] && ok "SRS's own GPU service wrote nothing (LACT owns the change)" || bad "the service wrote: $(cut -f2 "$LOG" | paste -sd' ')"

lactd --timer 30
printf '%s\n' "tick vo" "set vo -70" "click lact" wait-dialog "dialog-press ok" wait-dialog dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-revert"
gui revert
lact_clean revert
has "$TMP/gui-revert.log" "output: Not kept. SRS asked LACT to put the old values back" "not kept: SRS reverts"
has "$TMP/gui-revert.log" "output: Not kept: LACT put the old values back." "  ... and LACT reads back its old values"
has "$TMP/gui-revert.log" "output: The card now: voltage offset -40 mV" "  ... the card too"
python3 -I - "$TMP/lactd.log" <<'PY' && ok "  ... lactd got revert, never confirm" || bad "  ... the sequence: $(cat "$TMP/lactd.log")"
import json, sys
rq = [json.loads(l)["request"] for l in open(sys.argv[1]) if '"request"' in l]
c = [r["args"] for r in rq if r["command"] == "confirm_pending_config"]
assert c == [{"command": "revert"}], c
PY

lactd --timer 3
printf '%s\n' "tick vo" "set vo -70" "click lact" wait-dialog "dialog-press ok" wait-dialog wait-no-dialog sleep dump quit >"$TMP/script-late"
gui late
lact_clean late
has "$TMP/gui-late.log" "output: Not kept in time. SRS asked LACT to put the old values back" "no click in time: not kept"
grep -q '"command": "confirm"}' "$TMP/lactd.log" && bad "  ... SRS confirmed without a click" || ok "  ... never confirmed without the click"

lactd --refuse-set
printf '%s\n' "tick vo" "set vo -70" "click lact" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-refused"
gui refused
lact_clean refused
has "$TMP/gui-refused.log" "LACT refused: Could not apply settings: made-up refusal" "LACT refuses: its own words, nothing kept"
grep -q '"confirm_pending_config"' "$TMP/lactd.log" && bad "  ... SRS sent confirm or revert after LACT refused its change" || ok "  ... and no revert after a refused change (nothing of SRS's waits in LACT: third Fable check L2)"

echo "== Apply through LACT: LACT's own unticked values must be inside SRS's limits too (third Fable check M2)"
lactd --vo -150
printf '%s\n' "tick power" "set power 280" "click lact" sleep dump quit >"$TMP/script-m2vo"
gui m2vo
lact_clean m2vo
has "$TMP/gui-m2vo.log" "LACT would apply its own voltage offset again (-150 mV, a row you did not tick), and SRS does not hand that to LACT" "LACT's own -150 mV (unticked) past SRS's floor: refused, naming the value"
grep -q '"set_gpu_config"' "$TMP/lactd.log" && bad "  ... SRS sent the change anyway" || ok "  ... nothing was sent"
echo "== Apply through LACT keeps LACT's own power limit above factory when the power row is not ticked (owner: \"Keep LACT's own power\")"
cap() { cat "$H0/power1_cap"; }
# (fourth Fable check M1) the card at 290 W, LACT's own 374 W (factory 304 W), the power row not ticked: LACT sets the CARD to
# 374 W - said on the power line, and its own tick before Apply is possible
lactd --power 374 --timer 30
sed -i 's/power_cap: 290.0/power_cap: 374.0/' "$R/etc/lact/config.yaml"
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog dialog "dialog-press ok" "dialog-tick 0" dialog "dialog-press ok" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-m2pw"
gui m2pw
lact_clean m2pw
L=$TMP/gui-m2pw.log
blk "$L" dialog 1 >"$TMP/d1"
has "$TMP/d1" "Power limit: LACT will set the power limit to 374 W (the card has 290 W now; factory 304 W). This is LACT's own setting, not SRS's." "card 290 W, LACT's own 374 W (factory 304 W), power row not ticked: the power line says that LACT sets the card to 374 W"
has "$TMP/d1" "LACT raises the card's power limit above factory" "  ... a warning of its own"
has "$TMP/d1" "tick: I know LACT raises the power limit above factory [ ]" "  ... and its tick, not ticked"
has "$TMP/d1" "button: _Apply through LACT (greyed)" "  ... Apply through LACT is greyed until it is ticked"
has "$L" "dialog-press: ok is greyed" "  ... (pressing it does nothing)"
has "$TMP/d1" "LACT's own voltage offset, core clock offset and memory clock must be inside SRS's limits too" "  ... and the dialog says the other three are still checked"
blk "$L" dialog 2 >"$TMP/d2"
has "$TMP/d2" "tick: I know LACT raises the power limit above factory [x]" "  ... ticked"
hasnt "$TMP/d2" "button: _Apply through LACT (greyed)" "  ... then Apply through LACT can be pressed"
hasnt "$L" "LACT would apply its own power limit again" "  ... not refused"
has "$L" "output: Kept: LACT keeps the new values" "  ... the voltage change is kept"
has "$L" "output: The card's power limit went from 290 W to 374 W: LACT's own setting." "  ... and the output says the card's power limit went from 290 W to 374 W"
[ "$(cap)" = 374000000 ] && ok "  ... (the card is at 374 W: the stand-in applied LACT's whole block)" || bad "  ... the card's power limit: $(cap)"
python3 -I - "$TMP/lactd.log" <<'PY' && ok "  ... set_gpu_config carried the new voltage and LACT's own 374 W unchanged" || bad "  ... the request: $(grep set_gpu_config "$TMP/lactd.log")"
import json, sys
new = [json.loads(l)["request"]["args"]["config"] for l in open(sys.argv[1]) if '"set_gpu_config"' in l][0]
assert new["voltage_offset"] == -60 and new["power_cap"] == 374.0, new
PY
# the tick counts for one dialog only: LACT refuses the change (the card stays 290 W), and the next dialog asks again
od -40 100; printf '290000000\n' >"$H0/power1_cap"
lactd --power 374 --refuse-set
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-tick 0" "dialog-press ok" wait-no-dialog sleep "click lact" wait-dialog dialog "dialog-press ok" "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-m2once"
gui m2once
L=$TMP/gui-m2once.log
has "$L" "LACT refused: Could not apply settings: made-up refusal" "the tick for one use: the first Apply through LACT (ticked) is refused by LACT"
blk "$L" dialog 1 >"$TMP/d1"
has "$TMP/d1" "tick: I know LACT raises the power limit above factory [ ]" "  ... the next dialog asks again: not ticked"
has "$TMP/d1" "button: _Apply through LACT (greyed)" "  ... Apply through LACT greyed again"
has "$L" "output: Apply through LACT: cancelled. Nothing was changed." "  ... (cancelled)"
[ "$(cap)" = 290000000 ] && ok "  ... the card stays at 290 W" || bad "  ... the card's power limit: $(cap)"
# Put the old ones back: LACT's revert puts LACT's old values back, which have 374 W too - said plainly
lactd --power 374 --timer 30
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-tick 0" "dialog-press ok" wait-dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-m2rev"
gui m2rev
lact_clean m2rev
L=$TMP/gui-m2rev.log
has "$L" "output: Not kept: LACT put the old values back." "Put the old ones back: LACT puts its old values back"
has "$L" "output: The card's power limit is now 374 W, not the 290 W it had before: LACT's old values have the same power limit as its new ones, so putting them back does not bring 290 W back." "  ... and the output says plainly that the card is left at 374 W, not its earlier 290 W"
[ "$(cap)" = 374000000 ] && ok "  ... (the card is at 374 W)" || bad "  ... the card's power limit: $(cap)"
# the card already at LACT's 374 W (the owner's PC): nothing changes - no tick, "unchanged"
od -40 100; printf '374000000\n' >"$H0/power1_cap"
lactd --power 374 --timer 30
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog dialog "dialog-press ok" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-m2same"
gui m2same
lact_clean m2same
L=$TMP/gui-m2same.log
has "$L" "Power limit: 374 W (unchanged: LACT's own setting, above the factory 304 W; SRS does not change it)" "card 374 W = LACT's own 374 W (factory 304 W): the power line says unchanged"
hasnt "$L" "I know LACT raises the power limit above factory" "  ... no extra tick"
hasnt "$L" "dialog-press: ok is greyed" "  ... Apply through LACT can be pressed at once"
has "$L" "output: Kept: LACT keeps the new values" "  ... the voltage change is kept"
hasnt "$L" "The card's power limit went from" "  ... the card's power limit did not change"
# LACT's own value LOWER than the card's (card 300 W, LACT 280 W): said on the power line, no tick
od -40 100; printf '300000000\n' >"$H0/power1_cap"
sed -i 's/power_cap: 374.0/power_cap: 280.0/' "$R/etc/lact/config.yaml"
lactd --power 280 --timer 30
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-m2low"
gui m2low
L=$TMP/gui-m2low.log
has "$L" "Power limit: LACT will set the power limit to 280 W (the card has 300 W now; factory 304 W). This is LACT's own setting, not SRS's." "card 300 W, LACT's own 280 W (lowering): the power line says that LACT sets the card to 280 W"
hasnt "$L" "I know LACT raises the power limit above factory" "  ... no extra tick"
hasnt "$L" "button: _Apply through LACT (greyed)" "  ... Apply through LACT is not greyed"
grep -q '"set_gpu_config"' "$TMP/lactd.log" && bad "  ... (cancelled, yet sent)" || ok "  ... (cancelled: nothing sent)"
sed -i 's/power_cap: 280.0/power_cap: 374.0/' "$R/etc/lact/config.yaml"
od -40 100; printf '290000000\n' >"$H0/power1_cap"   # (the made-up card as before: the stand-in wrote what LACT kept)
lactd --power 374
printf '%s\n' "tick vo" "set vo -60" "tick power" "set power 350" "click lact" sleep dump quit >"$TMP/script-m2p350"
gui m2p350
has "$TMP/gui-m2p350.log" "Apply through LACT: SRS only sets a power limit up to the factory 304 W (the power row says 350 W); leave the power row unticked to keep LACT's own 374 W." "power row ticked at 350 W (below LACT's 374 W, above factory): refused, plainly"
[ "$(nreq)" = 0 ] && ok "  ... nothing sent, LACT not asked" || bad "  ... requests: $(cat "$TMP/lactd.log")"
lactd --power 374
printf '%s\n' "tick vo" "set vo -60" "tick power" "set power 300" "click lact" wait-dialog dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-m2ok"
gui m2ok
has "$TMP/gui-m2ok.log" "Power limit: 374 W -> 300 W" "  ... power row ticked at 300 W (at most factory): the dialog opens (LACT's 374 W -> 300 W)"
sed -i 's/power_cap: 374.0/power_cap: 290.0/' "$R/etc/lact/config.yaml"
has "$TMP/gui-m2ok.log" "Apply through LACT: cancelled. Nothing was changed." "  ... (cancelled: nothing sent)"

echo "== Apply through LACT: a confirmation or revert LACT refuses (third Fable check M1)"
lactd --timer 3 --confirm-error
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-press ok" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-noconf"
gui noconf
lact_clean noconf
L=$TMP/gui-noconf.log
has "$L" "output: LACT did NOT confirm (LACT refused: Could not confirm config): its timer puts the old values back." "Keep clicked, LACT refuses the confirmation: said plainly"
has "$L" "output: SRS waits" "  ... SRS waits out LACT's own timer before it reads back"
has "$L" "output: Not kept: LACT put the old values back." "  ... and the read-back says what really happened"
hasnt "$L" "output: Kept:" "  ... never \"Kept\" after a refused confirmation"
has "$L" "output: The card now: voltage offset -40 mV" "  ... the card is back on LACT's old value"
hasnt "$L" "does NOT show" "  ... LACT and the card agree"
grep -q '"timer": "reverted"' "$TMP/lactd.log" && ok "  ... (the stand-in's timer did put them back before the read-back)" || bad "  ... the stand-in's timer did not run: $(cat "$TMP/lactd.log")"
lactd --timer 3 --confirm-error
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-press ok" wait-dialog "dialog-press cancel" wait-no-dialog sleep dump quit >"$TMP/script-norev"
gui norev
lact_clean norev
L=$TMP/gui-norev.log
has "$L" "output: LACT did not take the request (LACT refused: Could not confirm config): its own timer puts them back." "Put the old ones back, LACT refuses the revert: said plainly"
has "$L" "output: Not kept: LACT put the old values back." "  ... after LACT's timer: the old values, from the read-back"
hasnt "$L" "neither its old values nor the new ones" "  ... no false alarm"

echo "== Apply through LACT: another program's change waits in LACT; no answer; a cut-off answer; LACT's timer off (L1, L2, L4)"
lactd --pending
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-pending"
gui pending
lact_clean pending
has "$TMP/gui-pending.log" "LACT has an unconfirmed change pending from another program; confirm or cancel it in LACT first" "another program's change waits in LACT: refused, plainly"
grep -q '"confirm_pending_config"' "$TMP/lactd.log" && bad "  ... SRS confirmed or reverted another program's change" || ok "  ... and SRS never confirmed or reverted it"
lactd --timer 2 --silent-set
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-silent"
gui silent
lact_clean silent
L=$TMP/gui-silent.log
has "$L" "LACT's service did not answer in time. SRS sends nothing more: if LACT took the change, its own timer puts the old values back." "no answer to the change: said plainly, nothing more sent"
grep -q '"confirm_pending_config"' "$TMP/lactd.log" && bad "  ... SRS sent confirm or revert without knowing the change was its" || ok "  ... no confirm, no revert (L2)"
has "$L" "output: Not kept: LACT put the old values back." "  ... the read-back after LACT's timer: the old values"
lactd --cut list_profiles
printf '%s\n' "tick vo" "set vo -60" "click lact" sleep dump quit >"$TMP/script-cut"
gui cut
has "$TMP/gui-cut.log" "LACT's answer was cut off" "an answer cut off before its newline is an error (third Fable check L4)"
[ "$(nreq)" = 3 ] && ok "  ... and nothing was sent after it" || bad "  ... requests: $(cat "$TMP/lactd.log")"
lactd --timer 0
printf '%s\n' "tick vo" "set vo -60" "click lact" wait-dialog "dialog-press ok" wait-no-dialog sleep dump quit >"$TMP/script-zero"
gui zero
lact_clean zero
L=$TMP/gui-zero.log
has "$L" "LACT's confirmation timer is off (apply_settings_timer: 0), so LACT put the old values back at once" "LACT answers a 0 s timer: not kept, said plainly (L1)"
has "$L" "output: Not kept: LACT put the old values back." "  ... and the read-back agrees"
hasnt "$L" "dialog: Keep these settings?" "  ... no Keep question"
sed -i 's/^apply_settings_timer: 5$/apply_settings_timer: 0/' "$R/etc/lact/config.yaml"
lactd
printf '%s\n' "tick vo" "set vo -60" "click lact" sleep dump quit >"$TMP/script-zerocfg"
gui zerocfg
has "$TMP/gui-zerocfg.log" "LACT's confirmation timer is off (apply_settings_timer: 0), so LACT would put the old values back at once; set it in LACT's settings" "LACT's settings say apply_settings_timer: 0: refused before anything is sent (L1)"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked at all" || bad "  ... requests: $(cat "$TMP/lactd.log")"
sed -i 's/^apply_settings_timer: 0$/apply_settings_timer: 5/' "$R/etc/lact/config.yaml"

lactd --version 0.11.0
printf '%s\n' "tick vo" "set vo -70" "click lact" sleep dump quit >"$TMP/script-ver"
gui ver
has "$TMP/gui-ver.log" "this LACT version (0.11.0) is not supported yet" "another LACT version: refused, plainly"
[ "$(nreq)" = 1 ] && ok "  ... after one question (its version): nothing else was sent" || bad "  ... requests: $(cat "$TMP/lactd.log")"

lactd
printf '%s\n' "tick power" "set power 350" "click lact" sleep "tick power" "tick sclk" "set sclk 600" "click lact" sleep dump quit >"$TMP/script-limits"
gui limits
has "$TMP/gui-limits.log" "SRS only sets a power limit up to the factory 304 W" "SRS's limits first: a power limit above factory is not handed to LACT"
has "$TMP/gui-limits.log" "SRS does not hand these values to LACT" "  ... nor a clock offset past the suggested cap"
[ "$(nreq)" = 0 ] && ok "  ... and LACT was not asked at all" || bad "  ... requests: $(cat "$TMP/lactd.log")"

echo "== Apply through LACT refuses as SRS's GPU service does: the wait after a GPU reset (third Fable check L5)"
lactd
reset_ev() { printf 'change@/devices/pci0000:00/0000:00:01.1/%s/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/%s/drm/card0|SUBSYSTEM=drm|WEDGED=none|PID=4242|TASK=kwin_wayland|SEQNUM=%s\n' "$PCI" "$PCI" "$RANDOM" >>"$UEV"; }
( for i in $(seq 1 75); do reset_ev; sleep 0.4; done ) & RPID=$!
sleep 0.8
printf '%s\n' "tick vo" "set vo -60" "click lact" sleep dump quit >"$TMP/script-reset"
gui reset
kill "$RPID" 2>/dev/null; wait "$RPID" 2>/dev/null
has "$TMP/gui-reset.log" "Apply through LACT: nothing can be changed now: the GPU was just reset" "a GPU reset a moment ago: Apply through LACT waits too, with the service's own words"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked" || bad "  ... requests: $(cat "$TMP/lactd.log")"
sleep 1.5

echo "== Apply through LACT refuses as SRS's GPU service does: another user's session, a pending automatic return, Try a setting busy (fourth Fable check L6)"
# srs-burnerd's test build started again (as at the top, ENV=VALUE ... added), on a tuning session record written here as
# the service writes it (tests/burnerd-session-test.sh): the made-up boot, card and ids, the last heartbeat now
dstop() { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=; }   # (it keeps an open session's record on disk)
dstart() {
    dstop
    rm -f "$SOCK"
    env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon2.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon2.log" && break; sleep 0.05; done
    [ -S "$SOCK" ] && grep -q ready "$TMP/daemon2.log" || { bad "the service did not start again"; cat "$TMP/daemon2.log"; exit 1; }
    sleep 1.1
}
srec() {   # srec UID [LINES]: the record of a session on the made-up card (its start value: the card's 290 W)
    printf 'boot = 22222222-3333-4444-5555-666666666666\ntoken = 0123456789abcdef0123456789abcdef\nuid = %s\npci = %s\nids = 1002:7550:1234:5678\npower_limit_w = 290\nheartbeat_boottime_ms = %s\n%s' \
        "$1" "$PCI" "$(awk '{printf "%d", $1 * 1000}' /proc/uptime)" "${2:-}" >|"$STATE/session"
    chmod 600 "$STATE/session"
}
od -40 100; printf '290000000\n' >"$H0/power1_cap"
lactd
dstop; srec "$((ME + 1))"
dstart SRS_BURNERD_TEST_HEARTBEAT_MS=60000
printf '%s\n' "tick vo" "set vo -60" "click lact" sleep dump quit >"$TMP/script-other"
gui other
has "$TMP/gui-other.log" "Apply through LACT: nothing can be changed now: another user's tuning session is open on this card (an SRS window or a search of user id $((ME + 1)))" "another user's tuning session on the card: refused, with the service's own words"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked" || bad "  ... requests: $(cat "$TMP/lactd.log")"
lactd
dstop; : >"$LOG"
srec "$((ME + 1))" "given_up = 1
due_since_boottime_ms = $(awk '{printf "%d", $1 * 1000}' /proc/uptime)
"
dstart SRS_BURNERD_TEST_QUIET_MS=60000
printf '%s\n' "tick vo" "set vo -60" "click lact" sleep dump quit >"$TMP/script-returning"
gui returning
has "$TMP/gui-returning.log" "Apply through LACT: nothing can be changed now: SRS's GPU service is putting this card back on the start values of a tuning session whose window stopped answering" "an automatic return pending on the card: refused, with the service's own words"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked" || bad "  ... requests: $(cat "$TMP/lactd.log")"
[ ! -s "$LOG" ] && ok "  ... and the return wrote nothing meanwhile (it waits)" || bad "  ... the service wrote: $(cut -f2 "$LOG" | paste -sd' ')"
dstop; rm -f "$STATE/session"
# Try a setting's change still on its way (the service pauses after its checks): Apply through LACT waits for it
limits 'allow_lact_override = 1
'
lactd
dstart SRS_BURNERD_TEST_GATE_PAUSE_MS=4000
printf '%s\n' "tick vo" "set vo -60" "click apply" wait-dialog "dialog-tick 0" "dialog-press ok" wait-no-dialog "click lact" sleep dump quit >"$TMP/script-trybusy"
gui trybusy
has "$TMP/gui-trybusy.log" "> click lact" "(Try a setting's Apply, \"Test anyway\" ticked, sent; then Apply through LACT clicked at once)"
has "$TMP/gui-trybusy.log" "Apply through LACT: a change on Try a setting is still running: wait until it is done. Nothing was changed." "a change of Try a setting still on its way: refused, plainly"
[ "$(nreq)" = 0 ] && ok "  ... LACT was not asked" || bad "  ... requests: $(cat "$TMP/lactd.log")"
dstop; rm -f "$STATE/session"
limits ''
od -40 100; printf '290000000\n' >"$H0/power1_cap"
dstart

lactd_stop
printf '%s\n' "tick vo" "set vo -70" "click lact" sleep dump quit >"$TMP/script-gone"
gui gone
has "$TMP/gui-gone.log" "LACT's service does not answer" "LACT not reachable: a plain message, nothing changed"
lact_off

echo "== 3.1.0 (the owner's hands-on test, 2026-12-01): the owner's card's own tables - the VRAM row searches from 1375 MHz up"
# OD_MCLK 0: 500 / 1: 1375 MHz, OD_RANGE MCLK 97 .. 1500 MHz, pp_dpm_mclk's top level 1258 MHz: before anything is typed,
# the row shows the card's 1375 MHz and its line says the search goes from 1375 to 1500 MHz (never from 1258 or 1259)
dstop; rm -f "$STATE/session"
printf 'OD_SCLK_OFFSET:\n100Mhz\nOD_MCLK:\n0: 500Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-40mV\n' >"$D0/pp_od_clk_voltage"
rm -f "$D0/pp_od_clk_voltage.committed"
printf '0: 96Mhz \n1: 456Mhz *\n2: 772Mhz \n3: 875Mhz \n4: 1124Mhz \n5: 1258Mhz \n' >"$D0/pp_dpm_mclk"
dstart
printf '%s\n' dump "tick saved" dump quit >"$TMP/script-owner"
gui owner
blk "$TMP/gui-owner.log" dump 1 >"$TMP/o1"
has "$TMP/o1" "now: Memory clock (highest): 1375 MHz" "the owner's card: the card now shows 1375 MHz (OD_MCLK 1:), not pp_dpm_mclk's 1258"
has "$TMP/o1" "row mclk: 1375 (500 .. 1500)" "  ... the VRAM row: 1375 MHz in the box, 500 .. 1500 MHz"
blk "$TMP/gui-owner.log" dump 2 >"$TMP/o2"
has "$TMP/o2" "Find best: 1375 MHz to 1500 MHz" "  ... its line before Start: Find best: 1375 MHz to 1500 MHz"
hasnt "$TMP/o2" "1259" "  ... 1259 appears nowhere"
rm -f "$D0/pp_dpm_mclk"
dstop; rm -f "$STATE/session"
od -40 100
dstart

echo "== 3.1.0: a start value that crashed the card - the result sentence says what was put back instead (once)"
# (the first safe-return code, e0c8068: a dangling else after the new safe-text lines overwrote every result that had no
# safe text with "... found no suggestion", and a Test's sentence would have carried the safe text twice)
# a. Find best voltage from -40 mV: a GPU reset at the very first step (-40 mV, the card's own start value): nothing
#    checked with these other values that is shallower -> factory settings, said once after the sentence
: >"$LOG"; : >"$TMP/step.log"; printf -- '-40 exit 14\n' >| "$TMP/plan"
od -40 100
printf '%s\n' "tick saved" "set step 1" "click find-vo" wait-dialog "dialog-press ok" wait-run wait-end dump quit >"$TMP/script-safe1"
gui safe1
blk "$TMP/gui-safe1.log" dump 1 >"$TMP/sf1"
has "$TMP/sf1" "result: Find a safe undervolt found no suggestion: " "a. a reset at the start value: the search's own sentence first"
has "$TMP/sf1" "The start values were NOT put back: -40 mV crashed the card in this run" "  ... then what crashed the card"
[ "$(grep '^result: ' "$TMP/sf1" | grep -o 'The start values were NOT put back' | wc -l)" = 1 ] && ok "  ... said once" || bad "  ... said $(grep '^result: ' "$TMP/sf1" | grep -o 'The start values were NOT put back' | wc -l) times"
hasnt "$TMP/sf1" "The card is back on the values it had before" "  ... never \"back on the values it had before\""
[ "$(vo)" != "-40mV" ] && ok "  ... and the card is not left on -40 mV (now $(vo))" || bad "  ... the card is on $(vo)"
# b. Test... of -50 mV on a card that sits on -50 mV: a GPU reset - the Test's sentence carries the safe text, once
: >"$LOG"; : >"$TMP/step.log"; printf -- '-50 exit 14\n' >| "$TMP/plan"
od -50 100
printf '%s\n' "tick saved" "set stress 5" "set vo -50" "click test-vo" wait-dialog "dialog-press ok" wait-run wait-end dump quit >"$TMP/script-safe2"
gui safe2
blk "$TMP/gui-safe2.log" dump 1 >"$TMP/sf2"
has "$TMP/sf2" "result: Test of -50 mV: FAILED. The start values were NOT put back: -50 mV crashed the card in this run" "b. Test... of the card's own -50 mV with a reset: FAILED, and what was not put back"
[ "$(grep '^result: ' "$TMP/sf2" | grep -o 'The start values were NOT put back' | wc -l)" = 1 ] && ok "  ... said once (not twice)" || bad "  ... said $(grep '^result: ' "$TMP/sf2" | grep -o 'The start values were NOT put back' | wc -l) times"
[ "$(vo)" != "-50mV" ] && ok "  ... and the card is not left on -50 mV (now $(vo))" || bad "  ... the card is on $(vo)"
: >| "$TMP/plan"
dstop; rm -f "$STATE/session"
od -40 100
dstart

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=
[ -s "$SHOTS/burner-quick.png" ] && ok "the screenshot burner-quick.png was drawn" || bad "screenshot burner-quick.png missing"
if command -v tesseract >/dev/null && [ -s "$SHOTS/burner-quick.png" ]; then
    hn=$(cat /proc/sys/kernel/hostname)
    tesseract "$SHOTS/burner-quick.png" - 2>/dev/null >"$TMP/ocr.txt"
    grep -qiw -- "$hn" "$TMP/ocr.txt" && bad "the computer's name is in the screenshot" || ok "the screenshot does not show this computer's name (OCR)"
    grep -q "Made-Up Radeon RX Test" "$TMP/ocr.txt" && ok "the screenshot shows the made-up card" || bad "the screenshot does not show the made-up card"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
