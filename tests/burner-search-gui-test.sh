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
    leakcheck "after the window ($1)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }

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
has "$TMP/r6" "row: -30 mV | final check: passed" "the final check at -30 mV passed"
has "$TMP/r6" "Suggested: -30 mV (checked by the final check). Deepest value that passed: -50 mV" "the result: -30 mV, checked"
has "$TMP/r6" "77 C" "the table shows the hottest temperature"
grep -q "plot points: [1-9]" "$TMP/r6" && ok "the plot has points" || bad "no plot points: $(grep 'plot points' "$TMP/r6")"
has "$TMP/r6" "history first: suggested -30 mV (checked)" "the history shows the run"
has "$TMP/r6" "start: on, stop: greyed" "after the end: Start again, Stop greyed"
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

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=   # (waited for: 3.0 triple check)
n=0; for f in burner-search burner-search-warning burner-search-running burner-search-result burner-search-crash; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 5 ] && ok "5 screenshots drawn"
if command -v tesseract >/dev/null; then
    hn=$(cat /proc/sys/kernel/hostname)
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
    [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
    tesseract "$SHOTS/burner-search-result.png" - 2>/dev/null | grep -q "Made-Up Radeon RX Test" && ok "the result screenshot shows the made-up card" || bad "the result screenshot does not show the made-up card"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
leakcheck "at the end"
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
