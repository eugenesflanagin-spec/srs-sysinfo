#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/co-search-gui-test.sh - the CO Search tab (4.0 chain A, Task 13) under Xvfb on a private bus, against srs-burnerd's TEST
# build on the made-up ryzen_smu driver (tests/fake_sysfs.c, preloaded into the service only): a Ryzen 7 7800X3D-like PC (8 cores x
# 2 threads, one CCD, every core at CO -10), 1 s per load (SRS_TEST_CYCLER_SECS), the Integer load only (SRS_TEST_CO_LOADS=int),
# the service's floor -12 (cpu.conf), a made-up kernel log.
#   - tab-opens: the tab "CO Search" right after "Core Cycler"; the CO line, the floor, the fixed loads as TEXT (no check boxes), the
#     estimate, the steps line; the window at most 1600 pixels wide at its smallest
#   - greyed reasons (t_gui_greyed_reasons): no service, a 3.2 service (the fake's v16 mode), two CCDs, no administrator
#     acceptance and no pkexec: each greys Start with its own line
#   - agreement-dialog: Start asks the CPU agreement (tick + I ACCEPT typed), then the administrator step (the fake pkexec gets
#     srs-burnerd --setup --accept-cpu-agreement=V, V from the service's own --cpu-agreement-version); no systemctl call at all
#   - smu-tool-dialog: an SMU program in the made-up /proc: the start dialog names it and offers [Stop it myself first] (nothing
#     started) and [Carry on anyway] (runs; the report names the choice, orange)
#   - run-table: the table fills, the result line is the command line's, every core is back at -10 afterwards
#   - stop-resume: Stop (no CRITICAL), the start values back, the record "stopped", the stopped banner, Resume finishes
#   - smu-resume: a program that starts mid-search stops the search; Resume shows the SMU-tool choice first ([Stop it myself first]
#     resumes nothing, [Carry on anyway] resumes and the report names the choice)
#   - other-pages-gated: during a search the other pages' Start / Run buttons are greyed and bench.lock stays held
#   - start-asks: another process's bench.lock makes Start ask first, naming it; Cancel starts nothing
#   - sigterm: SIGTERM to the window mid-search writes the record "stopped" and puts the start values back
#   - crash-banner: the PC goes down mid-search; the tab shows the banner; Resume finishes
#   - the floor's Change... dialog, a window closed mid-search (Stop it / Keep running)
# Every window's standard error is checked for GLib / GTK CRITICAL and WARNING lines (srs_glib_check).
#
#   tests/co-search-gui-test.sh SRS-GUI SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: the service is its TEST build on a made-up /sys and /proc in a scratch folder with FAKE-SYSFS.SO preloaded (it refuses
# any open of the REAL /sys/kernel/ryzen_smu_drv); scratch HOME, XDG_RUNTIME_DIR and TMPDIR; the pkexec is tests/fake-pkexec.sh (it
# runs nothing); the windows' test scripts run only on a made-up root with a socket that is not the real service's. Never the
# installed service, the real SMU, sudo or pkexec. Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}; SRS=${2:-}; SBIN=${3:-}; SHIM=${4:-}
[ -x "$GUI" ] && [ -x "$SRS" ] && [ -x "$SBIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-GUI SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
GUI=$(abs "$GUI"); SRS=$(abs "$SRS"); SBIN=$(abs "$SBIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsco.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID= DPID= FPID= K=
cleanup() {
    [ -n "$K" ] && kill -9 "$K" 2>/dev/null
    [ -n "$FPID" ] && kill "$FPID" 2>/dev/null
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${XPID:-} ${DPID:-} ${FPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    chmod -R u+rwx "$TMP" 2>/dev/null
    if [ -n "${CO_GUI_KEEP:-}" ]; then echo "(kept: $TMP)"; else rm -rf "$TMP"; fi
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME/srs" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; REC=$XDG_STATE_HOME/srs/co-search-run.json
SOCK=$TMP/run/srs-burnerd.sock; KMSG=$TMP/kmsg; PKLOG=$TMP/pkexec.log; INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
FSOCK=$TMP/run/fake.sock; FLOG=$TMP/fake.log
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_CYCLER_SECS=1 SRS_TEST_CYCLER_KMSG=$KMSG SRS_TEST_CO_LOADS=int SRS_TEST_BENCH_LOCK=$TMP/bench.lock
V=$("$SBIN" --cpu-agreement-version)   # IR-4: never a literal
[ -n "$V" ] || { echo "ABORT: the service did not say its CPU agreement version"; exit 2; }
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"

conf() {   # conf admin|none: the administrator's acceptance in cpu.conf, and the floor -12
    if [ "$1" = admin ]; then printf 'cpu_agreement = %s\ncpu_co_floor = -12\n' "$V" >| "$CPUC"; else printf 'cpu_co_floor = -12\n' >| "$CPUC"; fi
    chmod 644 "$CPUC"
}
ini() {   # ini agreed|none: this user's own acceptance in SRSDEF.ini (the load test terms are accepted)
    printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n%s\n[Tabs]\nLineup=Expert\n' "$([ "$1" = agreed ] && echo "CPU Tuning Agreement=$V, 2026-12-07")" >| "$INI"
}
machine() {   # a Ryzen 7 7800X3D: 8 cores x 2 threads (core i = CPUs i, i + 8), one CCD (machine 2ccd: cores 4..7 on a second one)
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system" "$R/sys/devices/system/machinecheck/machinecheck0" "$R/sys/class/hwmon/hwmon3"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: AMD Ryzen 7 7800X3D 8-Core Processor\n\n' >"$R/proc/cpuinfo"
    echo 1 >"$R/sys/devices/system/machinecheck/machinecheck0/check_interval"
    echo k10temp >"$R/sys/class/hwmon/hwmon3/name"; echo 71250 >"$R/sys/class/hwmon/hwmon3/temp1_input"
    local i t cpu d l3
    for i in 0 1 2 3 4 5 6 7; do
        for t in 0 1; do
            cpu=$((i + t * 8)); d=$R/sys/devices/system/cpu/cpu$cpu; l3=0
            [ "${1:-}" = 2ccd ] && [ $i -ge 4 ] && l3=1
            mkdir -p "$d/topology" "$d/cache/index3" "$d/cpufreq"
            echo "$i" >"$d/topology/core_id"; echo 0 >"$d/topology/physical_package_id"; echo $l3 >"$d/topology/die_id"
            echo "$i,$((i + 8))" >"$d/topology/thread_siblings_list"; echo $l3 >"$d/cache/index3/id"; echo 5100000 >"$d/cpufreq/scaling_cur_freq"
        done
    done
    mkdir -p "$SMU"; echo 20 >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    fakeco_all -10
}
fakeco_all() {
    local i; : >"$SMU/fake_co"
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 %d\n' "$i" "$1" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cos() {   # the CO of cores 0..7 as the made-up SMU holds them
    python3 -I -c 'import sys
v = {}
for l in open(sys.argv[1]):
    p = l.split()
    if len(p) >= 2 and p[0].startswith("0x00") and p[0].endswith("00000"):
        try: v[int(p[0][4])] = int(p[1])
        except ValueError: pass
print(" ".join(str(v.get(i)) for i in range(8)))' "$SMU/fake_co"; }
sets() { grep -c 'set core-mask' "$LOG" 2>/dev/null || true; }
stopsvc() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; FPID=; rm -f "$SOCK" "$FSOCK"; }
svc() {
    stopsvc; : >"$LOG"
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$SBIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    local i
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
fresh() {   # fresh [machine-kind]: every core at -10, no records, no locks, the administrator's acceptance, a new service
    stopsvc
    machine "${1:-}"
    rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"
    rm -f "$XDG_STATE_HOME"/srs/co-search-run*.json "$XDG_STATE_HOME"/srs/*.lock "$SRS_TEST_BENCH_LOCK" "$XDG_CACHE_HOME"/srs/co-search-*.txt "$PKLOG" "$TMP/systemctl.log"
    : >"$KMSG"; : >"$PKLOG"
    conf admin; ini agreed
    rm -rf "$R/proc/4242"
    svc
}
BOOTN=0
reboot_pc() {   # the PC restarts: the service killed, the record from another boot, a new boot id, the BIOS values back (kexec: the CPU keeps its values)
    [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=
    sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$REC"
    BOOTN=$((BOOTN + 1)); printf '0123abcd-4567-89ab-cdef-%012d\n' "$((4200 + BOOTN))" >"$R/proc/sys/kernel/random/boot_id"
    [ "${1:-}" = kexec ] || fakeco_all -10
    svc
}
recstate() { python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1])).get("state",""))' "$REC" 2>/dev/null; }
cosis() { [ "$(cos)" = "$1" ] && ok "$2: $1" || bad "$2: the made-up SMU holds $(cos), not $1"; }

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1200x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"

# start TAG [VAR=VALUE ...]: the window in the background with the script $TMP/script-TAG (SIGINT, SIGHUP, SIGTERM back to their
# default: a background job of a script inherits SIGINT ignored, and SRS keeps an ignored signal ignored)
start() {
    local tag=$1; shift
    rm -f "$TMP/gui-$tag.log"
    "$DFLSIG" INT,HUP,TERM env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKLOG "$@" \
        "SRS_TEST_CO_SCRIPT=$TMP/script-$tag" "SRS_TEST_CO_LOG=$TMP/gui-$tag.log" timeout 240 "$GUI" --gui-new --gui-open=co-search >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    for i in $(seq 1 120); do [ -s "$TMP/gui-$tag.log" ] && return 0; kill -0 "$GPID" 2>/dev/null || break; sleep 0.25; done
    bad "$tag: the CO Search tab never ran its script (no tab, or the window ended)"
    kill -9 "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
    tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'
}
# finish TAG: wait for the window to end by itself (the script's quit, or the window closed), not by a signal
finish() {
    local tag=$1
    [ -n "$GPID" ] || return 0
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    [ $GRC -lt 128 ] && [ $GRC != 124 ] || bad "$tag: the window ended by a signal or the time limit (exit $GRC)"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
gui() { start "$@"; finish "$1"; }
srs_pid() { pgrep -P "$GPID" | head -1; }   # the window's own process (GPID is the timeout around it)
blk() { awk -v n="$2" '$0 == "> mark " n {on=1; next} /^> mark /{on=0} on' "$1"; }   # blk LOG NAME: what the script logged after "mark NAME" up to the next mark
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -50; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -50; } || ok "$3"; }
width_ok() {   # FILE WHAT
    local w; w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$1" | tail -1)
    [ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "$2: the window is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "$2: window width '$w'"
}
START_DLG="Start the CO search"

# ======================================================================================================================
echo "== tab-opens: the tab, its lines, the fixed loads as text, the estimate"
fresh
printf '%s\n' "wait-probe 30" dump quit >|"$TMP/script-tab"
gui tab
L=$TMP/gui-tab.log
has "$L" "tab: CO Search" "the tab is called CO Search"
has "$L" "before: Core Cycler" "  ... right after Core Cycler"
has "$L" "in view: 1" "  ... and --gui-open=co-search shows it"
has "$L" "cpu: AMD Ryzen 7 7800X3D" "the CPU line names the CPU"
has "$L" "all-core -10" "the CO line reads: all-core -10"
has "$L" "co-line: CO (read from the CPU): all-core -10" "  ... in the words of the Core Cycler's line"
has "$L" "floor-line: Lowest CO: -12" "the lowest CO (the service's floor) is shown"
has "$L" "steps-line: Steps: 2, then 1 near a failure" "the steps line"
has "$L" "Back-off: never above the BIOS value" "  ... and the back-off rule"
has "$L" "loads-line: Loads: Integer" "the fixed loads are shown as text (the test narrows them to Integer)"
has "$L" "one thread per core" "  ... one thread per core"
has "$L" "check-boxes: 0" "no check boxes: the loads and threads are fixed (owner Q11)"
has "$L" "estimate: About " "the estimate is shown"
has "$L" "for 8 cores" "  ... for all 8 cores"
has "$L" "buttons: start=1 stop=0 skip=0 copy=0 floor=1" "Start can be pressed; Stop, Skip the wait and Copy report are greyed"
has "$L" "start-note: " "the line under Start is there (empty when nothing stops it)"
has "$L" "columns: [Core] [CPUs] [BIOS CO] [Testing] [Best so far] [Result] [Errors] [Top clock] [Max temp]" "the table's columns"
width_ok "$L" "tab"

# ======================================================================================================================
echo "== greyed reasons (t_gui_greyed_reasons): each greys Start with its own line"
grey() {   # grey TAG: the dump of a window opened on the made-up PC as it is now
    printf '%s\n' "wait-probe 30" dump quit >|"$TMP/script-$1"; gui "$1"
}
fresh; stopsvc
grey g1
has "$TMP/gui-g1.log" "buttons: start=0" "no service: Start is greyed"
has "$TMP/gui-g1.log" "start-note: Start is greyed: SRS's GPU service is not set up or not running" "  ... with its line"
fresh; stopsvc; mkdir -p "$TMP/fakeroot"
FAKE_ROOT=$TMP/fakeroot python3 -I "$HERE/fake-srs-burnerd.py" "$SOCK" "$FLOG" v16 >"$TMP/fake.out" 2>&1 8>&- 9>&- & FPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
grey g2
has "$TMP/gui-g2.log" "buttons: start=0" "a 3.2 service (the fake's v16): Start is greyed"
has "$TMP/gui-g2.log" "start-note: Start is greyed: the SRS GPU service running is an older one that cannot change CO; it is replaced at its next start" "  ... with the older-service line"
stopsvc
fresh 2ccd
grey g3
has "$TMP/gui-g3.log" "buttons: start=0" "two CCDs: Start is greyed"
has "$TMP/gui-g3.log" "start-note: Start is greyed: This CPU is read-only for SRS: " "  ... the read-only line"
has "$TMP/gui-g3.log" "more than one CCD" "  ... with the service's reason"
fresh; conf none; svc
printf '%s\n' "wait-probe 30" dump quit >|"$TMP/script-g4"
gui g4 SRS_TEST_PKEXEC=
has "$TMP/gui-g4.log" "buttons: start=0" "no administrator acceptance and no pkexec: Start is greyed"
has "$TMP/gui-g4.log" "start-note: Start is greyed: SRS's service has not been given the administrator's acceptance of the CPU agreement yet, and pkexec is not installed to ask for it. In a terminal: sudo /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=$V" "  ... with how to give it (the version from the service)"
fresh; conf none; svc
grey g5
has "$TMP/gui-g5.log" "buttons: start=1" "no administrator acceptance but pkexec there: Start can be pressed (it asks)"
[ "$(sets)" = 0 ] && ok "(nothing was written by any of them)" || bad "a write in a greyed case"

# ======================================================================================================================
echo "== agreement-dialog: tick + I ACCEPT, then the administrator step; nothing is switched off"
fresh; ini none; conf none; svc
cat >|"$TMP/script-agr" <<'EOF'
wait-probe 30
press start
wait-dialog 30
mark d1
dialog
dialog-press Unlock
dialog-tick 0
dialog-type 0 i accept
mark d2
dialog
dialog-type 0 I ACCEPT
mark d3
dialog
dialog-press Unlock
wait-dialog-title Administrator step 30
mark d4
dialog
dialog-press Go on
wait-idle 30
mark d5
dump
pause 300
quit
EOF
gui agr
L=$TMP/gui-agr.log
blk "$L" d1 >"$TMP/a1"
has "$TMP/a1" "dialog: Unlock the CO search" "Start opens the agreement dialog first"
has "$TMP/a1" "Changing the CPU's Curve Optimizer is at your own risk" "  ... with the CPU agreement's heading"
has "$TMP/a1" "Tested on one PC." "  ... and its paragraphs"
has "$TMP/a1" "button: _Unlock the CO search (greyed)" "  ... Unlock is greyed at first"
has "$TMP/a1" "text: Type I ACCEPT (in capital letters) to unlock:" "  ... the words to type"
blk "$L" d2 >"$TMP/a2"
has "$TMP/a2" "button: _Unlock the CO search (greyed)" "ticked, but lower-case 'i accept' typed: Unlock stays greyed"
blk "$L" d3 >"$TMP/a3"
grep -q "button: _Unlock the CO search$" "$TMP/a3" && ok "ticked and I ACCEPT typed: Unlock can be pressed" || { bad "Unlock not enabled"; cat "$TMP/a3"; }
blk "$L" d4 >"$TMP/a4"
has "$TMP/a4" "dialog: Administrator step" "then the administrator step"
grep -qF -- "--setup --accept-cpu-agreement=$V" "$PKLOG" && ok "the fake pkexec got: srs-burnerd --setup --accept-cpu-agreement=$V (V from the service)" || bad "pkexec log: $(cat "$PKLOG")"
[ ! -s "$TMP/systemctl.log" ] && ok "the fake systemctl log is EMPTY: nothing is switched off for the CPU agreement" || bad "systemctl was called: $(cat "$TMP/systemctl.log")"
grep -q "^CPU Tuning Agreement=$V" "$INI" && ok "your own acceptance is saved in SRSDEF.ini (CPU Tuning Agreement)" || bad "SRSDEF.ini: $(cat "$INI")"
has "$L" "status: Not started - " "the fake changed nothing, so the service still lacks it: not started"
has "$L" "still does not report" "  ... and says why"
[ "$(sets)" = 0 ] && ok "no CO was written" || bad "a write"
# Cancel keeps it all as it was
fresh; ini none; conf none; svc
printf '%s\n' "wait-probe 30" "press start" "wait-dialog 30" "dialog-press Cancel" "pause 500" dump quit >|"$TMP/script-agr2"
gui agr2
grep -q "CPU Tuning Agreement" "$INI" && bad "Cancel saved the agreement" || ok "Cancel: nothing saved, nothing run"
[ ! -s "$PKLOG" ] && ok "  ... pkexec was not called" || bad "pkexec called after Cancel"

# ======================================================================================================================
echo "== smu-tool-dialog: a program that sends SMU commands: a real choice"
fresh
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
cat >|"$TMP/script-smu" <<'EOF'
wait-probe 30
mark s0
dump
press start
wait-dialog-title Start the CO search 30
mark s1
dialog
dialog-press Stop it myself
wait-idle 30
mark s2
dump
quit
EOF
gui smu SRS_TEST_CO_CORES=0
L=$TMP/gui-smu.log
blk "$L" s0 >"$TMP/s0"
has "$TMP/s0" "co-line: CO: not read automatically while ZenTune runs (it shares the SMU buffer) - read at Start" "the tab's own CO read waits for Start while an SMU program runs (as the Core Cycler's)"
blk "$L" s1 >"$TMP/s1"
has "$TMP/s1" "dialog: Start the CO search" "the start dialog opens"
has "$TMP/s1" "ZenTune" "  ... it names the program"
has "$TMP/s1" "command buffer" "  ... and why (the shared command buffer)"
has "$TMP/s1" "button: _Stop it myself first" "  ... [Stop it myself first]"
has "$TMP/s1" "button: _Carry on anyway" "  ... [Carry on anyway]"
[ "$(sets)" = 0 ] && ok "[Stop it myself first]: nothing was started (no set line)" || bad "a write after Stop it myself first"
has "$L" "status: Not started - " "  ... the tab says it did not start"
cat >|"$TMP/script-smu2" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Carry on
wait-running 60
wait-idle 120
press copy
mark s3
dump
quit
EOF
gui smu2 SRS_TEST_CO_CORES=0
L=$TMP/gui-smu2.log
[ "$(sets)" -gt 0 ] && ok "[Carry on anyway]: the search ran" || bad "no write after Carry on anyway"
has "$L" "reasons: Carried on with ZenTune running" "  ... the tab says why (orange), in the report's own words"
has "$L" "copied-text: " "  ... and Copy report carries it too"
has "$L" "verdict-color: orange" "  ... and the result is orange, never green"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core is back at its start value"

# ======================================================================================================================
echo "== smu-scope (I-1): [Carry on anyway] covers only the programs the dialog named; one that starts after it is asked about"
fresh
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
rm -f "$TMP"/gh.*
cat >|"$TMP/script-scope" <<'EOF'
mark q0
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Carry on
wait-dialog-title Another SMU program 60
mark q1
dialog
dialog-press Cancel
wait-idle 30
mark q2
dump
quit
EOF
start scope SRS_TEST_CO_CORES=0 SRS_TEST_CO_HOLD_BEGIN=$TMP/gh
for i in $(seq 1 600); do [ -f "$TMP/gh.ready" ] && break; sleep 0.1; done
[ -f "$TMP/gh.ready" ] || bad "scope: the run never reached its begin"
mkdir -p "$R/proc/4343"; printf 'ryzenadj\0--stapm-limit=1\0' >"$R/proc/4343/cmdline"   # RyzenAdj starts after the answer
: >"$TMP/gh.go"
finish scope
L=$TMP/gui-scope.log
blk "$L" q1 >"$TMP/q1"
has "$TMP/q1" "dialog: Another SMU program" "the question comes back as a new dialog"
has "$TMP/q1" "RyzenAdj" "  ... it names the program that started after the answer"
[ "$(sets)" = 0 ] && ok "[Cancel]: nothing was written" || bad "a write after the unanswered program started"
has "$L" "status: Not started - " "  ... the tab says it did not start"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core is at its start value"
rm -rf "$R/proc/4343" "$R/proc/4242"

# ======================================================================================================================
echo "== run-table: the table fills, the result line is the command line's"
fresh
cat >|"$TMP/script-run" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
mark r1
dialog
dialog-press Start the search
wait-running 60
mark r2
dump
wait-idle 240
pause 700
press copy
pause 300
mark r3
dump
quit
EOF
gui run
L=$TMP/gui-run.log
blk "$L" r1 >"$TMP/r1"
has "$TMP/r1" "button: _Start the search" "the start dialog has [Start the search]"
has "$TMP/r1" "Tested on one PC" "  ... the honesty line"
has "$TMP/r1" "never above" "  ... the limits (back-off never above the BIOS value)"
has "$TMP/r1" "the lowest CO (-12)" "  ... the lowest CO (the service's floor)"
blk "$L" r2 >"$TMP/r2"
has "$TMP/r2" "buttons: start=0 stop=1" "while it runs: Start greyed, Stop can be pressed"
grep -q "^row 0: 0 | 0,8 | -10 " "$TMP/r2" && ok "row 0 names core 0 with its CPUs 0,8 and BIOS CO -10" || { bad "row 0"; cat "$TMP/r2"; }
blk "$L" r3 >"$TMP/r3"
grep -q "^rows: 8" "$TMP/r3" && ok "eight rows, one per core" || { bad "rows"; cat "$TMP/r3"; }
grep -q "^row 0: 0 | 0,8 | -10 | - | -12 | Found -12 " "$TMP/r3" && ok "core 0: best -12, Found -12" || { bad "core 0 row"; grep "^row" "$TMP/r3"; }
has "$TMP/r3" "verdict: Verdict  every searched core has a found value." "the verdict (cor_render's own words)"
has "$TMP/r3" "verdict-color: green" "  ... green: nothing makes it less certain"
has "$TMP/r3" "result: Result: Core 0: -12, Core 1: -12, Core 2: -12, Core 3: -12, Core 4: -12, Core 5: -12, Core 6: -12, Core 7: -12 - type these into the BIOS (Curve Optimizer, per core)." "the result line to type into the BIOS"
has "$TMP/r3" "margin: How the margin works: a value is 2 steps above the first value that failed" "  ... and how the margin works"
has "$TMP/r3" "copied: " "Copy report copied the report"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "after the end every core is at -10"
[ "$(recstate)" = done ] && ok "the record says done" || bad "record: $(recstate)"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "bench.lock is released at the end" || bad "bench.lock left"
# the same on the command line: the same result line
fresh; cli=$(SRS_TEST_CO_LOADS=int "$SRS" co-search --yes </dev/null 2>&1)
tbl=$(sed -n 's/^For your BIOS  *//p' <<<"$cli" | head -1)
[ -n "$tbl" ] && grep -qF -- "Result: $tbl - type these" "$L" && ok "the table line matches the command line's: $tbl" || bad "table vs CLI: '$tbl'"
width_ok "$L" "run"

# ======================================================================================================================
echo "== stop-resume"
fresh
cat >|"$TMP/script-stop" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 800
press stop
wait-idle 60
mark p2
dump
quit
EOF
gui stop SRS_TEST_CO_CORES=0,1
L=$TMP/gui-stop.log
has "$L" "press stop: pressed, status: Stopping" "Stop answers at once with Stopping..."
blk "$L" p2 >"$TMP/p2"
[ "$(recstate)" = stopped ] && ok "the record says stopped" || bad "record: $(recstate)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "the start values are back"
has "$TMP/p2" "banner: shown" "the stopped banner is shown"
has "$TMP/p2" "banner-text: The search was stopped at core " "  ... in the spec's words"
has "$TMP/p2" "Resume tests that step again." "  ... Resume tests that step again"
has "$TMP/p2" "banner-buttons: resume=shown start-over=shown dismiss=shown" "  ... [Resume] [Start over] [Dismiss]"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "bench.lock is released after the stop" || bad "bench.lock left"
cat >|"$TMP/script-resume" <<'EOF'
wait-probe 30
mark q1
dump
press resume
wait-dialog-title Resume the CO search 30
mark q2
dialog
dialog-press Resume the search
wait-running 60
wait-idle 240
pause 700
mark q3
dump
quit
EOF
gui resume SRS_TEST_CO_CORES=0,1
L=$TMP/gui-resume.log
blk "$L" q1 >"$TMP/q1"
has "$TMP/q1" "banner: shown" "the tab opened again shows the stopped banner"
blk "$L" q2 >"$TMP/q2"
has "$TMP/q2" "dialog: Resume the CO search" "Resume asks first"
blk "$L" q3 >"$TMP/q3"
has "$TMP/q3" "result: Result: Core 0: -12, Core 1: -12" "Resume finished the search"
has "$TMP/q3" "banner: hidden" "  ... the banner is gone"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core is at its start value"

# ======================================================================================================================
echo "== other-pages-gated: during a search nothing else starts, and bench.lock stays held"
fresh
cat >|"$TMP/script-gate" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
mark o1
dump
mark o2
gates
pause 1500
mark o3
gates
press stop
wait-idle 60
pause 500
mark o4
dump
quit
EOF
gui gate SRS_TEST_CO_CORES=0,1
L=$TMP/gui-gate.log
blk "$L" o1 >"$TMP/o1"
grep -Eq "^others: [0-9]+ start buttons, 0 can be pressed" "$TMP/o1" && ! grep -q "others: 0 start buttons" "$TMP/o1" && ok "the other pages' Start / Run buttons are all greyed" || { bad "others"; grep others "$TMP/o1"; }
blk "$L" o2 >"$TMP/o2"; blk "$L" o3 >"$TMP/o3"
grep -q "^bench.lock: [0-9]* " "$TMP/o2" && grep -q "^bench.lock: [0-9]* " "$TMP/o3" && ok "bench.lock is still held after a load_ui_update (twice)" || { bad "bench.lock"; cat "$TMP/o2" "$TMP/o3"; }
blk "$L" o4 >"$TMP/o4"
grep -Eq "^others: [0-9]+ start buttons, [1-9][0-9]* can be pressed" "$TMP/o4" && ok "after the search the other pages can start again" || { bad "others after"; grep others "$TMP/o4"; }

# ======================================================================================================================
echo "== start-asks: another process's bench.lock: Start asks first, naming it"
fresh; sleep 120 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
cat >|"$TMP/script-ask" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
mark k1
dialog
dialog-press Cancel
wait-idle 20
pause 300
dump
quit
EOF
gui ask SRS_TEST_CO_CORES=0
L=$TMP/gui-ask.log
blk "$L" k1 >"$TMP/k1"
has "$TMP/k1" "Crypto Benchmark" "the start dialog names the other benchmark (lg_ask)"
[ "$(sets)" = 0 ] && ok "Cancel: nothing was started, nothing written" || bad "a write after Cancel"
kill -9 $K 2>/dev/null; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"
echo "== a Memory Test running: Start is greyed, naming it"
fresh
python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d memtest\n" % os.getpid()); f.flush()
fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(120)' "$XDG_STATE_HOME/srs/memtest.lock" "$TMP/lock.ready" & K=$!
for _ in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
grey g6
has "$TMP/gui-g6.log" "buttons: start=0" "Start is greyed"
grep -qi "start-note: Start is greyed: .*Memory Test" "$TMP/gui-g6.log" && ok "  ... naming the Memory Test" || { bad "no Memory Test line"; grep start-note "$TMP/gui-g6.log"; }
kill -9 $K 2>/dev/null; wait $K 2>/dev/null; K=; rm -f "$XDG_STATE_HOME/srs/memtest.lock" "$TMP/lock.ready"

# ======================================================================================================================
echo "== sigterm: the window ended by a signal mid-search writes the record stopped"
fresh
cat >|"$TMP/script-term" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 30000
quit
EOF
start term SRS_TEST_CYCLER_SECS=4 SRS_TEST_CO_CORES=0,1
for i in $(seq 1 120); do grep -q "wait-running: yes" "$TMP/gui-term.log" && break; sleep 0.25; done
P=$(srs_pid)
[ -n "$P" ] && kill -TERM "$P" 2>/dev/null
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
[ $GRC = 143 ] && ok "SRS ended by the signal (143)" || bad "exit $GRC"
grep -q "SRS-TEST: signal 15: stopping the CO search" "$TMP/gui-term.out" && ok "the signal handler stopped the search" || bad "no handler line"
[ "$(recstate)" = stopped ] && ok "the record says stopped (not running)" || bad "record: $(recstate)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "the start values are back"
srs_glib_check "$TMP/gui-term.out" term || fail=1
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "bench.lock is released" || bad "bench.lock left"

# ======================================================================================================================
echo "== window closed mid-search: Stop it / Keep running"
fresh
cat >|"$TMP/script-close" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
close-window
pause 1000
dump
close-window
pause 3000
quit
EOF
gui close SRS_TEST_CYCLER_SECS=3 SRS_TEST_CO_CORES=0,1 SRS_TEST_LEAVE_ANSWER=keep
grep -q "SRS-TEST: leave guard: CO Search is still running -> keep" "$TMP/gui-close.out" && ok "the leave guard asks while the search runs (answered: keep running)" || bad "no leave guard line"
grep -q "^in view: 1" "$TMP/gui-close.log" && ok "Keep running: the window and the search stay" || bad "window gone"
fresh
cp "$TMP/script-close" "$TMP/script-close2"
gui close2 SRS_TEST_CYCLER_SECS=3 SRS_TEST_CO_CORES=0,1 SRS_TEST_LEAVE_ANSWER=stop
grep -q "SRS-TEST: leave guard: CO Search is still running -> stop" "$TMP/gui-close2.out" && ok "Stop it: the leave guard stops the search" || bad "no stop line"
[ "$(recstate)" = stopped ] && ok "  ... the record says stopped" || bad "record: $(recstate)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "  ... the start values are back"

# ======================================================================================================================
echo "== crash-banner: the PC goes down mid-search; the banner; Resume"
fresh
cat >|"$TMP/script-cr1" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 30000
quit
EOF
start cr1 SRS_TEST_CO_CORES=0 SRS_TEST_CO_CRASH=0:-12
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
[ $GRC = 77 ] && ok "(the window ended as the PC going down: 77)" || bad "crash stand-in: exit $GRC"
reboot_pc
cat >|"$TMP/script-cr2" <<'EOF'
wait-probe 30
mark c1
dump
press resume
wait-dialog-title Resume the CO search 30
dialog-press Resume the search
wait-running 60
wait-idle 240
pause 700
mark c2
dump
quit
EOF
gui cr2 SRS_TEST_CO_CORES=0
L=$TMP/gui-cr2.log
blk "$L" c1 >"$TMP/c1"
has "$TMP/c1" "banner: shown" "the crash banner is shown after the restart"
has "$TMP/c1" "banner-text: The search stopped: core 0 at CO -12 crashed the PC. Core 0 is marked failed at -12." "  ... in the spec's words"
has "$TMP/c1" "banner-buttons: resume=shown start-over=shown dismiss=shown" "  ... [Resume] [Start over] [Dismiss]"
blk "$L" c2 >"$TMP/c2"
has "$TMP/c2" "result: Result: Core 0: -10" "Resume finished (core 0 backs off to its BIOS value)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core is at its start value"

# ======================================================================================================================
echo "== the floor: Change... is the administrator's limit only"
fresh
cat >|"$TMP/script-floor" <<'EOF'
wait-probe 30
press floor
wait-dialog-title Lowest CO 30
dialog
dialog-spin 0 -20
dialog-press Change the limit
wait-idle 30
pause 800
dump
quit
EOF
gui floor
grep -qF -- "/usr/lib/srs/srs-burnerd --set-limit cpu-co-floor=-20" "$PKLOG" && ok "a stricter floor: pkexec srs-burnerd --set-limit cpu-co-floor=-20" || bad "pkexec log: $(cat "$PKLOG")"
grep -qF -- "--i-accept-the-risk" "$PKLOG" && bad "a stricter floor needed no risk option" || ok "  ... no --i-accept-the-risk"
: >|"$PKLOG"
cat >|"$TMP/script-floor2" <<'EOF'
wait-probe 30
press floor
wait-dialog-title Lowest CO 30
dialog-spin 0 -40
dialog-press Change the limit
wait-dialog-title Lowest CO 30
dialog-tick 0
mark f1
dialog
dialog-type 0 I ACCEPT
dialog-press Change the limit
pause 800
quit
EOF
gui floor2
blk "$TMP/gui-floor2.log" f1 >"$TMP/f1"
has "$TMP/f1" "button: _Change the limit (greyed)" "below the default (-30): Change the limit is greyed until the risk is accepted"
grep -qF -- "cpu-co-floor=-40 --i-accept-the-risk" "$PKLOG" && ok "  ... then pkexec srs-burnerd --set-limit cpu-co-floor=-40 --i-accept-the-risk" || bad "pkexec log: $(cat "$PKLOG")"

# ======================================================================================================================
echo "== a stop for another SMU program: Resume shows the choice first; [Stop it myself first] resumes nothing, [Carry on anyway] does"
fresh
cat >|"$TMP/script-z1" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
wait-idle 120
mark z1
dump
quit
EOF
start z1 SRS_TEST_CYCLER_SECS=5 SRS_TEST_CO_CORES=0
for i in $(seq 1 120); do grep -q "wait-running: yes" "$TMP/gui-z1.log" && break; sleep 0.25; done
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"   # a program starts mid-search
finish z1
[ "$(recstate)" = stopped ] && ok "a program that started mid-search stopped the search (resumable)" || bad "record: $(recstate)"
has "$TMP/gui-z1.log" "banner: shown" "the stopped banner is shown"
n0=$(sets)
cat >|"$TMP/script-z2" <<'EOF'
wait-probe 30
press resume
wait-dialog-title Resume the CO search 30
mark z2
dialog
dialog-press Stop it myself
wait-idle 30
mark z3
dump
quit
EOF
gui z2 SRS_TEST_CO_CORES=0
blk "$TMP/gui-z2.log" z2 >"$TMP/z2"
has "$TMP/z2" "ZenTune" "Resume shows the choice, naming the program"
has "$TMP/z2" "button: _Stop it myself first" "  ... [Stop it myself first]"
has "$TMP/z2" "button: _Carry on anyway" "  ... [Carry on anyway]"
[ "$(sets)" = "$n0" ] && ok "[Stop it myself first]: nothing was resumed (no new set line)" || bad "a write after Stop it myself first"
has "$TMP/gui-z2.log" "banner: shown" "  ... the banner is still there"
cat >|"$TMP/script-z4" <<'EOF'
wait-probe 30
press resume
wait-dialog-title Resume the CO search 30
dialog-press Carry on
wait-running 60
wait-idle 120
press copy
pause 300
mark z5
dump
quit
EOF
gui z4 SRS_TEST_CO_CORES=0
has "$TMP/gui-z4.log" "reasons: Carried on with ZenTune running" "[Carry on anyway]: the search resumed, and the tab names the choice (orange reasons line)"
has "$TMP/gui-z4.log" "verdict-color: orange" "  ... orange, never green"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core is at its start value"

# ======================================================================================================================
echo "== the start values are NOT confirmed back: red, \"Check the CO values\" - after the end, and after a Stop (the banner does not take it away)"
fresh
cat >|"$TMP/script-y1" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
wait-idle 120
pause 1500
press copy
pause 300
mark y1
dump
quit
EOF
gui y1 SRS_TEST_CO_CORES=0 SRS_TEST_CO_KEEP_SESSION=1
blk "$TMP/gui-y1.log" y1 >"$TMP/y1"
has "$TMP/y1" "verdict-color: red" "a finished search whose return is not confirmed: the verdict is red"
has "$TMP/y1" "warn: Check the CO values" "  ... with \"Check the CO values\" on the tab"
has "$TMP/y1" "WARNING: the start values are NOT confirmed back" "  ... and in Copy report"
# a NEW window on the same state (same boot) shows it too: red, and no "type these into the BIOS"
cat >|"$TMP/script-y1b" <<'EOF'
wait-probe 30
pause 500
mark n1
dump
quit
EOF
gui y1b SRS_TEST_CO_CORES=0
blk "$TMP/gui-y1b.log" n1 >"$TMP/n1"
has "$TMP/n1" "warn: Check the CO values" "another window in the same boot: the record's unconfirmed return is red too"
has "$TMP/n1" "verdict-color: red" "  ... the verdict is red"
has "$TMP/n1" "result: -" "  ... and there is no \"type these into the BIOS\" line"
# owner ruling 2026-12-07: core-0-at-0 = not confirmed back: red, the owner's note, in this window and in another one of the same boot
fresh; fakeco_all 0
cat >|"$TMP/script-z0" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
wait-idle 300
pause 1500
press copy
mark z0
dump
quit
EOF
gui z0 SRS_TEST_CO_CORES=0
blk "$TMP/gui-z0.log" z0 >"$TMP/z0"
has "$TMP/z0" "verdict-color: red" "core 0 started at 0 and searched: the verdict is red"
has "$TMP/z0" "warn: Check the CO values" "  ... with \"Check the CO values\" on the tab"
has "$TMP/z0" "Core 0 started at 0 (the BIOS default) and a read of 0 can't be told apart from no answer" "  ... and the plain note"
cat >|"$TMP/script-z0b" <<'EOF'
wait-probe 30
pause 500
mark z1
dump
quit
EOF
gui z0b SRS_TEST_CO_CORES=0
blk "$TMP/gui-z0b.log" z1 >"$TMP/z1"
has "$TMP/z1" "warn: Check the CO values" "another window in the same boot: red too (the record carries it)"
# no record at all (it was removed): the service's own last_return still says core0_unconfirmed, so the window is red from that alone
rm -f "$XDG_STATE_HOME"/srs/co-search-run*.json
cat >|"$TMP/script-z0c" <<'EOF'
wait-probe 30
pause 500
mark z2
dump
quit
EOF
gui z0c SRS_TEST_CO_CORES=0
blk "$TMP/gui-z0c.log" z2 >"$TMP/z2"
has "$TMP/z2" "warn: Check the CO values" "no record, the service alone says Core 0 cannot be confirmed: the window is red"
has "$TMP/z2" "Core 0 started at 0 (the BIOS default) and a read of 0 can't be told apart from no answer" "  ... with the owner's sentence"
fresh
cat >|"$TMP/script-y2" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 800
press stop
wait-idle 60
pause 1500
mark y2
dump
quit
EOF
gui y2 SRS_TEST_CO_CORES=0,1 SRS_TEST_CO_KEEP_SESSION=1
blk "$TMP/gui-y2.log" y2 >"$TMP/y2"
has "$TMP/y2" "banner: shown" "a stopped search whose return is not confirmed: the stopped banner is there"
has "$TMP/y2" "warn: Check the CO values" "  ... and the red \"Check the CO values\" stays (the banner's record does not take it away)"
has "$TMP/y2" "verdict-color: red" "  ... the verdict is red"
grep -qE "^banner-text: The search was stopped at core [0-9]+ \(CO -?[0-9]+\)\. Resume tests that step again\.$" "$TMP/y2" && ok "the stopped banner is exactly the spec's sentence" || { bad "banner sentence"; grep banner-text "$TMP/y2"; }

# the window closed (Stop it) while the values are not confirmed back: it stays, red
fresh
cat >|"$TMP/script-y3" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
close-window
pause 3500
mark w1
dump
quit
EOF
gui y3 SRS_TEST_CYCLER_SECS=3 SRS_TEST_CO_CORES=0 SRS_TEST_CO_KEEP_SESSION=1 SRS_TEST_LEAVE_ANSWER=stop
blk "$TMP/gui-y3.log" w1 >"$TMP/w1"
has "$TMP/w1" "in view: 1" "Stop it with the return not confirmed: the window is still there"
has "$TMP/w1" "warn: Check the CO values" "  ... showing the red \"Check the CO values\""

# ======================================================================================================================
echo "== the CPU still holds the last session's test values: Continue / Cancel, asked fresh by every start, only right after the question"
fresh
cat >|"$TMP/script-cr3" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 30000
quit
EOF
start cr3 SRS_TEST_CO_CORES=0 SRS_TEST_CO_CRASH=0:-12
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
reboot_pc kexec
n0=$(sets)
cat >|"$TMP/script-x1" <<'EOF'
wait-probe 30
press resume
wait-dialog-title Resume the CO search 30
dialog-press Resume the search
wait-dialog-title The CPU still holds test values 60
mark x1
dialog
dialog-press Cancel
wait-idle 30
pause 300
mark x2
dump
quit
EOF
gui x1 SRS_TEST_CO_CORES=0
blk "$TMP/gui-x1.log" x1 >"$TMP/x1"
has "$TMP/x1" "still has the last session" "Resume: the service's question is shown in its own words"
has "$TMP/x1" "button: Ca_ncel" "  ... [Cancel]"
has "$TMP/x1" "button: _Continue" "  ... [Continue]"
blk "$TMP/gui-x1.log" x2 >"$TMP/x2"
has "$TMP/x2" "status: Not started - " "Cancel: the tab says it did not start"
has "$TMP/x2" "banner: shown" "  ... the record's banner is still there"
[ "$(sets)" = "$n0" ] && ok "  ... nothing was written" || bad "a write after Cancel"
cat >|"$TMP/script-x3" <<'EOF'
wait-probe 30
press resume
wait-dialog-title Resume the CO search 30
dialog-press Resume the search
wait-dialog-title The CPU still holds test values 60
dialog-press Continue
wait-running 60
wait-idle 120
pause 700
mark x3
dump
quit
EOF
gui x3 SRS_TEST_CO_CORES=0
blk "$TMP/gui-x3.log" x3 >"$TMP/x3"
has "$TMP/x3" "result: Result: Core 0: -" "Continue: the search ran (core 0 backs off to its BIOS value after the crash charge)"
has "$TMP/x3" "reasons: The start values were taken as found, not proven to be the BIOS values" "  ... the reason is on the tab (orange)"
has "$TMP/x3" "verdict-color: orange" "  ... never green"
# a Start over is asked FRESH: a Resume's Continue is never carried to it
fresh
start cr3 SRS_TEST_CO_CORES=0 SRS_TEST_CO_CRASH=0:-12
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
reboot_pc kexec
n0=$(sets)
cat >|"$TMP/script-x4" <<'EOF'
wait-probe 30
press start-over
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-dialog-title The CPU still holds test values 60
mark x4
dialog
dialog-press Cancel
wait-idle 30
pause 300
dump
quit
EOF
gui x4 SRS_TEST_CO_CORES=0
blk "$TMP/gui-x4.log" x4 >"$TMP/x4"
has "$TMP/x4" "still has the last session" "Start over asks the question fresh (never answered for the user)"
[ "$(sets)" = "$n0" ] && ok "  ... Cancel: nothing was written" || bad "a write after Cancel"

# ======================================================================================================================
echo "== the tab closed mid-search (Ctrl+W, its x): the search stops, bench.lock is let go (G_DEBUG=fatal-criticals)"
fresh
cat >|"$TMP/script-ct" <<'EOF'
wait-probe 30
press start
wait-dialog-title Start the CO search 30
dialog-press Start the search
wait-running 60
pause 500
close-tab
wait-idle 90
pause 800
quit
EOF
gui ct SRS_TEST_CYCLER_SECS=3 SRS_TEST_CO_CORES=0,1 G_DEBUG=fatal-criticals
has "$TMP/gui-ct.log" "close-tab: closed" "the tab was closed during the search"
has "$TMP/gui-ct.log" "wait-idle: yes" "  ... the search stopped after the tab had gone"
[ "$(recstate)" = stopped ] && ok "  ... the record says stopped" || bad "record: $(recstate)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "  ... the start values are back"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "  ... bench.lock is let go" || bad "bench.lock left: $(cat "$SRS_TEST_BENCH_LOCK")"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "co-search-gui: ALL OK" || echo "co-search-gui: FAILED"
exit $fail
