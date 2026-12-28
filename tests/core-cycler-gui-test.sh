#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/core-cycler-gui-test.sh - the Core Cycler tab (SRS 3.2) under Xvfb on a private bus, on made-up cores only:
# 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3), 1 s per load (SRS_TEST_CYCLER_SECS; longer only where a
# run must still be going when the test acts), core 0 and the Integer load only (SRS_TEST_CYCLER_AUTOSTART=1), an empty
# made-up kernel log (SRS_TEST_CYCLER_KMSG) and a 4 s wait for late errors (a made-up check_interval).
#   - the tab: "Core Cycler" right after "SRS Burner" (which stays right after "Stress & Burnin") on Benchmarks & Stress, its controls, the columns, the CO column
#     and the CO line ("needs the ryzen_smu driver": the made-up tree has no driver); while a run goes, Start is greyed and so is every other tab's Start / Run, and SRS Burner's
#     searches (Quick tune's Test / Find, the search page's Start) do not start; Skip the wait;
#     row 0 reaches Pass; the verdict; Copy report; the window at most 1600 pixels wide at its smallest
#   - Stop after 1 s: the window keeps answering ("Stopping..."), row 0 is kept (not tested, "stopped before the end of its
#     turn"), the record says stopped, and the tab opened again shows no crash banner
#   - the window closed while a run goes (the leave guard answers Stop): the record says stopped, not "running"; the tab
#     closed while a run goes (as Ctrl+W does): the same, under G_DEBUG=fatal-criticals
#   - SIGTERM / SIGHUP / SIGINT during a run (a shutdown, a logout, Ctrl+C): SRS ends cleanly, the record says stopped, and
#     the tab opened again shows no crash banner
#   - SRS killed during a run: the banner in the engine's own words with Resume / Start over / Dismiss, the verdict says
#     what Resume does (never "passed"); Resume asks first (answered No: nothing starts); the same record as from another
#     boot (the PC restarted): "probably a crash", Resume -> row 0 FAIL "crash"
#   - a record cut short on the LAST core (core 0 Pass, core 1 running): the verdict and Copy report never say "passed"
#   - Start over after an interrupted run; Menu > Copy This Tab copies the report; an SRS Burner search running (a held
#     run lock): Start is greyed with the reason, and Start pressed anyway says why and does not start
#   - with SYSREPORT-SEARCH: a run going in another SRS (the command line): the banner says so, no Resume / Start over,
#     its row "testing (another SRS window)", the verdict "not yet", Start greyed with the reason (and says why when
#     pressed anyway), SRS Burner's searches do not start
#   - 3.2, the CO (design 13), with srs-burnerd's TEST build and tests/fake_sysfs.c (a made-up ryzen_smu driver; found
#     next to SRS-GUI in DIST/test, or BURNERD_TEST_BIN / FAKE_SYSFS_SO): the line "CO (read from the CPU): all-core -25",
#     the CO column -25, a FAIL "core 0 failed at CO -25", the run record's CO; and each "not available" line: needs the
#     SRS GPU service, not read on this CPU yet (Granite Ridge), could not be read reliably (another SMU program is busy:
#     ZenTune)
# Every window's standard error is checked for GLib / GTK CRITICAL and WARNING lines (srs_glib_check).
#
#   tests/core-cycler-gui-test.sh SRS-GUI [SYSREPORT-SEARCH]
#
# SAFETY: never a real Quick / Standard run (the autostart refuses without SRS_TEST_CYCLER_SECS and a made-up root), no GPU
# load, throw-away HOME, XDG and runtime folders, Xvfb on its own display, a private bus.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}; SRS=${2:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI [SYSREPORT-SEARCH]"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
GUI=$(abs "$GUI")
[ -n "$SRS" ] && SRS=$(abs "$SRS")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig   # dflsig LIST cmd...: LIST back to default for cmd only (no GNU env needed)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srscc.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID= CPID=
cleanup() {
    [ -n "${DPID:-}" ] && kill "$DPID" 2>/dev/null
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$CPID" ] && kill -9 "$CPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${CPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
R=$TMP/sysfs
for i in 0 1 2 3; do
    c=$R/sys/devices/system/cpu/cpu$i
    mkdir -p "$c/topology"
    echo $((i % 2)) >|"$c/topology/core_id"; echo 0 >|"$c/topology/physical_package_id"; echo 0 >|"$c/topology/die_id"
    echo "$((i % 2)),$((i % 2 + 2))" >|"$c/topology/thread_siblings_list"
    mkdir -p "$c/cache/index3"; echo 0 >|"$c/cache/index3/id"   # one L3 = one CCD (the CO read's tested layout)
done
mkdir -p "$R/sys/devices/system/machinecheck/machinecheck0"
echo 4 >|"$R/sys/devices/system/machinecheck/machinecheck0/check_interval"   # the wait for late errors: 4 s, not 300
: >|"$TMP/kmsg"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_TEST_CYCLER_KMSG=$TMP/kmsg SRS_TEST_NOCONFIRM=1 SRS_TEST_CYCLER_SECS=1
REC=$XDG_STATE_HOME/srs/core-cycler-run.json

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1200x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"

# start TAG [VAR=VALUE ...]: the window in the background with the script $TMP/script-TAG; waits until the tab's script runs
# (SIGINT, SIGHUP, SIGTERM back to their default: a background job of a script inherits SIGINT ignored, nohup SIGHUP,
# and SRS keeps an ignored signal ignored)
start() {
    local tag=$1; shift
    rm -f "$TMP/gui-$tag.log"
    "$DFLSIG" INT,HUP,TERM env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d "$@" "SRS_TEST_CYCLER_SCRIPT=$TMP/script-$tag" "SRS_TEST_CYCLER_LOG=$TMP/gui-$tag.log" \
        timeout 120 "$GUI" --gui-new --gui-open=core-cycler >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    for i in $(seq 1 120); do [ -s "$TMP/gui-$tag.log" ] && return 0; kill -0 "$GPID" 2>/dev/null || break; sleep 0.25; done
    bad "$tag: the Core Cycler tab never ran its script (no tab, or the window ended: exit status below)"
    kill -9 "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
    tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'
    echo "SOME FAILED"; exit 1
}
# finish TAG: wait for the window to end; it must end by itself (the script's quit, or the window closed), not a signal
finish() {
    local tag=$1
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    [ $GRC -lt 128 ] && [ $GRC != 124 ] || bad "$tag: the window ended by a signal or the time limit (exit $GRC)"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
gui() { start "$@"; finish "$1"; }
srs_pid() { pgrep -P "$GPID" | head -1; }   # the window's own process (GPID is the timeout around it)
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -40; } || ok "$3"; }
width_ok() {   # FILE WHAT
    local w; w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$1" | tail -1)
    [ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "$2: the window is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "$2: window width '$w'"
}
rec_state() { sed -n 's/.*"state":"\([a-z]*\)".*/\1/p' "$REC" 2>/dev/null | head -1; }

echo "== a run: core 0, Integer, 1 s; Skip the wait; Copy report"
printf '%s\n' "wait-running 15" dump gpu-gate "wait-result 0 Pass 20" "pause 700" dump "press skip" "wait-idle 20" "pause 1500" dump "press copy" dump menu-copy dump quit >|"$TMP/script-pass"
gui pass SRS_TEST_CYCLER_AUTOSTART=1
L=$TMP/gui-pass.log
sect "$L" 1 >"$TMP/p1"
has "$TMP/p1" "tab: Core Cycler" "the tab is called Core Cycler"
has "$TMP/p1" "before: SRS Burner" "  ... right after SRS Burner (which stays right after Stress & Burnin)"
has "$TMP/p1" "in view: 1" "  ... and --gui-open=core-cycler shows it"
has "$TMP/p1" "2 cores, 4 threads" "the CPU line names the made-up cores"
has "$TMP/p1" "time 0: Quick (~" "Quick shows its time"
has "$TMP/p1" "time 1: Standard (~" "Standard shows its time"
has "$TMP/p1" "time 2: Overnight (until Stop)" "Overnight (until Stop)"
has "$TMP/p1" "time 3: Custom:" "Custom: minutes per core"
has "$TMP/p1" "estimate: About " "the total estimate is shown"
has "$TMP/p1" "[Integer x]" "the Integer load is ticked (the autostart's choice)"
has "$TMP/p1" "threads-choice: One thread" "Threads: One thread (the default)"
has "$TMP/p1" "columns: [Core] [CPUs] [CO] [Result] [Failed load / after] [Errors (MCE)] [Top clock] [Max temp]" "the table's columns are cc_render's"
has "$TMP/p1" "row 0: 0 | 0,2 | needs the ryzen_smu driver |" "row 0: core 0 on CPUs 0,2, CO 'unknown - shown from 3.3'"
has "$TMP/p1" "co-line: CO: needs the ryzen_smu driver" "the CO line: needs the ryzen_smu driver (no driver in the made-up tree)"
has "$TMP/p1" "buttons: start=0 stop=1" "while it runs: Start greyed, Stop can be pressed"
grep -qE "^others: [1-9][0-9]* start buttons, 0 can be pressed" "$TMP/p1" && ok "while it runs: every other tab's Start / Run is greyed ($(grep '^others:' "$TMP/p1"))" \
    || bad "other loads can start during the run: $(grep '^others:' "$TMP/p1")"
width_ok "$TMP/p1" "during the run"
tw=$(sed -n 's/^tab width: smallest \([0-9]*\), natural [0-9]*$/\1/p' "$TMP/p1" | tail -1)
[ -n "$tw" ] && [ "$tw" -le 1000 ] && ok "  ... the tab itself needs only $tw pixels (it does not set the window's width)" || bad "  ... the tab's smallest width '$tw'"
has "$L" "gpu-gate: quick tune: rc=-1, the Core Cycler is running; wait for it or press Stop on its tab" "SRS Burner's Quick tune Test / Find does not start during the run"
has "$L" "gpu-gate: search Start: Not started - the Core Cycler is running; wait for it or press Stop on its tab." "  ... nor the search page's Start (it says why)"
grep -q "wait-result 0 Pass 20: yes" "$L" && ok "row 0 reached Pass ($(grep 'wait-result 0 Pass' "$L"))" || bad "row 0 never showed Pass: $(grep 'wait-result' "$L")"
sect "$L" 3 >"$TMP/p2"
has "$TMP/p2" "skip=1" "while it waits for late errors: Skip the wait can be pressed"
has "$TMP/p2" "Waiting" "  ... and the status says it waits"
has "$L" "press skip: pressed" "  ... Skip the wait pressed"
grep -q "wait-idle 20: yes" "$L" && ok "the run ended" || bad "the run did not end"
sect "$L" 5 >"$TMP/p4"
has "$TMP/p4" "row 0: 0 | 0,2 | needs the ryzen_smu driver | Pass |" "the finished table: row 0 Pass"
has "$TMP/p4" "status: Finished: 0 of 1 core failed." "the status: finished, 0 of 1 core failed"
has "$TMP/p4" "Summary saved to" "  ... and where the summary was saved"
has "$TMP/p4" "verdict: Verdict  every tested core passed at its present CO." "the verdict"
has "$TMP/p4" "verdict-color: orange" "  ... orange, not green: the wait for late errors was cut short (owner, 3.1.99-2)"
has "$TMP/p4" "The wait for late errors was cut short" "  ... says the wait for late errors was skipped"
has "$TMP/p4" "buttons: start=1 stop=0 skip=0 copy=1" "after the run: Start again, Stop greyed"
grep -qE "^others: [1-9][0-9]* start buttons, [1-9][0-9]* can be pressed" "$TMP/p4" && ok "after the run the other tabs' Start / Run work again ($(grep '^others:' "$TMP/p4"))" \
    || bad "the other tabs stayed greyed: $(grep '^others:' "$TMP/p4")"
width_ok "$TMP/p4" "after the run"
[ "$(rec_state)" = done ] && ok "the run record says done" || bad "the run record: $(cat "$REC" 2>/dev/null | head -c 300)"
ls "$XDG_CACHE_HOME"/srs/core-cycler-*.txt >/dev/null 2>&1 && ok "a summary file in ~/.cache/srs" || bad "no summary file"
sect "$L" 7 >"$TMP/p6"
grep -qE "^copied: [1-9][0-9]* bytes \(with the verdict\)" "$TMP/p6" && ok "Copy report copied the report ($(grep '^copied:' "$TMP/p6"))" || bad "Copy report: $(grep '^copied:' "$TMP/p6")"
grep -qE "^clipboard: [1-9][0-9]* bytes \(the Core Cycler report\)" "$TMP/p6" && ok "  ... it is on the clipboard (through the window's Copy: Options > Redact, kept after SRS quits)" || bad "  ... clipboard: $(grep '^clipboard:' "$TMP/p6")"
has "$L" "menu-copy: activated" "Menu > Copy This Tab on this tab"
sect "$L" 9 >"$TMP/p9"
grep -qE "^clipboard: [1-9][0-9]* bytes \(the Core Cycler report\)" "$TMP/p9" && grep -qE "^copied: [1-9][0-9]* bytes \(with the verdict\)" "$TMP/p9" \
    && ok "  ... copies the Core Cycler report ($(grep '^clipboard:' "$TMP/p9"))" || bad "  ... Copy This Tab: $(grep -E '^(copied|clipboard):' "$TMP/p9" | tr '\n' ' ')"

echo "== Stop after 1 s: the window keeps answering, row 0 is kept, the record says stopped"
printf '%s\n' "wait-running 15" "pause 1000" "press stop" dump "wait-idle 20" dump quit >|"$TMP/script-stop"
gui stop SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=20
L=$TMP/gui-stop.log
has "$L" "press stop: pressed" "Stop pressed during the load"
sect "$L" 2 >"$TMP/s2"
has "$TMP/s2" "status: Stopping..." "right after Stop the tab says Stopping... (the window still answers: the script went on)"
has "$TMP/s2" "buttons: start=0 stop=0" "  ... Start and Stop greyed while it stops"
grep -q "wait-idle 20: yes" "$L" && ok "the run ended after Stop" || bad "the run did not end after Stop"
sect "$L" 3 >"$TMP/s3"
has "$TMP/s3" "rows: 1" "row 0 is still there"
has "$TMP/s3" "row 0: 0 | 0,2 | needs the ryzen_smu driver | not tested | stopped before the end of its turn |" "  ... not tested, stopped before the end of its turn"
has "$TMP/s3" "status: Stopped: 0 of 1 core failed." "the status: stopped"
[ "$(rec_state)" = stopped ] && ok "the run record says stopped" || bad "the run record: $(head -c 300 "$REC" 2>/dev/null)"
printf '%s\n' dump quit >|"$TMP/script-reopen"
gui reopen
sect "$TMP/gui-reopen.log" 1 >"$TMP/r1"
has "$TMP/r1" "banner: hidden" "opened again: no crash banner (a stopped run is not a crash)"
has "$TMP/r1" "status: The last Core Cycler run was stopped." "  ... the status says the last run was stopped"
has "$TMP/r1" "row 0: 0 | 0,2 | needs the ryzen_smu driver | not tested |" "  ... and its table is shown"

echo "== the window closed while a run goes: Stop through the leave guard, the record says stopped"
printf '%s\n' "wait-running 15" "pause 500" close-window "pause 30000" >|"$TMP/script-close"
gui close SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=20 SRS_TEST_LEAVE_ANSWER=stop
has "$TMP/gui-close.log" "close-window: sent" "the window's close button was pressed during the load"
has "$TMP/gui-close.out" "SRS-TEST: leave guard: Core Cycler is still running -> stop" "  ... the leave guard asked (Stop it)"
[ "$GRC" = 0 ] && ok "  ... SRS ended normally" || bad "  ... SRS exit status $GRC"
[ "$(rec_state)" = stopped ] && ok "  ... the run record says stopped (not 'running', not an abort)" || bad "  ... the run record: $(head -c 300 "$REC" 2>/dev/null)"

echo "== the tab closed while a run goes (Ctrl+W, its x, the tab menu): the run stops, the window keeps answering"
rm -f "$REC"
printf '%s\n' "wait-running 15" "pause 500" close-tab "wait-idle 20" quit >|"$TMP/script-closetab"
gui closetab SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=20 G_DEBUG=fatal-criticals
has "$TMP/gui-closetab.log" "wait-running 15: yes" "the run started (a load was running)"
has "$TMP/gui-closetab.log" "close-tab: closed" "the tab was closed during the load (G_DEBUG=fatal-criticals)"
has "$TMP/gui-closetab.log" "wait-idle 20: yes" "  ... the run stopped after the tab had gone"
[ "$(rec_state)" = stopped ] && ok "  ... the run record says stopped" || bad "  ... the run record: $(head -c 300 "$REC" 2>/dev/null)"

for sig in TERM HUP INT; do
    echo "== SIG$sig during a run (a shutdown, a logout, Ctrl+C): SRS ends cleanly and the record says stopped"
    rm -f "$REC"
    printf '%s\n' "wait-running 15" dump "pause 60000" >|"$TMP/script-sig$sig"
    start sig$sig SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=30
    for i in $(seq 1 80); do grep -q "^end dump" "$TMP/gui-sig$sig.log" 2>/dev/null && break; sleep 0.25; done
    [ "$(rec_state)" = running ] && ok "SIG$sig: sent during the load (the record said running)" || bad "SIG$sig: the run had not started: $(head -c 300 "$REC" 2>/dev/null)"
    kill -$sig "$(srs_pid)"   # SRS itself (timeout, its parent, would not pass SIGINT on: a background job ignores it)
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    srs_glib_check "$TMP/gui-sig$sig.out" "sig$sig" || fail=1
    want=$((128 + $(kill -l $sig)))
    # it ends BY the signal after the run stopped (as before 3.2): an SRS Burner session is then given back by the service
    [ "$GRC" = "$want" ] && ok "  ... SRS then ended by SIG$sig (exit $GRC), as before" || bad "  ... exit status $GRC (want $want)"
    has "$TMP/gui-sig$sig.out" "SRS-TEST: signal" "  ... the signal handler ran"
    [ "$(rec_state)" = stopped ] && ok "  ... the run record says stopped (not 'running', which after a restart reads as a crash)" \
        || bad "  ... the run record: $(head -c 300 "$REC" 2>/dev/null)"
done
echo "== SIGTERM with no Core Cycler run going: the default action at once, as before 3.2 (nothing else done)"
cp "$REC" "$TMP/rec.idle"
printf '%s\n' dump "pause 60000" >|"$TMP/script-sigidle"
start sigidle
for i in $(seq 1 80); do grep -q "^end dump" "$TMP/gui-sigidle.log" 2>/dev/null && break; sleep 0.25; done
kill -TERM "$(srs_pid)"
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
[ "$GRC" = 143 ] && ok "idle: SRS ended by SIGTERM (exit 143)" || bad "idle: exit status $GRC"
has "$TMP/gui-sigidle.out" "SRS-TEST: signal 15: no Core Cycler run, default action" "  ... without the Core Cycler shutdown work"
cmp -s "$REC" "$TMP/rec.idle" && ok "  ... the run record unchanged" || bad "  ... the run record changed"
printf '%s\n' dump quit >|"$TMP/script-sigreopen"
gui sigreopen
has "$TMP/gui-sigreopen.log" "banner: hidden" "opened again after the signal: no crash banner"

echo "== SRS killed during a run: the banner (same boot), then the same record from another boot (a crash) and Resume"
printf '%s\n' "wait-running 15" dump "pause 60000" >|"$TMP/script-kill"
start kill SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=30
for i in $(seq 1 80); do grep -q "^end dump" "$TMP/gui-kill.log" 2>/dev/null && break; sleep 0.25; done
kill -9 "$(srs_pid)" "$GPID"; wait "$GPID" 2>/dev/null; GPID=   # SRS itself: timeout, killed alone, would pass SIGTERM on
[ "$(rec_state)" = running ] && ok "killed during the load: the record still says running" || bad "the record after kill -9: $(head -c 300 "$REC" 2>/dev/null)"
cp "$REC" "$TMP/rec.killed"
printf '%s\n' dump "press resume" "pause 1500" dump quit >|"$TMP/script-aborted"
gui aborted SRS_TEST_CONFIRM_ANSWER=no
sect "$TMP/gui-aborted.log" 1 >"$TMP/a1"
has "$TMP/a1" "banner: shown" "the tab opens with a banner"
has "$TMP/a1" "banner-text: SRS ended while core 0 was running Integer, without Stop being pressed (the PC did not restart)." "  ... in the engine's words (same boot: SRS ended without Stop being pressed)"
has "$TMP/a1" "banner-buttons: resume=shown start-over=shown dismiss=shown" "  ... with Resume, Start over and Dismiss"
has "$TMP/a1" "row 0: 0 | 0,2 | needs the ryzen_smu driver | interrupted | Integer - the run ended while this core was tested | 0 | - | -" "  ... and the run's table: row 0 interrupted (not 'testing...')"
has "$TMP/a1" "verdict: Verdict  core 0 was not finished; Resume tests it again." "  ... the verdict says what Resume does"
has "$TMP/gui-aborted.out" "SRS-TEST: confirm: Resume the Core Cycler? -> no" "Resume asks first (save your work), as Start does"
sect "$TMP/gui-aborted.log" 3 >"$TMP/a3"
has "$TMP/a3" "banner: shown" "  ... answered No: nothing started, the banner stays"
cmp -s "$REC" "$TMP/rec.killed" && ok "  ... the record unchanged" || bad "  ... the record changed: $(head -c 300 "$REC")"
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$REC"
printf '%s\n' dump "press resume" "wait-idle 30" "pause 1200" dump quit >|"$TMP/script-crash"
gui crash SRS_TEST_CONFIRM_ANSWER=yes
L=$TMP/gui-crash.log
sect "$L" 1 >"$TMP/c1"
has "$TMP/c1" "banner-text: The last Core Cycler run ended while core 0 was running Integer - probably a crash: that core is not stable at its CO." \
    "another boot: the banner says probably a crash, naming core 0 and the load"
has "$TMP/c1" "banner-buttons: resume=shown start-over=shown dismiss=shown" "  ... with Resume, Start over and Dismiss"
has "$TMP/c1" "row 0: 0 | 0,2 | needs the ryzen_smu driver | interrupted | Integer - the run ended while this core was tested | 0 | - | -" "  ... row 0 interrupted"
has "$TMP/c1" "verdict: Verdict  core 0: the PC went down during its turn - probably not stable; Resume marks it failed." "  ... the verdict: probably not stable, Resume marks it failed"
has "$L" "press resume: pressed" "Resume pressed"
has "$TMP/gui-crash.out" "SRS-TEST: confirm: Resume the Core Cycler? -> yes" "  ... it asked first (answered Yes)"
grep -q "wait-idle 30: yes" "$L" && ok "  ... the resumed run ended" || bad "  ... the resumed run did not end"
sect "$L" 3 >"$TMP/c3"
has "$TMP/c3" "banner: hidden" "  ... the banner is gone"
has "$TMP/c3" "row 0: 0 | 0,2 | needs the ryzen_smu driver | FAIL | Integer - crash | 0 | - | -" "  ... row 0: FAIL, Integer - crash"
has "$TMP/c3" "verdict: Verdict  core 0 failed under Integer (crash)" "  ... the verdict names core 0"
[ "$(rec_state)" = done ] && ok "  ... the record says done" || bad "  ... the record: $(head -c 300 "$REC" 2>/dev/null)"

echo "== a record cut short on the LAST core (core 0 Pass, core 1 running; another boot): never \"every tested core passed\""
cat >|"$REC" <<'J'
{"srs_core_cycler":1,"state":"running","pid":999999,"boot_id":"00000000-0000-0000-0000-000000000000","btime":"1","end_why":"","preset":0,"minutes":10,"loads":1,"threads":0,"ncores":0,"cores":[],"round":1,"phase":0,"cur_core":1,"cur_load":0,"cur_thread_step":0,"shared_mce":0,"other_mce":0,"errors_checked":1,"late_skipped":0,"errors_why":"","rows":[
{"core":0,"state":2,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":5000,"max_temp_c":60,"late":0,"aborts":0,"why":"","irq_note":"core 0 also handled most of the <i>dev</i> & \"q\" interrupts during this test (41,000) - results on this core can be a little lower"},
{"core":1,"state":1,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":4900,"max_temp_c":61,"late":0,"aborts":0,"why":""}]}
J
printf '%s\n' dump "press copy" dump quit >|"$TMP/script-last"
gui last
sect "$TMP/gui-last.log" 1 >"$TMP/t1"
has "$TMP/t1" 'row 0 tip: Interrupts: core 0 also handled most of the &lt;i&gt;dev&lt;/i&gt; &amp; &quot;q&quot; interrupts during this test (41,000) - results on this core can be a little lower (markup ok)' \
    "4.3: the record's interrupt note is row 0's tooltip, its device name escaped for the markup"
has "$TMP/t1" "row 1 tip: none" "  ... a row without a note has no tooltip of its own"
has "$TMP/t1" "banner-text: The last Core Cycler run ended while core 1 was running Integer - probably a crash" "the banner names core 1"
has "$TMP/t1" "row 1: 1 | 1,3 | not read | interrupted |" "  ... row 1 interrupted (a record from before the CO read: its CO column says not read)"
has "$TMP/t1" "verdict: Verdict  core 1: the PC went down during its turn - probably not stable; Resume marks it failed." "  ... the verdict names core 1"
hasnt "$TMP/gui-last.log" "every tested core passed" "  ... never \"every tested core passed\" (tab or Copy report)"
sect "$TMP/gui-last.log" 3 >"$TMP/t3"
has "$TMP/t3" "copied-verdict: Verdict  core 1: the PC went down during its turn" "  ... Copy report: the same verdict"

echo "== Start over after an interrupted run: a new run with the settings shown, the old record replaced"
printf '%s\n' "wait-running 15" dump "pause 60000" >|"$TMP/script-kill2"
start kill2 SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_SECS=30
for i in $(seq 1 80); do grep -q "^end dump" "$TMP/gui-kill2.log" 2>/dev/null && break; sleep 0.25; done
kill -9 "$(srs_pid)" "$GPID"; wait "$GPID" 2>/dev/null; GPID=   # SRS itself: timeout, killed alone, would pass SIGTERM on
[ "$(rec_state)" = running ] && ok "killed during the load again: the record says running" || bad "the record after kill -9: $(head -c 300 "$REC" 2>/dev/null)"
printf '%s\n' dump "press start-over" "wait-idle 30" "pause 1200" dump quit >|"$TMP/script-over"
gui over
L=$TMP/gui-over.log
sect "$L" 1 >"$TMP/o1"; has "$TMP/o1" "banner-buttons: resume=shown start-over=shown dismiss=shown" "the banner offers Start over"
has "$L" "press start-over: pressed" "Start over pressed"
grep -q "wait-idle 30: yes" "$L" && ok "  ... the new run ended" || bad "  ... the new run did not end"
sect "$L" 3 >"$TMP/o3"
has "$TMP/o3" "banner: hidden" "  ... the banner is gone"
has "$TMP/o3" "rows: 2" "  ... a new run over every core (the settings shown: Integer, every core)"
has "$TMP/o3" "row 0: 0 | 0,2 | needs the ryzen_smu driver | Pass | - | 0 | - | -" "  ... row 0 Pass"
has "$TMP/o3" "row 1: 1 | 1,3 | needs the ryzen_smu driver | Pass | - | 0 | - | -" "  ... row 1 Pass"
has "$TMP/o3" "verdict-color: green" "  ... the full wait for late errors, nothing less certain: the verdict is green"
[ "$(rec_state)" = done ] && ok "  ... the old record replaced: done" || bad "  ... the record: $(head -c 300 "$REC" 2>/dev/null)"

echo "== an SRS Burner search running (its run lock held): Start says why and does not start"
mkdir -p "$XDG_STATE_HOME/srs"
python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d voltage-test-run voltage\n" % os.getpid()); f.flush()
fcntl.lockf(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(120)' "$XDG_STATE_HOME/srs/burner-search.lock" "$TMP/lock.ready" & CPID=$!
for i in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
cp "$REC" "$TMP/rec.before"
printf '%s\n' "pause 1200" dump "press start" force-start dump quit >|"$TMP/script-search"
gui search
sect "$TMP/gui-search.log" 1 >"$TMP/q1"
has "$TMP/q1" "buttons: start=0" "Start is greyed while an SRS Burner search runs"
has "$TMP/q1" "start-tip: An SRS Burner search is running - wait for it or press Stop on its page" "  ... its tooltip says why"
has "$TMP/gui-search.log" "press start: greyed" "  ... pressing it does nothing"
sect "$TMP/gui-search.log" 4 >"$TMP/q2"
has "$TMP/q2" "status: Not started - An SRS Burner search is running - wait for it or press Stop on its page." "Start pressed anyway (the search began after the last tick): not started, says why"
cmp -s "$REC" "$TMP/rec.before" && ok "  ... no run was started (the record unchanged)" || bad "  ... the record changed"
kill "$CPID"; wait "$CPID" 2>/dev/null; CPID=
rm -f "$XDG_STATE_HOME/srs/burner-search.lock"

echo "== 4.0: a CO search running (its run lock held by another process): Start says why; SRS Burner's Quick tune and search Start refuse"
rm -f "$TMP/lock.ready"
python3 -I -c 'import fcntl, sys, time
f = open(sys.argv[1], "a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(120)' "$XDG_STATE_HOME/srs/co-search.lock" "$TMP/lock.ready" & CPID=$!
for i in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
cp "$REC" "$TMP/rec.before"
printf '%s\n' "pause 1200" dump "press start" gpu-gate quit >|"$TMP/script-cosearch"
gui cosearch
sect "$TMP/gui-cosearch.log" 1 >"$TMP/c1"
has "$TMP/c1" "buttons: start=0" "Start is greyed while a CO search runs"
has "$TMP/c1" "start-tip: A CO search is running in this or another SRS window; wait for it or press Stop on its page." "  ... its tooltip names the CO search (lg_blocked)"
has "$TMP/gui-cosearch.log" "press start: greyed" "  ... pressing it does nothing"
has "$TMP/gui-cosearch.log" "gpu-gate: quick tune: rc=-1, a CO search is running in this or another SRS window; wait for it or press Stop on its page." "SRS Burner's Quick tune Test / Find does not start during a CO search"
has "$TMP/gui-cosearch.log" "gpu-gate: search Start: Not started - a CO search is running in this or another SRS window; wait for it or press Stop on its page." "  ... nor the search page's Start (it says why)"
cmp -s "$REC" "$TMP/rec.before" && ok "  ... no run was started (the record unchanged)" || bad "  ... the record changed"
kill "$CPID"; wait "$CPID" 2>/dev/null; CPID=
rm -f "$XDG_STATE_HOME/srs/co-search.lock"

if [ -n "$SRS" ] && [ -x "$SRS" ]; then
    echo "== a run going in another SRS (the command line): the banner says so, no Resume, Start cannot"
    SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$SRS" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/cli.out" 2>&1 & CPID=$!
    for i in $(seq 1 40); do [ "$(rec_state)" = running ] && grep -q '"cur_core":0' "$REC" 2>/dev/null && break; sleep 0.25; done
    printf '%s\n' "pause 1200" dump "press start" force-start dump gpu-gate quit >|"$TMP/script-live"
    gui live SRS_TEST_LOCK_ANSWER=yes
    L=$TMP/gui-live.log
    sect "$L" 1 >"$TMP/l1"
    has "$TMP/l1" "banner-text: A Core Cycler run is in progress in another SRS window. Stop it there first" "the banner: a run is going in another SRS window"
    has "$TMP/l1" "banner-buttons: resume=hidden start-over=hidden dismiss=shown" "  ... no Resume, no Start over (it is not a crash)"
    has "$TMP/l1" "row 0: 0 | 0,2 | needs the ryzen_smu driver | testing (another SRS window) | Integer |" "  ... its row: testing (another SRS window), not 'interrupted'"
    has "$TMP/l1" "co-line: CO: not read during a Core Cycler run - read at Start" "  ... the tab does not read the CO beside a run (the line says so)"
    has "$TMP/l1" "verdict: Verdict  not yet - the run is in progress in another SRS window." "  ... the verdict: not yet (never 'passed')"
    has "$TMP/l1" "buttons: start=0" "  ... Start is greyed"
    has "$TMP/l1" "start-tip: A Core Cycler run is in progress in another SRS window - stop it there first" "  ... its tooltip says why"
    has "$L" "press start: greyed" "  ... pressing it does nothing"
    sect "$L" 4 >"$TMP/l3"
    has "$TMP/l3" "status: Not started - A Core Cycler run is in progress in another SRS window." "Start pressed anyway: not started, says why"
    has "$L" "gpu-gate: quick tune: rc=-1, the Core Cycler is running; wait for it or press Stop on its tab" "SRS Burner's Quick tune does not start during a run in another SRS"
    has "$L" "gpu-gate: search Start: Not started - the Core Cycler is running; wait for it or press Stop on its tab." "  ... nor the search page's Start"
    kill -INT "$CPID"; wait "$CPID" 2>/dev/null; CPID=
else echo "  skip  the run in another SRS (no SYSREPORT-SEARCH given)"; fi

echo "== the CO (3.2): read through srs-burnerd's test build and a made-up ryzen_smu driver"
BD=${BURNERD_TEST_BIN:-$(dirname "$GUI")/../test/srs-burnerd-test}; SHIM=${FAKE_SYSFS_SO:-$(dirname "$GUI")/../test/fake-sysfs.so}
if [ -x "$BD" ] && [ -f "$SHIM" ]; then
    BD=$(abs "$BD"); SHIM=$(abs "$SHIM")
    SMU=$R/sys/kernel/ryzen_smu_drv
    mkdir -p "$SMU" "$R/proc" "$TMP/bd/etc"
    echo 20 >|"$SMU/codename"; head -c 24 /dev/zero >|"$SMU/smu_args"; head -c 4 /dev/zero >|"$SMU/rsmu_cmd"
    printf '0x00000000 -25\n0x00100000 -25\n' >|"$SMU/fake_co"
    BSOCK=$TMP/bd/srs-burnerd.sock BCONF=$TMP/bd/etc/srs-burnerd.conf DPID=
    printf 'allowed_uids = %s\n' "$(id -u)" >|"$BCONF"; chmod 644 "$BCONF"
    bd_start() {   # bd_start [ENV=VALUE...]: the test service with the made-up driver preloaded
        env "$@" SRS_BURNERD_SOCKET="$BSOCK" SRS_BURNERD_CONFIG="$BCONF" SRS_BURNERD_STATE="$TMP/bd/state" SRS_BURNERD_SYSTEMCTL="$HERE/fake-systemctl.sh" \
            FAKE_SYSTEMCTL_LOG="$TMP/bd/systemctl.log" FAKE_SYSTEMCTL_DIR="$TMP/bd/nonexistent" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 \
            LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/bd/writes.log" "$BD" >>"$TMP/bd/daemon.log" 2>&1 & DPID=$!
        for i in $(seq 1 100); do [ -S "$BSOCK" ] && grep -q "srs-burnerd: ready" "$TMP/bd/daemon.log" && return 0; sleep 0.05; done
        bad "the test service did not start"; tail -5 "$TMP/bd/daemon.log"; return 1
    }
    bd_stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; rm -f "$BSOCK"; : >|"$TMP/bd/daemon.log"; }
    rm -f "$REC"
    if bd_start; then
        printf '%s\n' "pause 1500" dump "wait-running 15" "wait-idle 30" "pause 500" dump "press copy" dump quit >|"$TMP/script-co"
        gui co SRS_BURNERD_SOCKET="$BSOCK" SRS_TEST_CYCLER_AUTOSTART=1 SRS_TEST_CYCLER_FAULT=int
        L=$TMP/gui-co.log
        sect "$L" 1 >"$TMP/k1"
        has "$TMP/k1" "co-line: CO (read from the CPU): all-core -25" "the CO line: CO (read from the CPU): all-core -25"
        sect "$L" 4 >"$TMP/k2"
        has "$TMP/k2" "row 0: 0 | 0,2 | -25 | FAIL | Integer / " "row 0: CO -25, FAIL under Integer"
        has "$TMP/k2" "verdict: Verdict  core 0 failed at CO -25 under Integer (wrong result)" "the verdict: core 0 failed at CO -25"
        grep -q '"co":-25' "$REC" && grep -q '"co_line":"CO (read from the CPU): all-core -25"' "$REC" && ok "the run record keeps the CO at run start" \
            || bad "the run record has no CO: $(head -c 400 "$REC")"
        has "$TMP/k2" "copied: " "Copy report"
        grep -q "rsmu_cmd	0xD5 arg 0x00100000	status 0x01" "$TMP/bd/writes.log" && ! grep -q -e BLOCKED -e DENIED "$TMP/bd/writes.log" \
            && ok "the service sent RSMU 0xD5 per core to the made-up driver only (nothing BLOCKED)" || { bad "the service's commands"; cat "$TMP/bd/writes.log"; }
        bd_stop
    fi
    printf '%s\n' "pause 1500" dump quit >|"$TMP/script-na"
    gui na SRS_BURNERD_SOCKET="$TMP/bd/none.sock"
    has "$TMP/gui-na.log" "co-line: CO: needs the SRS GPU service (Setup on the SRS Burner page)" "no service: CO: needs the SRS GPU service (Setup on the SRS Burner page)"
    echo 23 >|"$SMU/codename"
    gui na SRS_BURNERD_SOCKET="$TMP/bd/none.sock"
    has "$TMP/gui-na.log" "co-line: CO: not read on this CPU yet" "Granite Ridge (not verified): CO: not read on this CPU yet"
    echo 20 >|"$SMU/codename"
    mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >|"$R/proc/4242/cmdline"
    rm -rf "$R/proc/4242"
    if bd_start; then   # the tab read, then a writer starts: the next tab read is left out, and its tooltip shows nothing of the old one
        printf '%s\n' "pause 1500" dump "pause 4000" co-reread "pause 1500" dump quit >|"$TMP/script-tip"
        start tip SRS_BURNERD_SOCKET="$BSOCK"
        mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >|"$R/proc/4242/cmdline"
        finish tip
        sect "$TMP/gui-tip.log" 1 >"$TMP/tp1"; sect "$TMP/gui-tip.log" 3 >"$TMP/tp3"
        has "$TMP/tp1" "co-tip-last: Raw answers (each core's 32-bit word; 0xFFFFFFE7 = -25): core 0 0xFFFFFFE7, core 1 0xFFFFFFE7" \
            "the tab read: the tooltip ends with the raw answer words (sign-extended)"
        has "$TMP/tp3" "co-line: CO: not read automatically while ZenTune runs (it shares the SMU buffer) - read at Start" "  ... ZenTune starts, the next tab read is left out"
        has "$TMP/tp3" "co-tip-last: Not read now: CO: not read automatically while ZenTune runs" "  ... and its tooltip shows nothing of the old reading (no raw words, no old why)"
        bd_stop
    fi
    if bd_start; then   # a known SMU writer runs: the tab does not read by itself (warn, don't refuse); Start does
        : >|"$TMP/bd/writes.log"
        gui na SRS_BURNERD_SOCKET="$BSOCK"
        has "$TMP/gui-na.log" "co-line: CO: not read automatically while ZenTune runs (it shares the SMU buffer) - read at Start" \
            "ZenTune runs: the tab's own read is skipped, the line says why"
        grep -q 'rsmu_cmd' "$TMP/bd/writes.log" && { bad "  ... but an SMU command was sent"; cat "$TMP/bd/writes.log"; } || ok "  ... and no SMU command was sent"
        rm -f "$REC"
        printf '%s\n' "pause 1500" "wait-running 15" "wait-idle 30" "pause 500" dump quit >|"$TMP/script-zt"
        gui zt SRS_BURNERD_SOCKET="$BSOCK" SRS_TEST_CYCLER_AUTOSTART=1
        has "$TMP/gui-zt.log" "co-line: CO (read from the CPU): all-core -25 - read while ZenTune runs (it shares the SMU buffer; two passes agreed)" \
            "  ... Start reads it, with the shared-buffer warning"
        has "$TMP/gui-zt.log" "row 0: 0 | 0,2 | -25 | Pass |" "  ... and the run has the CO"
        grep -q '"co_line":"CO (read from the CPU): all-core -25 - read while ZenTune runs' "$REC" && ok "  ... the report / record carry the warning" || bad "  ... the record: $(head -c 400 "$REC")"
        bd_stop
    fi
    if bd_start FAKE_SYSFS_FAULT=smu-busy; then
        rm -f "$REC"
        printf '%s\n' "pause 1500" "wait-running 15" "wait-idle 30" "pause 500" dump quit >|"$TMP/script-zb"
        gui zb SRS_BURNERD_SOCKET="$BSOCK" SRS_TEST_CYCLER_AUTOSTART=1
        has "$TMP/gui-zb.log" "co-line: CO: could not be read reliably (another SMU program is busy: ZenTune)" "the SMU busy at Start: CO: could not be read reliably (another SMU program is busy: ZenTune)"
        has "$TMP/gui-zb.log" "row 0: 0 | 0,2 | could not be read reliably | Pass |" "  ... the test ran all the same (warn, don't refuse)"
        bd_stop
    fi
    rm -rf "$R/proc/4242" "$SMU"
else echo "  skip  the CO through the test service (no srs-burnerd test build / fake-sysfs.so next to SRS-GUI)"; fi

echo "== 4.3 final review X2: a network device named after its MAC in a row's interrupt note; Copy report and the saved summary follow Options > Redact"
# a record cut short on the last core, core 0 passed with a note that names enx<MAC> (made up); Resume ends the run, which
# saves the summary. The tab itself shows the name (the panel is not a report); what leaves it is masked when Redact is on
x2rec() {
cat >|"$REC" <<'J'
{"srs_core_cycler":1,"state":"running","pid":999999,"boot_id":"00000000-0000-0000-0000-000000000000","btime":"1","end_why":"","preset":0,"minutes":10,"loads":1,"threads":0,"ncores":0,"cores":[],"round":1,"phase":0,"cur_core":1,"cur_load":0,"cur_thread_step":0,"shared_mce":0,"other_mce":0,"errors_checked":1,"late_skipped":0,"errors_why":"","rows":[
{"core":0,"state":2,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":5000,"max_temp_c":60,"late":0,"aborts":0,"why":"","irq_note":"core 0 also handled most of the enx02005e123456 interrupts during this test (41,000) - results on this core can be a little lower"},
{"core":1,"state":1,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":4900,"max_temp_c":61,"late":0,"aborts":0,"why":""}]}
J
}
x2run() {   # x2run TAG: the window on that record - Copy report, then Resume to the end (the summary is saved)
    x2rec; rm -f "$HOME"/.cache/srs/core-cycler-*.txt
    printf '%s\n' dump "press copy" dump "press resume" "wait-idle 30" "pause 1200" dump quit >|"$TMP/script-$1"
    gui "$1" SRS_TEST_CONFIRM_ANSWER=yes
    X2L=$TMP/gui-$1.log
    X2S=$(ls "$HOME"/.cache/srs/core-cycler-*.txt 2>/dev/null | head -1)
    grep -q "wait-idle 30: yes" "$X2L" && [ -n "$X2S" ] && grep -qF "Summary saved to $X2S" "$X2L" || bad "$1: the resumed run did not end with a saved summary: $(grep -E '^(status|wait-idle)' "$X2L" | tail -3)"
}
x2run x2on   # (the settings file of this test has no Redact line: on, the default)
has "$X2L" "row 0 tip: Interrupts: core 0 also handled most of the enx02005e123456 interrupts" "Redact on: the tab's own tooltip shows the device's name (the panel is not masked)"
grep -qF "clipboard-note: Interrupts: core 0 also handled most of the enx02005eXXXXXX interrupts" "$X2L" && ! grep -q '^clipboard-note:.*123456' "$X2L" \
    && ok "Redact on: Copy report keeps only the maker's half (enx02005eXXXXXX)" || bad "Redact on: Copy report: $(grep '^clipboard-note' "$X2L" | head -2)"
[ -n "$X2S" ] && grep -qF "most of the enx02005eXXXXXX interrupts" "$X2S" && ! grep -qF "123456" "$X2S" \
    && ok "Redact on: the saved summary keeps only the maker's half" || bad "Redact on: the saved summary: $(grep -F Interrupts "$X2S" 2>/dev/null | head -2)"
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\nRedact Reports=0\nRedact Reports Default=3\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
x2run x2off
grep -qF "clipboard-note: Interrupts: core 0 also handled most of the enx02005e123456 interrupts" "$X2L" \
    && ok "Redact off: Copy report has the device's full name (the user decides)" || bad "Redact off: Copy report: $(grep '^clipboard-note' "$X2L" | head -2)"
[ -n "$X2S" ] && grep -qF "most of the enx02005e123456 interrupts" "$X2S" \
    && ok "Redact off: the saved summary has the full name" || bad "Redact off: the saved summary: $(grep -F Interrupts "$X2S" 2>/dev/null | head -2)"
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
