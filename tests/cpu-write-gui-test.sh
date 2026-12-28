#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/cpu-write-gui-test.sh - chain D Tasks 13-15: the CPU Tuning window's shared session bar, its Limits page, its Curve Optimizer page (the
# per-core table, Check this CO; CW_GUI_ONLY=co runs only those cases) and its Profiles page (CW_GUI_ONLY=prof), as shipped (chain C's window
# with chain D's pages), under Xvfb on a private bus, against srs-burnerd's D TEST build (srs-burnerd-dtest, SRS_BURNERD_TEST_EXT=d) on the
# made-up SMU, PM table and cpufreq tree: a Ryzen 7 7800X3D-like PC (8 cores x 2 threads, one CCD, CO -10, PPT 88 W / TDC 75 A / EDC 150 A /
# Tctl 89 C, boost on). The window heartbeats every second (SRS_TEST_CPUTUNE_HB_MS); the service gives a session up after 3 s without one.
#
#   tests/cpu-write-gui-test.sh SRS-GUI SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ
#
# SAFETY: made-up hardware only (FAKE_SYSFS_ROOT + fake-sysfs.so preloaded into the service only), the service's test build, the fake pkexec
# (tests/fake-pkexec.sh: it runs nothing) and the fake systemctl; scratch HOME, XDG_*, runtime and TMP folders; never the real /sys, SMU, service,
# sudo or pkexec. Helper processes are ended by their own PID only. The window's test script runs only on a made-up root with a socket that is
# not the real service's (gtd_test_hooks_ok).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}; SRS=${2:-}; SBIN=${3:-}; SHIM=${4:-}; FCF=${5:-}
[ -x "$GUI" ] && [ -x "$SRS" ] && [ -x "$SBIN" ] && [ -f "$SHIM" ] && [ -x "$FCF" ] || { echo "usage: $0 SRS-GUI SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
GUI=$(abs "$GUI"); SRS=$(abs "$SRS"); SBIN=$(abs "$SBIN"); SHIM=$(abs "$SHIM"); FCF=$(abs "$FCF")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
UNIT=$(dirname "$SBIN")/cpw-earlier-unit
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srscw.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID= DPID= FPID= K= P=
cleanup() {
    [ -n "$K" ] && kill -9 "$K" 2>/dev/null
    [ -n "$P" ] && kill -9 "$P" 2>/dev/null
    [ -n "$FPID" ] && kill "$FPID" 2>/dev/null
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${XPID:-} ${DPID:-} ${FPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    chmod -R u+rwx "$TMP" 2>/dev/null
    if [ -n "${CW_GUI_KEEP:-}" ]; then echo "(kept: $TMP)"; else rm -rf "$TMP"; fi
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
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; CF=$R/sys/devices/system/cpu/cpufreq
SOCK=$TMP/run/srs-burnerd.sock; KM=$TMP/kmsg; KK=$TMP/kmsg-kept; PKLOG=$TMP/pkexec.log; INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf; PMT=$SMU/pm_table; WLOCK=$XDG_STATE_HOME/srs/cpu-write.lock
PROFDIR=$XDG_CONFIG_HOME/srs/cpu-profiles
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST SRS_RSMU_DIR=$SMU
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock SRS_TEST_CPUTUNE_MINUTE_S=1 SRS_TEST_CPUTUNE_HB_MS=1000 SRS_TEST_CPUSEE_PM_MIN_MS=0
export SRS_TEST_CPUTUNE_KMSG=$KM SRS_TEST_CPUTUNE_KMSG_KEPT=$KK SRS_TEST_CPUTUNE_QUIET_MS=4000
export SRS_BASE_CLOCK_MHZ=104   # (fix round 1, I-3) the base clock is made up too: never the real PC's TSC, cpuinfo or acpi_cppc
V=$("$SBIN" --cpu-agreement-version)   # IR-4: never a literal
[ -n "$V" ] || { echo "ABORT: the service did not say its CPU agreement version"; exit 2; }
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
CFARGS=(governor=powersave epp=balance_performance)

conf() { if [ "$1" = admin ]; then printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"; else : >| "$CPUC"; fi; chmod 644 "$CPUC"; }
ini() {   # ini agreed|none|old
    local a=""
    [ "$1" = agreed ] && a="CPU Tuning Agreement=$V, 2026-12-09"
    [ "$1" = old ] && a="CPU Tuning Agreement=1, 2026-12-01"
    printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n%s\n[Tabs]\nLineup=Expert\n' "$a" >| "$INI"
}
machine() {   # machine [2ccd]
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system" "$R/sys/devices/system/machinecheck/machinecheck0" "$R/sys/class/hwmon/hwmon3"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf '1000.00 900.00\n' >"$R/proc/uptime"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "$MODEL" >"$R/proc/cpuinfo"
    echo 1 >"$R/sys/devices/system/machinecheck/machinecheck0/check_interval"
    echo k10temp >"$R/sys/class/hwmon/hwmon3/name"; echo 71250 >"$R/sys/class/hwmon/hwmon3/temp1_input"
    local i t cpu l3
    for i in 0 1 2 3 4 5 6 7; do for t in 0 1; do
        cpu=$((i + t * 8)); l3=0
        [ "${1:-}" = 2ccd ] && [ $i -ge 4 ] && l3=1
        mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
        echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
        echo $l3 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"
        echo "$i,$((i + 8))" >"$R/sys/devices/system/cpu/cpu$cpu/topology/thread_siblings_list"
        echo $l3 >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
    done; done
    mkdir -p "$SMU"; echo 20 >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    fakeco_all -10
}
fakeco_all() {
    local i; : >"$SMU/fake_co"
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 %d\n' "$i" "$1" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cos() { awk '$1 ~ /^0x00[0-7]00000$/ { printf "%s ", $2 }' "$SMU/fake_co" | sed 's/ $//'; }
cpufreq() { "$FCF" "$R" "${CFARGS[@]}" "$@" >/dev/null || { bad "the made-up cpufreq tree could not be built"; exit 1; }; }
pmtab() {   # pmtab PPT TDC EDC TCTL [VERSION] (C's indexes: PPT 2, TDC 8, EDC 61, Tctl 10)
    python3 -I - "$PMT" "$SMU/pm_table_version" "$1" "$2" "$3" "$4" "${5:-0x540104}" <<'EOF'
import struct, sys
t = [0.0] * 426
t[3], t[11], t[271], t[275] = 45.0, 52.0, 1.10, 1.10
t[2], t[8], t[61], t[10] = (float(x) for x in sys.argv[3:7])
open(sys.argv[1], "wb").write(struct.pack("<426f", *t))
open(sys.argv[2], "wb").write(struct.pack("<I", int(sys.argv[7], 0)))
EOF
}
pmv() { python3 -I -c 'import struct, sys
t = struct.unpack("<426f", open(sys.argv[1], "rb").read()[:1704])
v = t[{"ppt": 2, "tdc": 8, "edc": 61, "tctl": 10}[sys.argv[2]]]
print(int(v) if v == int(v) else v)' "$PMT" "$1" 2>/dev/null; }
alllim() { echo "$(pmv ppt) $(pmv tdc) $(pmv edc) $(pmv tctl)"; }
lsetl() { grep -E '	status 0x[0-9A-F]+ (set|ignored|busy) (ppt|tdc|edc|tctl) ' "$LOG" | sed -E 's/.*(set|ignored|busy) ((ppt|tdc|edc|tctl) [0-9]+).*/\2/'; }
lsets() { lsetl | grep -c .; }
cfw() { grep -c 'cpufreq/' "$LOG"; }
rd() { cat "$CF/$1" 2>/dev/null; }
S88="88 75 150 89"
stopsvc() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; FPID=; rm -f "$SOCK"; }
svc() {
    stopsvc; : >"$LOG"
    env SRS_BURNERD_TEST_EXT=d SRS_BURNERD_TEST_HEARTBEAT_MS=3000 "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$SBIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    local i
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
fresh() {   # fresh [2ccd|nopm] [VAR=VALUE ...]: every core -10, the limits 88/75/150/89, boost on, no records, no locks, quiet kernel log, a new service
    local kind=""
    case "${1:-}" in 2ccd|nopm) kind=$1; shift ;; esac
    stopsvc
    machine "$([ "$kind" = 2ccd ] && echo 2ccd)"; cpufreq
    if [ "$kind" = 2ccd ]; then   # the cpufreq tool writes one CCD: cores 4..7 go on a second one again
        local c; for c in 4 5 6 7 12 13 14 15; do echo 1 >"$R/sys/devices/system/cpu/cpu$c/topology/die_id"; echo 1 >"$R/sys/devices/system/cpu/cpu$c/cache/index3/id"; done
    fi
    [ "$kind" = nopm ] || pmtab 88 75 150 89
    rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"
    rm -f "$XDG_STATE_HOME"/srs/*.lock "$SRS_TEST_BENCH_LOCK" "$PKLOG" "$TMP/systemctl.log" "$TMP"/go-*
    : >"$KM"; : >"$KK"; : >"$PKLOG"
    conf admin; ini agreed
    svc "$@"
}
status_json() { timeout 30 "$SRS" cpu-tune status --json </dev/null 2>/dev/null; }
no_session() { status_json | python3 -I -c 'import json,sys; d=json.load(sys.stdin); s=d["cpu"].get("session"); sys.exit(0 if not s else 1)'; }
lock_free() { python3 -I -c 'import fcntl, sys
try:
    f = open(sys.argv[1], "a"); fcntl.flock(f, fcntl.LOCK_EX | fcntl.LOCK_NB)
except BlockingIOError: sys.exit(1)
except FileNotFoundError: pass' "$WLOCK"; }
holdlock() {   # holdlock FILE TEXT: another process holds a lock file (K = its PID)
    rm -f "$TMP/lock.ready"
    python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d %s\n" % (os.getpid(), sys.argv[3])); f.flush()
fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(120)' "$1" "$TMP/lock.ready" "$2" & K=$!
    for _ in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
}
unhold() { [ -n "$K" ] && { kill "$K" 2>/dev/null; wait "$K" 2>/dev/null; }; K=; }

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1200x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"

# start TAG [VAR=VALUE ...]: the window (--gui-open=cputune) in the background with the script $TMP/script-TAG (default signals)
start() {
    local tag=$1; shift
    rm -f "$TMP/gui-$tag.log"
    "$DFLSIG" INT,HUP,TERM env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKLOG "$@" \
        "SRS_TEST_CPW_SCRIPT=$TMP/script-$tag" "SRS_TEST_CPW_LOG=$TMP/gui-$tag.log" timeout 300 "$GUI" --gui-new --gui-open="${CW_OPEN:-cputune}" >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    for i in $(seq 1 120); do [ -s "$TMP/gui-$tag.log" ] && return 0; kill -0 "$GPID" 2>/dev/null || break; sleep 0.25; done
    bad "$tag: the CPU Tuning window never ran D's script (no pages, or the window ended)"
    kill -9 "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
    tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'
}
finish() {
    local tag=$1
    [ -n "$GPID" ] || return 0
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    [ $GRC -lt 128 ] && [ $GRC != 124 ] || bad "$tag: the window ended by a signal or the time limit (exit $GRC)"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
gui() { start "$@"; finish "$1"; }
srs_pid() { pgrep -P "$GPID" | head -1; }   # the window's own process (GPID is the timeout around it)
blk() { awk -v n="$2" '$0 == "> mark " n {on=1; next} /^> mark /{on=0} on' "$1"; }
# (release, owner 2026-12-10) the Check this CO result block of a dump: co-status, co-details and the details' further lines
cores() { sed -n '/^co-status:/,/^co-search-button:/p' "$1" | grep -v '^co-search-button:'; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -60; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -60; } || ok "$3"; }
is() { [ "$1" = "$2" ] && ok "$3" || bad "$3 (got \"$1\", want \"$2\")"; }
waitfor() { local i; for i in $(seq 1 $(( ${3:-15} * 5 ))); do grep -qF -- "$2" "$1" 2>/dev/null && return 0; sleep 0.2; done; return 1; }
script() { cat >|"$TMP/script-$1"; }

# ======================================================================================================================
# chain D Task 14: the Curve Optimizer page (cpw_co_gui.c): the per-core table and "Check this CO". CW_GUI_ONLY=co runs only these cases.
fakeco_core() { awk -v m="0x00$1""00000" -v v="$2" '$1 == m { $2 = v } { print }' "$SMU/fake_co" >|"$SMU/fake_co.new" && mv "$SMU/fake_co.new" "$SMU/fake_co"; }
cosets() { grep 'set core-mask' "$LOG" | sed -E 's/.*set core-mask (0x[0-9A-F]+) co (-?[0-9]+).*/\1 \2/'; }
masks() { cosets | awk '{print $1}' | sort -u | tr '\n' ' '; }
CCREC=$XDG_STATE_HOME/srs/core-cycler-run.json; CKREC=$XDG_STATE_HOME/srs/cpu-check-run.json
cx_case() {
echo "== open-co-search: C's button on the Curve Optimizer tab switches to the CO Search tab of Benchmarks & Stress (no second search UI)"
# it ends by a normal quit: Ctrl+Q in SRS's main window (gui_gtk.c's own path: gtk_widget_destroy of the main window) with the CO Search tab opened
# beside the CPU Tuning window - no Gtk-CRITICAL (a test-only quit that destroyed GTK's own tooltip window used to flood it; see cx2_case)
fresh
script cx <<EOF
wait-view 30
pause 1000
mark x0
dump
co-press open-co-search
pause 2000
mark x1
dump
touch $TMP/go-cx
pause 60000
EOF
start cx
for _ in $(seq 1 300); do [ -e "$TMP/go-cx" ] && break; sleep 0.1; done
wid=$(DISPLAY=$d timeout 10 xdotool search --onlyvisible --name "SRS System Information" 2>/dev/null | head -1)
DISPLAY=$d timeout 10 xdotool windowfocus "$wid" key --clearmodifiers ctrl+q
finish cx
blk "$TMP/gui-cx.log" x0 >"$TMP/x0"; blk "$TMP/gui-cx.log" x1 >"$TMP/x1"
has "$TMP/x0" "co-search-button: Open CO Search" "C's 'Open CO Search' button is on the tab"
is "$(grep -c '^co-search-ui:' "$TMP/x0")" 0 "  ... and D adds no search controls of its own"
has "$TMP/x1" "main: bench | tab 4 CO Search" "pressing it shows Benchmarks & Stress, tab 4: CO Search"
is "$(grep -c 'CRITICAL' "$TMP/gui-cx.out")" 0 "  ... and the Ctrl+Q quit logged no Gtk-CRITICAL (not one)"
}
# the script's own quit (cpw_gui.c / cpu_tuning_gui.c quit_srs) with a tooltip on screen: it must destroy SRS's windows only, never GTK's own
# tooltip window (GtkTooltip keeps a pointer to it: destroying it made the main window's hide log thousands of Gtk-CRITICAL, integrator item 1)
cx2_case() {
echo "== quit-with-tooltip: the test quit with the CO Search tab open, the CPU Tuning window up and a tooltip showing: no Gtk-CRITICAL"
fresh
script cy <<EOF
wait-view 30
pause 1000
co-press open-co-search
pause 1500
popup
touch $TMP/go-cy
wait-tooltip 8
quit
EOF
start cy
for _ in $(seq 1 300); do [ -e "$TMP/go-cy" ] && break; sleep 0.1; done
wid=$(DISPLAY=$d timeout 10 xdotool search --onlyvisible --name "SRS System Information" 2>/dev/null | head -1)
for rep in $(seq 1 8); do   # the pointer moves over the header bar until the window's script sees a tooltip (then it quits at once)
    for x in 1100 1130 1160 1190; do
        grep -q "^wait-tooltip: " "$TMP/gui-cy.log" 2>/dev/null && break 2
        DISPLAY=$d timeout 5 xdotool mousemove --window "$wid" $x $((20 + (rep % 3) * 12)); sleep 0.25
    done
done
finish cy
has "$TMP/gui-cy.out" "SRS-TEST: quit leaves GTK's own window alone: GtkWindow" "  ... a popup toplevel (as a menu's) was up at the quit and was left alone (only SRS's normal windows are destroyed)"
if grep -q "^wait-tooltip: yes" "$TMP/gui-cy.log"; then
    has "$TMP/gui-cy.out" "SRS-TEST: quit leaves GTK's own window alone: GtkTooltipWindow" "  ... a tooltip window was on screen at the quit, and the quit left it alone"
else echo "  note  no tooltip came up in this run (Xvfb has no window manager; a pointer tooltip is not certain): only the popup check above was exercised"; fi
is "$(grep -c 'CRITICAL' "$TMP/gui-cy.out")" 0 "  ... no Gtk-CRITICAL after the script's quit with a tooltip showing"
}
co_cases() {
echo "== co-table: 8 rows at the start values; core 3 to -12 + Apply: one set, the bar says 'core 3 CO -12'"
fresh; rm -f "$CCREC" "$CKREC"
script ct <<'EOF'
wait-view 30
wait-co 30
pause 1000
mark t0
dump
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1200
mark t1
dump
back
wait-closed 60
quit
EOF
gui ct
blk "$TMP/gui-ct.log" t0 >"$TMP/t0"; blk "$TMP/gui-ct.log" t1 >"$TMP/t1"
is "$(grep -cE '^co row [0-7]: start -10 \| now -10 \| set -10 \| \| input' "$TMP/t0")" 8 "8 rows, each at its start value -10, each an input"
has "$TMP/t0" "co-range: (-30 .. 0)" "the range from the service: the session floor -30 to 0"
has "$TMP/t0" "co-apply: enabled" "Apply can be pressed"
has "$TMP/t1" "core 3 CO -12" "after Apply the bar says core 3 CO -12"
has "$TMP/t1" "co row 3: start -10 | now -12 |" "  ... and the table: core 3 now -12"
is "$(cosets | tr '\n' ' ')" "0x00300000 -12 0x00300000 -10 " "the made-up SMU: one set (core 3 -12), then the return (-10)"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "every core back at -10"

echo "== co-positive-cell: typing 3 shows the refusal; nothing is sent"
fresh
script cp <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 2 3
co-press apply
pause 1500
mark p1
dump
quit
EOF
gui cp
blk "$TMP/gui-cp.log" p1 >"$TMP/p1"
has "$TMP/p1" "co row 2: start -10 | now -10 | set 3 | SRS never sets a CO above 0 |" "core 2 at 3: the cell says SRS never sets a CO above 0"
has "$TMP/p1" "co-note: Not sent - core 2: SRS never sets a CO above 0" "  ... Apply sends nothing, and says why"
is "$(cosets | grep -c .)" 0 "  ... no CO set in the made-up SMU's log"
no_session && ok "  ... no session begun" || bad "  ... a session was begun"

echo "== co-positive-start (L2): a core whose start value is +2 accepts +2 (its own start value, the return of that core); +3 is refused"
fresh; fakeco_core 5 2
script cq <<'EOF'
wait-view 30
wait-co 30
pause 1000
mark q0
dump
co 5 2
pause 300
mark q1
dump
co 5 3
pause 300
mark q2
dump
co-press apply
pause 1500
mark q3
dump
quit
EOF
gui cq
for m in q0 q1 q2 q3; do blk "$TMP/gui-cq.log" $m >"$TMP/$m"; done
has "$TMP/q0" "co row 5: start 2 | now 2 | set 2 | |" "core 5 starts at +2 (the made-up SMU)"
has "$TMP/q1" "co row 5: start 2 | now 2 | set 2 | | input" "+2 typed in core 5: accepted (its own start value)"
has "$TMP/q2" "co row 5: start 2 | now 2 | set 3 | SRS never sets a CO above 0 |" "+3 in core 5: refused in the cell"
has "$TMP/q3" "co-note: Not sent - core 5: SRS never sets a CO above 0" "  ... Apply sends nothing"
is "$(cosets | grep -c .)" 0 "  ... no CO set"

echo "== co-floor-cell: -31 with the floor -30 shows 'lowest -30 (the administrator's limit)'; a core's own start value below the floor is accepted"
fresh; fakeco_core 6 -40
script cf <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 1 -31
co 6 -40
pause 300
mark f1
dump
co-press apply
pause 1500
mark f2
dump
quit
EOF
gui cf
blk "$TMP/gui-cf.log" f1 >"$TMP/f1"; blk "$TMP/gui-cf.log" f2 >"$TMP/f2"
has "$TMP/f1" "co row 1: start -10 | now -10 | set -31 | lowest -30 (the administrator's limit) |" "core 1 at -31: lowest -30 (the administrator's limit)"
has "$TMP/f1" "co row 6: start -40 | now -40 | set -40 | |" "core 6 starts at -40 (below the floor): its own start value is accepted"
has "$TMP/f2" "co-note: Not sent - core 1: lowest -30 (the administrator's limit)" "  ... Apply sends nothing, and says why"
is "$(cosets | grep -c .)" 0 "  ... no CO set"

echo "== co-order: core 0 -5 (from -10) and core 1 -20: core 0 (toward 0) is written first"
fresh
script co <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 1 -20
co 0 -5
co-press apply
wait-open 60
wait-idle 30
pause 1200
mark o1
dump
back
wait-closed 60
quit
EOF
gui co
has "$TMP/gui-co.log" "core 0 CO -5, core 1 CO -20" "the bar: core 0 CO -5, core 1 CO -20"
is "$(cosets | head -2 | tr '\n' ' ')" "0x00000000 -5 0x00100000 -20 " "the made-up SMU: core 0 -5 first (toward 0), then core 1 -20"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... every core back after Back to BIOS values"

echo "== check-this-co: C's clock-stretch check, then the Core Cycler's Standard set on core 3 (1 s loads); the session stays open, nothing else is written"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script ck <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1200
mark k0
dump
co-press check
wait-dialog-title Check this CO 30
mark k0d
dialog
dialog-press Start
wait-check-phase stretch 30
mark k1
dump
wait-check-phase cycler 90
pause 1200
mark k2
dump
wait-check-done 120
pause 1200
mark k3
dump
back
wait-closed 60
quit
EOF
gui ck SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for m in k0 k0d k1 k2 k3; do blk "$TMP/gui-ck.log" $m >"$TMP/$m"; done
has "$TMP/k0" "co row 3: start -10 | now -12 | set -12 | | input | tick on" "the tick: core 3 (its value differs from its start value) is ticked"
has "$TMP/k0" "co row 0: start -10 | now -10 | set -10 | | input | tick off" "  ... core 0 is not"
has "$TMP/k0d" "text: Check this CO on core 3: the clock stretch check of the Checks tab" "the question names the cores and the check in the guide's words"
hasnt "$TMP/gui-ck.log" "C's clock" "  ... and no internal chain name anywhere on the page"
has "$TMP/k1" "co-run: stretch" "C's clock-stretch check runs first"
has "$TMP/k1" "checks running: 1" "  ... and C's Checks tab shows a check running"
has "$TMP/k1" "co-apply: greyed" "  ... Apply is greyed during it"
has "$TMP/k2" "co-run: cycler" "then the Core Cycler's Standard set"
has "$TMP/k2" "co-apply: greyed" "  ... Apply is greyed during it"
has "$TMP/k2" "co-check: greyed" "  ... and Check this CO"
has "$TMP/k2" "session: open" "  ... the session is open during the run"
has "$TMP/k3" "co-run: none" "the run ended"
has "$TMP/k3" "co-status: Core 3: PASSED - no errors on this core in either test." "the result, verdict first in plain words: \"Core 3: PASSED - no errors on this core in either test.\""
has "$TMP/k3" "co-details: - Clock stretch check (" "  ... then what the clock stretch check found"
has "$TMP/k3" "- Core Cycler, Standard set (" "  ... and what the Core Cycler's Standard set found"
cores "$TMP/k3" | grep -q 'Standard set ([0-9]* s): no errors, no machine checks' && ok "  ... \"no errors, no machine checks\"" || bad "  ... the Core Cycler line: $(cores "$TMP/k3")"
has "$TMP/k3" "This check did not change your CO values." "  ... and that the check changed no CO value"
cores "$TMP/k3" | grep -iqE 'fail|ended early|did not start|not started|Finished:' && bad "a PASS shows a failed-sounding word or the Core Cycler's own status line: $(cores "$TMP/k3")" \
    || ok "  ... a PASS shows no \"fail\", \"ended early\", \"did not start\" and no Core Cycler status line"
printf '%s\n' "---- PASS (k3)" "$(cores "$TMP/k3")" >>"$TMP/co-wording.txt"
has "$TMP/k3" "session: open" "the session is still open after the run"
has "$TMP/k3" "core 3 CO -12" "  ... with core 3 at -12"
has "$TMP/k3" "co-apply: enabled" "  ... and Apply can be pressed again"
grep -q '"stretch"' "$CKREC" 2>/dev/null && ok "cpu-check-run.json has the stretch result" || bad "cpu-check-run.json: $(head -c 300 "$CKREC" 2>/dev/null)"
grep -q '"state":"done"' "$CCREC" 2>/dev/null && ok "core-cycler-run.json: done" || bad "core-cycler-run.json: $(head -c 300 "$CCREC" 2>/dev/null)"
grep -q '"preset":1' "$CCREC" 2>/dev/null && ok "  ... the Standard preset" || bad "  ... preset: $(grep -o '"preset":[0-9]*' "$CCREC")"
grep -q '"core":3,[^}]*"co":-12,' "$CCREC" 2>/dev/null && ok "  ... core 3 tested at CO -12 (the CO read made during the session, for the Core Cycler's record)" || bad "  ... core 3's row: $(grep -o '{"core":3,[^}]*' "$CCREC" | head -1)"
is "$(masks)" "0x00300000 " "no other core was written (only core 3: -12 and its return)"
is "$(cosets | grep -c .)" 2 "  ... exactly two CO sets in all: the Apply and the return (none during the Check)"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "every core back after Back to BIOS values"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "bench.lock still there: $(cat "$SRS_TEST_BENCH_LOCK")" || ok "bench.lock let go after the run"

echo "== check-this-co-gates (M8): during the run Stress & Burnin's Start is greyed naming the load; C's Checks tab shows the check; bench.lock is held"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cg <<EOF
wait-view 30
wait-co 30
pause 1000
co-tick 0 on
co-tick 1 on
co-tick 2 on
co-tick 3 on
co-tick 4 on
co-tick 5 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase stretch 30
pause 1500
mark g1
dump
touch $TMP/go-cg1
wait-check-phase cycler 90
pause 2500
mark g2
dump
touch $TMP/go-cg2
wait-check-done 180
pause 1500
quit
EOF
CW_OPEN=stressburn,cputune start cg SRS_TEST_BENCH_AUTO=none SRS_TEST_TERMS_ANSWER=agree SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 600); do [ -e "$TMP/go-cg1" ] && break; sleep 0.1; done
gl1=$(grep "SRS-TEST: gate stressburn" "$TMP/gui-cg.out" | tail -1); bl1=; bln=0
for _ in 1 2 3 4 5 6 7 8 9 10; do b=$(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null); [[ "$b" == *"Check this CO"* ]] && bln=$((bln + 1)) || bl1="$bl1 '$b'"; sleep 0.25; done
for _ in $(seq 1 900); do [ -e "$TMP/go-cg2" ] && break; sleep 0.1; done
bl2=$(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null); gl2=$(grep "SRS-TEST: gate stressburn" "$TMP/gui-cg.out" | tail -1)
finish cg
blk "$TMP/gui-cg.log" g1 >"$TMP/g1"; blk "$TMP/gui-cg.log" g2 >"$TMP/g2"
has "$TMP/g1" "co-run: stretch" "(the stretch check of 6 cores runs)"
has "$TMP/g1" "gate limits: Change CPU settings between tests: Check this CO is running on the Curve Optimizer tab" "(C1) the Limits tab's Apply is greyed by the run itself"
has "$TMP/g1" "apply-limits: greyed" "  ... Apply limits greyed"
has "$TMP/g1" "checks running: 1" "C's Checks tab shows a check running"
[[ "$gl1" == *"start=0"* && "$gl1" == *"CPU check is running"* ]] && ok "during the stretch check: Stress & Burnin's Start is greyed, naming a CPU check" || bad "Stress & Burnin during the stretch check: ${gl1:-no gate line}"
is "$bln" 10 "  ... bench.lock names the run in all 10 samples over 2.5 s of the stretch part (I1: the main window keeps it)${bl1:+ - missing:$bl1}"
has "$TMP/g2" "co-run: cycler" "(the Core Cycler part runs)"
[[ "$gl2" == *"start=0"* && "$gl2" == *"Core Cycler"* ]] && ok "during the Core Cycler part: Stress & Burnin's Start is greyed, naming the Core Cycler" || bad "Stress & Burnin during the Core Cycler part: ${gl2:-no gate line}"
[[ "$bl2" == *"Check this CO"* ]] && ok "  ... bench.lock still held" || bad "  ... bench.lock: '$bl2'"
has "$TMP/g2" "apply-limits: greyed" "  ... Apply limits still greyed in the Core Cycler part"
is "$(cosets | grep -c .)" 0 "the check wrote nothing"

echo "== check-this-co-sigterm (M8): SIGTERM during the run stops it within 2 s, its record says stopped, the start values are back"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cs <<EOF
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1000
co-tick 0 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase cycler 90
touch $TMP/go-cs
pause 60000
EOF
start cs SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 900); do [ -e "$TMP/go-cs" ] && break; sleep 0.1; done
pid=$(srs_pid); t0=$(date +%s%N); [ -n "$pid" ] && kill -TERM "$pid"
st=""; for _ in $(seq 1 100); do grep -q '"state":"stopped"' "$CCREC" 2>/dev/null && { st=$(( ($(date +%s%N) - t0) / 1000000 )); break; }; sleep 0.02; done
wait "$GPID" 2>/dev/null; GPID=
srs_glib_check "$TMP/gui-cs.out" "check-sigterm" || fail=1
[ -n "$st" ] && [ "$st" -le 2000 ] && ok "SIGTERM: the Core Cycler record says stopped after $st ms (at most 2 s)" || bad "SIGTERM: core-cycler-run.json '${st:-never}' ms: $(head -c 200 "$CCREC" 2>/dev/null)"
has "$TMP/gui-cs.out" "SRS-TEST: cpu writes: shutdown done" "  ... D's shutdown ran"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... the session's start values are back"
no_session && ok "  ... no session in status" || bad "  ... a session is still open"
lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "  ... bench.lock still there: $(cat "$SRS_TEST_BENCH_LOCK")" || ok "  ... bench.lock let go"

echo "== check-this-co-close: the close button during the Core Cycler part asks Stop it / Keep running; Keep stays, Stop stops it and closes"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cw <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1000
co-tick 0 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase cycler 90
co-closewin
wait-dialog-title Check this CO is still running 30
mark w1
dialog
dialog-press Keep
pause 1000
mark w2
dump
co-closewin
wait-dialog-title Check this CO is still running 30
dialog-press Stop
wait-note Back to BIOS values 60
pause 1000
mark w3
dump
quit
EOF
gui cw SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for m in w1 w2 w3; do blk "$TMP/gui-cw.log" $m >"$TMP/$m"; done
has "$TMP/w1" "text: Stop it and close the window, or keep it running and stay here?" "the close button asks Stop it / Keep running"
has "$TMP/w2" "window: open" "Keep running: the window stays"
has "$TMP/w2" "co-run: cycler" "  ... and the run goes on"
has "$TMP/w3" "window: (none)" "Stop it: the window closes"
grep -q '"state":"stopped"' "$CCREC" 2>/dev/null && ok "  ... the Core Cycler record says stopped" || bad "  ... core-cycler-run.json: $(head -c 200 "$CCREC" 2>/dev/null)"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... and the start values are back"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "  ... bench.lock still there: $(cat "$SRS_TEST_BENCH_LOCK")" || ok "  ... bench.lock let go"

echo "== check-this-co-stop: Stop check ends the Core Cycler part (the session stays); Back to BIOS values during a run stops it too"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cb <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1000
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase cycler 90
pause 500
co-press stop
wait-check-done 60
pause 1200
mark b1
dump
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase cycler 90
pause 500
back
wait-check-done 60
wait-closed 60
pause 1200
mark b2
dump
quit
EOF
gui cb SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
blk "$TMP/gui-cb.log" b1 >"$TMP/b1"; blk "$TMP/gui-cb.log" b2 >"$TMP/b2"
has "$TMP/b1" "co-status: Core 3: STOPPED - Stop was pressed before the Core Cycler part finished, so there is no result." "Stop check: \"Core 3: STOPPED - Stop was pressed ...\", no result"
cores "$TMP/b1" | grep -q 'PASSED' && bad "  ... a stopped run says PASSED" || ok "  ... never PASSED"
printf '%s\n' "---- STOPPED (b1)" "$(cores "$TMP/b1")" >>"$TMP/co-wording.txt"
has "$TMP/b1" "co-run: none" "  ... nothing runs"
has "$TMP/b1" "session: open" "  ... the session stays open"
has "$TMP/b1" "core 3 CO -12" "  ... with core 3 at -12"
has "$TMP/b2" "Core 3: STOPPED - Back to BIOS values was pressed" "Back to BIOS values during a run: \"Core 3: STOPPED - Back to BIOS values was pressed ...\""
has "$TMP/b2" "Note: your CPU values changed while the check ran" "  ... and the plain note that the values changed during the check"
printf '%s\n' "---- STOPPED by Back to BIOS values (b2)" "$(cores "$TMP/b2")" >>"$TMP/co-wording.txt"
has "$TMP/b2" "session: none" "  ... and the session ended"
grep -q '"state":"stopped"' "$CCREC" 2>/dev/null && ok "  ... the Core Cycler record says stopped" || bad "  ... core-cycler-run.json: $(head -c 200 "$CCREC" 2>/dev/null)"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... every core back at its start value"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "  ... bench.lock still there: $(cat "$SRS_TEST_BENCH_LOCK")" || ok "  ... bench.lock let go"

echo "== co-writer: another SMU program runs: the window makes no CO read on its own (as the Per core tab), and says so"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
script cz <<'EOF'
wait-view 30
pause 4000
dump
quit
EOF
gui cz
has "$TMP/gui-cz.log" "co-reason: CO: not read while another SMU program runs (" "the reason line says the CO is not read beside another SMU program"
has "$TMP/gui-cz.log" "co rows: 0" "  ... and no values are shown"
is "$(grep -c 'rsmu_cmd.*result' "$LOG")" 0 "  ... the service read nothing from the SMU for this window"
rm -rf "$R/proc/4242"

echo "== check-this-co-handover (C1): a slow CO read: the Core Cycler part starts as the clock stretch part ends; one owner lock all the time, no Limits write, no benchmark start"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"; rm -f "$TMP/samp.stop"
python3 -I - "$XDG_STATE_HOME/srs/cpu-check.lock" "$XDG_STATE_HOME/srs/core-cycler.lock" "$SRS_TEST_BENCH_LOCK" "$TMP/samp.stop" >"$TMP/samp.log" 2>&1 <<'PY2' & P=$!
import os, sys, time
def held(path):   # read /proc/locks only (a probe that took the lock could disturb the run)
    try:
        st = os.stat(path)
    except OSError:
        return 0
    key = "%02x:%02x:%d" % (os.major(st.st_dev), os.minor(st.st_dev), st.st_ino)
    try:
        # (fix round 3) only an EXCLUSIVE flock (WRITE) is a run holding its lock; the load gate's probes (rr_lock_busy, rr_lock_share) take a
        # SHARED one (READ) for an instant, and counting those made a free lock look held after the run had ended
        return int(any(f[1] == "FLOCK" and f[3] == "WRITE" and f[5] == key for f in (l.split() for l in open("/proc/locks")) if len(f) > 5))
    except OSError:
        return 0
def own():
    try:
        return open(sys.argv[3]).read().strip().endswith("Check this CO")
    except OSError:
        return False
# (fix round 2) one sample takes a few ms (two reads of /proc/locks), so its lock state and the bench.lock text are not read at the same
# moment. bench.lock is read BEFORE and AFTER the locks, and the sample counts as "lost" only when both reads miss the run's line: the
# run's first and last moments (an owner lock taken or let go within the sample) then cannot look like a loss, while a loss that lasts
# the whole sample still shows
while not os.path.exists(sys.argv[4]):
    b1 = own()
    ck, cc = held(sys.argv[1]), held(sys.argv[2])
    b2 = own()
    print("%.3f %d %d %s" % (time.time(), ck, cc, "own" if b1 or b2 else "other"), flush=True)
    time.sleep(0.02)
PY2
script ch <<EOF
wait-view 30
wait-co 30
pause 1000
co-tick 2 on
co-tick 3 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase stretch 30
pause 500
mark h1
dump
set PPT 80
press apply-limits
wait-check-phase cycler 60
pause 300
mark h2
dump
press apply-limits
wait-check-done 120
pause 1500
touch $TMP/samp.stop
quit
EOF
CW_OPEN=crypto,cputune gui ch SRS_TEST_BENCH_AUTO=none SRS_TEST_CPW_CO_DELAY_MS=5000 SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
touch "$TMP/samp.stop"; wait "$P" 2>/dev/null; P=
blk "$TMP/gui-ch.log" h1 >"$TMP/h1"; blk "$TMP/gui-ch.log" h2 >"$TMP/h2"
res=$(python3 -I - "$TMP/samp.log" <<'PY2'
rows = [l.split() for l in open(__import__("sys").argv[1]) if len(l.split()) == 4]
ck = [i for i, r in enumerate(rows) if r[1] == "1"]; cc = [i for i, r in enumerate(rows) if r[2] == "1"]
if not ck or not cc: print("no-run %d %d" % (len(ck), len(cc))); raise SystemExit
a, b = ck[0], cc[-1]
gap = best = 0.0; t0 = None; both = 0; lost = 0
for r in rows[a:b + 1]:
    t = float(r[0])
    if r[1] == "1" and r[2] == "1": both += 1
    if r[1] == "0" and r[2] == "0":
        t0 = t if t0 is None else t0; best = max(best, t - t0)
    else:
        t0 = None
        if r[3] != "own": lost += 1
print("gap %.2f both %d lost %d samples %d" % (best, both, lost, b - a + 1))
PY2
)
set -- $res
[ "$1" = gap ] && python3 -I -c 'import sys; sys.exit(0 if float(sys.argv[1]) <= 0.1 else 1)' "$2" && ok "(C1) from the clock stretch part to the end of the Core Cycler part an owner lock is held all the time (longest gap $2 s; at most 0.1 s, under the 20 ms sampling plus one 50 ms tick)" || bad "(C1) the hand-over: $res"
[ "${1:-}" = gap ] && [ "$4" = 0 ] && ok "  ... never both at once" || bad "  ... both locks at once: $res"
[ "${1:-}" = gap ] && [ "$6" = 0 ] && ok "  ... bench.lock names the run in every sample while a part runs ($8 samples)" || bad "  ... bench.lock: $res"
has "$TMP/gui-ch.out" "SRS-TEST: check this co: begun" "(the run began)"
hasnt "$TMP/gui-ch.out" "SRS-TEST: check this co: bench.lock taken again" "(fix round 2) bench.lock was never let go during the run (the Core Cycler part did not have to take it back)"
has "$TMP/gui-ch.out" "SRS-TEST: check this co: begun (bench.lock taken before cpu-check.lock)" "(fix round 2) bench.lock was this run's before the check took its own lock (no first moment without it)"
has "$TMP/h1" "co-run: stretch" "(the clock stretch part)"
has "$TMP/h2" "co-run: cycler" "the Core Cycler part started although the slow CO read had not come (no wait)"
has "$TMP/gui-ch.log" "press apply-limits: greyed" "the Limits tab's Apply could not be pressed during the run"
is "$(lsets)" 0 "  ... no limit was written"
grep -q '"co":-1000' "$CCREC" 2>/dev/null || grep -q '"co_line":"CO: not read' "$CCREC" 2>/dev/null && ok "  ... the Core Cycler record says the CO was not read (it had not come)" || bad "  ... core-cycler-run.json: $(head -c 300 "$CCREC")"
# (fix round 2) the main window prints one block of gate lines a second, ended by "SRS-TEST: load NAME" (NAME = the load it counts as running).
# Every block of the run must show no pressable Run page and a load. The one exception is a LAST block with "load none" after the Core Cycler
# part was seen running: that engine stops counting as running in its own thread, up to one 50 ms tick before this page prints "over", and
# then no load of the run is left (Run may be pressed). A "load none" anywhere earlier, at the hand-over included, still fails
gres=$(sed -n '/SRS-TEST: check this co: begun/,/SRS-TEST: check this co: over/p' "$TMP/gui-ch.out" | python3 -I -c '
import sys
blocks, cur = [], []
for l in sys.stdin:
    if l.startswith("SRS-TEST: gate ") and "stressburn" not in l: cur.append("start=1" in l)
    elif l.startswith("SRS-TEST: load "):
        blocks.append((l.split()[2], any(cur))); cur = []
seen_cc = False; bad = []
for i, (load, press) in enumerate(blocks):
    if load == "Core": seen_cc = True
    tail = i == len(blocks) - 1 and load == "none" and seen_cc
    if (press or load == "none") and not tail: bad.append("%d:%s%s" % (i, load, "+pressable" if press else ""))
print("blocks %d bad %s tail %s" % (len(blocks), ",".join(bad) or "-", "yes" if blocks and blocks[-1][0] == "none" else "no"))')
[[ "$gres" == "blocks "* && "$gres" != "blocks 0 "* && "$gres" == *" bad - "* ]] && ok "(C1) during the whole run the benchmark pages' Run could not be pressed and a load was always counted ($gres)" || bad "(C1) the benchmark pages during the run: $gres"

echo "== check-this-co-red (M2): a machine-check error in the clock stretch part ends the run: the Core Cycler part does not start"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cr <<EOF
wait-view 30
wait-co 30
pause 1000
co-tick 0 on
co-tick 1 on
co-tick 2 on
co-tick 3 on
co-tick 4 on
co-tick 5 on
co-tick 6 on
co-tick 7 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase stretch 30
touch $TMP/go-cr
wait-check-done 90
pause 1000
mark r1
dump
quit
EOF
start cr SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 300); do [ -e "$TMP/go-cr" ] && break; sleep 0.1; done
sleep 1.5
python3 -I - "$HERE/fixtures/mce-zen4-mixed.txt" >>"$TMP/ckkmsg" <<'PY2'
import sys
seq = 0
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY2
finish cr
blk "$TMP/gui-cr.log" r1 >"$TMP/r1"
grep -qE '^(co-status: )?Core [0-9]: FAILED - the clock stretch check saw [0-9]+ machine-check errors? on this core\. What to do: raise this core.s CO by 1 or 2 steps toward 0 and check again\.' "$TMP/r1" \
    && ok "a machine-check error in the clock stretch part: \"Core N: FAILED - the clock stretch check saw N machine-check errors on this core. What to do: ...\"" || bad "the FAILED line: $(cores "$TMP/r1")"
grep -qE "^(co-status: )?Cores? [0-9, -]+: NOT FINISHED - the clock stretch check found no error, but the Core Cycler part was not run: the clock stretch check found an error on another core, so the run ended there\.$" "$TMP/r1" && ok "  ... the other cores: one grouped NOT FINISHED line, with the reason (review I-2)" || bad "the grouped NOT FINISHED line: $(cores "$TMP/r1")"
is "$(grep -c 'NOT FINISHED' "$TMP/r1")" 1 "  ... one NOT FINISHED line for all of those cores"
is "$(cores "$TMP/r1" | grep -cE '^(co-status: )?Cores? [0-9]')" 2 "  ... (review I-2) all 8 cores ticked: two verdict lines (FAILED + the grouped NOT FINISHED), nothing cut"
grep -qE '^(co-status: )?Cores? [0-9, -]+: NOT FINISHED .*so the run ended there\.$' "$TMP/r1" && ok "  ... the NOT FINISHED line ends whole (\"... so the run ended there.\")" || bad "  ... the NOT FINISHED line was cut"
cores "$TMP/r1" | grep -q 'PASSED' && bad "  ... a core says PASSED" || ok "  ... no core says PASSED"
printf '%s\n' "---- FAILED in the clock stretch part (r1)" "$(cores "$TMP/r1")" >>"$TMP/co-wording.txt"
[ -e "$CCREC" ] && bad "  ... core-cycler-run.json was written: $(head -c 200 "$CCREC")" || ok "  ... the Core Cycler part never started (no record)"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "  ... bench.lock still there" || ok "  ... bench.lock let go"

echo "== check-this-co-sigterm-stretch (M1): SIGTERM during the clock stretch part: stopped, its record says so, the start values are back"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cu <<EOF
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1000
co-tick 0 on
co-tick 1 on
co-tick 2 on
co-tick 4 on
co-tick 5 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase stretch 30
pause 1500
touch $TMP/go-cu
pause 60000
EOF
start cu SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 600); do [ -e "$TMP/go-cu" ] && break; sleep 0.1; done
pid=$(srs_pid); [ -n "$pid" ] && kill -TERM "$pid"
wait "$GPID" 2>/dev/null; GPID=
srs_glib_check "$TMP/gui-cu.out" "sigterm-stretch" || fail=1
has "$TMP/gui-cu.out" "SRS-TEST: signal 15: stopping a CPU check" "SIGTERM in the clock stretch part: SRS stops the check"
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); s=d.get("stretch",{}); sys.exit(0 if s.get("stopped") is True else 1)' "$CKREC" 2>/dev/null && ok "  ... cpu-check-run.json's stretch result says stopped" || bad "  ... cpu-check-run.json: $(head -c 300 "$CKREC" 2>/dev/null)"
[ -e "$CCREC" ] && bad "  ... the Core Cycler part started: $(head -c 200 "$CCREC")" || ok "  ... the Core Cycler part never started"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... the session's start values are back"
no_session && ok "  ... no session in status" || bad "  ... a session is still open"
[ -s "$SRS_TEST_BENCH_LOCK" ] && bad "  ... bench.lock still there: $(cat "$SRS_TEST_BENCH_LOCK")" || ok "  ... bench.lock let go"

echo "== (review I-2) check-this-co-8: all 8 cores, Back to BIOS values during the run: one grouped STOPPED line and the whole values-changed Note"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script c8 <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1000
co-tick 0 on
co-tick 1 on
co-tick 2 on
co-tick 4 on
co-tick 5 on
co-tick 6 on
co-tick 7 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase stretch 30
pause 1500
back
wait-check-done 60
wait-closed 60
pause 1200
mark e8
dump
quit
EOF
gui c8 SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
blk "$TMP/gui-c8.log" e8 >"$TMP/e8"
has "$TMP/e8" "co-status: Cores 0-7: STOPPED - Back to BIOS values was pressed (the values it was checking are being removed) before the clock stretch check finished, so there is no result." \
    "8 cores stopped: one line, \"Cores 0-7: STOPPED - ...\""
grep -qxF "Note: your CPU values changed while the check ran (you applied a change, pressed Back to BIOS values, or the session ended), so this result may not be for the values you set." "$TMP/e8" \
    && ok "  ... and the values-changed Note is there whole (nothing cut)" || bad "  ... the Note: $(cores "$TMP/e8")"
printf '%s\n' "---- 8 cores STOPPED by Back to BIOS values (e8)" "$(cores "$TMP/e8")" >>"$TMP/co-wording.txt"

echo "== (release, owner 2026-12-10) check-this-co-fail-cycler: a machine-check error in the Core Cycler part: \"Core 3: FAILED\" with what to do"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"
script cf2 <<EOF
wait-view 30
wait-co 30
pause 1000
co-tick 3 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-check-phase cycler 90
touch $TMP/go-cf2
wait-check-done 120
pause 1000
mark f1
dump
quit
EOF
start cf2 SRS_TEST_CYCLER_SECS=2 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 900); do [ -e "$TMP/go-cf2" ] && break; sleep 0.1; done
python3 -I - "$HERE/fixtures/mce-zen4-mixed.txt" >>"$TMP/cckmsg" <<'PY2'
import sys
seq = 0
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY2
finish cf2
blk "$TMP/gui-cf2.log" f1 >"$TMP/f1"
has "$TMP/f1" "co-status: Core 3: FAILED - the Core Cycler reported: machine-check error" "\"Core 3: FAILED - the Core Cycler reported: machine-check error ...\""
has "$TMP/f1" "What to do: raise this core's CO by 1 or 2 steps toward 0 and check again." "  ... with what to do"
cores "$TMP/f1" | grep -q 'PASSED' && bad "  ... it says PASSED" || ok "  ... never PASSED"
printf '%s\n' "---- FAILED in the Core Cycler part (f1)" "$(cores "$TMP/f1")" >>"$TMP/co-wording.txt"
[ -n "${CW_WORDING_OUT:-}" ] && cp "$TMP/co-wording.txt" "$CW_WORDING_OUT" 2>/dev/null

echo "== check-this-co-ask-yes (M1): another process holds bench.lock; Yes, start it: the run goes on beside it, and its bench.lock line comes back"
fresh; rm -f "$CCREC" "$CKREC"; : >"$TMP/cckmsg"; : >"$TMP/ckkmsg"; sleep 120 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
script cy <<EOF
wait-view 30
wait-co 30
pause 1000
co-tick 3 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-dialog-title Another load is running 30
dialog-press Yes
wait-check-phase stretch 30
touch $TMP/go-cy
wait-check-done 120
pause 1000
mark y1
dump
quit
EOF
start cy SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1 SRS_TEST_CYCLER_KMSG=$TMP/cckmsg SRS_TEST_CPUSEE_KMSG=$TMP/ckkmsg
for _ in $(seq 1 600); do [ -e "$TMP/go-cy" ] && break; sleep 0.1; done
byl=$(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)
finish cy
blk "$TMP/gui-cy.log" y1 >"$TMP/y1"
[[ "$byl" == *"Check this CO"* ]] && ok "Yes: the run holds bench.lock while it goes" || bad "Yes: bench.lock during the run: '$byl'"
has "$TMP/gui-cy.out" "SRS-TEST: check this co: begun (bench.lock taken before cpu-check.lock)" "  ... taken after the Yes, before the check's own lock (fix round 2)"
has "$TMP/y1" "co-status: Core 3: PASSED - no errors on this core in either test." "  ... both parts ran: Core 3: PASSED"
grep -q "^$K Crypto Benchmark" "$SRS_TEST_BENCH_LOCK" && ok "  ... at the end the other process's bench.lock line is back" || bad "  ... bench.lock after the run: $(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)"
unhold; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== check-this-co-terms (I4): the load test terms not agreed: Check this CO starts nothing and shows the terms"
fresh; rm -f "$CCREC" "$CKREC"
sed -i '/^Accepted Load Test Terms=/d' "$INI"
script ct2 <<'EOF'
wait-view 30
wait-co 30
pause 1000
co-tick 3 on
co-press check
wait-dialog-title Load test terms 30
mark e1
dialog
dialog-press OK
wait-idle 30
pause 500
mark e2
dump
quit
EOF
gui ct2 SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1
blk "$TMP/gui-ct2.log" e1 >"$TMP/e1"; blk "$TMP/gui-ct2.log" e2 >"$TMP/e2"
has "$TMP/e1" "text: Stress tests and benchmarks: use at your own risk" "the terms are shown, in the Stress & Burnin / benchmark words"
has "$TMP/e2" "co-status: Not started: the load test terms were not agreed" "  ... not started"
[ -e "$CKREC" ] || [ -e "$CCREC" ] && bad "  ... a check record was written" || ok "  ... nothing ran"

echo "== co-back-to-start (M1): in a session, Apply sends a core back to its own start value"
fresh
script cs2 <<'EOF'
wait-view 30
wait-co 30
pause 1000
co 3 -12
co-press apply
wait-open 60
wait-idle 30
pause 1200
co 3 -10
co-press apply
wait-idle 30
pause 1200
mark s1
dump
back
wait-closed 60
quit
EOF
gui cs2
blk "$TMP/gui-cs2.log" s1 >"$TMP/s1"
is "$(cosets | head -2 | tr '\n' ' ')" "0x00300000 -12 0x00300000 -10 " "core 3 -12, then -10 (its start value) is sent"
has "$TMP/s1" "co row 3: start -10 | now -10 |" "  ... the table: core 3 back at its start value"
has "$TMP/s1" "none yet (the session is open)" "  ... the bar: no live change left"

echo "== check-this-co-ask: another process holds bench.lock: C's CPK_ASK makes the window ask; No starts nothing"
fresh; rm -f "$CCREC" "$CKREC"; sleep 120 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
script ca <<'EOF'
wait-view 30
wait-co 30
pause 1000
co-tick 3 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-dialog-title Another load is running 30
mark a1
dialog
dialog-press No
wait-idle 30
pause 1000
mark a2
dump
quit
EOF
gui ca SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1
blk "$TMP/gui-ca.log" a1 >"$TMP/a1"; blk "$TMP/gui-ca.log" a2 >"$TMP/a2"
has "$TMP/a1" "Crypto Benchmark" "the question names the other load (C's CPK_ASK words)"
has "$TMP/a1" "Start the check anyway?" "  ... and asks"
has "$TMP/a2" "co-status: Not started" "No: not started"
has "$TMP/a2" "co-run: none" "  ... nothing runs"
[ -e "$CKREC" ] && bad "  ... cpu-check-run.json was written" || ok "  ... no CPU check record"
[ -e "$CCREC" ] && bad "  ... core-cycler-run.json was written" || ok "  ... no Core Cycler record"
grep -q "^$K Crypto Benchmark" "$SRS_TEST_BENCH_LOCK" && ok "  ... bench.lock is still the other process's" || bad "  ... bench.lock: $(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)"
unhold; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== check-this-co-ask-race (follow-up): bench.lock taken early, then another process takes it before the check starts: C asks; No: nothing runs, this page holds nothing"
# (C's lg_ask asks only about ANOTHER process's bench.lock, so after this page took bench.lock before cpk_start the question can come only when another
# process takes it in between; SRS_TEST_CPW_BENCH_RACE writes that process's line right after this page's take)
fresh; rm -f "$CCREC" "$CKREC" "$SRS_TEST_BENCH_LOCK"; sleep 120 & K=$!
script cr2 <<'EOF'
wait-view 30
wait-co 30
pause 1000
co-tick 3 on
co-press check
wait-dialog-title Check this CO 30
dialog-press Start
wait-dialog-title Another load is running 30
mark q1
dump
dialog-press No
wait-idle 30
pause 1500
mark q2
dump
quit
EOF
gui cr2 "SRS_TEST_CPW_BENCH_RACE=$K Crypto Benchmark" SRS_TEST_CYCLER_SECS=1 SRS_TEST_CPUSEE_SECS=1
blk "$TMP/gui-cr2.log" q1 >"$TMP/q1"; blk "$TMP/gui-cr2.log" q2 >"$TMP/q2"
has "$TMP/q1" "gate limits: Change CPU settings between tests: Check this CO is running" "the run flag is set before bench.lock was taken (D's Apply greyed while C asks)"
has "$TMP/q2" "co-status: Not started - you chose not to run it beside the other load." "No: not started"
has "$TMP/q2" "co-run: none" "  ... nothing runs"
hasnt "$TMP/q2" "gate limits: Change CPU settings between tests: Check this CO is running" "  ... the run flag is cleared at once (D's Apply no longer greyed by it)"
is "$(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)" "$K Crypto Benchmark" "  ... bench.lock holds only the other process's line: no 'Check this CO' holder is left"
hasnt "$TMP/gui-cr2.out" "SRS-TEST: check this co: begun" "  ... no run began"
[ -e "$CKREC" ] || [ -e "$CCREC" ] && bad "  ... a check record was written" || ok "  ... no check record"
unhold; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== greyed-during-search: a held co-search.lock greys the table with the helper's words"
fresh
holdlock "$XDG_STATE_HOME/srs/co-search.lock" "co-search"
script cl <<'EOF'
wait-view 30
wait-co 30
pause 2500
dump
quit
EOF
gui cl
unhold; rm -f "$XDG_STATE_HOME/srs/co-search.lock"
has "$TMP/gui-cl.log" "co-reason: Change CPU settings between tests: a CO search is running in this or another SRS window" "the reason line: the load gate's words (a CO search)"
has "$TMP/gui-cl.log" "co row 3: start -10 | now -10 | set -10 | | greyed" "  ... the cells are greyed"
has "$TMP/gui-cl.log" "co-apply: greyed" "  ... Apply is greyed"
has "$TMP/gui-cl.log" "co-check: greyed" "  ... Check this CO is greyed (a CPU check cannot run beside a CO search)"

cx_case
cx2_case
}
# ======================================================================================================================
# chain D Task 15: the Profiles page (cpw_profiles_gui.c): save, compare, apply in the safe order, load into the tables, rename, delete.
# CW_GUI_ONLY=prof runs only these cases. Profiles live in the made-up HOME only ($PROFDIR).
profw() {   # profw NAME (the body on stdin): a profile file written by hand, as a user could (the folder 0700, the file 0600)
    mkdir -p "$PROFDIR"; chmod 700 "$PROFDIR"
    cat >|"$PROFDIR/$1.srscpu"; chmod 600 "$PROFDIR/$1.srscpu"
}
profhead() { printf '[CPU profile]\nname = %s\ncpu = %s\ncodename = 20\ncores = 8\nsaved = 2026-12-09 10:00\n' "$1" "$MODEL"; }
# the made-up hardware's write log, in order: CO sets, limit sets, boost / EPP writes
wseq() { grep -E 'set core-mask|	status 0x[0-9A-F]+ set (ppt|tdc|edc|tctl) |cpufreq/boost	|energy_performance_preference	' "$LOG" | sed -E \
    -e 's/.*set core-mask 0x00([0-7])00000 co (-?[0-9]+).*/core\1 \2/' -e 's/.*set (ppt|tdc|edc|tctl) ([0-9]+).*/\1 \2/' \
    -e 's/.*cpufreq\/boost	([01]).*/boost \1/' -e 's/.*policy([0-9]+)\/energy_performance_preference	([a-z_]+).*/epp\1 \2/' | tr '\n' ',' | sed 's/,$//'; }
noauto() { find "$HOME" \( -path '*autostart*' -o -name '*.service' -o -name '*.timer' \) -print 2>/dev/null | grep -c .; }
prof_cases() {
echo "== profiles-no-stale-line (M9) and no-startup: C's 'with CPU writes' line is gone, its 'Values in effect now' stays; the page says Nothing is applied at start-up"
fresh; rm -rf "$PROFDIR"
script pn <<'EOF'
wait-view 30
pause 2500
dump
quit
EOF
gui pn
L=$TMP/gui-pn.log
hasnt "$L" "ptab: Saved profiles arrive with CPU writes." "(M9) C's 'Saved profiles arrive with CPU writes.' is not shown"
has "$L" "ptab: Values in effect now" "  ... C's 'Values in effect now' list stays"
has "$L" "Nothing is applied at start-up; to have these values at every start, type them into the BIOS." "the page says: Nothing is applied at start-up"
has "$L" "Profiles are applied only when you press Apply." "  ... and: Profiles are applied only when you press Apply"
has "$L" "prof list: 0" "no profiles yet"
has "$L" "prof-apply: greyed" "  ... so Apply is greyed"
is "$(noauto)" 0 "no autostart file, unit or timer in the made-up HOME"
is "$(wseq)" "" "nothing was written"

echo "== profiles-save-apply: Save BIOS values; a copy with PPT 70 (and two CO changes, boost off) applies in the safe order; the bar; Back to BIOS values"
fresh; rm -rf "$PROFDIR"
script ps <<EOF
wait-view 30
wait-co 30
wait-prof-cpu 30
pause 1500
prof-press save-bios
wait-dialog-title Save BIOS values 30
dialog-type 0 bios
dialog-press Save
wait-prof bios 30
pause 300
mark s1
dump
touch $TMP/go-ps
wait-prof ppt70 30
prof-select ppt70
prof-press compare
pause 500
mark s2
dump
prof-press apply
wait-dialog-title Apply profile 30
mark s3
dialog
dialog-press Apply
wait-note Applied profile 120
wait-idle 60
pause 1200
mark s4
dump
prof-press save-current
wait-dialog-title Save current values 30
dialog-type 0 cur
dialog-press Save
wait-prof cur 30
prof-press save-bios
wait-dialog-title Save BIOS values 30
dialog-type 0 start
dialog-press Save
wait-prof start 30
back
wait-closed 120
pause 1000
mark s5
dump
quit
EOF
start ps
for _ in $(seq 1 600); do [ -e "$TMP/go-ps" ] && break; sleep 0.1; done
B=$PROFDIR/bios.srscpu
[ -f "$B" ] && ok "Save BIOS values wrote $B" || bad "no bios.srscpu"
for want in "name = bios" "cpu = $MODEL" "codename = 20" "cores = 8" "core3 = -10" "ppt_w = 88" "tdc_a = 75" "edc_a = 150" "tctl_c = 89" "boost = on" "epp = balance_performance"; do
    grep -qxF -- "$want" "$B" 2>/dev/null && ok "  ... $want" || bad "  ... no '$want' in the saved file"
done
[ "$(stat -c %a "$B" 2>/dev/null)" = 600 ] && ok "  ... the file is 0600" || bad "  ... the file is not 0600"
sed -e 's/^name = bios$/name = ppt70/' -e 's/^ppt_w = 88$/ppt_w = 70/' -e 's/^core2 = -10$/core2 = -5/' -e 's/^core1 = -10$/core1 = -20/' -e 's/^boost = on$/boost = off/' "$B" | profw ppt70
finish ps
L=$TMP/gui-ps.log
for m in s1 s2 s3 s4 s5; do blk "$L" $m >"$TMP/$m"; done
has "$TMP/s1" "prof row bios | fits this CPU" "the list: bios, fits this CPU"
has "$TMP/s1" "prof-note: Saved \"bios\"" "  ... the page says it was saved"
is "$(wseq | cut -d, -f1-4)" "core2 -5,ppt 70,core1 -20,boost 0" "the made-up hardware: core 2 -5 (toward 0), PPT 70 (lowered), core 1 -20 (away), boost off (the safe order, R-9)"
has "$TMP/s2" "prof-cmp: Setting                Profile              BIOS                 Now" "Show / compare: the CLI's table (Setting | Profile | BIOS | Now)"
grep -qE '^prof-cmp: PPT \(W\) +70 +88 +88 *$' "$TMP/s2" && ok "  ... PPT (W) 70 88 88" || bad "  ... no 'PPT (W) 70 88 88' row"
has "$TMP/s2" "prof-cmp: The plan (safe steps first): 4 steps." "  ... the CLI's plan line: 4 steps"
has "$TMP/s2" "prof-cmp:   1. Core 2 CO -5" "  ... step 1: core 2 -5 (toward 0)"
has "$TMP/s2" "prof-cmp:   2. PPT 70 W" "  ... step 2: PPT 70 W (lowered)"
has "$TMP/s2" "prof-cmp:   3. Core 1 CO -20" "  ... step 3: core 1 -20 (away from 0)"
has "$TMP/s2" "prof-cmp:   4. boost off" "  ... step 4: boost off"
has "$TMP/s2" "prof-apply: enabled" "  ... Apply can be pressed"
has "$TMP/s3" "dialog: Apply profile" "Apply shows the comparison and the steps first"
has "$TMP/s3" "4. boost off" "  ... with the ordered steps"
has "$TMP/s4" "bar: Live changes since" "the bar after the apply"
has "$TMP/s4" "PPT 70 W, core 1 CO -20, core 2 CO -5, boost off" "  ... PPT 70 W, core 1 CO -20, core 2 CO -5, boost off"
has "$TMP/s4" "note: Applied profile \"ppt70\": 4 steps" "  ... the note: Applied profile ppt70, 4 steps"
has "$TMP/s5" "bar: Live changes: none (BIOS values in use)" "Back to BIOS values: none"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "  ... every core back at -10"
is "$(alllim)" "$S88" "  ... every limit back"
is "$(rd boost)" 1 "  ... boost back on"
no_session && ok "  ... no session in status" || bad "  ... a session is still open"
is "$(noauto)" 0 "no-startup: after an apply, no autostart file, unit or timer in the made-up HOME"
for want in "ppt_w = 70" "core1 = -20" "core2 = -5" "boost = off"; do   # in the session: Save current = what SRS set
    grep -qxF -- "$want" "$PROFDIR/cur.srscpu" 2>/dev/null && ok "Save current in the session: $want" || bad "Save current in the session: no '$want'"
done
for want in "ppt_w = 88" "core1 = -10" "core2 = -10" "boost = on"; do   # ... and Save BIOS values = the session's start values
    grep -qxF -- "$want" "$PROFDIR/start.srscpu" 2>/dev/null && ok "Save BIOS values in the session: $want" || bad "Save BIOS values in the session: no '$want'"
done

echo "== profiles-equal-not-checked: TDC starts at 600 A, above the service's highest: a copy that changes only PPT is not greyed, and only PPT is sent"
fresh; pmtab 88 600 150 89; rm -rf "$PROFDIR"
{ profhead p70; printf '[Limits]\nppt_w = 70\ntdc_a = 600\n'; } | profw p70
script pq <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof p70 30
pause 2500
prof-select p70
pause 300
mark q1
dump
prof-press apply
wait-dialog-title Apply profile 30
dialog-press Apply
wait-note Applied profile 120
wait-idle 60
pause 800
mark q2
dump
back
wait-closed 120
quit
EOF
gui pq
L=$TMP/gui-pq.log
blk "$L" q1 >"$TMP/q1"; blk "$L" q2 >"$TMP/q2"
has "$TMP/q1" "prof-apply: enabled" "TDC 600 equals the value now (no step): Apply is not greyed for it"
has "$TMP/q2" "note: Applied profile \"p70\": 1 step (PPT 70 W)" "  ... one step: PPT 70 W"
is "$(wseq | cut -d, -f1)" "ppt 70" "  ... the made-up hardware: PPT 70 first"
grep -qE 'set tdc ' "$LOG" && bad "  ... a TDC write" || ok "  ... no TDC write"

echo "== profiles-other-cpu: a profile made on another CPU: Apply greyed with the reason; Load into the tables sends nothing"
fresh; rm -rf "$PROFDIR"
profw other <<'EOF'
[CPU profile]
name = other
cpu = AMD Ryzen 9 7950X 16-Core Processor
codename = 20
cores = 16
saved = 2026-12-01 10:00
[Curve Optimizer]
core3 = -12
[Limits]
ppt_w = 70
[Boost]
boost = off
EOF
script po <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof other 30
pause 1500
prof-select other
pause 300
mark o1
dump
prof-press apply
prof-press load
pause 1500
mark o2
dump
quit
EOF
gui po
L=$TMP/gui-po.log
blk "$L" o1 >"$TMP/o1"; blk "$L" o2 >"$TMP/o2"
has "$TMP/o1" "prof row other | NOT for this CPU: made on another CPU (AMD Ryzen 9 7950X 16-Core Processor, 16 cores)" "the list says: made on another CPU"
has "$TMP/o1" "prof-apply: greyed" "Apply is greyed"
has "$TMP/o1" "prof-reason: Apply is greyed: made on another CPU (AMD Ryzen 9 7950X 16-Core Processor, 16 cores)" "  ... with the reason"
has "$TMP/o1" "prof-load: enabled" "Load into the tables can be pressed"
has "$L" "prof-press apply: greyed" "  ... pressing Apply does nothing"
has "$TMP/o2" "lim PPT: start 88 W | now 88 W | set 70 |" "Load: the Limits table's PPT Set to is 70"
has "$TMP/o2" "co row 3: start -10 | now -10 | set -12 |" "  ... the CO table's core 3 Set to is -12"
has "$TMP/o2" "boost: off | input" "  ... boost off on the Limits tab"
has "$TMP/o2" "prof-note: Loaded \"other\" into the tables" "  ... the page says so"
is "$(wseq)" "" "  ... nothing was written"
no_session && ok "  ... no session begun" || bad "  ... a session was begun"

echo "== profiles-save-positive-bios (L2): core 5 starts at +2: Save BIOS values saves core 5 as not set, with the note; the file loads"
fresh; fakeco_core 5 2; rm -rf "$PROFDIR"
script pb <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
pause 1500
prof-press save-bios
wait-dialog-title Save BIOS values 30
dialog-type 0 posbios
dialog-press Save
wait-prof posbios 30
pause 300
mark b1
dump
quit
EOF
gui pb
L=$TMP/gui-pb.log
blk "$L" b1 >"$TMP/b1"
F=$PROFDIR/posbios.srscpu
[ -f "$F" ] && ok "posbios.srscpu was written" || bad "no posbios.srscpu"
grep -q '^core5 = ' "$F" 2>/dev/null && bad "  ... core 5 was saved" || ok "  ... core 5 is not set in the file"
has "$F" "# core5: BIOS CO +2 is not saved (SRS never sets a CO above 0)" "  ... the file carries the note"
has "$F" "core4 = -10" "  ... the other cores are saved"
has "$TMP/b1" "core5: BIOS CO +2 is not saved (SRS never sets a CO above 0)" "the page shows the note"
has "$TMP/b1" "prof row posbios | fits this CPU" "the saved file loads (in the list, fits this CPU)"
timeout 30 "$SRS" cpu-tune profile show posbios </dev/null >"$TMP/pbshow" 2>&1 && ok "  ... and cpu-tune profile show reads it" || bad "  ... cpu-tune profile show refused it: $(cat "$TMP/pbshow")"
is "$(wseq)" "" "nothing was written"

echo "== profiles-stop-on-refusal: the 'performance' governor: the EPP step is refused (epp-locked); it stops there, the earlier steps stay live, the session stays open"
CFARGS=(governor=performance epp=performance); fresh; CFARGS=(governor=powersave epp=balance_performance)
rm -rf "$PROFDIR"
{ profhead eppx; printf '[Curve Optimizer]\ncore3 = -12\n[Limits]\nppt_w = 70\n[Boost]\nboost = off\nepp = power\n'; } | profw eppx
script pr <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof eppx 30
pause 1500
prof-select eppx
pause 300
mark r0
dump
prof-press apply
wait-dialog-title Apply profile 30
dialog-press Apply
wait-note refused 120
wait-idle 60
pause 1500
mark r1
dump
back
wait-closed 120
quit
EOF
gui pr
L=$TMP/gui-pr.log
blk "$L" r0 >"$TMP/r0"; blk "$L" r1 >"$TMP/r1"
has "$TMP/r0" "prof-apply: enabled" "Apply is not greyed for a locked EPP (the service refuses that step)"
has "$TMP/r0" "prof-info: EPP cannot be changed now" "  ... the page says EPP cannot be changed now"
has "$TMP/r1" "step 4 of 4 (EPP power) was refused" "the note names the step: step 4 of 4 (EPP power) was refused"
has "$TMP/r1" "Nothing more was sent" "  ... Nothing more was sent"
has "$TMP/r1" "PPT 70 W, core 3 CO -12, boost off" "  ... the earlier steps stay live (the bar)"
has "$TMP/r1" "session: open" "  ... the session stays open"
is "$(wseq | cut -d, -f1-3)" "ppt 70,core3 -12,boost 0" "the made-up hardware: PPT 70, core 3 -12, boost off; no EPP write"
grep -q 'energy_performance_preference' "$LOG" && bad "  ... an EPP write" || ok "  ... no EPP write"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "after Back to BIOS values every core is back"
is "$(alllim)" "$S88" "  ... every limit back"
is "$(rd boost)" 1 "  ... boost back on"

echo "== profiles-bounds: Tctl above its start value, PPT below the service's lowest, and limits not readable: Apply greyed, each with its reason"
fresh; rm -rf "$PROFDIR"
{ profhead hot; printf '[Limits]\ntctl_c = 95\n'; } | profw hot
{ profhead low; printf '[Limits]\nppt_w = 30\n'; } | profw low
script pd <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof low 30
pause 2000
prof-select hot
pause 300
mark d1
dump
prof-select low
pause 300
mark d2
dump
quit
EOF
gui pd
L=$TMP/gui-pd.log
blk "$L" d1 >"$TMP/d1"; blk "$L" d2 >"$TMP/d2"
has "$TMP/d1" "prof-reason: Apply is greyed: Tctl 95 C is above its start value 89 C (SRS can only lower Tctl)" "Tctl 95 above the start value 89: greyed, with the reason"
has "$TMP/d2" "prof-reason: Apply is greyed: PPT 30 W is below the lowest SRS's service allows (40 W)" "PPT 30 below the service's lowest: greyed, with the reason"
has "$TMP/d2" "prof-apply: greyed" "  ... Apply greyed"
fresh nopm; rm -rf "$PROFDIR"
{ profhead p80; printf '[Limits]\nppt_w = 80\n'; } | profw p80
script pm <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof p80 30
pause 2500
prof-select p80
pause 300
dump
quit
EOF
gui pm
L=$TMP/gui-pm.log
has "$L" "prof-apply: greyed" "limits not readable (no PM table): Apply greyed"
grep -qE '^prof-reason: Apply is greyed: .*limits' "$L" && ok "  ... with the limits' reason" || { bad "  ... no limits reason"; grep '^prof-' "$L" | sed 's/^/        /'; }

echo "== profiles-rename-delete: Rename... and Delete... change only the files"
fresh; rm -rf "$PROFDIR"
{ profhead one; printf '[Limits]\nppt_w = 80\n'; } | profw one
script pz <<EOF
wait-view 30
wait-prof one 30
pause 800
prof-select one
prof-press rename
wait-dialog-title Rename profile 30
dialog-type 0 two
dialog-press Rename
wait-prof two 30
pause 300
mark z1
dump
touch $TMP/go-pz
wait-file $TMP/go-pz2 30
prof-select two
prof-press delete
wait-dialog-title Delete profile 30
dialog-press Delete
pause 800
mark z2
dump
quit
EOF
start pz
for _ in $(seq 1 300); do [ -e "$TMP/go-pz" ] && break; sleep 0.1; done
[ -f "$PROFDIR/two.srscpu" ] && [ ! -e "$PROFDIR/one.srscpu" ] && ok "Rename: two.srscpu, no one.srscpu" || bad "Rename: the files: $(ls "$PROFDIR")"
grep -qxF "name = two" "$PROFDIR/two.srscpu" 2>/dev/null && ok "  ... its name inside is two" || bad "  ... no 'name = two' inside"
touch "$TMP/go-pz2"
finish pz
L=$TMP/gui-pz.log
blk "$L" z1 >"$TMP/z1"; blk "$L" z2 >"$TMP/z2"
has "$TMP/z1" "prof row two |" "Rename: the list has two"
hasnt "$TMP/z1" "prof row one |" "  ... and no longer one"
has "$TMP/z2" "prof list: 0" "Delete: the list is empty"
[ ! -e "$PROFDIR/two.srscpu" ] && ok "  ... the file is gone" || bad "  ... two.srscpu is still there"
is "$(wseq)" "" "nothing was written"

echo "== (fix round 1, I-1) the plan changes between confirm and run (PPT drifts to 70 in the made-up PM table): it stops before the first send"
fresh; rm -rf "$PROFDIR"
{ profhead p70; printf '[Limits]\nppt_w = 70\n'; } | profw p70
script pv <<EOF
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof p70 30
pause 2000
prof-select p70
prof-press apply
wait-dialog-title Apply profile 30
mark v0
dialog
touch $TMP/go-pv
wait-file $TMP/go-pv2 30
dialog-press Apply
wait-note The plan changed 120
wait-idle 60
pause 800
mark v1
dump
quit
EOF
start pv
for _ in $(seq 1 600); do [ -e "$TMP/go-pv" ] && break; sleep 0.1; done
pmtab 70 75 150 89   # PPT now reads 70: the worker's plan has no step, the confirmed one had "PPT 70 W"
touch "$TMP/go-pv2"
finish pv
L=$TMP/gui-pv.log
blk "$L" v0 >"$TMP/v0"; blk "$L" v1 >"$TMP/v1"
has "$TMP/v0" "1. PPT 70 W" "the confirmed plan: 1. PPT 70 W"
has "$TMP/v1" "The plan changed since you confirmed it - check it again" "the worker's plan differs: it says so"
has "$TMP/v1" "Nothing was sent." "  ... Nothing was sent"
is "$(lsets)" 0 "  ... no limit set in the made-up SMU's log"
no_session && ok "  ... the session with no change was ended" || bad "  ... a session is still open"
lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"

echo "== (fix round 1, I-2) an earlier session's record (a kexec-like restart kept PPT 120): Save BIOS values is greyed with the reason"
fresh; rm -rf "$PROFDIR"
"$DFLSIG" INT,HUP,TERM "$SRS" cpu-tune set-limits --ppt 120 --yes --allow-raise </dev/null >"$TMP/hp.out" 2>&1 & P=$!
waitfor "$TMP/hp.out" "Holding these values" 60 || bad "the limits hold did not start: $(cat "$TMP/hp.out")"
kill -9 "$P"; wait "$P" 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004280\n' >"$R/proc/sys/kernel/random/boot_id"   # kexec: PPT still reads 120
svc
script pk <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
pause 2500
mark k1
dump
prof-press save-bios
quit
EOF
gui pk
L=$TMP/gui-pk.log
blk "$L" k1 >"$TMP/k1"
grep -q '^earlier-json: .' "$TMP/k1" && ok "the earlier session's record is there (status earlier_boot)" || bad "no earlier session's record in the view"
has "$TMP/k1" "prof-save-bios: greyed" "Save BIOS values is greyed"
has "$TMP/k1" "prof-reason: Save BIOS values is greyed: the PC went down while SRS had values set, so the values now may be test values" "  ... with the reason"
has "$TMP/k1" "prof-save-current: enabled" "  ... Save current stays (it saves the values now, as it says)"
has "$L" "prof-press save-bios: greyed" "  ... pressing it does nothing"
[ -e "$PROFDIR" ] && [ -n "$(ls "$PROFDIR" 2>/dev/null)" ] && bad "  ... a profile was written" || ok "  ... no profile written"

echo "== (fix round 1, M2) a profile raising PPT and TDC beside CoolerControl asks the CoolerControl question once"
fresh; mkdir -p "$R/proc/102"; printf 'coolercontrold\n' >"$R/proc/102/comm"; printf '/usr/bin/coolercontrold\0' >"$R/proc/102/cmdline"
rm -rf "$PROFDIR"
{ profhead up; printf '[Limits]\nppt_w = 120\ntdc_a = 80\n'; } | profw up
script pc <<'EOF'
wait-view 30
wait-co 30
wait-prof-cpu 30
wait-prof up 30
pause 2000
prof-select up
prof-press apply
wait-dialog-title Apply profile 30
dialog-press Apply
wait-dialog-title Raise a limit above its start value? 60
mark c0
dialog
dialog-press Raise it
wait-dialog-title CoolerControl and a higher limit 60
dialog
dialog-press Carry on
wait-note Applied profile 60
wait-idle 60
pause 800
mark c1
dump
back
wait-closed 120
quit
EOF
gui pc
L=$TMP/gui-pc.log
blk "$L" c1 >"$TMP/c1"
is "$(grep -c '^dialog: Raise a limit above its start value' "$L")" 1 "(release ruling) the raise question came once for the whole profile, before any step"
has "$L" "This sets PPT from 88 W (its start value) to 120 W, TDC from 75 A (its start value) to 80 A." "  ... naming both start values and the new ones"
is "$(grep -c '^dialog: CoolerControl and a higher limit' "$L")" 1 "the CoolerControl question came"
has "$TMP/c1" "note: Applied profile \"up\": 2 steps (PPT 120 W, TDC 80 A)" "  ... once: both raising steps were applied after one answer"
is "$(lsetl | head -2 | tr '\n' ' ')" "ppt 120 tdc 80 " "  ... the made-up SMU: PPT 120, then TDC 80 (one request each)"
is "$(alllim)" "$S88" "  ... Back to BIOS values: every limit back"
}
if [ "${CW_GUI_ONLY:-}" = prof ]; then prof_cases; srs_rt_check || fail=1; [ $fail = 0 ] && echo "cpu-write-gui: ALL OK" || echo "cpu-write-gui: FAILED"; exit $fail; fi

if [ "${CW_GUI_ONLY:-}" = cx ]; then cx_case; cx2_case; srs_rt_check || fail=1; [ $fail = 0 ] && echo "cpu-write-gui: ALL OK" || echo "cpu-write-gui: FAILED"; exit $fail; fi   # only the open-co-search case
if [ "${CW_GUI_ONLY:-}" = co ]; then co_cases; srs_rt_check || fail=1; [ $fail = 0 ] && echo "cpu-write-gui: ALL OK" || echo "cpu-write-gui: FAILED"; exit $fail; fi

# ======================================================================================================================
echo "== limits-page, no-double-limits (M6), shown-only (M9), width: the shipped window (C's window with D's pages)"
fresh
script lp <<'EOF'
wait-view 30
pause 2500
dump
quit
EOF
gui lp
L=$TMP/gui-lp.log
sj=$(status_json)
want_rng() { python3 -I -c 'import json,sys; L=json.loads(sys.argv[1])["cpu"]["limits"]; k=sys.argv[2]
lo=L["floor"][k]; hi=L["max"][k]
if k == "tctl": hi = 89 if hi is None or hi > 89 else hi
print("(%d .. %d%s)" % (lo, hi, "; only lower" if k == "tctl" else ""))' "$sj" "$1"; }
has "$L" "lim PPT: start 88 W | now 88 W | set 88 | $(want_rng ppt) | input" "PPT: Start 88 W, Now 88 W, Set to 88, the range from the service's status"
has "$L" "lim TDC: start 75 A | now 75 A | set 75 | $(want_rng tdc) | input" "TDC: 75 / 75, the service's range"
has "$L" "lim EDC: start 150 A | now 150 A | set 150 | $(want_rng edc) | input" "EDC: 150 / 150, the service's range"
has "$L" "lim Tctl: start 89 C | now 89 C | set 89 | $(want_rng tctl) | input" "Tctl: 89 / 89, only lower than its start value (no fused maximum, R-10)"
has "$L" "bar: Live changes: none (BIOS values in use)" "the session bar: none (BIOS values in use)"
has "$L" "back: hidden" "  ... and no Back button without a session"
has "$L" "apply-limits: enabled" "Apply limits can be pressed"
hasnt "$L" "vis: Package power limit (PPT)" "(M6) C's limit rows are hidden (each value once)"
hasnt "$L" "vis: Boost (cpufreq)" "  ... and C's boost row"
hasnt "$L" "vis: Fmax and the PBO scalar are shown with CPU writes" "(M9) C's 'shown with CPU writes' line is gone"
has "$L" "vis: Your BIOS keeps the permanent values." "  ... C's BIOS line stays"
is "$(grep -c '^vis: Now$' "$L")" 1 "(M6) one Now column on the Limits tab"
is "$(grep -c '^vis: Package power (PPT)$' "$L")" 1 "(M6) the PPT limit is one row"
has "$L" "shown-only inputs: 0" "(shown-only) Fmax and the PBO scalar have no input widget"
has "$L" "shown-only: Boost override (Fmax): not read     PBO scalar: not read" "  ... both 'not read' (no PM field)"
has "$L" "is expected to lock the boost clock on X3D CPUs; SRS never raises it" "  ... with the 'is expected to' wording"
has "$L" "boost: on | input" "boost: on, from the kernel"
has "$L" "epp: balance_performance | input" "EPP: balance_performance"
w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$L" | tail -1)
[ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "(width) the window is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "window width '$w'"
is "$(lsets)" 0 "nothing was written"; is "$(cfw)" 0 "  ... no cpufreq write"


# ======================================================================================================================
echo "== apply-limits: PPT 120, the bar says so; Back to BIOS values: 88 and none"
fresh
script al <<'EOF'
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-open 60
pause 1500
mark a1
dump
back
wait-closed 120
pause 2500
mark a2
dump
quit
EOF
gui al
L=$TMP/gui-al.log
blk "$L" a1 >"$TMP/a1"; blk "$L" a2 >"$TMP/a2"
has "$TMP/a1" "bar: Live changes since " "the bar: Live changes since HH:MM"
has "$TMP/a1" "PPT 120 W" "  ... PPT 120 W"
has "$TMP/a1" "back: enabled" "  ... [Back to BIOS values] can be pressed"
has "$TMP/a1" "lim PPT: start 88 W | now 120 W" "the Limits page: Start 88 W, Now 120 W (the PM table)"
has "$TMP/a2" "bar: Live changes: none (BIOS values in use)" "after Back to BIOS values: none"
has "$TMP/a2" "note: Back to BIOS values: the service confirmed the start values are back." "  ... the service confirmed it"
has "$TMP/a2" "lim PPT: start 88 W | now 88 W" "  ... PPT reads 88 W again"
is "$(lsetl | tr '\n' ' ')" "ppt 120 ppt 88 " "the made-up SMU: PPT 120, then PPT 88 (the return)"
is "$(alllim)" "$S88" "every limit at its start value"
no_session && ok "no session in the service's status" || bad "a session is still open"
lock_free && ok "cpu-write.lock is free" || bad "cpu-write.lock still held"

echo "== partial apply (decision 9): PPT written, TDC refused (state-unwritable): what WAS applied is shown, and Back to BIOS values returns it"
fresh SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=5
script pa <<'EOF'
wait-view 30
pause 1500
set PPT 120
set TDC 80
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-note Applied before it stopped 60
mark r1
dump
back
wait-closed 120
quit
EOF
gui pa
blk "$TMP/gui-pa.log" r1 >"$TMP/r1"
has "$TMP/r1" "Applied before it stopped: PPT 120 W (it goes back with Back to BIOS values)." "the note names what was applied and that it goes back"
has "$TMP/r1" "Nothing more was sent" "  ... with the service's words"
is "$(alllim)" "$S88" "  ... and every limit is back"

# ======================================================================================================================
echo "== window-close-returns: PPT 120 + boost off, then the window closes: the start values go back"
fresh
script wc <<'EOF'
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-open 60
boost off
press apply-boost
wait-note Set boost off 60
mark w1
dump
close
wait-note Back to BIOS values 120
pause 500
quit
EOF
gui wc
L=$TMP/gui-wc.log
blk "$L" w1 >"$TMP/w1"
has "$TMP/w1" "PPT 120 W, boost off" "the bar: PPT 120 W, boost off"
has "$TMP/gui-wc.out" "SRS-TEST: cpu tuning window delete-event: closing" "  ... the close went through the delete-event path (C's close question, then D's destroy handler), not a direct destroy"
is "$(alllim)" "$S88" "after the close: every limit back"
is "$(rd boost)" 1 "  ... boost back on"
no_session && ok "  ... no session in status" || bad "  ... a session is still open"
lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"

# ======================================================================================================================
echo "== sigterm-gui: SIGTERM to srs-gui with a session: start values back, no CRITICAL, the lock free"
fresh
script st <<EOF
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-open 60
boost off
press apply-boost
wait-note Set boost off 60
touch $TMP/go-st
pause 60000
EOF
start st SRS_TEST_CPW_NOTE_MS=0
waitfor "$TMP/gui-st.log" "touch" 90 && for _ in $(seq 1 50); do [ -e "$TMP/go-st" ] && break; sleep 0.1; done
pid=$(srs_pid); [ -n "$pid" ] && kill -TERM "$pid"
wait "$GPID" 2>/dev/null; GPID=
srs_glib_check "$TMP/gui-st.out" "sigterm" || fail=1
has "$TMP/gui-st.out" "SRS-TEST: cpu writes: shutdown done" "SIGTERM: D's shutdown ran (off the main thread, waited for the end)"
has "$TMP/gui-st.out" "SRS-TEST: cpu writes: shutdown note shown" "(final review M-5) the quit waited behind a small \"Putting the start values back\" window (the test shows it at once)"
is "$(alllim)" "$S88" "  ... every limit back"; is "$(rd boost)" 1 "  ... boost back on"
no_session && ok "  ... no session in status" || bad "  ... a session is still open"
lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"

# ======================================================================================================================
echo "== gui-hang (M17): SIGSTOP the window with PPT 120 + boost off: the service returns every value; SIGCONT: the bar says so"
fresh
script gh <<EOF
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-open 60
boost off
press apply-boost
wait-note Set boost off 60
touch $TMP/go-gh
wait-file $TMP/go-gh2 90
wait-note The service ended the session 30
mark h1
dump
quit
EOF
start gh
for _ in $(seq 1 600); do [ -e "$TMP/go-gh" ] && break; sleep 0.1; done
pid=$(srs_pid); kill -STOP "$pid"
for _ in $(seq 1 100); do [ "$(alllim)" = "$S88" ] && [ "$(rd boost)" = 1 ] && break; sleep 0.2; done
is "$(alllim)" "$S88" "stopped window: the service put every limit back (no heartbeat)"; is "$(rd boost)" 1 "  ... and boost"
kill -CONT "$pid"; touch "$TMP/go-gh2"
finish gh
blk "$TMP/gui-gh.log" h1 >"$TMP/h1"
has "$TMP/h1" "note: The service ended the session and put the start values back" "after SIGCONT the bar says the service put the start values back"
has "$TMP/h1" "bar: Live changes: none (BIOS values in use)" "  ... and none is live"
lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"
echo "== gui-hang (M17), the main loop alone hangs: the worker thread runs on, but no heartbeat goes out"
fresh
script gs <<'EOF'
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-open 60
stall 7000
wait-note The service ended the session 30
mark s1
dump
quit
EOF
gui gs
has "$TMP/gui-gs.log" "note: The service ended the session and put the start values back" "a main loop that hangs 7 s: the heartbeat stops (it is driven from the main loop) and the service returns the values"
is "$(alllim)" "$S88" "  ... every limit back"

# ======================================================================================================================
echo "== lock-held-by-window (M4): the window's session holds cpu-write.lock"
fresh
script lw <<EOF
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-open 60
touch $TMP/go-lw
wait-file $TMP/go-lw2 120
back
wait-closed 60
quit
EOF
start lw
for _ in $(seq 1 600); do [ -e "$TMP/go-lw" ] && break; sleep 0.1; done
out=$(timeout 60 "$SRS" co-search --yes --cores 1 </dev/null 2>&1)
grep -qF "a live CPU setting session" <<<"$out" && ok "co-search refuses, naming a live CPU setting session" || bad "co-search: $out"
out=$(timeout 60 "$SRS" cpu-tune set-boost --boost off --yes --for 1 </dev/null 2>&1)
grep -qF "another SRS window or command holds a live CPU session" <<<"$out" && ok "cpu-tune set-boost refuses with the lock's words" || bad "cpu-tune: $out"
touch "$TMP/go-lw2"; finish lw
is "$(alllim)" "$S88" "every limit back"

# ======================================================================================================================
echo "== ask-bench-lock (M4): another process holds bench.lock: Apply asks, naming it; No writes nothing; Yes applies"
fresh; sleep 120 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
script ab <<'EOF'
wait-view 30
pause 1500
mark b0
dump
set PPT 80
press apply-limits
wait-dialog-title Another load is running 30
mark b1
dialog
dialog-press No
wait-idle 30
mark b2
dump
set PPT 80
press apply-limits
wait-dialog-title Another load is running 30
dialog-press Yes
wait-open 60
mark b3
dump
back
wait-closed 60
quit
EOF
gui ab
L=$TMP/gui-ab.log
blk "$L" b0 >"$TMP/b0"; blk "$L" b1 >"$TMP/b1"; blk "$L" b2 >"$TMP/b2"; blk "$L" b3 >"$TMP/b3"
has "$TMP/b0" "lim-info: Apply asks first: another SRS benchmark (Crypto Benchmark" "before Apply: the page says Apply asks first, naming the load"
has "$TMP/b0" "apply-limits: enabled" "  ... Apply is not greyed (Ask, not refuse)"
has "$TMP/b1" "Crypto Benchmark" "Apply asks, naming the other load"
has "$TMP/b1" "Change CPU settings anyway?" "  ... in the brief's words"
hasnt "$TMP/b1" "is running. Change" "  ... said once (no doubled 'is running')"
has "$TMP/b2" "note: Not started - you chose not to change CPU settings" "No: not started"
has "$TMP/b3" "PPT 80 W" "Yes: PPT 80 applied"
is "$(lsetl | tr '\n' ' ')" "ppt 80 ppt 88 " "only the Yes wrote (PPT 80, then the return)"
unhold; rm -f "$SRS_TEST_BENCH_LOCK"

# ======================================================================================================================
echo "== agreement-v2-dialog: I ACCEPT, then the administrator step with --accept-cpu-agreement=$V (the constant); nothing switched off"
fresh; stopsvc; ini none; conf none; svc
script ag <<'EOF'
wait-view 30
pause 1500
mark g0
dump
set PPT 80
press apply-limits
wait-dialog 30
mark g1
dialog
dialog-tick 0
dialog-type 0 I ACCEPT
dialog-press Unlock
wait-dialog-title Administrator step 30
mark g2
dialog
dialog-press Go on
wait-idle 60
mark g3
dump
quit
EOF
gui ag
L=$TMP/gui-ag.log
blk "$L" g0 >"$TMP/g0"; blk "$L" g1 >"$TMP/g1"; blk "$L" g2 >"$TMP/g2"; blk "$L" g3 >"$TMP/g3"
has "$TMP/g0" "lim-info: Apply asks you to accept the CPU agreement (version $V) first." "no agreement: the page says Apply asks for it first"
has "$TMP/g1" "dialog: Unlock CPU changes" "Apply opens A's agreement dialog"
has "$TMP/g1" "text: Type I ACCEPT (in capital letters) to unlock:" "  ... the words to type"
has "$TMP/g2" "dialog: Administrator step" "then the administrator step"
is "$V" 2 "(the service's agreement version is 2: CPU_AGREEMENT_VERSION)"
grep -qF -- "srs-burnerd --setup --accept-cpu-agreement=$V" "$PKLOG" && ok "the setup stand-in got srs-burnerd --setup --accept-cpu-agreement=$V" || bad "pkexec log: $(cat "$PKLOG")"
[ ! -s "$TMP/systemctl.log" ] && ok "the fake systemctl log is EMPTY" || bad "systemctl was called: $(cat "$TMP/systemctl.log")"
grep -q "^CPU Tuning Agreement=$V" "$INI" && ok "your own acceptance is saved (CPU Tuning Agreement=$V)" || bad "SRSDEF.ini: $(cat "$INI")"
has "$TMP/g3" "still does not report the CPU agreement" "the stand-in changed nothing: not started, and why"
is "$(lsets)" 0 "nothing was written"

# ======================================================================================================================
echo "== t_gui_greyed_reasons_d: each greys with its own line"
gdump() { script "$1" <<'EOF'
wait-view 30
pause 1500
dump
quit
EOF
gui "$@"; }
fresh; stopsvc
gdump gr1
has "$TMP/gui-gr1.log" "gate limits: Changes are greyed: SRS's GPU service is not set up or not running" "no service: the limits greyed, with the line"
has "$TMP/gui-gr1.log" "apply-limits: greyed" "  ... Apply limits greyed"; has "$TMP/gui-gr1.log" "apply-boost: greyed" "  ... Apply (boost) greyed"
has "$TMP/gui-gr1.log" "lim PPT: start 88 W | now 88 W" "  ... the window still reads (read-only and usable without the service)"
has "$TMP/gui-gr1.log" "vis: Your BIOS keeps the permanent values." "  ... C's window is there"
mkdir -p "$TMP/fakeroot"
FAKE_ROOT=$TMP/fakeroot python3 -I "$HERE/fake-srs-burnerd.py" "$SOCK" "$TMP/fake.log" cpu17 >"$TMP/fake.out" 2>&1 8>&- 9>&- & FPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
gdump gr2
has "$TMP/gui-gr2.log" "gate limits: Changes are greyed: the SRS service running is an older build without the PBO limits" "the v17 fake (an older service): limits greyed with the update line"
has "$TMP/gui-gr2.log" "gate boost: Changes are greyed: this service has no boost status (an older one)" "  ... boost greyed with its line"
stopsvc
fresh 2ccd
gdump gr3
grep -q "^gate limits: Changes are greyed: .*CCD" "$TMP/gui-gr3.log" && ok "two CCDs: the limits greyed with the service's read-only reason" || bad "2ccd: $(grep '^gate' "$TMP/gui-gr3.log")"
has "$TMP/gui-gr3.log" "apply-limits: greyed" "  ... Apply limits greyed"
fresh; stopsvc; conf none; svc
gdump gr4 SRS_TEST_PKEXEC=
has "$TMP/gui-gr4.log" "gate limits: Changes are greyed: SRS's service has not been given the administrator's acceptance of the CPU agreement yet, and pkexec is not installed to ask for it. In a terminal: sudo /usr/lib/srs/srs-burnerd --setup --accept-cpu-agreement=$V" "no administrator acceptance and no pkexec: greyed, with how to give it"
agdecline() { script "$1" <<'EOF'
wait-view 30
pause 1500
mark a0
dump
set PPT 80
press apply-limits
wait-dialog 30
mark a1
dialog
dialog-press Cancel
wait-idle 30
mark a2
dump
quit
EOF
gui "$1"; }
for k in "gr5|none|no agreement" "gr6|old|a v1 agreement (it counts as none)"; do
    tg=${k%%|*}; r=${k#*|}; how=${r%%|*}; wh=${r#*|}
    fresh; ini "$how"
    agdecline "$tg"
    blk "$TMP/gui-$tg.log" a0 >"$TMP/$tg-0"; blk "$TMP/gui-$tg.log" a1 >"$TMP/$tg-1"; blk "$TMP/gui-$tg.log" a2 >"$TMP/$tg-2"
    has "$TMP/$tg-0" "lim-info: Apply asks you to accept the CPU agreement (version $V) first." "$wh: its line (ruling: Apply asks, as the CO Search tab)"
    has "$TMP/$tg-0" "apply-limits: enabled" "  ... Apply is enabled"
    has "$TMP/$tg-1" "dialog: Unlock CPU changes" "  ... pressing it opens the agreement dialog"
    has "$TMP/$tg-2" "note: Not started - the CPU agreement was not accepted." "  ... declining it: not started"
    is "$(lsets)" 0 "  ... no limit written"; is "$(cfw)" 0 "  ... no cpufreq write"
    no_session && ok "  ... no session begun" || bad "  ... a session was begun"
done
fresh nopm
script gr7 <<'EOF'
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-idle 60
dump
quit
EOF
gui gr7
grep -qE "^(gate limits|note|lim-reason): .*(not available|PM table|cannot be read)" "$TMP/gui-gr7.log" && ok "limits not confirmed / not readable: the limits are refused with the service's reason, nothing sent" || bad "nopm: $(grep -E '^(gate|note|lim-reason)' "$TMP/gui-gr7.log")"
is "$(lsets)" 0 "  ... no limit written"
fresh
script gr8 <<EOF
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-open 60
touch $TMP/go-g8
wait-file $TMP/go-g8b 60
pause 2500
mark c1
dump
back
wait-closed 60
quit
EOF
start gr8
for _ in $(seq 1 600); do [ -e "$TMP/go-g8" ] && break; sleep 0.1; done
holdlock "$XDG_STATE_HOME/srs/core-cycler.lock" "core-cycler"; touch "$TMP/go-g8b"
finish gr8; unhold; rm -f "$XDG_STATE_HOME/srs/core-cycler.lock"
blk "$TMP/gui-gr8.log" c1 >"$TMP/c1"
has "$TMP/c1" "gate limits: Change CPU settings between tests: a Core Cycler run is in progress" "a held core-cycler.lock: greyed with its line"
has "$TMP/c1" "apply-limits: greyed" "  ... Apply limits greyed"
has "$TMP/c1" "back: enabled" "  ... [Back to BIOS values] stays enabled for this window's own session"
is "$(alllim)" "$S88" "  ... and Back put the values back"
fresh
"$DFLSIG" INT,HUP,TERM "$SRS" cpu-tune set-boost --boost off --yes </dev/null >"$TMP/hold.out" 2>&1 & P=$!
waitfor "$TMP/hold.out" "Holding these values" 30 || bad "the CLI hold did not start: $(cat "$TMP/hold.out")"
gdump gr9
has "$TMP/gui-gr9.log" "gate limits: Changes are greyed: live CPU changes are held by another SRS window or command" "cpu-write.lock held by a CLI hold: greyed with its line"
has "$TMP/gui-gr9.log" "bar: Live changes: held by another SRS window or command" "  ... the bar says so"
kill -TERM "$P"; wait "$P" 2>/dev/null; P=
is "$(rd boost)" 1 "(the hold ended, boost back)"

# ======================================================================================================================
echo "== program-dialogs: a kernel-power program, CoolerControl on a raise, an SMU program on every limit change (M13)"
fresh; mkdir -p "$R/proc/101"; printf 'power-profiles-\n' >"$R/proc/101/comm"; printf '/usr/lib/power-profiles-daemon\0' >"$R/proc/101/cmdline"
script pp <<EOF
wait-view 30
pause 1500
boost off
press apply-boost
wait-dialog-title A power settings program 30
mark p1
dialog
dialog-press Stop it myself
wait-idle 30
mark p2
dump
touch $TMP/go-pp
pause 500
boost off
press apply-boost
wait-dialog-title A power settings program 30
dialog-press Carry on
wait-note Set boost off 60
mark p3
dump
back
wait-closed 60
mark p4
dump
quit
EOF
start pp
for _ in $(seq 1 600); do [ -e "$TMP/go-pp" ] && break; sleep 0.1; done
w_pp=$(cfw)
finish pp
L=$TMP/gui-pp.log
blk "$L" p1 >"$TMP/p1"; blk "$L" p2 >"$TMP/p2"; blk "$L" p3 >"$TMP/p3"; blk "$L" p4 >"$TMP/p4"
has "$TMP/p1" "power-profiles-daemon" "the warning names power-profiles-daemon"
has "$TMP/p1" "button: Stop it myself first" "  ... [Stop it myself first]"; has "$TMP/p1" "button: Carry on anyway" "  ... [Carry on anyway]"
has "$TMP/p2" "note: Not started - you chose to stop power-profiles-daemon yourself first." "[Stop it myself first]: nothing changes"
is "$w_pp" 0 "  ... no cpufreq write"
has "$TMP/p3" "choices: power-profiles-daemon" "[Carry on anyway]: applied, and the choice is recorded"
has "$TMP/p3" "boost off" "  ... boost off"
has "$TMP/p4" "In that session you carried on with power-profiles-daemon running (your choice)." "  ... the report line names it after the end"
rm -rf "$R/proc/101"
fresh; mkdir -p "$R/proc/102"; printf 'coolercontrold\n' >"$R/proc/102/comm"; printf '/usr/bin/coolercontrold\0' >"$R/proc/102/cmdline"
script cc <<'EOF'
wait-view 30
pause 1500
set PPT 120
press apply-limits
wait-dialog-title Raise a limit above its start value? 60
dialog-press Raise it
wait-dialog-title CoolerControl and a higher limit 30
mark k1
dialog
dialog-press Carry on
wait-note Set PPT 120 60
set PPT 80
press apply-limits
wait-note Set PPT 80 60
mark k2
dump
back
wait-closed 60
quit
EOF
gui cc
has "$TMP/gui-cc.log" "CoolerControl controls your CPU fans. Higher limits make more heat; check that its CPU fan curve follows the CPU temperature." "raising PPT beside CoolerControl: the note"
is "$(grep -c '^dialog: CoolerControl and a higher limit' "$TMP/gui-cc.log")" 1 "  ... lowering (PPT 80) asks nothing"
is "$(lsetl | tr '\n' ' ')" "ppt 120 ppt 80 ppt 88 " "  ... PPT 120, PPT 80, then the return"
rm -rf "$R/proc/102"
echo "== (release ruling 2026-12-10) raise-dialog: a limit ABOVE its start value is confirmed first; [Do not raise] sends nothing; lowering never asks"
fresh
script rd <<'EOF'
wait-view 30
pause 1500
set EDC 160
press apply-limits
wait-dialog-title Raise a limit above its start value? 30
mark d1
dialog
dialog-press Do not raise
wait-note you chose not to raise 30
mark d2
dump
set EDC 140
press apply-limits
wait-note Set EDC 140 60
mark d3
dump
back
wait-closed 60
quit
EOF
gui rd
L=$TMP/gui-rd.log
blk "$L" d1 >"$TMP/d1"; blk "$L" d2 >"$TMP/d2"
has "$TMP/d1" "dialog: Raise a limit above its start value?" "raising EDC 150 -> 160: the question"
has "$TMP/d1" "This sets EDC from 150 A (its start value) to 160 A." "  ... naming the start value and the new one"
has "$TMP/d1" "button: Do not raise" "  ... [Do not raise]"; has "$TMP/d1" "button: Raise it" "  ... [Raise it]"
has "$TMP/d2" "note: EDC 160 A was not sent - you chose not to raise a limit above its start value." "[Do not raise]: not sent, said in the note"
is "$(grep -c '^dialog: Raise a limit above its start value' "$L")" 1 "  ... lowering EDC to 140 asked nothing"
is "$(lsetl | tr '\n' ' ')" "edc 140 edc 150 " "  ... the made-up SMU: only EDC 140, then the return (EDC 160 never sent)"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
script zt <<'EOF'
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-dialog-title Another SMU program 30
mark z1
dialog
dialog-press Carry on
wait-dialog-title A limit change beside another SMU program 60
mark z2
dialog
dialog-press Carry on
wait-note Set PPT 80 60
set PPT 70
press apply-limits
wait-dialog-title A limit change beside another SMU program 60
mark z3
dialog
dialog-press Carry on
wait-note Set PPT 70 60
back
wait-closed 60
quit
EOF
gui zt
L=$TMP/gui-zt.log
blk "$L" z1 >"$TMP/z1"; blk "$L" z2 >"$TMP/z2"; blk "$L" z3 >"$TMP/z3"
has "$TMP/z1" "ZenTune" "an SMU program (ZenTune): the warning at the first Apply names it"
has "$TMP/z1" "A limit change while it runs can restart the PC at once" "  ... with the restart sentence (M13)"
has "$TMP/z2" "Another SMU program is running (ZenTune). A limit change while it runs can restart the PC at once. Stop it first, or carry on?" "the limit change itself asks again (M13)"
has "$TMP/z3" "A limit change while it runs can restart the PC at once. Stop it first, or carry on?" "  ... and again before the next limit Apply"
is "$(lsetl | tr '\n' ' ')" "ppt 80 ppt 70 ppt 88 " "PPT 80, PPT 70, then the return"
rm -rf "$R/proc/4242"

# ======================================================================================================================
echo "== epp-greyed: the 'performance' governor greys EPP with the reason"
CFARGS=(governor=performance epp=performance); fresh; CFARGS=(governor=powersave epp=balance_performance)
gdump ep
has "$TMP/gui-ep.log" "| greyed | (greyed: the 'performance' governor holds EPP at performance)" "EPP greyed with the reason"

# ======================================================================================================================
echo "== quiet-countdown: a machine-check line greys Apply with a countdown; Back to BIOS values stays enabled"
mceline() {   # mceline AGE_S >> FILE: the fixture's machine-check lines, stamped AGE_S before the made-up uptime (1000 s)
    python3 -I - "$1" "$HERE/fixtures/mce-amd-zen4-decode.txt" <<'PY'
import sys
age = float(sys.argv[1]); t = int((1000 - age) * 1e6)
lines = [l.rstrip("\n") for l in open(sys.argv[2]) if not l.startswith("#")][:8]
for i, l in enumerate(lines):
    print("6,%d,%d,-;%s" % (i + 900, t, l))
PY
}
fresh
script qc <<EOF
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-open 60
touch $TMP/go-qc
wait-mce 30
pause 300
mark q1
dump
wait-quiet 30
pause 1500
mark q2
dump
back
wait-closed 60
quit
EOF
start qc
for _ in $(seq 1 600); do [ -e "$TMP/go-qc" ] && break; sleep 0.1; done
mceline 0 >>"$KM"
finish qc
blk "$TMP/gui-qc.log" q1 >"$TMP/q1"; blk "$TMP/gui-qc.log" q2 >"$TMP/q2"
grep -qE "^lim-reason: A machine-check error was seen at [0-9]{2}:[0-9]{2}:[0-9]{2}: waiting [0-9]+ s$" "$TMP/q1" && ok "a machine-check line: Apply greyed with the countdown line" || bad "q1: $(grep -E '^(lim-reason|quiet)' "$TMP/q1")"
has "$TMP/q1" "apply-limits: greyed" "  ... Apply limits greyed"
has "$TMP/q1" "back: enabled" "  ... Back to BIOS values stays enabled"
has "$TMP/q2" "apply-limits: enabled" "after the wait: Apply enabled again"
echo "== quiet-before-window (M15): a machine-check line 5 s before the window opened greys the FIRST Apply"
fresh
mceline 5 >"$KK"
script qb <<'EOF'
wait-view 30
pause 300
mark k1
dump
wait-quiet 30
pause 1500
mark k2
dump
quit
EOF
gui qb SRS_TEST_CPUTUNE_QUIET_MS=14000
blk "$TMP/gui-qb.log" k1 >"$TMP/k1"; blk "$TMP/gui-qb.log" k2 >"$TMP/k2"
grep -qE "^lim-reason: A machine-check error was seen at .*: waiting [0-9]+ s$" "$TMP/k1" && ok "the kept log's line greys the first Apply with the countdown" || bad "k1: $(grep -E '^(lim-reason|quiet)' "$TMP/k1")"
has "$TMP/k1" "apply-limits: greyed" "  ... Apply limits greyed"
has "$TMP/k2" "apply-limits: enabled" "  ... enabled after the wait"
: >"$KK"

# ======================================================================================================================
echo "== drift-line: a hand-changed value shows the yellow line; no write"
fresh
script dr <<EOF
wait-view 30
pause 1500
boost off
press apply-boost
wait-note Set boost off 60
touch $TMP/go-dr
wait-file $TMP/go-dr2 60
wait-drift 30
mark d1
dump
touch $TMP/go-dr3
wait-file $TMP/go-dr4 60
back
wait-closed 60
quit
EOF
start dr
for _ in $(seq 1 600); do [ -e "$TMP/go-dr" ] && break; sleep 0.1; done
n0=$(cfw); echo 1 >"$CF/boost"; touch "$TMP/go-dr2"
for _ in $(seq 1 600); do [ -e "$TMP/go-dr3" ] && break; sleep 0.1; done
n1=$(cfw); touch "$TMP/go-dr4"
finish dr
blk "$TMP/gui-dr.log" d1 >"$TMP/d1"
has "$TMP/d1" "drift: boost now reads 1 (SRS set 0)" "the drift line names the changed value"
is "$n1" "$n0" "  ... no write while it was shown"

# ======================================================================================================================
echo "== crash-banner-d, crash-in-report: a three-kind earlier-boot record (core 3 CO -28, PPT 120 W, boost off)"
threekinds() {   # threekinds BOOT-SUFFIX: a CLI hold of core 3 CO -28, PPT 120 W, boost off, then the PC goes down (the hold and the service killed)
    timeout 60 "$SRS" cpu-tune profile save pc --from now --yes </dev/null >/dev/null 2>&1
    PF=$PROFDIR/pc.srscpu
    sed -i -E 's/^ppt_w = .*/ppt_w = 120/; s/^boost = .*/boost = off/' "$PF"
    python3 -I - "$PF" <<'PY'
import re, sys
t = open(sys.argv[1]).read()
t2 = re.sub(r'(?m)^(core ?3 *= *|core_3 *= *|3 *= *)-?\d+', lambda m: m.group(1) + "-28", t, count=1)
open(sys.argv[1], "w").write(t2)
PY
    grep -qE '(^|[^0-9])-28' "$PF" || bad "the profile has no core 3 line to edit: $(cat "$PF")"
    "$DFLSIG" INT,HUP,TERM "$SRS" cpu-tune profile apply pc --yes --allow-raise </dev/null >"$TMP/papply.out" 2>&1 & P=$!
    waitfor "$TMP/papply.out" "Holding these values" 60 || bad "the profile hold did not start: $(cat "$TMP/papply.out")"
    kill -9 "$P"; wait "$P" 2>/dev/null; P=
    kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
    printf '0123abcd-4567-89ab-cdef-00000000%04d\n' "$1" >"$R/proc/sys/kernel/random/boot_id"
}
fresh
threekinds 4250
fakeco_all -10; pmtab 88 75 150 89; cpufreq   # a restart: the BIOS values are back
svc
SENT="The PC went down while SRS had set: core 3 CO -28, PPT 120 W, boost off. After a restart the BIOS values are back."
script cb <<'EOF'
wait-view 30
wait-banner 30
mark e1
dump
dismiss
pause 300
mark e2
dump
quit
EOF
gui cb
blk "$TMP/gui-cb.log" e1 >"$TMP/e1"; blk "$TMP/gui-cb.log" e2 >"$TMP/e2"
has "$TMP/e1" "banner: $SENT" "the crash banner names all three kinds"
has "$TMP/e2" "banner: " "Dismiss: the banner goes"; hasnt "$TMP/e2" "banner: The PC" "  ... it is gone"
# Problems and errors reads the journal: the service's own warning line at its start carries the same sentence
python3 -I - "$TMP/daemon.log" "$TMP/journal" <<'PY'
import json, sys
out = open(sys.argv[2], "w")
for i, l in enumerate(open(sys.argv[1])):
    l = l.rstrip("\n")
    if l.startswith("<4>srs-burnerd: ") or l.startswith("<3>srs-burnerd: "):
        out.write(json.dumps({"MESSAGE": l.split(": ", 1)[1], "PRIORITY": l[1], "__REALTIME_TIMESTAMP": str((1764000100 + i) * 1000000), "SYSLOG_IDENTIFIER": "srs-burnerd"}) + "\n")
PY
: >"$TMP/kmsg-empty"
SRS_TEST_EXPLAIN_KMSG=$TMP/kmsg-empty SRS_TEST_EXPLAIN_JOURNAL=$TMP/journal SRS_TEST_EXPLAIN_BOOT=1764000000 timeout 60 "$SRS" explain --json </dev/null >"$TMP/explain.json" 2>&1
python3 -I -c 'import json, sys
d = json.load(open(sys.argv[1]))
sys.exit(0 if any(sys.argv[2] in g.get("line", "") for g in d["groups"]) else 1)' "$TMP/explain.json" "$SENT" && ok "(crash-in-report) Problems and errors shows the same sentence (the service's journal line)" || bad "Problems and errors: $(head -c 1500 "$TMP/explain.json")"
sed -n 's/^earlier-json: //p' "$TMP/e1" >"$TMP/earlier.json"
if [ -s "$TMP/earlier.json" ] && [ -x "$UNIT" ]; then
    "$UNIT" "$TMP/earlier.json" >"$TMP/unit.out" 2>&1
    has "$TMP/unit.out" "Banner: $SENT" "(crash-in-report) the client's sentence from the service's own record equals the banner"
    has "$TMP/unit.out" "When the PC went down: PPT 120 W, boost off." "(crash-in-report, CO-search record) A's earlier-boot sentence gets D's kinds through A's hook (IR-7)"
else bad "no earlier-boot record in the dump, or no $UNIT"; fi

# ======================================================================================================================
echo "== not-reset (decision 6): a kexec-like restart kept CO, boost and the limits at their test values: one question per kind"
fresh
threekinds 4260
svc   # nothing reset the made-up hardware (kexec keeps the CPU's values)
script nr1 <<'EOF'
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-dialog-title An earlier session 60
mark n0
dialog
dialog-press Go on
wait-dialog-title The CPU still holds test values 60
mark n1
dialog
dialog-press Keep
wait-dialog-title The last session's boost values 30
mark n2
dialog
dialog-press Keep
wait-dialog-title The limits still hold test values 60
mark n3
dialog
dialog-press Cancel
wait-idle 120
mark n4
dump
quit
EOF
gui nr1
L=$TMP/gui-nr1.log
blk "$L" n0 >"$TMP/n0"; blk "$L" n1 >"$TMP/n1"; blk "$L" n2 >"$TMP/n2"; blk "$L" n3 >"$TMP/n3"; blk "$L" n4 >"$TMP/n4"
has "$TMP/n0" "The PC went down while SRS had set: core 3 CO -28, PPT 120 W, boost off." "first the earlier session, in the banner's words"
has "$TMP/n1" "dialog: The CPU still holds test values" "the CO record's own question"
has "$TMP/n2" "also clears the record of the last session's boost values (boost was off then)" "the boost record's own question (the same accept_current clears it)"
has "$TMP/n3" "dialog: The limits still hold test values" "the limits record's own question, after the CO and boost answers"
has "$TMP/n4" "note: Not started - the limits are not available in this session" "Cancel on the limits question: not started"
grep -q "chose to keep the current CO values" "$TMP/daemon.log" && ok "  ... the CO answer reached the service (accept_current)" || bad "no accept_current in the service's log"
grep -q "chose to keep the current PBO limits" "$TMP/daemon.log" && bad "accept_current_limits was sent without the limits answer" || ok "  ... the CO and boost answers did NOT send accept_current_limits"
is "$(lsets)" 0 "  ... no limit written"
script nr2 <<'EOF'
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-dialog-title The limits still hold test values 60
mark m1
dialog
dialog-press Keep
wait-note Set PPT 80 90
mark m2
dump
back
wait-closed 120
quit
EOF
gui nr2
has "$TMP/gui-nr2.log" "dialog: The limits still hold test values" "a new Apply: only the limits question is left"
hasnt "$TMP/gui-nr2.log" "dialog: The CPU still holds test values" "  ... the CO question was answered before and is not asked again"
grep -q "chose to keep the current PBO limits as the start values (accept_current_limits)" "$TMP/daemon.log" && ok "  ... the limits answer sends accept_current_limits" || bad "no accept_current_limits in the service's log"
is "$(lsetl | head -1)" "ppt 80" "  ... PPT 80 was written after the answer"
is "$(pmv ppt)" 120 "  ... and the end put back the present value kept as the start value (120)"

# ======================================================================================================================
echo "== (fix round 1, I-3) highest clock: all cores, the real MHz at the made-up 104 MHz base clock, the cpufreq write and the return"
fresh
script mx <<'EOF'
wait-view 30
pause 1500
mark x0
dump
maxall 4500
pause 300
mark x1
dump
press apply-boost
wait-note Set every core's highest clock 4500 MHz 60
mark x2
dump
back
wait-closed 60
quit
EOF
gui mx
L=$TMP/gui-mx.log
blk "$L" x0 >"$TMP/x0"; blk "$L" x1 >"$TMP/x1"; blk "$L" x2 >"$TMP/x2"
has "$TMP/x0" "max: 5053 | MHz (about 5255 MHz at your 104 MHz base clock)" "the brief's line: [5053] MHz (about 5255 MHz at your 104 MHz base clock)"
has "$TMP/x1" "max: 4500 | MHz (about 4680 MHz at your 104 MHz base clock)" "  ... and it follows the value (4500 kernel MHz = 4680 real MHz)"
has "$TMP/x2" "core 0 highest clock 4500 MHz" "the bar names the change"
[ "$(grep -c 'scaling_max_freq	4500000' "$LOG")" -ge 1 ] && ok "the made-up cpufreq tree got 4500000 kHz" || bad "no 4500000 write: $(grep scaling_max_freq "$LOG" | head -3)"
is "$(for p in $(seq 0 15); do rd policy$p/scaling_max_freq; done | sort -u | tr '\n' ' ')" "5053000 " "after Back to BIOS values every highest clock is 5053000 again"

# ======================================================================================================================
echo "== (fix round 1, I-1) a change that waits (here: the machine-check wait after a question) never begins after the window closes or SIGTERM"
qstop() {   # qstop TAG close|sigterm
    fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
    script "$1" <<EOF
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-dialog-title Another SMU program 30
touch $TMP/go-$1
wait-file $TMP/go-$1b 30
dialog-press Carry on
pause 800
$([ "$2" = close ] && echo close || echo "touch $TMP/go-$1c")
pause $([ "$2" = close ] && echo 6000 || echo 60000)
dump
quit
EOF
    start "$1"
    for _ in $(seq 1 300); do [ -e "$TMP/go-$1" ] && break; sleep 0.1; done
    mceline 0 >>"$KM"; touch "$TMP/go-$1b"
    if [ "$2" = sigterm ]; then
        for _ in $(seq 1 300); do [ -e "$TMP/go-$1c" ] && break; sleep 0.1; done
        kill -TERM "$(srs_pid)"; wait "$GPID" 2>/dev/null; GPID=
        srs_glib_check "$TMP/gui-$1.out" "$1" || fail=1
    else finish "$1"; fi
    sleep 5   # (the made-up quiet wait is 4 s: a change that went on would have written by now)
    is "$(lsets)" 0 "$2 while the change waited: no limit written"
    grep -qE 'CPU (CO|boost|limits) return \(' "$TMP/daemon.log" && bad "  ... a session was begun (the service returned one): $(grep -E 'return \(' "$TMP/daemon.log" | head -2)" || ok "  ... no session was begun (the service returned none)"
    no_session && ok "  ... no session in status" || bad "  ... a session is open"
    lock_free && ok "  ... cpu-write.lock is free" || bad "  ... cpu-write.lock still held"
    rm -rf "$R/proc/4242"
}
qstop qs1 close
qstop qs2 sigterm

# ======================================================================================================================
echo "== (fix round 1, I-2) the end before a new begin fails (the service lost the session): the lock is not stranded"
fresh
"$DFLSIG" INT,HUP,TERM "$SRS" cpu-tune set-limits --ppt 120 --yes --allow-raise </dev/null >"$TMP/hl.out" 2>&1 & P=$!
waitfor "$TMP/hl.out" "Holding these values" 60 || bad "the limits hold did not start: $(cat "$TMP/hl.out")"
kill -9 "$P"; wait "$P" 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004270\n' >"$R/proc/sys/kernel/random/boot_id"   # kexec: PPT still reads 120
svc
script le <<EOF
wait-view 30
pause 1500
set PPT 80
press apply-limits
wait-dialog-title An earlier session 60
dialog-press Go on
wait-dialog-title The limits still hold test values 60
touch $TMP/go-le
wait-file $TMP/go-le2 60
dialog-press Keep
wait-idle 120
pause 1500
mark l1
dump
touch $TMP/go-le3
wait-file $TMP/go-le4 90
quit
EOF
start le
for _ in $(seq 1 600); do [ -e "$TMP/go-le" ] && break; sleep 0.1; done
stopsvc; rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"; svc   # a new service that knows no session: the end answers no-session
touch "$TMP/go-le2"
for _ in $(seq 1 1500); do [ -e "$TMP/go-le3" ] && break; sleep 0.1; done
lock_free && ok "while the window is still open: cpu-write.lock is not stranded" || bad "while the window is open: cpu-write.lock still held"
out=$(timeout 60 "$SRS" cpu-tune set-boost --boost off --yes --for 1 </dev/null 2>&1)
grep -qF "another SRS window or command holds a live CPU session" <<<"$out" && bad "the CLI is locked out: $out" || ok "  ... the command line can begin a session again"
touch "$TMP/go-le4"
finish le
blk "$TMP/gui-le.log" l1 >"$TMP/l1"
has "$TMP/l1" "note: Not started - the session could not be ended before a new one" "the failed end is said"
is "$(lsetl | grep -c 'ppt 80')" 0 "  ... PPT 80 was never written"

co_cases
prof_cases

srs_rt_check || fail=1
[ $fail = 0 ] && echo "cpu-write-gui: ALL OK" || echo "cpu-write-gui: FAILED"
exit $fail
