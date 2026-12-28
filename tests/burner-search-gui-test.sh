#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-search-gui-test.sh - the SRS Burner tab's "Find a safe undervolt" page (SRS 3.0 phase 6) under Xvfb: the
# numbers, the warning, Start (greyed until "I have saved my work" is ticked; its confirmation's default is Cancel), a
# whole search run by the page through the runner and srs-burnerd's TEST build on a made-up card (scripted step test),
# the live table, the plot, the result and the history; a search started on the command line is found and followed by
# a page opened later (re-attach); the note of a step that never finished and Forget. SRS_SHOT_DIR=docs/images also
# saves the guide's screenshots (from the made-up card only).
#
#   tests/burner-search-gui-test.sh SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-search-test.sh (made-up /sys and kernel log, the service's test build on a scratch socket with
# the recording fake amdgpu, the scripted step test that loads nothing). The window runs on Xvfb (its own free display,
# -displayfd) on a PRIVATE D-Bus bus that activates no service (private-bus.sh), with a private runtime folder, a
# throw-away HOME and XDG folders, no portal, no Wayland. Before and after the window runs, the test checks that no new
# gvfsd*, xdg-*portal*, kwalletd* or gnome-keyring* process of this user appeared and that the mounts under
# /run/user/UID did not change; it fails (and stops) on any leak. Helper processes are ended by their own PID only.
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
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsw.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsw.XXXXXX) || exit 2; }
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
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -30; } || ok "$3"; }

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
. "$HERE/private-runtime.sh" "$TMP"   # (3.0 phase 9 triple check: and the real /run/user/UID/srs checked untouched at the end)
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

# ---------------------------------------------------------------- the made-up card and the service's test build
R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon3
PCI=0000:0c:00.0
LOG=$TMP/writes.log
rm -rf "$R"; mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run" "$R/usr/share/libdrm"
printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1234\n' >"$D0/subsystem_vendor"; printf '0x5678\n' >"$D0/subsystem_device"
printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=%s\n' "$PCI" >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage"
# od_same: no OverDrive VALUE was changed - 4.2.1: a power limit alone on a card with a memory clock line is a re-commit, the
# card's own lines staged again as they are (0 mV, 0 MHz, one memory clock), then "c"; never "r"
od_same() { ! cut -f2 "$LOG" | grep -E '^(vo|s|m|c|r)( |$)' | grep -qvE '^(vo 0|s 0|m 1 [0-9]+|c)$' && [ "$(cut -f2 "$LOG" | grep '^m 1 ' | sort -u | wc -l)" -le 1 ]; }
printf 'amdgpu\n' >"$H0/name"
printf '304000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
printf 'edge\n' >"$H0/temp1_label"; printf '41000\n' >"$H0/temp1_input"
printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
printf '22222222-3333-4444-5555-666666666666\n' >"$R/proc/sys/kernel/random/boot_id"   # (a boot id of the kernel's shape: the service keeps its sessions on disk)
: >"$LOG"
SOCK=$TMP/bd.sock CONF=$TMP/etc/srs-burnerd.conf STATE=$TMP/state UEV=$TMP/uevents KMSG=$TMP/kmsg
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"; : >"$UEV"; : >"$KMSG"
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_TEST_STEP_CMD=$HERE/fake-step.sh FAKE_STEP_PLAN=$TMP/plan FAKE_STEP_LOG=$TMP/step.log FAKE_STEP_PIDS=$TMP/step.pids FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV
export SRS_TEST_KMSG=$KMSG SRS_TEST_SEARCH_QUIET_MS=1200 SRS_TEST_SEARCH_GRACE_S=3
env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1000 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 & DPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon.log" && break; sleep 0.05; done
[ -S "$SOCK" ] && ok "srs-burnerd's test build on a scratch socket, the made-up card" || { bad "the service did not start"; cat "$TMP/daemon.log"; exit 1; }
sleep 1.1   # (a return waits the quiet time after the service's start)
vo() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$f"; }

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"
gui() {   # gui TAG: the window with $TMP/script-TAG; its log in $TMP/gui-TAG.log
    leakcheck "before the window ($1)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_SEARCH_SCRIPT="$TMP/script-$1" SRS_TEST_SEARCH_LOG="$TMP/gui-$1.log" \
        timeout 180 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$1.out" 2>&1
    grep -q "script: end\|script: quit" "$TMP/gui-$1.log" 2>/dev/null || { bad "$1: the script did not finish"; tail -20 "$TMP/gui-$1.out"; tail -20 "$TMP/gui-$1.log"; }
    srs_glib_check "$TMP/gui-$1.out" "$1" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    leakcheck "after the window ($1)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
# widthok FILE WHAT: the window's width in a dump is at most 1600 pixels (3.0 phase 9 triple check: 1493 on an empty page
# but 1569 once a search had rows); its smallest width too, so the window can never be made wider than the screen
widthok() {
    local w m
    w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    m=$(sed -n 's/^window width: [0-9]* (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$1" | tail -1)
    [ -n "$w" ] && [ "$w" -gt 0 ] && [ "$w" -le 1600 ] && [ -n "$m" ] && [ "$m" -le 1600 ] && ok "$2: the window is $w pixels wide (smallest $m), at most 1600" || bad "$2: window width '$w', smallest '$m' (more than 1600, or not dumped)"
}

echo "== the page, the warning, Cancel, then a whole search from the window"
printf -- '-60 exit 11\n' >| "$TMP/plan"
cat >"$TMP/script-run" <<EOF
show
dump
set seconds 1
set final-seconds 2
set start -30
set to -80
dump
shot $SHOTS/burner-search.png
tick
dump
click start
dialog
shot $SHOTS/burner-search-warning.png
dialog-enter
dump
click start
dialog-press ok
wait-step
shot $SHOTS/burner-search-running.png
wait-end
dump
shot $SHOTS/burner-search-result.png
quit
EOF
gui run
L=$TMP/gui-run.log
sect "$L" 2 >"$TMP/r1"
has "$TMP/r1" "card: Made-Up Radeon RX Test" "the page names the made-up card"
has "$TMP/r1" "Values: 0 mV to -110 mV in 10 mV steps (12 steps), 60 s of GPU Burnin each" "the default numbers: 0 to -110 mV, 12 steps of 60 s"
has "$TMP/r1" "never deeper than -110 mV" "the suggestion is never deeper than -110 mV"
has "$TMP/r1" "Final check: 10 minutes of load" "a 10-minute final check by default"
has "$TMP/r1" "start: greyed" "Start is greyed until \"I have saved my work\" is ticked"
has "$TMP/r1" "lact tick: hidden" "LACT is not running: no \"Test anyway while LACT runs\" tick (owner F7)"
widthok "$TMP/r1" "the empty undervolt page"
sect "$L" 7 >"$TMP/r2"
has "$TMP/r2" "Values: -30 mV to -80 mV in 10 mV steps (6 steps), 1 s of GPU Burnin each" "Options change the numbers"
sect "$L" 10 >"$TMP/r3"
has "$TMP/r3" "start: on" "ticked: Start can be pressed"
sect "$L" 12 >"$TMP/r4"
has "$TMP/r4" "This search can crash the PC or the graphics driver." "the confirmation: it can crash the PC or the driver"
has "$TMP/r4" "Save your work and close other programs" "save your work first"
has "$TMP/r4" "Warranty." "warranty"
has "$TMP/r4" "button: Cancel (default)" "its default button is Cancel"
sect "$L" 15 >"$TMP/r5"
has "$TMP/r5" "rows: 0" "Enter = Cancel: no search started"
has "$L" "start: cancelled" "... the page says it was cancelled"
sect "$L" 21 >"$TMP/r6"
has "$TMP/r6" "row: -30 mV | passed" "the table: -30 mV passed"
has "$TMP/r6" "row: -60 mV | FAILED: wrong results" "the table: -60 mV FAILED (wrong results)"
has "$TMP/r6" "row: -30 mV | final check: load 1 of 1 passed" "the final check at -30 mV passed (3.1.0: the row names its load)"
has "$TMP/r6" "Suggested: -30 mV (checked by the final check). Deepest value that passed: -50 mV" "the result: -30 mV, checked"
has "$TMP/r6" "77 C" "the table shows the hottest temperature"
grep -q "plot points: [1-9]" "$TMP/r6" && ok "the plot has points" || bad "no plot points: $(grep 'plot points' "$TMP/r6")"
has "$TMP/r6" "history first: suggested -30 mV (checked)" "the history shows the run"
has "$TMP/r6" "start: on, stop: greyed" "after the end: Start again, Stop greyed"
widthok "$TMP/r6" "the undervolt page with its result"
has "$TMP/r6" "status: The search has ended. The card is back on the values it had when the search began." "the page says the card is back (the search confirmed it)"
[ "$(vo)" = "0mV" ] && ! grep -q power1_cap "$LOG" && ! grep -q BLOCKED "$LOG" && ok "the card is back at 0 mV; the power limit was never written; no real file touched" || bad "after the window's search: $(vo), $(grep -c power1_cap "$LOG") power writes"
[ "$(cut -f2 "$LOG" | grep '^vo' | paste -sd' ')" = "vo -30 vo -40 vo -50 vo -60 vo -50 vo -30 vo 0" ] && ok "through SRS's GPU service: each step, back to -50, the suggestion, then the start value" || bad "writes: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== a search started on the command line is followed by a window opened later"
: >"$LOG"; printf '' >| "$TMP/plan"
nice -n 19 "$SRS" burner search undervolt --yes --run-id cli1 --start -30 --to -50 --seconds 3 --final-check 0 >"$TMP/cli1.out" 2>&1 & RPID=$!
for i in $(seq 1 100); do grep -q . "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
printf 'show\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-attach"
gui attach
wait "$RPID"; RPID=
sect "$TMP/gui-attach.log" 2 >"$TMP/a1"
has "$TMP/a1" "start: greyed, stop: on" "a running search is found: Start greyed, Stop on"
grep -q "status: Step [0-9] of 3" "$TMP/a1" && ok "the page follows its event log (Step N of 3)" || bad "no step status: $(grep status "$TMP/a1")"
sect "$TMP/gui-attach.log" 4 >"$TMP/a2"
has "$TMP/a2" "Suggested: -30 mV (NOT checked)" "... to its end: -50 passed everything, -30 suggested, not checked (no final check)"
has "$TMP/a2" "row: -50 mV | passed" "... with every row"

echo "== the runs folder cannot be written: Start says the search did not start, and why (3.0 triple check)"
: >"$LOG"
chmod 500 "$XDG_STATE_HOME/srs/burner-runs"
printf 'show\ntick\nclick start\ndialog-press ok\ndump\nquit\n' >"$TMP/script-ro"
gui ro
chmod 700 "$XDG_STATE_HOME/srs/burner-runs"
sect "$TMP/gui-ro.log" 5 >"$TMP/ro1"
has "$TMP/ro1" "status: The search did not start (nothing was changed by it): SRS cannot write in $XDG_STATE_HOME/srs/burner-runs" "a runs folder that cannot be written: the page says the search did not start, and why"
[ "$(cut -f2 "$LOG" | grep -c '^vo')" = 0 ] && ok "... nothing was written" || bad "... a write: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== LACT runs (owner F7): the administrator does not allow tests - the refusal points to Limits and LACT..., no tick"
# LACT "runs": its socket in the made-up /run (the one thing the service and the window look at); the limits file beside
# the service's settings file (the test build's limits.conf)
LIMF=$TMP/etc/limits.conf
: >"$LOG"; printf '' >| "$TMP/plan"; : >"$R/run/lactd.sock"; rm -f "$LIMF"
printf 'show\ntick\nset to -80\ndump\nclick start\ndump\nquit\n' >"$TMP/script-lactno"
gui lactno
sect "$TMP/gui-lactno.log" 4 >"$TMP/ln1"
has "$TMP/ln1" "why: LACT is running and controls this card, so SRS's GPU service refuses every change while it runs, and a search does not start." "LACT runs, not allowed: the page says the search does not start"
has "$TMP/ln1" "with Limits and LACT... on the Try a setting page (Allow testing while LACT runs)" "... and points to Limits and LACT... (not \"only from the command line\")"
has "$TMP/ln1" "lact tick: hidden" "... no \"Test anyway while LACT runs\" tick"
has "$TMP/ln1" "start: greyed" "... Start stays greyed after a number was changed (it never turns on past the orange line)"
grep -q "only possible from the command line\|Go back to factory\|LACT is running (LACT" "$TMP/gui-lactno.log" && bad "LACT not allowed: the old words are still shown" || ok "... neither \"only from the command line\" nor \"Go back to factory settings\", and no doubled \"LACT is running (LACT is running\""
has "$TMP/gui-lactno.log" "click: start is greyed or hidden" "... Start cannot be pressed"
[ "$(cut -f2 "$LOG" | grep -c '^vo')" = 0 ] && ok "... nothing was written" || bad "LACT not allowed: a write: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== LACT runs (owner F7): the administrator allows tests - the tick, Start only with it, the search gets --override-lact"
printf 'allow_lact_override = 1\n' >| "$LIMF"; chmod 644 "$LIMF"
: >"$LOG"; printf '' >| "$TMP/plan"
printf 'show\ntick\nset seconds 1\nset final-seconds 0\nset start -30\nset to -50\ndump\ntick-lact\ndump\nclick start\ndialog\ndialog-press ok\nwait-end\ndump\nquit\n' >"$TMP/script-lactyes"
gui lactyes
L=$TMP/gui-lactyes.log
sect "$L" 7 >"$TMP/ly1"
has "$TMP/ly1" "lact tick: shown, not ticked" "LACT runs, allowed: the \"Test anyway while LACT runs\" tick is shown, not ticked"
has "$TMP/ly1" "lact note: LACT is running and controls this card. This is a test only: LACT puts its own values back at its next apply. Tick \"Test anyway while LACT runs\" to start the search with it." "... with Try a setting's warning (one text)"
has "$TMP/ly1" "start: greyed" "... Start greyed until it is ticked (the reason beside it)"
grep -q "^why: ." "$TMP/ly1" && bad "LACT allowed: an orange refusal line: $(grep '^why:' "$TMP/ly1")" || ok "... no refusal line (no \"No automatic return\", no \"Go back to factory settings\")"
sect "$L" 9 >"$TMP/ly2"
has "$TMP/ly2" "lact tick: shown, ticked" "ticked"
has "$TMP/ly2" "start: on" "... Start can be pressed"
sect "$L" 11 >"$TMP/ly3"
has "$TMP/ly3" "LACT is running. This search is a test while LACT runs (Test anyway)" "the Start dialog repeats it in one line"
has "$L" "start argv: burner search undervolt --yes" "the window started the search"
grep "^start argv:" "$L" | grep -q -- " --override-lact" && ok "... with --override-lact" || bad "no --override-lact: $(grep '^start argv:' "$L")"
sect "$L" 14 >"$TMP/ly4"
has "$TMP/ly4" "Suggested: -30 mV (NOT checked)" "the search ran to its end while LACT runs (-50 passed, -30 suggested)"
has "$TMP/ly4" "lact tick: shown, not ticked" "... the tick counted for that one search (never remembered)"
[ "$(cut -f2 "$LOG" | grep -o '^vo -*[0-9]*' | paste -sd' ')" = "vo -30 vo -40 vo -50 vo 0" ] && ok "through SRS's GPU service with \"test anyway\": each step, then the start value (the tuning session's return while LACT runs)" || bad "LACT allowed: writes: $(cut -f2 "$LOG" | paste -sd' ')"
grep "^start argv:" "$L" | grep -q -- " --pulse" && bad "a search without the Pulsed load tick got --pulse" || ok "... no --pulse without the Pulsed load tick (4.2.1)"
rm -f "$R/run/lactd.sock" "$LIMF"

echo "== 4.2.1: Pulsed load - the tick, a step too short for one pulse greys Start, the search gets --pulse 2:2, every load pulsed"
: >"$LOG"; printf '' >| "$TMP/plan"; : >"$TMP/step.log"
printf 'show\ntick\nset seconds 1\nset final-seconds 0\nset start -30\nset to -40\ndump\ntick-pulse\ndump\nset seconds 4\ndump\nclick start\ndialog\ndialog-press ok\nwait-end\ndump\nquit\n' >"$TMP/script-pulse"
gui pulse
L=$TMP/gui-pulse.log
sect "$L" 7 >"$TMP/pu1"
has "$TMP/pu1" "pulse tick: not ticked" "the undervolt page has the Pulsed load tick, not ticked by default"
sect "$L" 9 >"$TMP/pu2"
has "$TMP/pu2" "pulse tick: ticked" "... ticked"
has "$TMP/pu2" "start: greyed" "... 1 s per step is shorter than one pulse (2 s + 2 s): Start greyed"
has "$TMP/pu2" "at least one whole pulse (4 s)" "... and the page says why"
sect "$L" 11 >"$TMP/pu3"
has "$TMP/pu3" "start: on" "4 s per step: Start can be pressed"
has "$TMP/pu3" "Load: pulsed - 2 s of full load, then 2 s idle" "... the page's numbers name the pulsed load"
grep "^start argv:" "$L" | grep -q -- " --pulse 2:2" && ok "the search was started with --pulse 2:2" || bad "no --pulse 2:2: $(grep '^start argv:' "$L")"
[ "$(grep -c -- '--pulse 2:2' "$TMP/step.log")" -ge 2 ] && [ "$(grep -vc -- '--pulse 2:2' "$TMP/step.log")" = 0 ] && ok "... every step's GPU Burnin load got --pulse 2:2" || { bad "step loads without --pulse"; cat "$TMP/step.log"; }
has "$L" "Suggested: -20 mV (NOT checked)" "... the search ran to its end (-40 passed, -20 suggested)"

echo "== runs the page follows: a step back that failed, a line longer than any buffer, a search that did not start"
# holder RUN LINES WAIT-FOR MORE: holds the search lock as a running search does, writes LINES into the run's event log,
# then (once the window's log shows WAIT-FOR) appends MORE and lets go. It changes nothing else.
holder() {
    python3 -I - "$XDG_STATE_HOME/srs" "$1" "$2" "$TMP/gui-$1.log" "$3" "${4:-}" <<'PY' &
import fcntl, os, sys, time
d, run, lines, glog, pat, more = sys.argv[1:7]
os.makedirs(d + "/burner-runs", exist_ok=True)
fd = os.open(d + "/burner-search.lock", os.O_RDWR | os.O_CREAT, 0o600)
fcntl.lockf(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
os.ftruncate(fd, 0)
os.write(fd, ("%d %s\n" % (os.getpid(), run)).encode())
ev = "%s/burner-runs/%s.jsonl" % (d, run)
with open(ev, "w") as f:
    f.write(open(lines).read())
for i in range(1200):
    try:
        if pat in open(glog).read():
            break
    except OSError:
        pass
    time.sleep(0.1)
if more:
    with open(ev, "a") as f:
        f.write(open(more).read())
time.sleep(3)
PY
    HPID=$!
}
python3 -I - "$TMP/fake1" "$TMP/fake1.end" "$TMP/fake2" <<'PY'
import json, sys
def L(**k):
    k.setdefault("t_s", 1.0)
    return json.dumps(k) + "\n"
open(sys.argv[1], "w").write(L(event="search_start", run="fake1", kind="undervolt", card="0000:0c:00.0", values=[-30, -40, -50], total=3, seconds=1)
    + '{"event":"note","run":"fake1","t_s":1.0,"text":"' + "x" * 30000 + '"}\n'
    + L(event="step_start", run="fake1", value=-50, index=3, total=3, seconds=1)
    + L(event="step_result", run="fake1", value=-50, index=3, total=3, verdict="fail", failure="compute-errors", detail="3 wrong results", seconds=1)
    + L(event="step_back", run="fake1", value=-40, ok=False, detail="busy: another change is running"))
open(sys.argv[2], "w").write(L(event="search_end", run="fake1", ending="failure", failure="compute-errors", last_good=-40, suggestion=-20,
    checked=False, returned=True, text="suggested -20 mV (not checked)", start_value=0, end_value=0))
open(sys.argv[3], "w").write(L(event="search_end", run="fake2", ending="not-started", failure="", checked=False,
    text="SRS's GPU service did not open a tuning session: a made-up refusal (busy)"))
PY
printf 'show\nwait-step\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-fake1"
holder fake1 "$TMP/fake1" "Could NOT step back" "$TMP/fake1.end"
gui fake1
wait "$HPID" 2>/dev/null; HPID=
sect "$TMP/gui-fake1.log" 3 >"$TMP/f1"
has "$TMP/f1" "status: Could NOT step back to -40 mV (busy: another change is running)" "a step back that failed is shown as failed (not as \"Stepped back\")"
has "$TMP/f1" "row: -50 mV | FAILED: wrong results" "... after a 30000-byte line the page still read every event"
sect "$TMP/gui-fake1.log" 5 >"$TMP/f2"
has "$TMP/f2" "Suggested: -20 mV (NOT checked)" "... and the end"
printf 'show\nwait-end\ndump\nquit\n' >"$TMP/script-fake2"
holder fake2 "$TMP/fake2" "did not start"
gui fake2
wait "$HPID" 2>/dev/null; HPID=
sect "$TMP/gui-fake2.log" 3 >"$TMP/f3"
has "$TMP/f3" "status: The search did not start (nothing was changed by it): SRS's GPU service did not open a tuning session: a made-up refusal (busy). The card is on: voltage offset 0 mV" "a search that did not start: said so, with the values the card is on (never \"NOT confirmed back\")"
grep -q "NOT confirmed" "$TMP/f3" && bad "... it claims the card is not confirmed back" || ok "... no false \"card NOT confirmed back\""

echo "== 3.1.0 (owner): the final check shows its whole progress; the header names the start value and the value now"
# the owner stopped a final check twice after its loads had passed (it looked endless: the row's "56 s of 60" began again
# with every load, and the header still said "voltage offset now -110 mV" - the start value - during the check at -130 mV)
python3 -I - "$TMP/fakefc" "$TMP/fakefc.end" "$TMP/fakefp" "$TMP/fakefp.end" <<'PY'
import json, sys
def L(**k):
    k.setdefault("t_s", 1.0)
    return json.dumps(k) + "\n"
def head(run):
    t = L(event="search_start", run=run, kind="undervolt", card="0000:0c:00.0", values=[-30, -40], total=2, seconds=1, now=-10,
          final_s=600, final_load_s=60, final_pause_s=15)
    for i, v in ((1, -30), (2, -40)):
        t += L(event="step_start", run=run, value=v, index=i, total=2, seconds=1)
        t += L(event="step_result", run=run, value=v, index=i, total=2, verdict="pass", failure="", detail="", seconds=1, gflops=100.0)
    for i in (1, 2, 3):
        t += L(event="final_check", run=run, value=-20, index=i, total=10, seconds=60)
        t += L(event="final_result", run=run, value=-20, index=i, total=10, verdict="pass", failure="", detail="", seconds=65, gflops=100.0)
    return t
def end(run):
    return (L(event="final_result", run=run, value=-20, index=4, total=10, verdict="none", failure="stopped", detail="stopped before the step was finished", seconds=20)
            + L(event="session_end", run=run, ok=True, pending=False, text="")
            + L(event="search_end", run=run, ending="no-verdict", failure="stopped", last_good=-40, partial_suggestion=-20, checked=False,
                returned=True, service_gone=False, card_session="none", final_passed=3, final_total=10, start_value=-10, end_value=-10,
                text="no suggestion: the search was stopped before the final check of -20 mV passed (3 of its 10 loads passed), so it suggests nothing"))
open(sys.argv[1], "w").write(head("fakefc") + L(event="final_check", run="fakefc", value=-20, index=4, total=10, seconds=60)
    + L(event="sample", run="fakefc", value=-20, step_t_s=20.0, gflops=100.0, errors=0, hot_c=70, power_w=300))
open(sys.argv[2], "w").write(end("fakefc"))
open(sys.argv[3], "w").write(head("fakefp"))
open(sys.argv[4], "w").write(L(event="final_check", run="fakefp", value=-20, index=4, total=10, seconds=60) + end("fakefp"))
PY
printf 'show\nwait-step\n#\n#\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-fakefc"
holder fakefc "$TMP/fakefc" "load 4 of 10" "$TMP/fakefc.end"
gui fakefc
wait "$HPID" 2>/dev/null; HPID=
sect "$TMP/gui-fakefc.log" 3 >"$TMP/fc1"
has "$TMP/fc1" "status: Final check at -20 mV: load 4 of 10 - 3 passed - about 9 min left. Its length: Options, Final check (minutes)." \
    "during the final check the status line shows its whole progress: load 4 of 10, 3 passed, about 9 min left, where its length is set"
has "$TMP/fc1" "row: -20 mV | final check: load 4 of 10: 20 s of 60" "  ... the running row names the load, not only its seconds"
has "$TMP/fc1" "row: -20 mV | final check: load 3 of 10 passed" "  ... each finished load's row says which load passed"
has "$TMP/fc1" "voltage offset: started at -10 mV, now -20 mV (final check)" "the header names the start value and the value the search has the card on now (never the start value as \"now\")"
hasnt "$TMP/fc1" "voltage offset now -10 mV" "  ... no stale \"now\" (the start value) during the run"
sect "$TMP/gui-fakefc.log" 5 >"$TMP/fc2"
has "$TMP/fc2" "No suggestion - the final check did not finish: 3 of its 10 loads at -20 mV passed before you stopped it (the whole check takes about 13 min; its length: Options, Final check (minutes))." \
    "Stop during the final check: the result says how many loads passed, how long the whole check takes and where its length is set"
has "$TMP/fc2" "Partial suggestion: -20 mV - PARTIAL, not checked by the whole final check" "  ... the value is a partial suggestion, said so"
has "$TMP/fc2" "Import a search result... on the Profiles page cannot take it. To use it anyway: Try a setting, set -20 mV, Apply - then Save current values as..." \
    "  ... it is no search result (Import cannot take it: the safety rule holds) - and how to use it anyway"
grep "^card:" "$TMP/fc2" | grep -q "voltage offset now " && ok "  ... after the end the header reads the card again (\"now\")" || bad "header after the end: $(grep '^card:' "$TMP/fc2")"
widthok "$TMP/fc2" "the page with the final check's partial result"
printf 'show\nwait-step\n#\n#\ndump\nwait-end\nquit\n' >"$TMP/script-fakefp"
holder fakefp "$TMP/fakefp" "pause 15 s" "$TMP/fakefp.end"
gui fakefp
wait "$HPID" 2>/dev/null; HPID=
sect "$TMP/gui-fakefp.log" 3 >"$TMP/fp1"
has "$TMP/fp1" "status: Final check at -20 mV: load 3 of 10 passed (3 passed so far) - pause 15 s, load 4 of 10 next - about 9 min left." \
    "in the pause between two loads: what passed, the pause, the next load and the time left"

echo "== 3.1.1 (review F4 of 3.1.0): the header never shows the run before while the next one begins"
# the header's start value / value now / final check mode of a run stayed after it ended: the next run's page showed
# "started at -10 mV, now -20 mV (final check)" of the run before until the new run's first event came in
python3 -I - "$TMP/fakeh1" "$TMP/fakeh1.end" "$TMP/fakeh2" "$TMP/fakeh2more" <<'PY'
import json, sys
def L(**k):
    k.setdefault("t_s", 1.0)
    return json.dumps(k) + "\n"
def head(name, now, step, fin):
    t = L(event="search_start", run=name, kind="undervolt", card="0000:0c:00.0", values=[step], total=1, seconds=1, now=now,
          final_s=60, final_load_s=60, final_pause_s=15)
    t += L(event="step_start", run=name, value=step, index=1, total=1, seconds=1)
    t += L(event="step_result", run=name, value=step, index=1, total=1, verdict="pass", failure="", detail="", seconds=1, gflops=100.0)
    t += L(event="final_check", run=name, value=fin, index=1, total=1, seconds=60)
    return t
def end(name, now, step, fin):
    t = L(event="final_result", run=name, value=fin, index=1, total=1, verdict="pass", failure="", detail="", seconds=65, gflops=100.0)
    t += L(event="session_end", run=name, ok=True, pending=False, text="")
    t += L(event="search_end", run=name, ending="limit", failure="", last_good=step, suggestion=fin, checked=True, returned=True,
           service_gone=False, card_session="none", final_passed=1, final_total=1, start_value=now, end_value=now, text="suggested %d mV" % fin)
    return t
open(sys.argv[1], "w").write(head("fakeh1", -10, -30, -20))
open(sys.argv[2], "w").write(end("fakeh1", -10, -30, -20))
open(sys.argv[3], "w").write("")
open(sys.argv[4], "w").write(head("undervolt-fakeh2", -50, -60, -55) + end("undervolt-fakeh2", -50, -60, -55))
PY
# run 1 is followed into its final check, then ends; run 2 begins with an empty event log (as a runner does before its
# first event; its name says its kind, so the page follows it at once), the page is redrawn (refresh) and dumped - only
# then does run 2 write its events
printf 'show\nwait-follow\nwait-step\ndump r1\nwait-end\ndump\nwait-follow\nrefresh\ndump h2\nwait-end\ndump\nquit\n' >"$TMP/script-fakeh1"
ln -sf "$TMP/gui-fakeh1.log" "$TMP/gui-undervolt-fakeh2.log"   # (holder watches gui-RUN.log: both runs, one window)
holder fakeh1 "$TMP/fakeh1" "> dump r1" "$TMP/fakeh1.end"
H1=$HPID
( while kill -0 "$H1" 2>/dev/null; do sleep 0.1; done
  holder undervolt-fakeh2 "$TMP/fakeh2" "> dump h2" "$TMP/fakeh2more"; wait "$HPID" ) & H2=$!
gui fakeh1
wait "$H1" "$H2" 2>/dev/null; HPID=
sect "$TMP/gui-fakeh1.log" 4 >"$TMP/h0"
has "$TMP/h0" "voltage offset: started at -10 mV, now -20 mV (final check)" "run 1 in its final check: the header names its start value and the value now"
sect "$TMP/gui-fakeh1.log" 6 >"$TMP/h1"
grep "^card:" "$TMP/h1" | grep -q "voltage offset now " && ok "  ... after it ended the header reads the card (\"now\")" || bad "header after run 1: $(grep '^card:' "$TMP/h1")"
sect "$TMP/gui-fakeh1.log" 9 >"$TMP/h2"
grep -q "^status: Starting the search" "$TMP/h2" && ok "run 2 has begun (followed, no event yet) when the page is redrawn" || bad "run 2 not followed yet: $(grep '^status:' "$TMP/h2")"
hasnt "$TMP/h2" "started at -10 mV" "  ... the header never names the run before's start value"
hasnt "$TMP/h2" "now -20 mV (final check)" "  ... nor its final check"
grep "^card:" "$TMP/h2" | grep -q "voltage offset now " && ok "  ... it reads the card until the new run's first event" || bad "  ... header: $(grep '^card:' "$TMP/h2")"
sect "$TMP/gui-fakeh1.log" 11 >"$TMP/h3"
grep -q "Suggested: -55 mV" "$TMP/h3" && ok "  ... and the page followed the second run to its own result" || { bad "  ... the second run: $(grep '^result\|^status' "$TMP/h3")"; }

echo "== 3.1.0 (review): Stop - or the temperature limit - during the final check after the steps ended on a FAILING value"
# the usual undervolt / overclock path: the steps end on a failing value, the suggestion gets its final check, and the
# user presses Stop during it. The runner then keeps ending "failure" and the failing step's reason (the safe return and
# the suggestion depend on them) and names why the final check ended in its own field, final_check_end. The result must
# say "you stopped it" - never "it ended without a verdict (wrong results)", the failing STEP's reason
python3 -I - "$TMP/fakefx" "$TMP/fakefx.end" "$TMP/fakeft" "$TMP/fakeft.end" <<'PY'
import json, sys
def L(**k):
    k.setdefault("t_s", 1.0)
    return json.dumps(k) + "\n"
def head(run):
    t = L(event="search_start", run=run, kind="undervolt", card="0000:0c:00.0", values=[-30, -40, -50], total=3, seconds=1, now=-10,
          final_s=600, final_load_s=60, final_pause_s=15)
    for i, v, vd, f in ((1, -30, "pass", ""), (2, -40, "pass", ""), (3, -50, "fail", "compute-errors")):
        t += L(event="step_start", run=run, value=v, index=i, total=3, seconds=1)
        t += L(event="step_result", run=run, value=v, index=i, total=3, verdict=vd, failure=f, detail="3 wrong results" if f else "", seconds=1, gflops=100.0)
    t += L(event="step_back", run=run, value=-40, ok=True, detail="")
    for i in (1, 2, 3):
        t += L(event="final_check", run=run, value=-20, index=i, total=10, seconds=60)
        t += L(event="final_result", run=run, value=-20, index=i, total=10, verdict="pass", failure="", detail="", seconds=65, gflops=100.0)
    return t + L(event="final_check", run=run, value=-20, index=4, total=10, seconds=60)
def end(run, why, words):
    # (the runner's own search_end of this case - tests/burner-search-test.sh "Stop in the pause", plan -50 exit 11)
    return (L(event="final_result", run=run, value=-20, index=4, total=10, verdict="none", failure=why, detail=words, seconds=20)
            + L(event="session_end", run=run, ok=True, pending=False, text="")
            + L(event="search_end", run=run, ending="failure", failure="compute-errors", final_check_end=why, last_good=-40, partial_suggestion=-20,
                checked=False, returned=True, service_gone=False, card_session="none", final_passed=3, final_total=10, start_value=-10, end_value=-10,
                text="no suggestion: the search was stopped before the final check of -20 mV passed (3 of its 10 loads passed), so it suggests nothing; "
                     "partial suggestion -20 mV (partial - not checked by the final check: the search did not finish; deepest value that passed -40 mV)"))
open(sys.argv[1], "w").write(head("fakefx"))
open(sys.argv[2], "w").write(end("fakefx", "stopped", "stopped before the step was finished"))
open(sys.argv[3], "w").write(head("fakeft"))
open(sys.argv[4], "w").write(end("fakeft", "temperature-limit", "the temperature limit was reached"))
PY
for c in "fakefx|you stopped it|Stop" "fakeft|it reached the temperature limit|the temperature limit"; do
    IFS='|' read -r tag how what <<<"$c"
    printf 'show\nwait-step\n#\n#\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-$tag"
    holder "$tag" "$TMP/$tag" "load 4 of 10" "$TMP/$tag.end"
    gui "$tag"
    wait "$HPID" 2>/dev/null; HPID=
    sect "$TMP/gui-$tag.log" 5 >"$TMP/$tag.r"
    has "$TMP/$tag.r" "No suggestion - the final check did not finish: 3 of its 10 loads at -20 mV passed before $how (" \
        "$what during the final check after the steps ended on a failing value: the result says \"$how\""
    hasnt "$TMP/$tag.r" "ended without a verdict (wrong results)" "  ... never the failing step's reason as the reason the final check ended"
    has "$TMP/$tag.r" "Partial suggestion: -20 mV - PARTIAL, not checked by the whole final check" "  ... the value is still only a partial suggestion"
done

echo "== the note of a step that never finished, and Forget"
mkdir -p "$XDG_STATE_HOME/srs"
printf '{"format":"srs-burner-crash","axis":"undervolt","card":"%s","value":-70,"started":"2026-11-25T09:00:00+0000"}\n' "$PCI" >| "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-0c-00.0.json"
printf 'show\ndump\nshot %s/burner-search-crash.png\nclick forget\ndialog\ndialog-enter\ndump\nclick forget\ndialog-press ok\ndump\nquit\n' "$SHOTS" >"$TMP/script-crash"
gui crash
sect "$TMP/gui-crash.log" 2 >"$TMP/c1"
has "$TMP/c1" "crash: The last search did not finish: the step at -70 mV was running" "the page shows the step that never finished"
has "$TMP/c1" "Values: 0 mV to -60 mV" "and the numbers stop one step above it (-60 mV)"
sect "$TMP/gui-crash.log" 5 >"$TMP/c2"
has "$TMP/c2" "not proven safe" "Forget asks first: it was not proven safe"
has "$TMP/c2" "button: Cancel (default)" "... Cancel is the default"
sect "$TMP/gui-crash.log" 7 >"$TMP/c3"
has "$TMP/c3" "crash: The last search did not finish" "Enter = Cancel: the note stays"
sect "$TMP/gui-crash.log" 10 >"$TMP/c4"
grep -q "^crash: $" "$TMP/c4" && grep -q "Values: 0 mV to -110 mV" "$TMP/c4" && ok "Forget it: the note is gone, the full range again" || { bad "after Forget"; cat "$TMP/c4"; }
printf '{"format":"srs-burner-crash","axis":"undervolt","card":"%s","value":-70,"started":"2026-11-25T09:00:00+0000","ended":"stopped"}\n' "$PCI" >| "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-0c-00.0.json"
printf 'show\ndump\nquit\n' >"$TMP/script-crash2"
gui crash2
sect "$TMP/gui-crash2.log" 2 >"$TMP/c5"
has "$TMP/c5" "crash: The last search ended while the card was on -70 mV (that step began 2026-11-25T09:00:00+0000). The search was stopped while the card was on that value" "a search that was stopped with the card not confirmed back: the note says so (not 'the PC locked up')"
grep -q "locked up" "$TMP/c5" && bad "... it still claims a lock-up" || ok "... and does not claim a lock-up"
rm -f "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-0c-00.0.json"

echo "== Find a safe overclock: its page, the pause at the suggested cap and the typed number (3.0)"
printf '33000000\n' >"$H0/power1_average"
sed -i '/^OD_SCLK_OFFSET:/{n;s/.*/450Mhz/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
: >"$LOG"; printf '' >| "$TMP/plan"
cat >"$TMP/script-oc" <<EOF
show
dump
set seconds 1
set final-seconds 2
set to 600
dump
shot $SHOTS/burner-overclock.png
tick
click start
dialog
dialog-press ok
wait-pause
dialog
shot $SHOTS/burner-overclock-pause.png
dialog-press ok
dialog-type 599
dialog-press ok
dialog-type 600
dialog-press ok
wait-end
dump
shot $SHOTS/burner-overclock-result.png
quit
EOF
SRS_TEST_SEARCH_PAGE=overclock SRS_TEST_SEARCH_PAUSE_S=90 gui oc
L=$TMP/gui-oc.log
sect "$L" 2 >"$TMP/o1"
has "$TMP/o1" "core clock offset now +450 MHz" "the overclock page names the card's clock offset"
has "$TMP/o1" "Values: +450 MHz to +1000 MHz in 25 MHz steps" "by default: from the offset the card has, up to the clock ceiling"
has "$TMP/o1" "The search PAUSES at the suggested cap (+500 MHz) and goes past it only if you then type 1000" "the numbers name the pause and the number to type"
has "$TMP/o1" "Only the clock offset is changed: never the power limit, never the voltage" "only the clock offset: never the power limit, never the voltage"
sect "$L" 6 >"$TMP/o2"
has "$TMP/o2" "Values: +450 MHz to +600 MHz in 25 MHz steps (7 steps)" "Options change the numbers"
sect "$L" 10 >"$TMP/o3"
has "$TMP/o3" "Overclocking can void the card's warranty" "the start dialog: the warranty"
has "$TMP/o3" "it never raises the power limit and never raises the voltage" "the start dialog: never more power, never more voltage"
has "$TMP/o3" "The suggested cap." "the start dialog explains the pause"
has "$TMP/o3" "button: Cancel (default)" "its default button is Cancel"
sect "$L" 13 >"$TMP/o4"
has "$TMP/o4" "The search has reached the suggested cap (+500 MHz)" "the pause dialog opens by itself at the cap"
has "$TMP/o4" "This is above the suggested cap. Type 600 to confirm:" "it asks for the typed number"
has "$TMP/o4" "The search waits 2 minutes (the card stays on the last value that passed)" "it says how long the search waits (here the test's 90 s)"
has "$TMP/o4" "button: Decide later (default)" "its default button decides nothing"
has "$TMP/o4" "button: End the search here" "it can end the search at the cap"
[ "$(grep -c 'dialog-press: ok is greyed' "$L")" = 2 ] && ok "Go on is greyed with nothing typed, and with the wrong number (599)" || { bad "the typed number was not needed"; grep -n 'dialog-press\|pause:' "$L"; }
has "$L" "pause: typed 600" "with 600 typed, Go on works"
sect "$L" 21 >"$TMP/o5"
has "$TMP/o5" "row: +525 MHz | passed" "after the typed number: +525 MHz was tested"
has "$TMP/o5" "Suggested: +550 MHz (checked by the final check). Highest value that passed: +600 MHz" "the result: +550 MHz, checked"
has "$TMP/o5" "It is ABOVE the suggested cap (+500 MHz): you confirmed going past it at the pause" "the result says it is above the cap, and what that means"
has "$TMP/o5" "status: The search has ended. The card is back on the values it had when the search began." "the card is back"
[ "$(cut -f2 "$LOG" | grep '^s ' | cut -d' ' -f2 | paste -sd' ')" = "450 475 500 525 550 575 600 550 450" ] && ! grep -q power1_cap "$LOG" && ! cut -f2 "$LOG" | grep -qvE '^(s -?[0-9]+|vo 0|m 1 1258|c)$' && ! grep -q BLOCKED "$LOG" \
    && ok "only clock offsets were changed (no power limit; 0 mV and 1258 MHz only staged again, 4.2.1), +525 and above only after the typed number" || bad "writes: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== the pause: Decide later, Answer the pause..., End the search here"
: >"$LOG"
cat >"$TMP/script-oc2" <<EOF
show
set seconds 1
set final-seconds 2
set to 600
tick
click start
dialog-press ok
wait-pause
dialog-press cancel
dump
click pause
dialog
dialog-press end
wait-end
dump
quit
EOF
SRS_TEST_SEARCH_PAGE=overclock SRS_TEST_SEARCH_PAUSE_S=90 gui oc2
L=$TMP/gui-oc2.log
has "$L" "pause: decide later" "Decide later sends nothing"
sect "$L" 10 >"$TMP/o6"
has "$TMP/o6" "status: PAUSED at the suggested cap (+500 MHz)" "... the page still says the search is paused"
has "$L" "pause: end here" "Answer the pause... opens the question again; End the search here"
sect "$L" 15 >"$TMP/o7"
has "$TMP/o7" "Suggested: +450 MHz (checked by the final check)" "the search ended at the cap with its suggestion (+450 MHz)"
! cut -f2 "$LOG" | grep -qE '^s (5[0-9][1-9]|5[1-9][0-9]|[6-9][0-9][0-9])$' && ok "nothing above +500 MHz was ever written" || bad "writes: $(cut -f2 "$LOG" | paste -sd' ')"

echo "== Find best efficiency: its page and its table (3.0)"
sed -i '/^OD_SCLK_OFFSET:/{n;s/.*/0Mhz/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
: >"$LOG"; printf '304 speed 100 300\n286 speed 99 280\n268 speed 97 255\n250 speed 93 236\n232 speed 88 220\n214 speed 80 205\n' >| "$TMP/plan"
cat >"$TMP/script-eff" <<EOF
show
dump
set seconds 1
set final-seconds 2
shot $SHOTS/burner-efficiency.png
tick
click start
dialog
dialog-press ok
wait-end
dump
shot $SHOTS/burner-efficiency-result.png
quit
EOF
SRS_TEST_SEARCH_PAGE=efficiency gui eff
L=$TMP/gui-eff.log
sect "$L" 2 >"$TMP/e1"
has "$TMP/e1" "power limit now 304 W" "the efficiency page names the card's power limit"
has "$TMP/e1" "Power limits: 304 W down to 214 W in 18 W steps (6 rows)" "by default: six rows from the limit the card has down to its lowest"
has "$TMP/e1" "Never a value above 304 W" "never a value above the limit the card has (or its factory limit)"
has "$TMP/e1" "SRS never suggests more power" "SRS never suggests more power"
sect "$L" 8 >"$TMP/e2"
has "$TMP/e2" "This search only LOWERS the power limit." "the start dialog: it only lowers the power limit"
sect "$L" 11 >"$TMP/e3"
has "$TMP/e3" "row: 250 W | passed: 0.394 GFLOPS/W | 1 s | 77 C | 236 W | 93 GFLOPS" "the table shows each row's work per watt, its draw and its speed"
has "$TMP/e3" "Suggested: power limit 250 W (checked by the final check)" "the result: 250 W, checked"
has "$TMP/e3" "status: The search has ended. The card is back on the values it had when the search began." "the card is back"
od_same && [ "$(grep power1_cap "$LOG" | cut -f2 | awk '{ printf "%d ", $1 / 1000000 }')" = "286 268 250 232 214 250 304 " ] && ! grep -q BLOCKED "$LOG" \
    && ok "only the power limit was changed, never above 304 W; no OverDrive value changed (its lines only staged again)" || bad "writes: $(cut -f1,2 "$LOG" | paste -sd' ')"

echo "== 3.1.0: the card ABOVE factory (374 W of 304 W): by default from 304 W; the tick starts at 374 W, typed to confirm it"
printf '374000000\n' >| "$H0/power1_cap"
: >"$LOG"; printf '374 speed 100 370\n342 speed 99 280\n310 speed 97 300\n278 speed 93 275\n246 speed 88 260\n214 speed 80 214\n' >| "$TMP/plan"
cat >"$TMP/script-effa" <<EOF
show
dump
tick-above
dump
set seconds 1
set final-seconds 2
tick
click start
dialog
dialog-press ok
dialog-type 370
dialog-press ok
dialog-type 374
shot $SHOTS/burner-efficiency-above.png
dialog-press ok
wait-end
dump
quit
EOF
SRS_TEST_SEARCH_PAGE=efficiency gui effa
L=$TMP/gui-effa.log
sect "$L" 2 >"$TMP/a1"
has "$TMP/a1" "above tick: shown, not ticked" "the card at 374 W: the tick \"Start at your present limit\" is shown, NOT ticked"
has "$TMP/a1" "above label: Start at your present limit, 374 W (above the factory 304 W) - Start asks you to type 374" "  ... its words name both numbers"
has "$TMP/a1" "first power limit: 304 (box 212 .. 304)" "  ... by default the First power limit is the factory 304 W, and the box goes no higher"
has "$TMP/a1" "Power limits: 304 W down to 214 W" "  ... and the plan starts at 304 W (as before)"
sect "$L" 4 >"$TMP/a2"
has "$TMP/a2" "above tick: shown, ticked" "ticked:"
has "$TMP/a2" "first power limit: 374 (box 212 .. 374)" "  ... the First power limit is 374 W, the box goes up to the present limit (never higher)"
has "$TMP/a2" "It starts ABOVE the factory limit (304 W), at most at the limit the card has now (374 W)" "  ... the plan says it starts above factory"
has "$TMP/a2" "Start asks you to type 374 to confirm it" "  ... and that Start asks for the typed number"
has "$TMP/a2" "SRS never suggests more power than factory" "  ... and that only a value below factory is suggested"
sect "$L" 9 >"$TMP/a3"
has "$TMP/a3" "Above the factory power limit." "the Start dialog: the above-factory warning"
has "$TMP/a3" "power cables and connectors, and the power supply" "  ... the same damage words as Try a setting (cables, connectors, power supply)"
has "$TMP/a3" "Warranty: damage from running above the factory limit may not be covered." "  ... warranty"
has "$TMP/a3" "This is your decision and your responsibility." "  ... your responsibility"
has "$TMP/a3" "To undo: at the end the search puts the card back on the values it had (374 W)" "  ... how to undo"
has "$TMP/a3" "Type 374 to confirm:" "  ... and the typed number"
[ "$(grep -c 'dialog-press: ok is greyed' "$L")" = 2 ] && ok "Start is greyed until the number is typed: nothing typed, then 370 - both greyed" || bad "  ... greyed count: $(grep -c 'dialog-press: ok is greyed' "$L")"
has "$L" "--start 374 --to 212" "the search's command line: from 374 W"
has "$L" "--confirm start=374" "  ... with the typed number (--confirm start=374)"
sect "$L" 17 >"$TMP/a4"
has "$TMP/a4" "Suggested: power limit 278 W (checked by the final check)" "the result: 278 W, below factory (342 W did more work per watt, but it is above factory)"
od_same && [ "$(grep power1_cap "$LOG" | cut -f2 | awk '{ printf "%d ", $1 / 1000000 }')" = "342 310 278 246 214 278 374 " ] && ! grep -q BLOCKED "$LOG" \
    && ok "only the power limit was written: 342 and 310 above factory (the service writes them only with above_factory_power), never above 374 W, back to 374 W" || bad "writes: $(cut -f1,2 "$LOG" | paste -sd' ')"
printf '304000000\n' >| "$H0/power1_cap"
echo "== 3.1.0: the card on a value that crashed it recently - the Start dialog says so first (and Cancel changes nothing)"
# (on -50 mV: an offset of 0 is factory, with nothing safer to set - that edge case below. The case's own run records are
# removed after it, so its crash does not reach the later cases: gate run 4 of 3.1.0)
ls "$XDG_STATE_HOME/srs/burner-runs" >| "$TMP/runs-before" 2>/dev/null
sed -i '/^OD_VDDGFX_OFFSET:/{n;s/.*/-50mV/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
cv=$(vo); cv=${cv%mV}
printf '{"format":"srs-burner-run","format_version":1,"run":"undervolt-plan-20261201-121612-w9","kind":"undervolt","started":"2026-12-01T12:16:16-0500","card":{"pci":"%s"},"plan":{"start":%s,"stop":%s,"values":[%s]},"first_fail":%s,"failure":"kernel-reset","ending":"failure","summary":"made up for the test"}\n' \
    "$PCI" "$cv" "$cv" "$cv" "$cv" >| "$XDG_STATE_HOME/srs/burner-runs/undervolt-plan-20261201-121612-w9.json"
: >"$LOG"
printf -- '-50 exit 14\n' >| "$TMP/plan"
printf '%s\n' show tick "click start" dialog "dialog-press cancel" "set seconds 1" "set final-seconds 2" "click start" "dialog-press ok" wait-end dump quit >| "$TMP/script-crashw"
SRS_TEST_SEARCH_PAGE=undervolt gui crashw
L=$TMP/gui-crashw.log
sect "$L" 4 >"$TMP/cw1"
has "$TMP/cw1" "The card is on a value that crashed it." "the Start dialog: the card is on $cv mV, which crashed it (a GPU reset, run undervolt-plan-...-w9)"
has "$TMP/cw1" "crashed the card at" "  ... with the time"
has "$TMP/cw1" "Set a safe value first?" "  ... and asks to set a safe value first"
has "$TMP/cw1" "SRS will NOT put that value back at the end" "  ... and says that value is not put back at the end"
sect "$L" 11 >"$TMP/cw2"
has "$TMP/cw2" "status: The search has ended. The start values were NOT put back: $cv mV" "started anyway, a GPU reset at $cv mV: the page says the start values were NOT put back, and why"
hasnt "$TMP/cw2" "The card is back on the values it had when the search began" "  ... and never that the card is back on the values it had"
[ "$(vo)" != "${cv}mV" ] && ok "  ... and the card is not left on $cv mV (now $(vo))" || bad "  ... the card is on $(vo)"
echo "== 3.1.0: a crash AT 0 mV (factory): nothing safer to set - no \"set a safe value first\", and 0 mV is put back as it is"
sed -i '/^OD_VDDGFX_OFFSET:/{n;s/.*/0mV/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
printf '{"format":"srs-burner-run","format_version":1,"run":"undervolt-plan-20261201-121612-w9","kind":"undervolt","started":"2026-12-01T12:16:16-0500","card":{"pci":"%s"},"plan":{"start":0,"stop":0,"values":[0]},"first_fail":0,"failure":"kernel-reset","ending":"failure","summary":"made up for the test"}\n' \
    "$PCI" >| "$XDG_STATE_HOME/srs/burner-runs/undervolt-plan-20261201-121612-w9.json"
: >"$LOG"
printf '0 exit 14\n' >| "$TMP/plan"
printf '%s\n' show tick "set seconds 1" "set final-seconds 2" "click start" dialog "dialog-press ok" wait-end dump quit >| "$TMP/script-crash0"
SRS_TEST_SEARCH_PAGE=undervolt gui crash0
L=$TMP/gui-crash0.log
hasnt "$L" "The card is on a value that crashed it." "a crash at 0 mV before: the Start dialog does not ask to set a safer value first (0 mV is factory: there is none)"
hasnt "$L" "+0 mV" "  ... \"+0 mV\" appears nowhere"
has "$L" "status: The search has ended. The card is back on the values it had when the search began." "a GPU reset at 0 mV again: 0 mV is put back as it is (nothing \"NOT put back\", no \"factory settings instead\" - the same value)"
hasnt "$L" "NOT put back" "  ... never \"NOT put back\""
[ "$(vo)" = "0mV" ] && ok "  ... the card on 0 mV" || bad "  ... the card is on $(vo)"
# (both cases' own run records and the made-up one go: their crashes must not reach the later cases)
ls "$XDG_STATE_HOME/srs/burner-runs" | grep -vxF -f "$TMP/runs-before" | while read -r f; do rm -f "$XDG_STATE_HOME/srs/burner-runs/$f"; done
sed -i '/^OD_VDDGFX_OFFSET:/{n;s/.*/0mV/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"

echo "== Find best VRAM speed: its page, its run and its bandwidth curve (3.0)"
: >"$LOG"; printf '1258 bw 600\n1283 bw 612\n1308 bw 625\n1333 bw 610\n' >| "$TMP/plan"
cat >"$TMP/script-vram" <<EOF
show
dump
set seconds 1
set final-seconds 2
set to 1358
dump
shot $SHOTS/burner-vram.png
tick
click start
dialog
dialog-press ok
wait-end
dump
shot $SHOTS/burner-vram-result.png
set start 1400
dump
set start 1201
dump
quit
EOF
SRS_TEST_SEARCH_PAGE=vram gui vram
L=$TMP/gui-vram.log
sect "$L" 2 >"$TMP/v1"
has "$TMP/v1" "memory clock now 1258 MHz" "the VRAM page names the card's memory clock"
sect "$L" 6 >"$TMP/v2"
has "$TMP/v2" "Memory clocks: 1258 MHz to 1358 MHz in 25 MHz steps (5 steps)" "the numbers: from the card's present memory clock, up in 25 MHz steps"
has "$TMP/v2" "never the power limit, the voltage or the core clock" "only the memory clock is changed"
has "$TMP/v2" "one step (25 MHz) below the step with the best bandwidth" "the suggestion: one step below the best"
widthok "$TMP/v2" "the empty VRAM page"
sect "$L" 10 >"$TMP/v3"
has "$TMP/v3" "Silent errors." "the start dialog has the VRAM search's own warning (silent errors)"
has "$TMP/v3" "ONLY the memory clock" "  ... and says it changes only the memory clock"
sect "$L" 13 >"$TMP/v4"
has "$TMP/v4" "row: 1333 MHz | ENDS HERE: the bandwidth fell (no wrong values)" "NO ERRORS BUT FALLING BANDWIDTH: the table says the step at 1333 MHz ended the search"
has "$TMP/v4" "610.0 GB/s" "  ... with its bandwidth in the table"
has "$TMP/v4" "Suggested: memory clock 1283 MHz (checked by the final check), one step below the step with the best bandwidth. Best bandwidth: 625.0 GB/s at 1308 MHz." "the result: 1283 MHz, checked, one step below the best (625 GB/s at 1308 MHz)"
has "$TMP/v4" "status: The search has ended. The card is back on the values it had when the search began." "the card is back"
widthok "$TMP/v4" "the VRAM page with its result (the long ENDS HERE row)"
sect "$L" 16 >"$TMP/v5"
has "$TMP/v5" "Memory clocks: 1258 MHz to" "the First memory clock field cannot go above the card's present 1258 MHz (1400 typed: still 1258)"
# 3.1.0 (the owner's hands-on test, 2026-12-01): nor below it - 3.0.99 searched from a lower value in this box, its first
# write lowered the memory clock and the PC froze
sect "$L" 18 >"$TMP/v6"
has "$TMP/v6" "Memory clocks: 1258 MHz to" "  ... nor below it (1201 typed: still 1258 - the search only goes up from the card's memory clock now)"
hasnt "$TMP/v6" "Memory clocks: 1201" "  ... 1201 MHz never becomes the first memory clock"
[ "$(cut -f2 "$LOG" | grep '^m 1 ' | cut -d' ' -f3 | paste -sd' ')" = "1283 1308 1333 1308 1283 1258" ] && ! cut -f2 "$LOG" | grep -qvE '^(m 1 [0-9]+|c|vo 0|s 0)$' && ! grep -q 'power1_cap\|BLOCKED' "$LOG" \
    && ok "only the memory clock was written (the step at 1258 measured the card as it was, nothing written; 1283 .. 1333, back to 1308, the final check at 1283, back to 1258); no power limit, voltage or core clock" || bad "writes: $(cut -f1,2 "$LOG" | paste -sd' ')"


echo "== triple check: a search started from the command line while the page is open; another search's page; two windows; a kill during the pause"
RUNS=$XDG_STATE_HOME/srs/burner-runs
: >"$LOG"; printf '' >| "$TMP/plan"
printf 'show\ndump\nwait-follow\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-follow"
( for i in $(seq 1 600); do grep -q "^> show" "$TMP/gui-follow.log" 2>/dev/null && break; sleep 0.1; done; sleep 1
  nice -n 19 "$SRS" burner search overclock --yes --run-id follow1 --seconds 1 --final-check 2 --final-load 1 --final-pause 1 --to 100 </dev/null >"$TMP/follow1.out" 2>&1 ) & CP=$!
SRS_TEST_SEARCH_PAGE=overclock gui follow
wait "$CP"
L=$TMP/gui-follow.log
sect "$L" 2 >"$TMP/f1"; sect "$L" 4 >"$TMP/f2"; sect "$L" 6 >"$TMP/f3"
grep -q "start: greyed, stop: greyed" "$TMP/f1" && grep -q "stop: on" "$TMP/f2" && grep -q "status: Starting the search\|status: Step\|status: Search started\|status: Final check" "$TMP/f2" \
    && ok "the overclock page, open BEFORE a command-line search began, follows it by itself" || { bad "the page did not follow the command-line search"; cat "$TMP/f2"; tail -5 "$TMP/follow1.out"; grep -n "watch:\|^> " "$L"; }
grep -q "Suggested: +50 MHz (checked by the final check)" "$TMP/f3" && ok "  ... to its result" || { bad "  ... to its result"; grep -v "^  \|^row\|^numbers\|^The search\|^Suggestion\|^Final\|^At most\|^card:\|^crash" "$L"; }
# 3.0 phase 9 triple check, recipes 5 and 6: the VRAM page follows a command-line search, rebuilds its hill and names the
# best step as the runner does (its last good value)
: >"$LOG"; printf '1258 bw 600\n1283 bw 612\n1308 bw 625\n1333 bw 610\n' >| "$TMP/plan"
printf 'show\ndump\nwait-follow\ndump\nwait-end\ndump\nquit\n' >"$TMP/script-vfollow"
( for i in $(seq 1 600); do grep -q "^> show" "$TMP/gui-vfollow.log" 2>/dev/null && break; sleep 0.1; done; sleep 1
  nice -n 19 "$SRS" burner search vram --yes --run-id vfollow1 --seconds 1 --final-check 2 --final-load 1 --final-pause 1 --to 1358 </dev/null >"$TMP/vfollow1.out" 2>&1 ) & CP=$!
SRS_TEST_SEARCH_PAGE=vram gui vfollow
wait "$CP"
sect "$TMP/gui-vfollow.log" 6 >"$TMP/vf3"
grep -q "Suggested: memory clock 1283 MHz (checked by the final check)" "$TMP/vf3" && grep -q "Best bandwidth: 625.0 GB/s at 1308 MHz" "$TMP/vf3" && grep -q "plot points: [1-9]" "$TMP/vf3" \
    && ok "the VRAM page follows a command-line search to its result: the hill rebuilt, the best named at 1308 MHz (the runner's), 1283 MHz suggested" \
    || { bad "the VRAM page did not follow the command-line search"; grep "^result\|^status\|plot points" "$TMP/vf3"; tail -5 "$TMP/vfollow1.out"; }
widthok "$TMP/vf3" "the VRAM page that followed a search, with its result"
printf '' >| "$TMP/plan"
nice -n 19 "$SRS" burner search overclock --yes --run-id other2 --seconds 30 --final-check 0 --to 25 </dev/null >"$TMP/cli2.out" 2>&1 & CP=$!
for i in $(seq 1 100); do grep -q '"event":"step_start"' "$RUNS/other2.jsonl" 2>/dev/null && break; sleep 0.1; done
printf 'show\n#\n#\n#\ndump\nquit\n' >"$TMP/script-other"
SRS_TEST_SEARCH_PAGE=undervolt gui other
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1; wait "$CP"
sect "$TMP/gui-other.log" 2 >"$TMP/f4"
has "$TMP/f4" "why: Find a safe overclock is running now (other2, one search at a time): its own page shows it" "another search's page says which search runs (it does not follow it)"
grep -q "^start: greyed" "$TMP/f4" && ok "  ... and its Start is greyed" || { bad "  ... its Start is not greyed"; grep "^start:" "$TMP/f4"; }
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
# two windows: A starts the search and leaves its pause dialog open; B, opened during the pause, answers it - A's closes by itself
sed -i '/^OD_SCLK_OFFSET:/{n;s/.*/450Mhz/}' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
: >"$LOG"; printf '' >| "$TMP/plan"
printf 'show\nset seconds 1\nset final-seconds 2\nset to 600\ntick\nclick start\ndialog-press ok\nwait-pause\ndialog\nwait-end\ndialog\ndump\nquit\n' >"$TMP/script-twoA"
printf 'show\nwait-pause\ndialog-type 600\ndialog-press ok\nwait-end\ndump\nquit\n' >"$TMP/script-twoB"
( for i in $(seq 1 600); do ls "$RUNS"/*.pause >/dev/null 2>&1 && break; sleep 0.1; done
  env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_SEARCH_PAGE=overclock SRS_TEST_SEARCH_SCRIPT="$TMP/script-twoB" SRS_TEST_SEARCH_LOG="$TMP/gui-twoB.log" \
      timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-twoB.out" 2>&1 ) & BP=$!
SRS_TEST_SEARCH_PAGE=overclock SRS_TEST_SEARCH_PAUSE_S=90 gui twoA
wait "$BP"
srs_glib_check "$TMP/gui-twoB.out" "twoB" || fail=1
grep -q "pause: typed 600" "$TMP/gui-twoB.log" && ok "window B, opened during the pause, shows the question by itself and answers it" || { bad "window B"; tail -8 "$TMP/gui-twoB.log"; }
sect "$TMP/gui-twoA.log" 11 >"$TMP/f5"; sect "$TMP/gui-twoA.log" 12 >"$TMP/f6"
grep -q "dialog: none" "$TMP/f5" && ok "  ... window A's open question closed by itself when the pause ended" || { bad "  ... A's dialog stayed open"; cat "$TMP/f5"; }
has "$TMP/f6" "Suggested: +550 MHz" "  ... both windows follow the search to its result"
grep -q "Suggested: +550 MHz" "$TMP/gui-twoB.log" && ok "  ... (window B too)" || bad "  ... window B's result"
[ "$(cut -f2 "$LOG" | grep '^s ' | cut -d' ' -f2 | paste -sd' ')" = "450 475 500 525 550 575 600 550 450" ] && ok "  ... +525 and above only after B's typed number" || bad "writes: $(cut -f2 "$LOG" | paste -sd' ')"
# a kill during the pause: the open question closes by itself
: >"$LOG"
printf 'show\nset seconds 1\nset final-seconds 2\nset to 600\ntick\nclick start\ndialog-press ok\nwait-pause\nwait-end\ndialog\ndump\nquit\n' >"$TMP/script-kill"
( for i in $(seq 1 600); do ls "$RUNS"/*.pause >/dev/null 2>&1 && break; sleep 0.1; done; sleep 1
  kp=$(cut -d' ' -f1 "$XDG_STATE_HOME/srs/burner-search.lock" 2>/dev/null)
  [ -n "$kp" ] && tr '\0' ' ' <"/proc/$kp/cmdline" 2>/dev/null | grep -q "burner search overclock" && kill -9 "$kp" ) & KP=$!
SRS_TEST_SEARCH_PAGE=overclock SRS_TEST_SEARCH_PAUSE_S=90 gui kill
wait "$KP"
sect "$TMP/gui-kill.log" 10 >"$TMP/f7"; sect "$TMP/gui-kill.log" 11 >"$TMP/f8"
grep -q "dialog: none" "$TMP/f7" && ok "the search killed while the pause dialog is open: the dialog closes by itself" || { bad "the dialog stayed open after the kill"; cat "$TMP/f7"; }
has "$TMP/f8" "The search ended without writing its last line (was it killed?)" "  ... and the page says the search ended without its last line"
for i in $(seq 1 150); do python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"status"}' >"$TMP/st.json" 2>/dev/null
    python3 -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1]))["result"]["session"] is None else 1)' "$TMP/st.json" 2>/dev/null && break; sleep 0.2; done
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
# 3.0: a card above 2500 MHz (the made-up card at 2518 MHz, as an RX 9070 XT reports) - the VRAM page has a step field whose
# lowest is the smallest step that can show a rise (30 MHz there; 25 MHz would be 0.99 % of the start and is refused)
sed -i 's/^1: [0-9]*MHz$/1: 2518MHz/; s/^MCLK: .*/MCLK:      97Mhz       2800Mhz/' "$D0/pp_od_clk_voltage"; rm -f "$D0/pp_od_clk_voltage.committed"
: >"$LOG"; printf '' >| "$TMP/plan"
cat >"$TMP/script-v2518" <<EOF
show
dump
set seconds 1
set final-seconds 2
set to 2638
set step 25
dump
tick
dump
click start
dialog-press ok
wait-end
dump
set step 40
dump
quit
EOF
SRS_TEST_SEARCH_PAGE=vram gui v2518
L=$TMP/gui-v2518.log
sect "$L" 2 >"$TMP/w1"; sect "$L" 7 >"$TMP/w2"; sect "$L" 9 >"$TMP/w2t"; sect "$L" 13 >"$TMP/w3"; sect "$L" 15 >"$TMP/w4"
has "$TMP/w1" "step: 30 (lowest 30, highest 100)" "a card at 2518 MHz: the VRAM page's step field starts at 30 MHz, its lowest (1 % of 2518, rounded up to 5)"
has "$TMP/w2" "step: 30 (lowest 30, highest 100)" "  ... 25 typed: the field stays at its lowest, 30"
has "$TMP/w2" "Memory clocks: 2518 MHz to 2638 MHz in 30 MHz steps (5 steps)" "  ... the numbers: 2518 .. 2638 MHz in 30 MHz steps, so the search CAN start"
grep -q "^start: on" "$TMP/w2t" && ok "  ... with the tick, Start is not greyed" || { bad "  ... Start greyed at 2518 MHz"; grep "^why\|^start" "$TMP/w2t"; }
has "$TMP/w3" "Suggested: memory clock 2608 MHz (checked by the final check)" "  ... a whole search from the page: 2608 MHz suggested, one step below the best (2638)"
[ "$(cut -f2 "$LOG" | grep '^m 1 ' | cut -d' ' -f3 | paste -sd' ')" = "2548 2578 2608 2638 2608 2518" ] && ! cut -f2 "$LOG" | grep -qvE '^(m 1 [0-9]+|c|vo 0|s 450)$' && ! grep -q 'power1_cap\|BLOCKED' "$LOG" \
    && ok "  ... only the memory clock was written, in 30 MHz steps (2518 measured as the card was, nothing written; 2548 .. 2638, the final check at 2608, back to 2518)" || bad "writes: $(cut -f1,2 "$LOG" | paste -sd' ')"
has "$TMP/w4" "in 40 MHz steps" "  ... a larger step (40 MHz) is taken by the field"
widthok "$TMP/w3" "the VRAM page at 2518 MHz with its result"
echo "== (3.0 follow the moved floor) the administrator's floor at -150 mV: the Last value goes to -150, past -110 the value is typed"
LIMF=$TMP/etc/limits.conf
printf 'voltage_floor_mv = -150\n' >| "$LIMF"; chmod 644 "$LIMF"
printf -- '-150 exit 11\n' >| "$TMP/plan"
cat >"$TMP/script-deep" <<EOF
show
refresh
set seconds 1
set final-seconds 2
set start -130
set to -170
dump
tick
click start
dialog
dialog-press ok
dialog-entry-enter
dialog
dialog-type -15
dialog-press ok
dialog-type -150
shot $SHOTS/burner-search-deep.png
dialog-press ok
wait-step
wait-end
dump
quit
EOF
gui deep
L=$TMP/gui-deep.log
sect "$L" 7 >"$TMP/d1"
has "$TMP/d1" "Values: -130 mV to -150 mV in 10 mV steps (3 steps)" "moved floor: the Last value goes down to the floor, -150 mV (-170 is held at it)"
has "$TMP/d1" "never deeper than -150 mV (the administrator's floor)" "  ... the suggestion follows the floor"
has "$TMP/d1" "The last value is past -110 mV: Start asks you to type it (-150) to confirm." "  ... and the page says Start asks for the typed value"
sect "$L" 10 >"$TMP/d2"
has "$TMP/d2" "Type -150 to confirm:" "the Start dialog asks for -150 typed"
has "$TMP/d2" "button: Cancel (default)" "  ... Cancel stays its default"
sect "$L" 11 >"$TMP/d3"; has "$TMP/d3" "dialog-press: ok is greyed" "  ... Start the search is greyed until the value is typed"
sect "$L" 13 >"$TMP/d4"
grep -q "^start: Enter in the field - not yet (nothing cancelled)" "$L" && has "$TMP/d4" "Not yet: type -150 exactly" "  ... Enter in the field with nothing typed: not yet, never cancels" || bad "  ... Enter in the field: $(grep '^start:' "$L")"
sect "$L" 15 >"$TMP/d5"; has "$TMP/d5" "dialog-press: ok is greyed" "  ... -15 is not -150: still greyed"
RD=$XDG_STATE_HOME/srs/burner-runs
DR=$(ls -t "$RD"/undervolt-*.json 2>/dev/null | grep -v '[.]start[.]' | head -1)
[ -n "$DR" ] && python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["plan"]["stop"] == -150 and d["plan"]["floor"] == -150 and d["suggestion"] == -120 else 1)' "$DR" &&
    ok "  ... -150 typed: the search ran to -150 (it failed there), the suggestion is -120 mV (deeper than -110: it follows the floor)" || { bad "deep search from the window: $DR"; [ -n "$DR" ] && head -c 800 "$DR"; tail -8 "$L"; }
! grep -q "vo -1[6-9][0-9]" "$LOG" && ok "  ... nothing deeper than the floor was written" || bad "  ... a value past the floor"
rm -f "$LIMF"
printf '%s\n' show refresh "set to -150" dump quit >"$TMP/script-deep2"
gui deep2
sect "$TMP/gui-deep2.log" 4 >"$TMP/d6"
has "$TMP/d6" "Values: 0 mV to -110 mV in 10 mV steps (12 steps)" "the floor back at its default: the Last value stops at -110 mV again"
has "$TMP/d6" "never deeper than -110 mV." "  ... and so does the suggestion"
echo "== RTM review M7 / M14: the window goes away while the Start dialog is up - Cancel, nothing started, no crash"
# (as the tray's Quit SRS does it: the dialog is destroyed with its window. Freed memory is filled - MALLOC_PERTURB_ - and a
#  GLib critical aborts, so a touch of the freed dialog shows)
printf '%s\n' show tick "click start" dialog destroy-window >"$TMP/script-gone"
leakcheck "before the window (gone)"
env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d G_DEBUG=fatal-criticals MALLOC_PERTURB_=165 GSETTINGS_BACKEND=memory SRS_TEST_SEARCH_PAGE=vram \
    SRS_TEST_SEARCH_SCRIPT="$TMP/script-gone" SRS_TEST_SEARCH_LOG="$TMP/gui-gone.log" timeout 60 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-gone.out" 2>&1; rc=$?
L=$TMP/gui-gone.log
grep -q "^  button: Start the search" "$L" && grep -q "^destroy-window: the window goes" "$L" && grep -q "^start: cancelled" "$L" && [ $rc = 0 ] &&
    ok "the main window destroyed under the Start dialog: answered Cancel, the window ended normally" || { bad "gone: exit $rc"; tail -6 "$L" | sed 's/^/        /'; tail -5 "$TMP/gui-gone.out" | sed 's/^/        /'; }
grep -q "^start: [0-9a-z]" "$L" && ! grep -q "^start: cancelled" "$L" && bad "  ... a search was started" || ok "  ... no search was started"
srs_glib_check "$TMP/gui-gone.out" "gone (G_DEBUG=fatal-criticals)" || fail=1
leakcheck "after the window (gone)"
echo "== 3.1: the temperature limit box - the card's range, a typed confirmation above 100 C, remembered (made-up crit files)"
printf '112000\n' >"$H0/temp1_crit"   # the made-up card's edge sensor: critical at 112 C, so up to 107 C
cat >"$TMP/script-limit" <<EOF
show
dump
set limit 99
dump
set limit 105
dialog
dialog-press ok
dialog-type 105
dialog-press ok
dump
set limit 107
dialog-press cancel
dump
quit
EOF
gui limit
L=$TMP/gui-limit.log
sect "$L" 2 | grep -q '^limit: box 95, remembered 95, range 70\.\.107, note: 70 to 107 C: this card.s own critical edge temperature is 112 C\.' \
    && ok "the box: 95 C (the default), 70 to 107 C - the card's own critical 112 C minus 5" || bad "first limit line: $(sect "$L" 2 | grep '^limit:')"
sect "$L" 4 | grep -q '^limit: box 99, remembered 99' && ok "99 C: taken without a question, remembered" || bad "99: $(sect "$L" 4 | grep '^limit:')"
sect "$L" 6 | grep -q 'Type 105 to confirm' && sect "$L" 6 | grep -q 'At your own risk' && ok "105 C: the typed confirmation, with its warning" || bad "105 dialog: $(sect "$L" 6 | head -8)"
sect "$L" 7 | grep -q 'ok is greyed' && ok "  ... its OK is greyed until the value is typed" || bad "  ... ok not greyed: $(sect "$L" 7)"
grep -q '^limit: 105 confirmed' "$L" && sect "$L" 10 | grep -q '^limit: box 105, remembered 105' && ok "  ... typed 105: confirmed and remembered" || bad "  ... 105 not taken: $(sect "$L" 10 | grep '^limit:')"
grep -q '^limit: 107 not confirmed' "$L" && sect "$L" 13 | grep -q '^limit: box 105, remembered 105' && ok "107 C cancelled: the box goes back to 105 C" || bad "cancel 107: $(sect "$L" 13 | grep '^limit:')"
grep -Eq '^Search Temperature Limit ?= ?105$' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "SRSDEF.ini: Search Temperature Limit = 105" || bad "ini: $(grep -i 'temperature limit' "$XDG_CONFIG_HOME/srs/SRSDEF.ini")"
printf 'show\ndump\nquit\n' >"$TMP/script-limit2"
SRS_TEST_SEARCH_PAGE=overclock gui limit2
grep -q '^limit: box 105, remembered 105, range 70\.\.107' "$TMP/gui-limit2.log" && ok "a new window, another search page: 105 C remembered (one setting for all)" || bad "remembered: $(grep '^limit:' "$TMP/gui-limit2.log")"
grep -q 'hotspot (junction) 105 C\|edge 105 C' "$TMP/gui-limit2.log" && ok "  ... and the page's plan text names 105 C" || bad "  ... plan text: $(grep -o '[a-z()]* [0-9]* C' "$TMP/gui-limit2.log" | head -3)"
rm -f "$H0/temp1_crit"
SRS_TEST_SEARCH_PAGE=overclock gui limit2
grep -q '^limit: box 100, remembered 105, range 70\.\.100, note: 70 to 100 C (this card reports no critical temperature)' "$TMP/gui-limit2.log" \
    && ok "no critical temperature: 70 to 100 C, the remembered 105 C shown as 100 C" || bad "no crit: $(grep '^limit:' "$TMP/gui-limit2.log")"
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=   # (waited for: 3.0 triple check)
n=0; for f in burner-overclock burner-overclock-pause burner-overclock-result burner-efficiency burner-efficiency-result burner-efficiency-above burner-vram burner-vram-result; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 8 ] && ok "8 screenshots of the overclock, efficiency and VRAM pages drawn"
n=0; for f in burner-search burner-search-warning burner-search-running burner-search-result burner-search-crash burner-search-deep; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 6 ] && ok "6 screenshots drawn"

if command -v tesseract >/dev/null; then
    hn=$(cat /proc/sys/kernel/hostname)
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
    [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
    tesseract "$SHOTS/burner-search-result.png" - 2>/dev/null | grep -q "Made-Up Radeon RX Test" && ok "the result screenshot shows the made-up card" || bad "the result screenshot does not show the made-up card"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
leakcheck "at the end"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
