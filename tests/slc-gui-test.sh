#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's (tray, notifications)
# tests/slc-gui-test.sh - the Storage Benchmark window's "Test" choice: SLC cache size (SRS 4.2 A).
# Under Xvfb the window is opened with SRS_OPEN=storagebench, the Test choice is set to "SLC cache size (one long write)"
# (SRS_TEST_STORAGE_MODE=slc) and Run is pressed (SRS_TEST_BENCH_AUTO answers the question with Yes):
#   gui_trace        a made-up speed trace with a drop: Finished, its own result file (about 120.0 GB)
#   gui_stop         a long trace, Stop after 400 ms: Stopped, "Stopped because you pressed Stop", the folder is empty
#   gui_fail_closed  no test trace: the window refuses ("test mode: a full SLC run is not allowed here")
#   gui_speed_kept   the speed test's result file is not touched by an SLC run
#   gui_gate_*       the Storage page's autorun hook does nothing without SRS_TEST_STORAGE_MODE=slc or without
#                    SRS_TESTING=1 (it would otherwise answer Yes to a real speed write). These runs point the window
#                    at a folder in RAM (/dev/shm), which the speed test refuses, so even a broken gate writes nothing.
#
# SAFETY: every run uses SRS_TESTING=1 and a made-up file system (SRS_TEST_SLC_FS_GB / FREE_GB / USED_GB). With a trace
# nothing is written to any drive; without one the test refuses before it creates a file. A throw-away HOME, XDG folders
# and runtime folder. SRS_TEST_STORAGE_DIR and SRS_TEST_SLC_MAX_MB are never set (they are unset below).
#
#   tests/slc-gui-test.sh SRS-GUI
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
GUI=${1:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
unset SRS_TEST_SLC_TRACE SRS_TEST_SLC_MAX_MB SRS_TEST_SLC_FS_GB SRS_TEST_SLC_FREE_GB SRS_TEST_SLC_USED_GB SRS_TEST_SLC_DISK \
      SRS_TEST_SLC_TRACE_MS SRS_TEST_BENCH_AUTO SRS_TEST_STORAGE_DIR SRS_TEST_STORAGE_MODE
TMP=$(mktemp -d)
chmod 700 "$TMP"
cleanup() { [ -n "${G:-}" ] && kill "$G" 2>/dev/null; [ -n "${XPID:-}" ] && kill "$XPID" 2>/dev/null; rm -rf "$TMP"; [ -n "${SHM:-}" ] && rm -rf "$SHM"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$(dirname "$0")/private-runtime.sh" "$TMP"   # SRS's bench.lock never in the real /run/user/UID/srs
export SRS_TESTING=1 LC_ALL=C.UTF-8
mkdir -p "$XDG_CONFIG_HOME/srs" "$HOME/.cache/srs"
printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\nLayout=side\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
C=$HOME/.cache/srs
D=$TMP/slcdir          # the folder the window tests (a trace writes nothing into it)
mkdir -p "$D"
DREAL=$(readlink -f "$D")
# made-up speed traces (MB/s per virtual second), kept outside the test folder
KNEE=$TMP/knee.trace; printf '6000\n%.0s' $(seq 20) >"$KNEE"; printf '1500\n%.0s' $(seq 40) >>"$KNEE"
LONG=$TMP/long.trace; printf '6000\n%.0s' $(seq 200) >"$LONG"
printf 'OLD SPEED RESULT\n' >"$C/bench-storage.txt"
cp "$C/bench-storage.txt" "$TMP/speed.orig"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
d_empty() { [ -z "$(find "$D" -mindepth 1 2>/dev/null)" ]; }
XPID=
for try in 1 2 3; do
    d=:$((70 + RANDOM % 20))
    Xvfb "$d" -screen 0 1400x1000x24 -nolisten tcp >/dev/null 2>&1 & XPID=$!
    sleep 1
    kill -0 "$XPID" 2>/dev/null && break
    XPID=
done
[ -n "$XPID" ] || { echo "  FAIL  Xvfb did not start (display in use?) - re-run"; exit 1; }
BIG=(SRS_TEST_SLC_FS_GB=2000 SRS_TEST_SLC_FREE_GB=1000 SRS_TEST_SLC_USED_GB=1000)
# run NAME AUTO [VAR=VALUE...]: open the window, set Test to SLC, press Run; LINE = the end line of the run
run() {
    local name=$1 auto=$2 i
    shift 2
    printf '%s\n' "$D" >"$C/storage-folder.txt"   # the window starts in the test folder
    env -u WAYLAND_DISPLAY GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_TERMS_ANSWER=agree SRS_TESTING=1 SRS_TEST_STORAGE_MODE=slc \
        "${BIG[@]}" "$@" SRS_TEST_BENCH_AUTO="$auto" SRS_OPEN=storagebench "$GUI" >"$TMP/log.$name" 2>&1 & G=$!
    for i in $(seq 1 60); do grep -qE "SRS-TEST: bench .* (done|not started)" "$TMP/log.$name" && break; sleep 0.5; done
    kill $G 2>/dev/null; wait $G 2>/dev/null; G=
    LINE=$(grep -E "SRS-TEST: bench .* (done|not started)" "$TMP/log.$name" | tail -1)
    grep -q "run pressed" "$TMP/log.$name" || { bad "$name: Run was not pressed"; grep SRS-TEST "$TMP/log.$name"; }
    [ -n "$LINE" ] || bad "$name: no end of the run within 30 s"
}

echo "== gui_trace: Test = SLC cache size, a made-up trace with a drop after 120 GB"
run trace storage,1,1,0 SRS_TEST_SLC_TRACE="$KNEE"
grep -qF 'SRS-TEST: bench storage-slc done stopped=0 rc=0 run=1 status=Finished' <<<"$LINE" && ok "done: ${LINE#*SRS-TEST: }" || bad "done line: $LINE"
grep -qF 'about 120.0 GB' "$C/bench-storage-slc.txt" 2>/dev/null && ok "bench-storage-slc.txt: about 120.0 GB" \
    || bad "bench-storage-slc.txt: $(grep -i "cache size" "$C/bench-storage-slc.txt" 2>/dev/null || echo missing)"
grep '^Folder' "$C/bench-storage-slc.txt" 2>/dev/null | grep -qF " $DREAL (" && ok "the run was in the test folder (the result's Folder line)" \
    || bad "result Folder line: $(grep '^Folder' "$C/bench-storage-slc.txt" 2>/dev/null || echo missing)"
d_empty && ok "the test folder is empty" || bad "files left in the test folder: $(ls -A "$D")"

echo "== gui_speed_kept: the speed test's result is not touched"
cmp -s "$TMP/speed.orig" "$C/bench-storage.txt" && ok "bench-storage.txt is byte-for-byte unchanged" \
    || bad "bench-storage.txt changed: $(head -3 "$C/bench-storage.txt")"

echo "== gui_stop: a long trace (100 ms per second), Stop after 400 ms"
run stop storage,1,1,400 SRS_TEST_SLC_TRACE="$LONG" SRS_TEST_SLC_TRACE_MS=100
grep -q "stop pressed" "$TMP/log.stop" || bad "gui_stop: Stop was not pressed"
grep -qF 'SRS-TEST: bench storage-slc done' <<<"$LINE" && grep -qF ' run=1 ' <<<"$LINE" && grep -q 'status=.*Stopped' <<<"$LINE" \
    && ok "stopped: ${LINE#*status=}" || bad "gui_stop line: $LINE"
grep -qE 'Stopped because +you pressed Stop' "$C/bench-storage-slc.txt" 2>/dev/null && ok "result: Stopped because you pressed Stop" \
    || bad "result: $(grep 'Stopped because' "$C/bench-storage-slc.txt" 2>/dev/null || echo missing)"
h=$(awk -F'\t' '$2 == "storage-slc" { r = $4 } END { print r }' "$C/bench-history.tsv" 2>/dev/null)
grep -qF ' STOPPED, ' <<<"$h" && ok "history: $h" || bad "history result not marked STOPPED: '$h'"
d_empty && ok "the test folder is empty" || bad "files left in the test folder: $(ls -A "$D")"
cmp -s "$TMP/speed.orig" "$C/bench-storage.txt" && ok "bench-storage.txt still unchanged" || bad "bench-storage.txt changed"

echo "== gui_fail_closed: no test trace and no small-write hook"
run failclosed storage,1,1,0
grep -q 'status=Not started: test mode: a full SLC run is not allowed here' <<<"$LINE" && ok "refused: ${LINE#*status=}" || bad "gui_fail_closed line: $LINE"
d_empty && ok "the test folder is empty" || bad "files left in the test folder: $(ls -A "$D")"

# gate NAME [env -u options] VAR=VALUE...: the autorun hook must refuse (no Run pressed, no run, nothing written)
gate() {
    local name=$1 i
    shift
    printf '%s\n' "$SHM" >"$C/storage-folder.txt"
    env -u WAYLAND_DISPLAY "$@" GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_TERMS_ANSWER=agree "${BIG[@]}" \
        SRS_TEST_SLC_TRACE="$KNEE" SRS_TEST_BENCH_AUTO=storage,1,1,0 SRS_OPEN=storagebench "$GUI" >"$TMP/log.$name" 2>&1 & G=$!
    for i in $(seq 1 30); do grep -qE "SRS-TEST: bench storage autorun refused|run pressed" "$TMP/log.$name" && break; sleep 0.5; done
    sleep 1   # a run a broken gate started would show its end line by now (the speed test refuses /dev/shm at once)
    kill $G 2>/dev/null; wait $G 2>/dev/null; G=
    if grep -q "run pressed" "$TMP/log.$name"; then bad "$name: Run was pressed: the autorun gate is broken"
    elif grep -q "SRS-TEST: bench storage autorun refused" "$TMP/log.$name"; then ok "$name: the autorun hook refused, Run not pressed"
    else bad "$name: no autorun answer within 15 s"; fi
    grep -qE "SRS-TEST: bench .* (done|not started)" "$TMP/log.$name" && bad "$name: a run ended: $(grep -E 'SRS-TEST: bench .* (done|not started)' "$TMP/log.$name")"
    [ -z "$(find "$SHM" -mindepth 1 2>/dev/null)" ] && ok "$name: the RAM folder is empty" || bad "$name: files in $SHM: $(ls -A "$SHM")"
}
SHM=
if [ -d /dev/shm ] && [ "$(stat -f -c %T /dev/shm 2>/dev/null)" = tmpfs ]; then SHM=$(mktemp -d /dev/shm/srs-slc-gui.XXXXXX); fi
if [ -n "$SHM" ]; then
    echo "== gui_gate_mode: SRS_TESTING=1 but no SRS_TEST_STORAGE_MODE"
    gate gate_mode SRS_TESTING=1
    echo "== gui_gate_testing: SRS_TEST_STORAGE_MODE=slc but SRS_TESTING not set"
    gate gate_testing -u SRS_TESTING SRS_TEST_STORAGE_MODE=slc
else
    echo "  skip  gui_gate_*: no RAM folder (/dev/shm as tmpfs) to point the window at safely"
fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "slc-gui-test: all passed" || echo "slc-gui-test: SOME FAILED"
exit $fail
