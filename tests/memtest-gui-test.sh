#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/memtest-gui-test.sh - the Memory Test tab (SRS 4.0) under Xvfb on a private bus, on a made-up PC only: 4 CPUs (2 cores x 2
# threads), a made-up kernel log, a made-up MemAvailable file, and every run on a 32 MB area (SRS_TEST_MEMTEST_MB through
# tests/memtest-lib.sh: mt_run exports SRS_TESTING=1 and the size and checks them before each window or command line starts).
# A run is a few seconds (a 2 s wait for late errors: a made-up check_interval); the holds are 60 s but always ended by Stop,
# a signal or a kill. Never a real-size memory test.
#   - tab-opens: "Memory Test" right after "CO Search"; the four boxes; the made-up cores; EDAC not present, DIMM temperature "-"
#   - dropdown: the 5 built-ins, "Extreme, until Stop", a user .srsmt, a recent TM5 file (SRSDEF.ini [Memory Test]); Standard chosen
#   - import-sheet: a TestMem5 file's sheet (approximated / Mapped as-is / Not used / skipped); [Use it] selects it and
#     SRSDEF.ini [Memory Test] lists it first
#   - run-counts: a fault run (a stuck bit 46) fills the per-cell counts, equal to the command line's; Details: the error table,
#     the bit chart with lane 46 darkest; the verdict FAIL; red AND orange reasons both shown
#   - stop: Stop during a refresh hold says "Stopping..." with the honest worst case, then the rows are kept and the record
#     says stopped (no crash banner on reopen); SIGTERM during the hold: SRS ends in under 3 s, the record says stopped, no
#     engine is left
#   - crash-banner: a record from another boot: "probably a crash" and the Curve Optimizer caveat; Resume asks, then goes on and
#     the crashed cell stays red; the records that are never resumed: damaged (a plain reason, Discard), another PC's
#     (untouched, byte for byte), a run going in another window (greyed Start)
#   - safety-net: MemAvailable drops: "Area reduced from" in the log and the Memory box
#   - gates: a held core-cycler.lock greys Start naming the Core Cycler; while Memory Test runs the other pages' Start / Run are
#     greyed naming Memory Test; another SRS's benchmark (bench.lock) is ASKED about once (No: nothing starts; Yes: it runs);
#     a benchmark running in this window refuses; 7 warnings at once are all shown and listed in the one confirmation
#   - guide, width (<= 1600 px at its smallest), no GLib / GTK CRITICAL or WARNING (srs_glib_check)
#
#   tests/memtest-gui-test.sh SRS-GUI [SYSREPORT-SEARCH]
#
# SAFETY: no real-size run (mt_run refuses without SRS_TESTING=1 and a made-up size 16..64 MB), throw-away HOME, XDG and runtime
# folders and TMPDIR, Xvfb on its own display, a private bus. Every process this script starts is reaped and killed only by its
# recorded PID.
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
. "$HERE/memtest-lib.sh"
DFLSIG=$HERE/dflsig   # dflsig LIST cmd...: LIST back to default for cmd only, the command takes the process's place (exec)
FIX=$HERE/memtest_fixtures
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsmtg.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID= CPID= HPID= BPID=
cleanup() {
    local p
    for p in "$GPID" "$CPID" "$HPID" "$BPID"; do [ -n "$p" ] && kill -9 "$p" 2>/dev/null; done
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${CPID:-} ${HPID:-} ${BPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export TMPDIR=$TMP/tmp XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs/memtest" "$XDG_STATE_HOME/srs" "$XDG_CACHE_HOME/srs" "$XDG_RUNTIME_DIR" "$TMPDIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
ST=$XDG_STATE_HOME/srs
REC=$ST/memtest-run.json
INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini
mkroot() {   # mkroot DIR: 4 CPUs, 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3), a machine id, check_interval 2
    local r=$1 i c
    for i in 0 1 2 3; do
        c=$r/sys/devices/system/cpu/cpu$i
        mkdir -p "$c/topology"
        echo $((i % 2)) >|"$c/topology/core_id"; echo 0 >|"$c/topology/physical_package_id"; echo 0 >|"$c/topology/die_id"
        echo "$((i % 2)),$((i % 2 + 2))" >|"$c/topology/thread_siblings_list"
    done
    mkdir -p "$r/etc" "$r/sys/devices/system/machinecheck/machinecheck0"
    echo "0123456789abcdef0123456789abcdef" >|"$r/etc/machine-id"
    echo 2 >|"$r/sys/devices/system/machinecheck/machinecheck0/check_interval"
}
R=$TMP/sysfs; mkroot "$R"
: >|"$TMP/kmsg"; echo 8388608 >|"$TMP/memavail"
export SRS_TEST_SYSFS_ROOT=$R SRS_TEST_CYCLER_KMSG=$TMP/kmsg SRS_TEST_MEMTEST_MEMAVAIL=$TMP/memavail SRS_TEST_BENCH_LOCK=$TMP/bench.lock
mt_run true || { echo "ABORT: test mode is not set up"; exit 2; }   # exports SRS_TESTING=1 and the 32 MB size, and asserts them

cat >|"$TMP/mini.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=CLI mini
Cycles=1
Time=1
Workers=0
Sequence=0,1

[Step0]
Test=random
Time=1
Seed=0x1234

[Step1]
Test=march
Time=1
P
cat >|"$TMP/hold.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=CLI hold
Cycles=1
Time=100
Workers=2
Sequence=0,1

[Step0]
Test=fade
Time=100
Wait=60

[Step1]
Test=random
Time=1
Seed=0x4321
P
cat >|"$TMP/shrink.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=GUI shrink
Cycles=1
Time=100
Workers=4
Sequence=0,1

[Step0]
Test=fade
Time=100
Wait=60

[Step1]
Test=random
Time=1
P
cat >|"$TMP/warn.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=Warnings
Cycles=1
Workers=8
Sequence=0,1
Bogus=1

[Step0]
Test=random
Time=1

[Step1]
Test=hammer
P
cat >|"$XDG_CONFIG_HOME/srs/memtest/MyMini.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=My own mini
Description=made by the test
Cycles=1
Sequence=0

[Step0]
Test=random
P
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n[Memory Test]\nRecent TM5 1=%s\n' "$FIX/tm5-quirks.cfg" >|"$INI"

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1200x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"

# start TAG [VAR=VALUE ...]: the window in the background with the script $TMP/script-TAG; waits until the tab's script runs.
# LIMITL=KB in the environment of this call lowers the lock limit of that window only.
start() {
    local tag=$1; shift
    local pre=()
    rm -f "$TMP/gui-$tag.log"
    mt_run true || { bad "$tag: test mode lost (nothing started)"; exit 99; }   # (M11: before every window)
    [ -n "${LIMITL:-}" ] && pre=(sh -c 'ulimit -l '"$LIMITL"'; exec "$@"' sh)
    "$DFLSIG" INT,HUP,TERM "${pre[@]}" env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d "$@" "SRS_TEST_MEMTEST_SCRIPT=$TMP/script-$tag" "SRS_TEST_MEMTEST_LOG=$TMP/gui-$tag.log" \
        timeout 90 "$GUI" --gui-new --gui-open=memory-test >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    for i in $(seq 1 120); do [ -s "$TMP/gui-$tag.log" ] && return 0; kill -0 "$GPID" 2>/dev/null || break; sleep 0.25; done
    bad "$tag: the Memory Test tab never ran its script (no tab, or the window ended)"
    kill -9 "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
    tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'
    echo "SOME FAILED"; exit 1
}
finish() {   # finish TAG: wait for the window to end by itself (the script's quit), not by a signal
    local tag=$1
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    [ $GRC -lt 128 ] && [ $GRC != 124 ] || bad "$tag: the window ended by a signal or the time limit (exit $GRC)"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
gui() { start "$@"; finish "$1"; }
srs_pid() { pgrep -P "$GPID" | head -1; }   # the window's own process (GPID is the timeout around it)
dmp() { awk -v n="$2" '/^> dump$/{k++} k==n' "$1"; }   # the n-th dump (and the lines after it up to the next dump)
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -50; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -50; } || ok "$3"; }
width_ok() {   # FILE WHAT
    local w; w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$1" | tail -1)
    [ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "$2: the window is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "$2: window width '$w'"
}
rec_state() { sed -n 's/.*"state":"\([a-z]*\)".*/\1/p' "$REC" 2>/dev/null | head -1; }
clear_rec() { rm -f "$REC" "$REC.new"; }
waitlog() {   # waitlog FILE TEXT SECONDS
    local i; for ((i = 0; i < $3 * 5; i++)); do grep -q -- "$2" "$1" 2>/dev/null && return 0; sleep 0.2; done; return 1
}
cli() { mt_run env "$@" </dev/null 2>&1; }   # cli VAR=VALUE... PROGRAM args: a command line run, in test mode


# ---- fix round 1: the window closed during a run and during a Stop, Skip the wait, Start over keeps the record when refused,
# ---- Save report follows Redact, the whole verdict is shown. (MTG_ONLY=fix1 runs only these.)
echo "== close-window mid-run (the leave guard answers Stop): the window ends, the record says stopped, no engine is left"
clear_rec
printf '%s\n' "wait-hold 20" dump "pause 300" close-window "pause 30000" >|"$TMP/script-closerun"
start closerun SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt" SRS_TEST_LEAVE_ANSWER=stop
waitlog "$TMP/gui-closerun.log" "^end dump" 25 || bad "closerun: the hold never started"
EP=$(sed -n 's/^running: .* engine-pid=\([0-9]*\)$/\1/p' "$TMP/gui-closerun.log" | head -1)
finish closerun
[ "$GRC" = 0 ] && ok "SRS ended normally (exit 0) after the window was closed during the run" || bad "exit status $GRC"
has "$TMP/gui-closerun.out" "leave guard" "  ... the leave guard asked"
[ "$(rec_state)" = stopped ] && ok "  ... the record says stopped" || bad "  ... the record: $(head -c 300 "$REC" 2>/dev/null)"
[ -n "$EP" ] && ! kill -0 "$EP" 2>/dev/null && ok "  ... no engine is left" || bad "  ... engine '$EP' alive"
echo "== close-window while a Stop is under way: the finishing Stop never touches the gone window"
clear_rec
printf '%s\n' "wait-hold 20" "pause 300" "press stop" close-window "pause 30000" >|"$TMP/script-closestop"
start closestop SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt"
finish closestop
[ "$GRC" = 0 ] && ok "SRS ended normally (exit 0)" || bad "exit status $GRC"
has "$TMP/gui-closestop.log" "close-window: sent" "  ... the window was closed right after Stop"
[ "$(rec_state)" = stopped ] && ok "  ... the record says stopped" || bad "  ... the record: $(head -c 300 "$REC" 2>/dev/null)"

echo "== skip: Skip the wait ends a long wait for late errors; the result is orange, never green"
R2=$TMP/sysfs2; mkroot "$R2"; echo 60 >|"$R2/sys/devices/system/machinecheck/machinecheck0/check_interval"
clear_rec
printf '%s\n' "wait-running 15" "wait-late 20" dump "press skip" "wait-idle 15" dump quit >|"$TMP/script-skip"
gui skip SRS_TEST_SYSFS_ROOT="$R2" SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/mini.srsmt"
L=$TMP/gui-skip.log
dmp "$L" 1 >"$TMP/k1"; dmp "$L" 2 >"$TMP/k2"
has "$TMP/k1" "skip=1" "during the late-error wait Skip the wait can be pressed"
has "$TMP/k1" "Waiting for late errors: " "  ... and the Status box says it waits"
has "$L" "wait-idle 15: yes" "  ... Skip ends the 60 s wait at once"
has "$TMP/k2" "skip=0" "after the run Skip is greyed again"
has "$TMP/k2" "verdict-color: orange" "the verdict is orange"
hasnt "$TMP/k2" "verdict: Verdict: PASS" "  ... never PASS"
has "$TMP/k2" "late-error wait skipped (errors the kernel logs later are not counted)" "  ... with the reason shown"

echo "== start-over: a refused start keeps the interrupted run's record; an accepted one replaces it"
clear_rec
printf '%s\n' "wait-hold 20" dump "pause 60000" >|"$TMP/script-so1"
start so1 SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt"
waitlog "$TMP/gui-so1.log" "^end dump" 25 || bad "so1: the hold never started"
EP=$(sed -n 's/^running: .* engine-pid=\([0-9]*\)$/\1/p' "$TMP/gui-so1.log" | head -1)
kill -9 "$(srs_pid)" "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
for i in $(seq 1 50); do [ -n "$EP" ] && kill -0 "$EP" 2>/dev/null || break; sleep 0.1; done
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-0000-0000-0000-000000000000"/' "$REC"
cp "$REC" "$TMP/rec.so"
rm -f "$TMP/ready"
python3 -I -c 'import fcntl,sys,time; f=open(sys.argv[1],"a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2],"w").close(); time.sleep(120)' "$ST/core-cycler.lock" "$TMP/ready" & HPID=$!
for i in $(seq 1 50); do [ -e "$TMP/ready" ] && break; sleep 0.1; done
printf '%s\n' dump force-over dump quit >|"$TMP/script-so2"
gui so2 SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-so2.log" 2 >"$TMP/so2"
has "$TMP/so2" "Not started - " "Start over refused (a Core Cycler run is going): not started, with the reason"
cmp -s "$REC" "$TMP/rec.so" && ok "  ... and the interrupted run's record is still there, byte for byte" || bad "  ... the record changed"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
printf '%s\n' dump "select My own mini" "press start-over" "wait-running 15" "wait-idle 40" dump quit >|"$TMP/script-so3"
gui so3 SRS_TEST_CONFIRM_ANSWER=yes SRS_TEST_MEMTEST_NOLOCK=1
dmp "$TMP/gui-so3.log" 2 >"$TMP/so3"
grep -q "wait-idle 40: yes" "$TMP/gui-so3.log" && ok "an accepted Start over runs and ends" || bad "start over: $(grep wait- "$TMP/gui-so3.log")"
has "$TMP/so3" "banner: hidden" "  ... the banner is gone"
[ "$(rec_state)" = done ] && ok "  ... and the record is the new run's (done)" || bad "  ... record: $(head -c 300 "$REC" 2>/dev/null)"
clear_rec

echo "== redact: Save report follows Options > Redact (a hostname-like string in the report is masked)"
HN=$(uname -n)
sed "s/^Name=CLI mini/Name=host-$HN-end/" "$TMP/mini.srsmt" >|"$TMP/hostmini.srsmt"
if [ -n "$SRS" ]; then
    clear_rec
    out=$(cli "$SRS" memtest --profile "$TMP/hostmini.srsmt" --yes)
    grep -qF "$HN" <<<"$out" && ok "control: the command line's report does carry the string ($HN is in the profile name)" || bad "control: the string is not in the report"
fi
clear_rec
rm -f "$XDG_CACHE_HOME"/srs/memtest-*.txt
printf '%s\n' "wait-running 15" "wait-idle 40" "press save" dump quit >|"$TMP/script-redact"
gui redact SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hostmini.srsmt"
f=$(ls "$XDG_CACHE_HOME"/srs/memtest-*.txt 2>/dev/null | head -1)
[ -n "$f" ] && grep -q "^Profile" "$f" && ok "Save report wrote the report ($(basename "$f"))" || bad "no saved report"
[ -n "$f" ] && ! grep -qF "$HN" "$f" && ok "  ... the hostname-like string is not in it (masked)" || bad "  ... the saved report carries the unmasked string"
clear_rec
rm -f "$XDG_CACHE_HOME"/srs/memtest-*.txt
echo "== fix round 2: Save report fails closed without the window's hook, and never changes the Redact global"
for mode in hook nohook; do
    clear_rec; rm -f "$XDG_CACHE_HOME"/srs/memtest-*.txt
    printf '%s\n' "wait-running 15" "wait-idle 40" "set-redact 1" "press save" dump quit >|"$TMP/script-r2$mode"
    if [ $mode = nohook ]; then gui r2$mode SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hostmini.srsmt" SRS_TEST_MEMTEST_NOREDACTHOOK=1
    else gui r2$mode SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hostmini.srsmt"; fi
    f=$(ls "$XDG_CACHE_HOME"/srs/memtest-*.txt 2>/dev/null | head -1)
    [ -n "$f" ] && grep -q "^Profile" "$f" && ! grep -qF "$HN" "$f" && ok "$mode: the saved report is masked" || bad "$mode: saved report '$f' carries the string"
    has "$TMP/gui-r2$mode.log" "srs-redact: 1" "$mode: the Redact global is as it was after Save report (1, not reset to 0)"
done
clear_rec; rm -f "$XDG_CACHE_HOME"/srs/memtest-*.txt
printf '%s\n' "wait-running 15" "wait-idle 40" "press save" dump quit >|"$TMP/script-maskfail"
gui maskfail SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hostmini.srsmt" SRS_TEST_MEMTEST_MASKFAIL=1
ls "$XDG_CACHE_HOME"/srs/memtest-*.txt >/dev/null 2>&1 && bad "masking failed but a report was saved" || ok "masking fails: no report file is written"
has "$TMP/gui-maskfail.log" "Could not mask the report, so it was not saved." "  ... and the window says so"
clear_rec; rm -f "$XDG_CACHE_HOME"/srs/memtest-*.txt
[ "${MTG_ONLY:-}" = fix1 ] && { [ $fail = 0 ] && echo "memtest-gui-test (fix1): ALL OK" || echo "memtest-gui-test (fix1): SOME FAILED"; exit $fail; }

echo "== tab-opens: the tab, the four boxes, the made-up cores"
printf '%s\n' dump options\ open dump quit >|"$TMP/script-open"
gui open
L=$TMP/gui-open.log
dmp "$L" 1 >"$TMP/o1"
has "$TMP/o1" "tab: Memory Test" "the tab is called Memory Test"
has "$TMP/o1" "before: CO Search" "  ... right after the CO Search (tab 5, contract section 3)"
has "$TMP/o1" "in view: 1" "  ... and --gui-open=memory-test shows it"
has "$TMP/o1" "boxes: Processor | Memory | Tests | Status" "the four boxes: Processor, Memory, Tests, Status"
has "$TMP/o1" "2 cores, 4 threads" "the Processor box names the made-up cores"
has "$TMP/o1" "EDAC: not present" "the Memory box: EDAC not present (no ECC memory on the made-up PC)"
has "$TMP/o1" "DIMM temperature: -" "  ... and '-' for the DIMM temperatures (no sensors)"
has "$TMP/o1" "buttons: start=1 stop=0 copy=0 save=0 combo=1 open=1 info=1" "idle: Start, the drop-down and Open can be used; Stop, Copy and Save are greyed"
has "$TMP/o1" "options: memory=Auto cycles=off cycles-value=1 stop-first=0 leave-one=0 expanded=0" "More options: collapsed, Auto memory, Stop at first error off, Leave one thread off"
has "$TMP/o1" "status: Not run yet." "nothing runs by itself: 'Not run yet'"
grep -q "^cell 0: " "$TMP/o1" && ok "the Tests box shows one cell per step of the profile ($(grep -c '^cell ' "$TMP/o1"))" || bad "no cells"
has "$TMP/o1" "Sequence: " "the sequence line"
width_ok "$TMP/o1" "idle"
dmp "$L" 2 >"$TMP/o2"
has "$TMP/o2" "expanded=1" "More options opens"
tw=$(sed -n 's/^tab width: smallest \([0-9]*\), natural [0-9]*$/\1/p' "$TMP/o1" | tail -1)
[ -n "$tw" ] && [ "$tw" -le 1000 ] && ok "  ... the tab itself needs only $tw pixels (it does not set the window's width)" || bad "  ... the tab's smallest width '$tw'"

echo "== dropdown: built-ins, Extreme until Stop, my own profile, a recent TM5 file; Standard chosen"
dmp "$L" 1 | grep '^profile-list:' >"$TMP/dl"
for w in "Quick (SRS)" "Light (SRS)" "Standard (SRS)" "Heavy (SRS)" "Extreme (SRS)" "Extreme, until Stop" "My own mini (my profile)" "tm5-quirks.cfg (TM5)" "Open TM5 profile..." "Open SRS profile..."; do
    has "$TMP/dl" "$w" "the drop-down lists '$w'"
done
has "$TMP/o1" "profile-choice: Standard (SRS)" "Standard is chosen"

echo "== import-sheet: a TestMem5 file"
printf '%s\n' "import $FIX/tm5-quirks.cfg" import-text "import-press use" dump quit >|"$TMP/script-imp"
cp "$INI" "$TMP/ini.before"
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n' >|"$INI"   # no recent file yet
gui imp
L=$TMP/gui-imp.log
sed -n '/^import-text:/,/^import-text end/p' "$L" >"$TMP/sheet"
for w in "approximated" "Mapped as-is:" "Not used:" "skipped"; do has "$TMP/sheet" "$w" "the sheet has '$w'"; done
has "$L" "import: sheet open" "the sheet is a dialog of its own"
has "$L" "import-press use: done" "[Use it] pressed"
dmp "$L" 1 >"$TMP/i4"
has "$TMP/i4" "profile-choice: tm5-quirks.cfg (TM5)" "[Use it] selects the file"
has "$TMP/i4" "import-sheet: none" "  ... and closes the sheet"
sed -n '/^\[Memory Test\]/,/^\[/p' "$INI" >"$TMP/ini.mt"
has "$TMP/ini.mt" "Recent TM5 1=$FIX/tm5-quirks.cfg" "SRSDEF.ini [Memory Test] lists it first"
has "$TMP/ini.mt" "Profile=$FIX/tm5-quirks.cfg" "  ... and keeps it as the profile"
printf '%s\n' "import $FIX/tm5-quirks.cfg" "import-press cancel" dump quit >|"$TMP/script-impc"
gui impc
has "$TMP/gui-impc.log" "import-sheet: none" "[Cancel] closes the sheet"
cp "$TMP/ini.before" "$INI"

echo "== run-counts: a stuck bit 46 - per-cell counts equal the command line's; Details; the verdict; red and orange reasons"
if [ -n "$SRS" ]; then
    clear_rec
    cliout=$(cli SRS_TEST_MEMTEST_FAULT=stuck:1000:46:0 "$SRS" memtest --profile "$TMP/mini.srsmt" --yes); clirc=$?
    awk '/^Steps/{s=1} s && $1 ~ /^[0-9]+$/ && $0 ~ /FAIL/ { for (i = 1; i <= NF; i++) if ($i == "FAIL") { print $1 ":" $(i+1); break } }' <<<"$cliout" | tr '\n' ' ' >"$TMP/cli.cells"
    clitotal=$(sed -n 's/^  Errors  *\([0-9][0-9]*\)$/\1/p' <<<"$cliout" | head -1)
    [ "$clirc" = 1 ] && [ -n "$clitotal" ] && ok "the command line: exit 1, $clitotal errors, cells $(cat "$TMP/cli.cells")" || bad "the command line run: rc $clirc total '$clitotal': $cliout"
else
    clitotal= ; : >|"$TMP/cli.cells"; bad "no SYSREPORT-SEARCH given: the counts cannot be compared with the command line"
fi
clear_rec
printf '%s\n' "wait-running 15" "wait-idle 40" "details open" "pause 500" dump quit >|"$TMP/script-fault"
gui fault SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/mini.srsmt" SRS_TEST_MEMTEST_FAULT=stuck:1000:46:0 SRS_TEST_MEMTEST_NOLOCK=1
L=$TMP/gui-fault.log
has "$L" "wait-idle 40: yes" "the run ended by itself"
dmp "$L" 1 >"$TMP/f"
grep '^cell ' "$TMP/f" | sed -n 's/^cell \([0-9]*\): .*state=red errors=\([0-9]*\)$/\1 \2/p' | awk '{ printf "%d:%d ", $1 + 1, $2 }' >"$TMP/gui.cells"
[ -s "$TMP/gui.cells" ] && [ "$(cat "$TMP/gui.cells")" = "$(cat "$TMP/cli.cells")" ] && ok "the red cells' counts equal the command line's ($(cat "$TMP/gui.cells"))" || bad "cells: window '$(cat "$TMP/gui.cells")', command line '$(cat "$TMP/cli.cells")'"
tot=$(sed -n 's/^status-box: .*Errors: \([0-9]*\)|.*/\1/p' "$TMP/f")
[ -n "$clitotal" ] && [ "$tot" = "$clitotal" ] && ok "the Status box's Errors ($tot) equals the command line's" || bad "Errors: window '$tot', command line '$clitotal'"
has "$TMP/f" "Cycle: 1 of 1" "the Status box: Cycle 1 of 1"
grep -q "^log: .* [1-9][0-9]* error lines" "$TMP/f" && ok "the log shows the error lines ($(grep '^log: ' "$TMP/f"))" || bad "log: $(grep '^log: ' "$TMP/f")"
has "$TMP/f" "details: open" "Details opens"
has "$TMP/f" "error-table: $clitotal rows; columns: [#] [Cycle] [Step] [Test] [Worker] [CPU] [Offset] [Address] [Read] [Expected] [XOR] [Bits] [Kind] [Seen before]" "Details: the error table, one row per error, the 8.1 columns"
has "$TMP/f" "bit-chart: cells=64 darkest=46 " "the bit chart: 64 cells, lane 46 darkest"
has "$TMP/f" "verdict: Verdict: FAIL - " "the verdict: FAIL - ..."
has "$TMP/f" "verdict-color: red" "  ... in red"
has "$TMP/f" "reasons: - " "an orange reason is shown under the red verdict"
has "$TMP/f" "not fully locked" "  ... the lock reason (this run could not lock its area)"
has "$TMP/f" "hints: " "the plain-English hint follows the FAIL"
has "$TMP/f" "buttons: start=1 stop=0 copy=1 save=1" "after the run: Start again, Copy and Save report can be used"
width_ok "$TMP/f" "after the FAIL verdict"

echo "== stop: Stop during a refresh hold; the window keeps answering; the record says stopped"
clear_rec
printf '%s\n' "wait-hold 20" "pause 1000" "press stop" dump "wait-idle 20" dump quit >|"$TMP/script-stop"
gui stop SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt"
L=$TMP/gui-stop.log
has "$L" "press stop: pressed" "Stop pressed during the hold"
has "$L" "after stop: Stopping..." "right after Stop the tab says Stopping..."
has "$L" "at most about 6.5 s" "  ... with the honest worst case (usually 1 to 3 s, at most about 6.5 s)"
grep -q "wait-idle 20: yes" "$L" && ok "the run ended after Stop (the window answered meanwhile)" || bad "the run did not end after Stop"
dmp "$L" 2 >"$TMP/s5"
has "$TMP/s5" "cell 0: num=0 test=Refresh hold" "the rows are kept: the hold's cell is still there"
has "$TMP/s5" "stop=0" "  ... Stop greyed again"
hasnt "$TMP/s5" "verdict: Verdict: PASS" "  ... and no PASS for a stopped run"
[ "$(rec_state)" = stopped ] && ok "the run record says stopped" || bad "the run record: $(head -c 300 "$REC" 2>/dev/null)"
printf '%s\n' dump quit >|"$TMP/script-reopen"
gui reopen
dmp "$TMP/gui-reopen.log" 1 >"$TMP/r1"
has "$TMP/r1" "banner: hidden" "opened again: no crash banner (a stopped run is not a crash)"
has "$TMP/r1" "cell 0: num=0 test=Refresh hold" "  ... and the stopped run's rows are shown"

echo "== sigterm-in-hold: SIGTERM during a 60 s hold"
clear_rec
printf '%s\n' "wait-hold 20" dump "pause 60000" >|"$TMP/script-sigterm"
start sigterm SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt"
waitlog "$TMP/gui-sigterm.log" "^end dump" 25 || bad "sigterm: the hold never started"
EP=$(sed -n 's/^running: .* engine-pid=\([0-9]*\)$/\1/p' "$TMP/gui-sigterm.log" | head -1)
[ "$(rec_state)" = running ] && [ -n "$EP" ] && [ "$EP" != 0 ] && ok "SIGTERM sent during the hold (the record said running; engine $EP)" || bad "no hold: record '$(rec_state)', engine '$EP'"
SP=$(srs_pid)
t0=$(date +%s.%N)
kill -TERM "$SP"
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
t1=$(date +%s.%N)
awk -v a="$t0" -v b="$t1" 'BEGIN{exit !(b-a < 3)}' && ok "SRS ended within 3 s ($(awk -v a="$t0" -v b="$t1" 'BEGIN{printf "%.1f", b-a}') s)" || bad "SRS took $(awk -v a="$t0" -v b="$t1" 'BEGIN{printf "%.1f", b-a}') s to end"
[ "$GRC" = 143 ] && ok "  ... by the signal (exit 143), as the Core Cycler does" || bad "  ... exit status $GRC"
srs_glib_check "$TMP/gui-sigterm.out" "sigterm" || fail=1
[ "$(rec_state)" = stopped ] && ok "  ... the run record says stopped (not 'running': that would read as a crash)" || bad "  ... the run record: $(head -c 300 "$REC" 2>/dev/null)"
[ -n "$EP" ] && ! kill -0 "$EP" 2>/dev/null && ok "  ... no engine process is left" || bad "  ... the engine $EP is still alive"
printf '%s\n' dump quit >|"$TMP/script-sigreopen"
gui sigreopen
has "$TMP/gui-sigreopen.log" "banner: hidden" "opened again after the signal: no crash banner"

echo "== crash-banner: a record from another boot, Resume"
clear_rec
printf '%s\n' "wait-hold 20" dump "pause 60000" >|"$TMP/script-kill"
start kill SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt"
waitlog "$TMP/gui-kill.log" "^end dump" 25 || bad "kill: the hold never started"
EP=$(sed -n 's/^running: .* engine-pid=\([0-9]*\)$/\1/p' "$TMP/gui-kill.log" | head -1)
SP=$(srs_pid)
kill -9 "$SP" "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
for i in $(seq 1 50); do [ -n "$EP" ] && kill -0 "$EP" 2>/dev/null || break; sleep 0.1; done
[ -n "$EP" ] && kill -0 "$EP" 2>/dev/null && { bad "the engine outlived SRS"; kill -9 "$EP" 2>/dev/null; }
[ "$(rec_state)" = running ] && ok "SRS killed during the hold: the record still says running" || bad "record after kill -9: $(head -c 300 "$REC" 2>/dev/null)"
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-0000-0000-0000-000000000000"/' "$REC"
cp "$REC" "$TMP/rec.crash"
printf '%s\n' dump "press resume" "pause 500" dump quit >|"$TMP/script-crashno"
gui crashno SRS_TEST_CONFIRM_ANSWER=no
dmp "$TMP/gui-crashno.log" 1 >"$TMP/c1"
has "$TMP/c1" "banner: shown" "the tab opens with the banner"
has "$TMP/c1" "probably a crash" "  ... it says 'probably a crash'"
has "$TMP/c1" "Curve Optimizer" "  ... and names the CPU settings too (Curve Optimizer)"
has "$TMP/c1" "banner-buttons: resume=shown start-over=shown dismiss=shown discard=hidden" "  ... with Resume, Start over and Dismiss"
has "$TMP/c1" "cell 0: num=0 test=Refresh hold state=red" "the crashed step's cell is red"
has "$TMP/gui-crashno.out" "SRS-TEST: confirm: Resume the memory test?" "Resume asks first"
has "$TMP/gui-crashno.out" "-> no" "  ... answered No"
dmp "$TMP/gui-crashno.log" 2 >"$TMP/c3"
has "$TMP/c3" "mine=0" "  ... nothing started on No"
cmp -s "$REC" "$TMP/rec.crash" && ok "  ... and the record is untouched" || bad "  ... the record changed"
printf '%s\n' "press resume" "pause 500" "wait-idle 40" dump quit >|"$TMP/script-resume"
gui resume SRS_TEST_CONFIRM_ANSWER=yes SRS_TEST_MEMTEST_WATCHDOG=20
L=$TMP/gui-resume.log
has "$L" "press resume: pressed" "Resume pressed"
grep -q "wait-idle 40: yes" "$L" && ok "Resume went on and the run ended" || bad "the resumed run did not end: $(grep wait-idle "$L")"
dmp "$L" 1 >"$TMP/rs"
has "$TMP/rs" "cell 0: num=0 test=Refresh hold state=red" "the crashed cell stays red"
has "$TMP/rs" "cell 1: num=1 test=Random data state=green" "  ... and the next step ran (green)"
grep -q "^verdict: Verdict: FAIL" "$TMP/rs" && ok "the verdict is FAIL (a crash during a step is never green)" || bad "verdict: $(grep '^verdict:' "$TMP/rs")"

echo "== records never resumed: damaged (Discard), another PC's (untouched), another window's (greyed)"
clear_rec
printf '{"srs_memtest":1,"state":"running"' >|"$REC"
printf '%s\n' dump "press resume" "press start-over" "force-start" dump "press discard" dump quit >|"$TMP/script-damaged"
gui damaged SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-damaged.log" 1 >"$TMP/d1"
has "$TMP/d1" "banner: shown" "a damaged record: the banner shows"
has "$TMP/d1" "damaged" "  ... with the plain reason (it is damaged)"
has "$TMP/d1" "banner-buttons: resume=hidden start-over=hidden dismiss=shown discard=shown" "  ... Discard offered, no Resume, no Start over"
has "$TMP/gui-damaged.log" "press resume: hidden" "Resume cannot be pressed on a damaged record"
dmp "$TMP/gui-damaged.log" 2 >"$TMP/d4"
has "$TMP/d4" "Not started - " "Start on a damaged record: not started, with the reason"
has "$TMP/d4" "mine=0" "  ... nothing runs"
[ ! -e "$REC" ] && ok "Discard removed the damaged record (after asking)" || bad "the record is still there"
dmp "$TMP/gui-damaged.log" 3 >"$TMP/d7"
has "$TMP/d7" "banner: hidden" "  ... and the banner is gone"
clear_rec
cli SRS_TEST_MEMTEST_NOLOCK=1 "$SRS" memtest --profile "$TMP/mini.srsmt" --yes >/dev/null
sed -i 's/"machine":[0-9]*/"machine":1234567/' "$REC"
cp "$REC" "$TMP/foreign.json"
printf '%s\n' dump "press resume" "press discard" "press start-over" "force-start" dump quit >|"$TMP/script-foreign"
gui foreign SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-foreign.log" 1 >"$TMP/g1"
has "$TMP/g1" "another PC or user" "another PC's record: the plain reason is shown"
has "$TMP/g1" "banner-buttons: resume=hidden start-over=hidden dismiss=shown discard=hidden" "  ... no button that could touch it"
has "$TMP/g1" "verdict: -" "  ... and it is not shown as this PC's result"
dmp "$TMP/gui-foreign.log" 2 >"$TMP/g5"
has "$TMP/g5" "Not started - " "Start is refused"
cmp -s "$REC" "$TMP/foreign.json" && ok "  ... and the file is byte for byte as it was" || bad "  ... the foreign record changed"
clear_rec
mt_run true
"$DFLSIG" INT,HUP,TERM "$SRS" memtest --profile "$TMP/hold.srsmt" --yes </dev/null >"$TMP/live.out" 2>&1 & CPID=$!
waitlog "$TMP/live.out" "^Step 1 of 2" 15 || bad "live: the command line run did not reach its hold"
printf '%s\n' dump "press start" "force-start" dump quit >|"$TMP/script-live"
gui live SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-live.log" 1 >"$TMP/v1"
has "$TMP/v1" "A memory test is running in another SRS window." "a run going elsewhere: the banner says so"
has "$TMP/v1" "start=0" "  ... Start is greyed"
has "$TMP/v1" "start-tip: A memory test is running in another SRS window or terminal" "  ... with the reason"
has "$TMP/gui-live.log" "press start: greyed" "  ... and cannot be pressed"
dmp "$TMP/gui-live.log" 2 >"$TMP/v3"
has "$TMP/v3" "Not started - " "Start forced anyway: refused with the reason"
EP=$(pgrep -P "$CPID" | head -1)
kill -INT "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
[ -n "$EP" ] && for i in $(seq 1 50); do kill -0 "$EP" 2>/dev/null || break; sleep 0.1; done
clear_rec

echo "== safety-net: MemAvailable drops during the hold"
echo 8388608 >|"$TMP/memavail"
printf '%s\n' "wait-hold 20" dump "pause 3500" dump "press stop" "wait-idle 20" quit >|"$TMP/script-net"
start net SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/shrink.srsmt"
waitlog "$TMP/gui-net.log" "^end dump" 25 || bad "net: the hold never started"
echo 409600 >|"$TMP/memavail"; sleep 1.3; echo 8388608 >|"$TMP/memavail"
finish net
dmp "$TMP/gui-net.log" 2 >"$TMP/n2"
has "$TMP/n2" "Area reduced from" "the log says 'Area reduced from'"
grep '^memory: ' "$TMP/n2" | grep -q "Area reduced from" && ok "  ... and so does the Memory box" || bad "the Memory box: $(grep '^memory: ' "$TMP/n2")"
clear_rec

echo "== gates-in-window: a held Core Cycler lock, and Memory Test's own run"
rm -f "$TMP/ready"
python3 -I -c 'import fcntl,sys,time; f=open(sys.argv[1],"a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2],"w").close(); time.sleep(120)' "$ST/core-cycler.lock" "$TMP/ready" & HPID=$!
for i in $(seq 1 50); do [ -e "$TMP/ready" ] && break; sleep 0.1; done
printf '%s\n' dump "press start" "force-start" dump quit >|"$TMP/script-ccl"
gui ccl
dmp "$TMP/gui-ccl.log" 1 >"$TMP/k1"
has "$TMP/k1" "start=0" "a Core Cycler run in another window: Start is greyed"
has "$TMP/k1" "start-tip: A Core Cycler run is in progress" "  ... naming the Core Cycler"
dmp "$TMP/gui-ccl.log" 2 >"$TMP/k3"
has "$TMP/k3" "Core Cycler" "Start forced anyway: refused, naming the Core Cycler"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
printf '%s\n' "wait-hold 20" dump "press stop" "wait-idle 20" dump quit >|"$TMP/script-own"
gui own SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/hold.srsmt" SRS_OPEN=crypto
dmp "$TMP/gui-own.log" 1 >"$TMP/w2"
grep -qE "^others: [1-9][0-9]* start buttons, 0 can be pressed" "$TMP/w2" && ok "while Memory Test runs, every other page's Start / Run is greyed ($(grep '^others:' "$TMP/w2"))" || bad "others: $(grep -E '^(others|pressable):' "$TMP/w2" | tr '\n' ' ')"
has "$TMP/w2" "others-tip: Memory Test is running" "  ... with 'Memory Test is running' as the reason"
dmp "$TMP/gui-own.log" 2 >"$TMP/w4"
grep -qE "^others: [1-9][0-9]* start buttons, [1-9][0-9]* can be pressed" "$TMP/w4" && ok "after Stop the other pages can start again ($(grep '^others:' "$TMP/w4"))" || bad "after Stop: $(grep '^others:' "$TMP/w4")"
clear_rec

echo "== ask-bench: another SRS's benchmark (bench.lock) is asked about once"
sleep 120 & BPID=$!
echo "$BPID test-bench" >|"$SRS_TEST_BENCH_LOCK"
printf '%s\n' dump "press start" "pause 600" dump quit >|"$TMP/script-askno"
gui askno SRS_TEST_CONFIRM_ANSWER=no
n=$(grep -c "SRS-TEST: confirm: memtest-ask:" "$TMP/gui-askno.out")
[ "$n" = 1 ] && grep -q "SRS-TEST: confirm: memtest-ask: .*test-bench.* -> no" "$TMP/gui-askno.out" && ok "one question, naming the benchmark (test-bench)" || bad "questions: $n: $(grep 'SRS-TEST: confirm' "$TMP/gui-askno.out")"
dmp "$TMP/gui-askno.log" 2 >"$TMP/a3"
has "$TMP/a3" "Not started - " "answered No: not started"
has "$TMP/a3" "mine=0" "  ... nothing runs"
[ ! -e "$REC" ] && ok "  ... and no record was written" || bad "a record was written"
printf '%s\n' "select My own mini" "press start" "wait-running 15" "wait-idle 40" dump quit >|"$TMP/script-askyes"
gui askyes SRS_TEST_CONFIRM_ANSWER=yes SRS_TEST_MEMTEST_NOLOCK=1
n=$(grep -c "SRS-TEST: confirm: " "$TMP/gui-askyes.out")
grep -q "SRS-TEST: confirm: memtest-ask: .* -> yes" "$TMP/gui-askyes.out" && ok "answered Yes: the question was asked" || bad "no question: $(grep 'SRS-TEST' "$TMP/gui-askyes.out")"
grep -q "wait-idle 40: yes" "$TMP/gui-askyes.log" && grep -q "wait-running 15: yes" "$TMP/gui-askyes.log" && ok "  ... and the run started and ended" || bad "the run: $(grep -E 'wait-(running|idle)' "$TMP/gui-askyes.log")"
grep -q "^$BPID test-bench" "$SRS_TEST_BENCH_LOCK" && ok "  ... the other holder's bench.lock is put back" || bad "bench.lock: $(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)"
kill "$BPID" 2>/dev/null; wait "$BPID" 2>/dev/null; BPID=; rm -f "$SRS_TEST_BENCH_LOCK"
clear_rec

echo "== same-window-bench: a benchmark running in this window refuses Start"
printf '%s\n' "pause 1500" dump "force-start" dump quit >|"$TMP/script-sw"
gui sw SRS_TEST_BENCH_AUTO="crypto,4,1,0" SRS_OPEN=crypto SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-sw.log" 2 >"$TMP/z3"
grep -qi "Not started - .*benchmark.* is running" "$TMP/z3" && ok "Start refuses: $(grep '^status:' "$TMP/z3" | cut -c1-100)" || bad "same-window bench: $(grep '^status:' "$TMP/z3")"
has "$TMP/z3" "mine=0" "  ... nothing runs"
clear_rec

echo "== warnings: all of them shown, listed in the one confirmation (a made-up PC with 7 reasons)"
W=$TMP/rootw; cp -r "$R" "$W"
mkdir -p "$W/sys/class/power_supply/BAT0" "$W/sys/class/hwmon/hwmon0" "$W/proc/4242"
echo Battery >|"$W/sys/class/power_supply/BAT0/type"; echo Discharging >|"$W/sys/class/power_supply/BAT0/status"
echo spd5118 >|"$W/sys/class/hwmon/hwmon0/name"; echo 75000 >|"$W/sys/class/hwmon/hwmon0/temp1_input"
echo memtester >|"$W/proc/4242/comm"; printf 'Name:\tmemtester\nVmRSS:\t2000000 kB\n' >|"$W/proc/4242/status"
printf '%s\n' "select Warnings" "pause 800" dump "press start" "wait-running 15" "wait-idle 40" dump quit >|"$TMP/script-warn"
cp "$TMP/warn.srsmt" "$XDG_CONFIG_HOME/srs/memtest/warn.srsmt"
LIMITL=1024 gui warn SRS_TEST_SYSFS_ROOT="$W" SRS_TEST_CONFIRM_ANSWER=yes
dmp "$TMP/gui-warn.log" 1 >"$TMP/q2"
nw=$(sed -n 's/^warnings: \([0-9]*\)$/\1/p' "$TMP/q2")
[ "$nw" = 7 ] && ok "7 warnings shown (workers, lock limit, battery, DIMM temperature, programs, step, note)" || bad "warnings shown: '$nw' (want 7): $(grep '^warning ' "$TMP/q2" | cut -c1-70)"
n=$(grep -c "SRS-TEST: confirm: Start the memory test?" "$TMP/gui-warn.out")
[ "$n" = 1 ] && ok "one Start confirmation" || bad "confirmations: $n"
c=$(sed -n '/SRS-TEST: confirm: Start the memory test?/,/-> yes/p' "$TMP/gui-warn.out" | grep -o -E "memtester|battery|75 C|lock limit|clamp|not available|Bogus" | sort -u | wc -l)
[ "$c" -ge 5 ] && ok "  ... it lists them ($c of the distinct reasons spot-checked)" || bad "the confirmation lists too few ($c): $(sed -n '/SRS-TEST: confirm: Start the memory test?/,/-> yes/p' "$TMP/gui-warn.out" | cut -c1-150)"
rm -f "$XDG_CONFIG_HOME/srs/memtest/warn.srsmt"
clear_rec

echo "== Start over and Resume show the same warnings as a Start (a made-up PC on battery, with a memory-heavy program)"
cp "$TMP/rec.crash" "$REC"
printf '%s\n' dump "press start-over" "pause 500" dump quit >|"$TMP/script-sowarn"
gui sowarn SRS_TEST_SYSFS_ROOT="$W" SRS_TEST_CONFIRM_ANSWER=no
sed -n '/SRS-TEST: confirm: Start over?/,/-> no/p' "$TMP/gui-sowarn.out" >|"$TMP/sow"
c=$(grep -o -E "memtester|battery|can freeze" "$TMP/sow" | sort -u | wc -l)
[ "$c" = 3 ] && ok "Start over: the confirmation lists the warnings and the freeze warning" || bad "Start over confirmation ($c of 3): $(cut -c1-200 "$TMP/sow")"
cmp -s "$REC" "$TMP/rec.crash" && ok "  ... and on No the record is untouched" || bad "  ... the record changed"
printf '%s\n' dump "press resume" "pause 500" dump quit >|"$TMP/script-rswarn"
gui rswarn SRS_TEST_SYSFS_ROOT="$W" SRS_TEST_CONFIRM_ANSWER=no
sed -n '/SRS-TEST: confirm: Resume the memory test?/,/-> no/p' "$TMP/gui-rswarn.out" >|"$TMP/rsw"
c=$(grep -o -E "memtester|battery|can freeze" "$TMP/rsw" | sort -u | wc -l)
[ "$c" = 3 ] && ok "Resume: the confirmation lists the warnings and the freeze warning" || bad "Resume confirmation ($c of 3): $(cut -c1-200 "$TMP/rsw")"
cmp -s "$REC" "$TMP/rec.crash" && ok "  ... and on No the record is untouched" || bad "  ... the record changed"
clear_rec

echo "== guide: the Guide button opens the Section Reference entry memory-test"
printf '%s\n' "press guide" quit >|"$TMP/script-guide"
gui guide SRS_TEST_GUIDE_STANDIN=1
has "$TMP/gui-guide.out" "sections-tools--memory-test" "the Guide button asks for sections-tools--memory-test ($(grep 'SRS-TEST: guide' "$TMP/gui-guide.out"))"
printf '%s\n' dump quit >|"$TMP/script-guiderow"
gui guiderow
has "$TMP/gui-guiderow.log" "guide-row: top, next to Open TM5 profile" "the Guide button sits in the top row, next to Open TM5 profile (owner 2026-12-07)"

echo "== a copy of the report (redacted by the window's Copy) and Save report"
clear_rec
printf '%s\n' "wait-running 15" "wait-idle 40" "press copy" dump "press save" dump quit >|"$TMP/script-copy"
gui copy SRS_TEST_MEMTEST_AUTOSTART=1 SRS_TEST_MEMTEST_PROFILE="$TMP/mini.srsmt"
dmp "$TMP/gui-copy.log" 1 >"$TMP/y3"
grep -qE "^copied: [1-9][0-9]* bytes \(with the verdict\)" "$TMP/y3" && ok "Copy report copied the report ($(grep '^copied:' "$TMP/y3"))" || bad "Copy: $(grep -E '^(copied|clipboard):' "$TMP/y3")"
grep -qE "^clipboard: [1-9][0-9]* bytes \(the Memory Test report\)" "$TMP/y3" && ok "  ... it is on the clipboard (through the window's Copy)" || bad "  ... clipboard: $(grep '^clipboard:' "$TMP/y3")"
dmp "$TMP/gui-copy.log" 2 >"$TMP/y5"
has "$TMP/y5" "Report saved to " "Save report says where it saved"
ls "$XDG_CACHE_HOME"/srs/memtest-*.txt >/dev/null 2>&1 && ok "  ... a report file in ~/.cache/srs" || bad "no report file"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "memtest-gui-test: ALL OK" || echo "memtest-gui-test: SOME FAILED"
exit $fail
