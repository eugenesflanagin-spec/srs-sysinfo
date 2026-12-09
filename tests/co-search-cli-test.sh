#!/usr/bin/env bash
# tests/co-search-cli-test.sh - sysreport-search co-search (4.0 chain A Task 12), the CO search on the command line, against
# srs-burnerd's TEST build on the made-up ryzen_smu driver (tests/fake_sysfs.c, preloaded into the service only).
# Covered: --help, the one-time agreement (agree, a terminal needed), a run that finds the floor, the back-off capped at the
# BIOS value, a core unstable at its BIOS value, a positive BIOS CO, an SMU tool running (a choice, written in the report),
# Ctrl+C and --resume, nohup (an ignored signal stays ignored), a crash of the PC and --resume / --start-over, a safety stop
# (never resumed), the not-reset question (--accept-current-co), --check-write, a read-only CPU, the one-load-at-a-time gates.
#
#   tests/co-search-cli-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: the service is its TEST build on a made-up /sys and /proc in a scratch folder with FAKE-SYSFS.SO preloaded (it refuses
# any open of the REAL /sys/kernel/ryzen_smu_drv); scratch ROOT, HOME and XDG_RUNTIME_DIR; every lock file is a made-up one under
# the scratch folder. The loads are the 1-second Integer load on the made-up cores. Runs as the normal user; never the installed
# service, the real socket, the real SMU or the zensmu / ruv locks; never sudo or pkexec. Helper processes are ended by their own
# PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SBIN=${2:-}; SHIM=${3:-}
[ -x "$BIN" ] && [ -x "$SBIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SBIN=$(abs "$SBIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d /tmp/srscc.XXXXXX) || exit 2
chmod 700 "$TMP"
DPID=; K=; P=
cleanup() {
    [ -n "$P" ] && kill -9 "$P" 2>/dev/null; [ -n "$K" ] && kill -9 "$K" 2>/dev/null; [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"
}
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME/srs"
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; REC=$XDG_STATE_HOME/srs/co-search-run.json
SOCK=$TMP/run/srs-burnerd.sock; KMSG=$TMP/kmsg
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_CYCLER_SECS=1 SRS_TEST_CYCLER_KMSG=$KMSG SRS_TEST_CO_LOADS=int SRS_TEST_BENCH_LOCK=$TMP/bench.lock
unset DBUS_SESSION_BUS_ADDRESS
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$("$SBIN" --cpu-agreement-version)" >| "$CPUC"; chmod 644 "$CPUC"

machine() {   # a Ryzen 7 7800X3D: 8 cores x 2 threads (core i = CPUs i, i + 8), one CCD
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system" "$R/sys/devices/system/machinecheck/machinecheck0" "$R/sys/class/hwmon/hwmon3"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: AMD Ryzen 7 7800X3D 8-Core Processor\n\n' >"$R/proc/cpuinfo"
    echo 1 >"$R/sys/devices/system/machinecheck/machinecheck0/check_interval"
    echo k10temp >"$R/sys/class/hwmon/hwmon3/name"; echo 71250 >"$R/sys/class/hwmon/hwmon3/temp1_input"
    local i t cpu d
    for i in 0 1 2 3 4 5 6 7; do
        for t in 0 1; do
            cpu=$((i + t * 8)); d=$R/sys/devices/system/cpu/cpu$cpu
            mkdir -p "$d/topology" "$d/cache/index3" "$d/cpufreq"
            echo "$i" >"$d/topology/core_id"; echo 0 >"$d/topology/physical_package_id"; echo 0 >"$d/topology/die_id"
            echo "$i,$((i + 8))" >"$d/topology/thread_siblings_list"; echo 0 >"$d/cache/index3/id"; echo 5100000 >"$d/cpufreq/scaling_cur_freq"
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
fakeco_core() { awk -v m="0x00$1""00000" -v v="$2" '$1 == m { $2 = v } { print }' "$SMU/fake_co" >|"$SMU/fake_co.new" && mv "$SMU/fake_co.new" "$SMU/fake_co"; }
cos() {   # the CO of cores 0..7 as the made-up SMU holds them
    python3 -I -c 'import sys
v = {}
for l in open(sys.argv[1]):
    p = l.split()
    if len(p) >= 2 and p[0].startswith("0x00") and p[0].endswith("00000"):
        try: v[int(p[0][4])] = int(p[1])
        except ValueError: pass
print(" ".join(str(v.get(i)) for i in range(8)))' "$SMU/fake_co"; }
sets() { grep -c 'set core-mask' "$LOG"; }
setsv() { grep -c "set core-mask 0x00${1}00000 co $2\$" "$LOG"; }   # setsv CORE VALUE: writes of that value to that core
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
svc() {   # svc [VAR=VALUE ...]: the service (the made-up SMU preloaded into it only)
    stop; : >"$LOG"
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$SBIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    local i
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
fresh() {   # fresh [VAR=VALUE ...]: every core at -10, no records, no locks, a new service
    stop
    machine
    rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"
    rm -f "$XDG_STATE_HOME"/srs/co-search-run*.json "$XDG_STATE_HOME"/srs/*.lock "$SRS_TEST_BENCH_LOCK" "$XDG_CACHE_HOME"/srs/co-search-*.txt
    : >"$KMSG"
    svc "$@"
}
BOOTN=0
reboot_pc() {   # the PC restarts: the service killed, the record from another boot, a new boot id, the BIOS values back (unless kexec)
    [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=
    sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$REC"
    BOOTN=$((BOOTN + 1)); printf '0123abcd-4567-89ab-cdef-%012d\n' "$((4200 + BOOTN))" >"$R/proc/sys/kernel/random/boot_id"
    [ "${1:-}" = kexec ] || fakeco_all -10
    svc
}
co() { "$BIN" co-search "$@" </dev/null 2>&1; }   # no terminal

# a terminal: ptyrun ANSWERS_FILE ARGS...; each line of ANSWERS_FILE is "PROMPT-TEXT<TAB>TEXT-TO-TYPE"; prints the output, exit code last
PTYRUN=$TMP/ptyrun.py
cat >"$PTYRUN" <<'EOF'
import os, pty, sys, select, time
answers = [l.rstrip("\n").split("\t", 1) for l in open(sys.argv[1]) if l.strip()]
pid, fd = pty.fork()
if pid == 0:
    os.execv(sys.argv[2], sys.argv[2:])
out = b""; i = 0; t0 = time.time()
while time.time() - t0 < 60:
    r, _, _ = select.select([fd], [], [], 0.2)
    if r:
        try: d = os.read(fd, 4096)
        except OSError: break
        if not d: break
        out += d
        if i < len(answers) and answers[i][0].encode() in out:
            os.write(fd, (answers[i][1] + "\n").encode()); out += b"<<typed " + answers[i][1].encode() + b">>\n"; i += 1
    else:
        try:
            p, st = os.waitpid(pid, os.WNOHANG)
        except ChildProcessError: break
        if p:
            while True:
                r, _, _ = select.select([fd], [], [], 0.2)
                if not r: break
                try: d = os.read(fd, 4096)
                except OSError: break
                if not d: break
                out += d
            sys.stdout.write(out.decode("utf-8", "replace").replace("\r", "")); print("EXIT %d" % (os.waitstatus_to_exitcode(st)))
            sys.exit(0)
try:
    p, st = os.waitpid(pid, 0)
except ChildProcessError: st = 0
sys.stdout.write(out.decode("utf-8", "replace").replace("\r", "")); print("EXIT %d" % (os.waitstatus_to_exitcode(st)))
EOF
pty() { python3 -I "$PTYRUN" "$@"; }
want() {   # want RC "text" -- co-search ARGS   (no terminal)
    local rc=$1 txt=$2; shift 3
    out=$(co "$@"); got=$?
    [ "$got" = "$rc" ] && grep -qiF -- "$txt" <<<"$out" && ok "$* -> $rc, \"$txt\"" || bad "$* -> $got (want $rc, \"$txt\"): $out"
}
has() { grep -qiF -- "$1" <<<"$out" && ok "$2" || bad "$2 (no \"$1\"): $out"; }
hasnt() { grep -qiF -- "$1" <<<"$out" && bad "$2 (found \"$1\"): $out" || ok "$2"; }
cosis() { [ "$(cos)" = "$1" ] && ok "$2: $1" || bad "$2: the made-up SMU holds $(cos), not $1"; }
recstate() { python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1])).get("state",""))' "$REC" 2>/dev/null; }

echo "== setup: the made-up PC, the service, the agreement"
fresh || exit 1
echo "== help"
out=$("$BIN" co-search --help 2>&1); rc=$?
[ $rc = 0 ] && ok "--help exits 0" || bad "--help: $rc"
for f in --cores --floor --resume --start-over --skip-late-wait --ignore-smu-tool --accept-current-co --yes --check-write agree status; do has "$f" "--help lists $f"; done
for c in "0 " "1 " "2 " "3 " "130 "; do grep -q "Exit codes" <<<"$out" && grep -qF -- "$c" <<<"$out" && ok "--help names exit code ${c% }" || bad "--help misses exit code ${c% }"; done
hasnt "--loads" "--help has no --loads"; hasnt "--threads" "--help has no --threads"
want 2 "unknown option" -- --loads int
want 2 "unknown option" -- --threads one

echo "== no agreement: exit 2, nothing written"
want 2 "co-search agree" -- --yes --cores 0
[ "$(sets)" = 0 ] && ok "no set line in the fake log" || bad "a set line without an agreement"
echo "== agree needs a terminal"
out=$("$BIN" co-search agree </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -qi "terminal" <<<"$out" && ok "agree </dev/null refuses (exit 2, needs a terminal)" || bad "agree </dev/null: $rc $out"
want 2 "co-search agree" -- --yes --cores 0
out=$("$BIN" co-search agree --show </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "NOT accepted" "agree --show: not accepted yet" || bad "agree --show: $rc $out"
printf 'Type I ACCEPT\tsomething else\n' >"$TMP/ans"
out=$(pty "$TMP/ans" "$BIN" co-search agree); has "EXIT 1" "agree with other words typed: exit 1, not accepted"
want 2 "co-search agree" -- --yes --cores 0
printf 'Type I ACCEPT\tI ACCEPT\n' >"$TMP/ans"
out=$(pty "$TMP/ans" "$BIN" co-search agree); has "EXIT 0" "agree with I ACCEPT typed in a terminal: exit 0"
out=$("$BIN" co-search agree --show </dev/null 2>&1); has "have accepted" "agree --show: accepted"
out=$("$BIN" co-search agree --withdraw </dev/null 2>&1); has "withdrawn" "agree --withdraw"
want 2 "co-search agree" -- --yes --cores 0
printf 'Type I ACCEPT\tI ACCEPT\n' >"$TMP/ans"; pty "$TMP/ans" "$BIN" co-search agree >/dev/null

echo "== the start asks YES in its own words; --yes skips only that"
want 2 "YES" -- --cores 0
out=$(co --cores 0); hasnt "counts as agreeing" "the start question is not ask_start's (no 'counts as agreeing')"
has "tested on one PC" "the start text carries the honesty line"
has "never above" "the start text names the limits (back-off never above the core's BIOS value)"
[ "$(sets)" = 0 ] && ok "nothing written without YES" || bad "a write without YES"
printf 'Type YES\tno\n' >"$TMP/ans"
out=$(pty "$TMP/ans" "$BIN" co-search --cores 0); has "EXIT 2" "a terminal and the wrong words: not started, exit 2"
[ "$(sets)" = 0 ] && ok "  ... nothing written" || bad "  ... a write"

echo "== run: --yes --cores 0,1 finds the floor"
fresh; out=$(co --yes --cores 0,1 --floor -12); rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc: $out"
has "Core 0: -12, Core 1: -12" "the table line: Core 0: -12, Core 1: -12"
has "Summary saved to" "the summary path is printed"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "no bench.lock left" || bad "bench.lock left"
[ "$(recstate)" = done ] && ok "the record says done" || bad "record state: $(recstate)"

echo "== unstable at -11: the back-off is capped at the BIOS value"
fresh; out=$(SRS_TEST_CO_UNSTABLE=0:-11 co --yes --cores 0 --floor -12); rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc: $out"
has "Core 0: -10" "Core 0: -10"
has "kept at your BIOS value" "the note: kept at your BIOS value"
[ "$(setsv 0 -9)" = 0 ] && ok "no write of -9 to Core 0 in the fake log (the cap)" || bad "a write of -9: $(grep 'co -9' "$LOG")"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"

echo "== unstable at the BIOS value: exit 1"
fresh; out=$(SRS_TEST_CO_UNSTABLE=0:-10 co --yes --cores 0 --floor -12); rc=$?
[ $rc = 1 ] && ok "exit 1" || bad "exit $rc: $out"
has "unstable at your BIOS value - raise it" "named in the report"

echo "== a positive BIOS CO is not searched: exit 1"
fresh; fakeco_core 1 3; out=$(co --yes --cores 0,1 --floor -12); rc=$?
[ $rc = 1 ] && ok "exit 1" || bad "exit $rc: $out"
has "BIOS CO above 0: not searched" "named in the report"
[ "$(setsv 1 3)" = 0 ] && [ "$(grep -c 'core-mask 0x00100000' "$LOG")" = 0 ] && ok "Core 1 is never written" || bad "Core 1 written: $(grep 0x00100000 "$LOG")"

echo "== an SMU tool running: a choice, written in the report"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
out=$(co --yes --cores 0 --floor -12); rc=$?
[ $rc = 2 ] && ok "no --ignore-smu-tool, no terminal: exit 2 (--yes does not carry on)" || bad "exit $rc: $out"
has "ZenTune" "the warning names ZenTune"; has "smu_args" "... and says why (the shared buffer)"
[ "$(sets)" = 0 ] && ok "nothing written" || bad "a write"
out=$(co --yes --cores 0 --floor -12 --ignore-smu-tool); rc=$?
[ $rc = 1 ] && ok "with --ignore-smu-tool it runs and ends ORANGE: exit 1 (M-10: never green after carrying on)" || bad "exit $rc: $out"
has "carried on with ZenTune running" "the report: carried on with ZenTune running"
has "Another SMU program was running: ZenTune" "  ... with the reason visible"
grep -n "WARNING: another program" <<<"$out" >/dev/null && ok "  ... the warning was shown (before the run)" || bad "  ... no warning shown"
rm -rf "$R/proc/4242"
out=$(co --yes --cores 0 --floor -12 --ignore-smu-tool); rc=$?
[ $rc = 0 ] && hasnt "carried on" "--ignore-smu-tool with no program running: nothing carried on, exit 0 (the flag answers only a warning that was shown)" || bad "flag without a program: $rc $out"
printf 'Type YES\tYES\nCARRY ON\tCARRY ON\n' >"$TMP/ans"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
out=$(pty "$TMP/ans" "$BIN" co-search --cores 0 --floor -12); has "carried on with ZenTune running" "a terminal: YES, then CARRY ON typed: it runs and the report says so"
has "EXIT 1" "  ... exit 1 (orange)"
rm -rf "$R/proc/4242"

echo "== I-1: the choice covers only the programs the user was shown (RyzenAdj starts after the answer, before the begin)"
holdgo() {   # holdgo: wait for the run to stop before its begin (SRS_TEST_CO_HOLD_BEGIN), start RyzenAdj, let it go
    local i
    for i in $(seq 1 400); do [ -f "$TMP/hold.ready" ] && break; sleep 0.05; done
    [ -f "$TMP/hold.ready" ] || bad "the run never reached its begin"
    mkdir -p "$R/proc/4343"; printf 'ryzenadj\0--stapm-limit=1\0' >"$R/proc/4343/cmdline"
    : >"$TMP/hold.go"
}
fresh; rm -f "$TMP"/hold.*; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
printf 'Type YES\tYES\nCARRY ON\tCARRY ON\nRyzenAdj\tno\n' >"$TMP/ans"
SRS_TEST_CO_HOLD_BEGIN=$TMP/hold pty "$TMP/ans" "$BIN" co-search --cores 0 --floor -12 >"$TMP/i1p.out" 2>&1 &
HP=$!
holdgo
wait "$HP"
out=$(cat "$TMP/i1p.out")
has "EXIT 2" "a terminal: CARRY ON typed for ZenTune, RyzenAdj starts: the new question is asked, 'no' typed: exit 2"
has "RyzenAdj" "  ... the new question names RyzenAdj"
has "not started" "  ... not started"
[ "$(sets)" = 0 ] && ok "  ... nothing written" || bad "a write after the unanswered program started"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "  ... every core at its start value"
fresh; rm -f "$TMP"/hold.*; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
SRS_TEST_CO_HOLD_BEGIN=$TMP/hold "$BIN" co-search --yes --cores 0 --floor -12 --ignore-smu-tool </dev/null >"$TMP/i1f.out" 2>&1 &
HP=$!
holdgo
wait "$HP"; rc=$?
out=$(cat "$TMP/i1f.out")
[ $rc = 1 ] && ok "--ignore-smu-tool: the new question is shown, the flag answers it, the search runs ORANGE (exit 1)" || bad "flag run: exit $rc: $out"
grep -n "WARNING: another program.*RyzenAdj" <<<"$out" >/dev/null && ok "  ... the warning naming RyzenAdj was shown before it ran" || bad "  ... no warning naming RyzenAdj: $out"
has "carried on with" "  ... the report says it carried on"
has "RyzenAdj" "  ... naming both programs"
rm -rf "$R/proc/4242" "$R/proc/4343"

echo "== Ctrl+C stops it (exit 130, start values back, record stopped); --resume finishes it"
fresh; SRS_TEST_CYCLER_SECS=20 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o1" 2>&1 &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o1" && break; sleep 0.2; done
grep -q "^Core 0 " "$TMP/o1" && ok "the run is live" || bad "no live line: $(cat "$TMP/o1")"
kill -INT $P; wait $P; rc=$?; P=
[ $rc = 130 ] && ok "SIGINT -> 130" || bad "rc=$rc: $(cat "$TMP/o1")"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "the start values are back"
[ "$(recstate)" = stopped ] && ok "the record says stopped" || bad "record: $(recstate)"
out=$(co --cores 0); rc=$?
[ $rc = 2 ] && grep -qi "resume" <<<"$out" && ok "a plain co-search prints the stopped record's text and starts nothing" || bad "plain co-search after a stop: $rc $out"
out=$(co --resume --yes); rc=$?
[ $rc = 0 ] && ok "--resume finishes: exit 0" || bad "--resume: exit $rc: $out"
has "Core 0: -12" "  ... and finds Core 0 at -12"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"

echo "== a quit signal started ignored stays ignored (nohup, trap '' HUP)"
fresh
( trap '' HUP; SRS_TEST_CYCLER_SECS=20 exec "$DFLSIG" INT,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o2" 2>&1 ) &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o2" && break; sleep 0.2; done
grep -q "^Core 0 " "$TMP/o2" && ok "the run is live" || bad "no live line: $(cat "$TMP/o2")"
kill -HUP $P; sleep 1.5
kill -0 $P 2>/dev/null && [ "$(recstate)" = running ] && ok "SIGHUP while started with SIGHUP ignored: still going (record running)" || bad "the run did not survive SIGHUP: $(cat "$TMP/o2")"
kill -TERM $P; wait $P; rc=$?; P=
[ $rc = 130 ] && [ "$(recstate)" = stopped ] && ok "  ... SIGTERM stops it (130, record stopped)" || bad "  ... SIGTERM: rc=$rc state=$(recstate)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "  ... start values back"
echo "== SIGHUP (not ignored) stops it too"
fresh
SRS_TEST_CYCLER_SECS=20 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o3" 2>&1 &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o3" && break; sleep 0.2; done
kill -HUP $P; wait $P; rc=$?; P=
[ $rc = 130 ] && ok "SIGHUP -> 130" || bad "SIGHUP: rc=$rc: $(cat "$TMP/o3")"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "start values back"

echo "== a crash of the PC: plain co-search starts nothing, --resume finishes, --start-over clears"
fresh; out=$(SRS_TEST_CO_CRASH=0:-12 co --yes --cores 0 --floor -12); rc=$?
[ $rc = 77 ] && ok "the made-up crash took the command down (77)" || bad "crash hook: $rc $out"
reboot_pc
out=$(co --cores 0); rc=$?
[ $rc = 2 ] && grep -qi "crashed the PC" <<<"$out" && ok "a plain co-search prints the crash text, exit 2" || bad "plain after crash: $rc $out"
[ "$(sets)" = 0 ] && ok "  ... and starts nothing" || bad "  ... a write"
out=$(co --resume --yes); rc=$?
echo "        (resume after the crash: exit $rc)"
[ $rc = 0 ] && ok "--resume runs to the end: exit 0 (a tied charge changes nothing about certainty)" || bad "--resume: $rc $out"
has "Core 0: -10" "  ... Core 0 is found at its BIOS value -10 (the charged -12 backs off to the cap)"
has "kept at your BIOS value" "  ... noted: kept at your BIOS value"
[ "$(setsv 0 -12)" = 0 ] && ok "  ... no write of -12 after the reboot" || bad "  ... -12 written again: $(grep 'co -12' "$LOG")"
has "crashed the PC" "  ... and its report keeps the crash words"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"
fresh; out=$(SRS_TEST_CO_CRASH=0:-12 co --yes --cores 0 --floor -12); reboot_pc
out=$(co --start-over --yes --cores 0 --floor -12); rc=$?
[ $rc = 0 ] && ok "--start-over clears the record and starts anew: exit 0" || bad "--start-over: $rc $out"
[ -e "$XDG_STATE_HOME/srs/co-search-run.cleared.json" ] && ok "  ... the old record is kept aside" || bad "  ... no cleared record"
out=$(co --resume --start-over --yes); rc=$?; [ $rc = 2 ] && ok "--resume with --start-over: usage, exit 2" || bad "--resume --start-over: $rc"

echo "== a safety stop (exit 3) is never resumed"
fresh FAKE_SYSFS_FAULT=smu-set-wrong-core-once; out=$(co --yes --cores 0 --floor -12); rc=$?
[ $rc = 3 ] && ok "smu-set-wrong-core-once: exit 3" || bad "exit $rc: $out"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "the start values are back"
out=$(co --resume --yes); rc=$?
[ $rc = 2 ] && grep -qi "a safety stop is not resumed" <<<"$out" && ok "--resume: exit 2, a safety stop is not resumed" || bad "--resume after safety: $rc $out"
out=$(co --cores 0); rc=$?
[ $rc = 2 ] && ok "a plain co-search after a safety stop starts nothing (exit 2; --start-over starts a new search)" || bad "plain after safety: $rc $out"

echo "== the CPU still holds the last session's test values: the question, per run"
fresh; out=$(SRS_TEST_CO_CRASH=0:-12 co --yes --cores 0 --floor -12); reboot_pc kexec
out=$(co --start-over --yes --cores 0 --floor -12); rc=$?
[ $rc = 2 ] && ok "no terminal, no --accept-current-co: exit 2" || bad "exit $rc: $out"
has "still has the last session" "the warning is shown"
n=$(sets); [ "$n" = 0 ] && ok "no set line" || bad "writes: $n"
out=$(co --yes --cores 0 --floor -12 --accept-current-co); rc=$?
[ $rc = 1 ] && ok "--accept-current-co answers that run's own question; the search ends ORANGE (exit 1)" || bad "exit $rc: $out"
has "taken as found, not proven to be the BIOS values" "  ... with the reason visible"
has "Core 0: -12" "  ... and the search ran"

echo "== a crash with no core under test (late wait) can never be green: exit 1"
fresh; out=$(SRS_TEST_CO_CRASH=0:-12:late_wait co --yes --cores 0 --floor -12); rc=$?
[ $rc = 77 ] && ok "the made-up crash in the late wait (77)" || bad "late_wait crash hook: $rc $out"
reboot_pc
out=$(co --resume --yes); rc=$?
[ $rc = 1 ] && ok "--resume: exit 1" || bad "--resume after a late-wait crash: $rc $out"
has "could not be tied to a core value" "  ... the report says why it is not green"
echo "== --accept-current-co with no question: a note"
fresh; out=$(co --yes --cores 0 --floor -12 --accept-current-co); rc=$?
[ $rc = 0 ] && has "was not needed" "exit 0, and the flag is said to be unused" || bad "accept without a question: $rc $out"
echo "== the start values not confirmed back: exit 3 (a stop, and a finish)"
fresh; out=$(SRS_TEST_CO_KEEP_SESSION=1 co --yes --cores 0 --floor -12); rc=$?
[ $rc = 3 ] && ok "a finished search whose return is not confirmed: exit 3" || bad "keep-session finish: $rc $out"
has "NOT confirmed back" "  ... the WARNING line"
fresh; SRS_TEST_CO_KEEP_SESSION=1 SRS_TEST_CYCLER_SECS=20 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o5" 2>&1 &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o5" && break; sleep 0.2; done
kill -INT $P; wait $P; rc=$?; P=
[ $rc = 3 ] && ok "a stopped search whose return is not confirmed: exit 3 (not 130)" || bad "keep-session stop: $rc: $(cat "$TMP/o5")"
grep -q "NOT confirmed back" "$TMP/o5" && ok "  ... the WARNING line" || bad "  ... no warning"

echo "== owner ruling 2026-12-07: core-0-at-0 = not confirmed back (core 0 starts at 0, the BIOS default)"
fresh; fakeco_core 0 0; out=$(co --yes --cores 0,1 --floor -2); rc=$?
[ $rc = 3 ] && ok "core 0 at CO 0, searched: exit 3 (not 1)" || bad "core 0 at 0: exit $rc: $out"
has "Core 0 started at 0 (the BIOS default) and a read of 0 can't be told apart from no answer, so SRS can't confirm Core 0 is back. Check Core 0 in the BIOS, or reboot: a reboot always puts the BIOS values back." "  ... the owner's sentence"
has "NOT confirmed back" "  ... the loud WARNING"
hasnt "For your BIOS" "  ... and no 'type these in' line"
out=$(co status); rc=$?
[ $rc = 0 ] && ok "co-search status right after: exit 0" || bad "status: $rc $out"
has "were NOT confirmed back: Core 0 started at 0 (the BIOS default)" "  ... the service's last_return core0_unconfirmed: never \"confirmed back\", the owner's sentence"
hasnt "were confirmed back" "  ... and not 'confirmed back'"
has "its start values were NOT confirmed back" "  ... the 'Search record' line mentions the unconfirmed return"
fresh; fakeco_core 0 0; out=$(co --yes --cores 1 --floor -12); rc=$?
[ $rc = 0 ] || [ $rc = 1 ] && ok "a search that does not write core 0: not affected (exit $rc)" || bad "core 1 only: exit $rc: $out"
hasnt "Core 0 started at 0" "  ... no word about core 0"

echo "== a stop for smu-tool-new: --resume needs --ignore-smu-tool or a typed CARRY ON"
smu_stop() {   # a run cut short because a program started mid-search
    fresh
    SRS_TEST_CYCLER_SECS=6 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o6" 2>&1 &
    P=$!
    for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o6" && break; sleep 0.2; done
    mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
    wait $P; rc=$?; P=
}
smu_stop
[ $rc = 130 ] && [ "$(recstate)" = stopped ] && ok "a program started mid-search: stopped, resumable (130)" || bad "smu stop: rc=$rc state=$(recstate): $(cat "$TMP/o6")"
out=$(co --resume --yes); rc=$?
[ $rc = 2 ] && has "ZenTune" "--resume --yes, the program still running: exit 2, naming it" || bad "resume with the tool: $rc $out"
has "WARNING: another program" "  ... the warning was shown first"
out=$(co --resume --yes --ignore-smu-tool); rc=$?
[ $rc = 1 ] && has "carried on with ZenTune running" "--resume --ignore-smu-tool: it runs, ORANGE (exit 1), the report says so" || bad "resume --ignore-smu-tool: $rc $out"
smu_stop
printf 'Type YES\tYES\nCARRY ON\tCARRY ON\n' >"$TMP/ans"
out=$(SRS_TEST_CYCLER_SECS=1 pty "$TMP/ans" "$BIN" co-search --resume); has "carried on with ZenTune running" "a terminal: YES then CARRY ON typed resumes it"
rm -rf "$R/proc/4242"

echo "== --resume asks the same start questions: the other benchmark is named"
fresh; SRS_TEST_CYCLER_SECS=20 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o7" 2>&1 &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o7" && break; sleep 0.2; done
kill -INT $P; wait $P; P=
sleep 60 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
out=$(co --resume); rc=$?
[ $rc = 2 ] && grep -q "Crypto Benchmark" <<<"$out" && ok "--resume without --yes: exit 2, naming the benchmark" || bad "resume bench-ask: $rc $out"
has "Tested on one PC" "  ... the limits and the honesty line are printed"
out=$(co --resume --yes); rc=$?
[ $rc = 0 ] && grep -q "Crypto Benchmark" <<<"$out" && ok "--resume --yes: it resumes (and still names it)" || bad "resume bench-ask --yes: $rc $out"
kill -9 $K; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== --resume with a program running and the CPU not reset: both answers, in order"
fresh; out=$(SRS_TEST_CO_CRASH=0:-12 co --yes --cores 0 --floor -12); reboot_pc kexec
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
out=$(co --resume --yes --ignore-smu-tool --accept-current-co); rc=$?
[ $rc = 1 ] && ok "--resume --ignore-smu-tool --accept-current-co: it runs, ORANGE (exit 1)" || bad "both answers: $rc $out"
has "WARNING: another program" "  ... the SMU warning was shown"
has "taken as found" "  ... and the not-proven-BIOS reason"
rm -rf "$R/proc/4242"

echo "== --check-write CORE: one step toward 0, always ends the session"
fresh; out=$(co --check-write 1 --yes); rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc: $out"
[ "$(sets)" = 2 ] && ok "exactly 2 sets in the fake log" || bad "sets: $(sets): $(grep 'set core-mask' "$LOG")"
[ "$(setsv 1 -9)" = 1 ] && [ "$(setsv 1 -10)" = 1 ] && ok "Core 1: -10 -> -9 -> -10" || bad "the sets: $(grep 'set core-mask' "$LOG")"
has "0xFFFFFFF7" "the raw word of the moved core is printed (-9)"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"
fresh FAKE_SYSFS_FAULT=smu-set-wrong-core-once; out=$(co --check-write 1 --yes); rc=$?
[ $rc = 3 ] && ok "a safety stop of the write: exit 3, never lowered" || bad "check-write safety stop: $rc $out"
cosis "-10 -10 -10 -10 -10 -10 -10 -10" "  ... the start values are back"
fresh; fakeco_core 2 0; out=$(co --check-write 2 --yes); rc=$?
[ $rc = 2 ] && [ "$(sets)" = 0 ] && ok "a core at CO 0 is refused (only toward 0), nothing written" || bad "check-write at 0: $rc $out"
fresh; out=$(co --check-write 9 --yes); rc=$?; [ $rc = 2 ] && [ "$(sets)" = 0 ] && ok "no such core: exit 2, nothing written" || bad "check-write 9: $rc $out"
fresh; out=$(co --check-write 1); rc=$?; [ $rc = 2 ] && [ "$(sets)" = 0 ] && ok "no terminal, no --yes: exit 2, nothing written" || bad "check-write w/o yes: $rc $out"

echo "== a CPU with two CCDs is read-only: exit 2, no set"
fresh; for i in 4 5 6 7 12 13 14 15; do echo 1 >"$R/sys/devices/system/cpu/cpu$i/cache/index3/id"; done
svc
out=$(co --yes --cores 0 --floor -12); rc=$?
[ $rc = 2 ] && ok "exit 2" || bad "exit $rc: $out"
has "core numbering not verified" "named: core numbering not verified"
[ "$(sets)" = 0 ] && ok "no set line" || bad "a write"
out=$(co --check-write 1 --yes); rc=$?; [ $rc = 2 ] && [ "$(sets)" = 0 ] && ok "--check-write refuses too" || bad "check-write read-only: $rc $out"

echo "== status: the service's cpu block in plain words"
fresh; out=$(co status); rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "status: $rc $out"
has "agreement" "status names the agreement"; has "floor" "status names the floor"

echo "== the run holds bench.lock; another load is refused naming the CO search"
fresh
SRS_TEST_CYCLER_SECS=6 "$DFLSIG" INT,HUP,TERM "$BIN" co-search --yes --cores 0 --floor -12 </dev/null >"$TMP/o4" 2>&1 &
P=$!
for _ in $(seq 1 100); do grep -q "^Core 0 " "$TMP/o4" && break; sleep 0.2; done
[ -e "$SRS_TEST_BENCH_LOCK" ] && grep -q "^$P " "$SRS_TEST_BENCH_LOCK" && ok "bench.lock names the CO search's PID while it runs" || bad "bench.lock: $(cat "$SRS_TEST_BENCH_LOCK" 2>&1)"
out=$("$BIN" cycle --yes --cores 0 --loads int --skip-late-wait </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -qi "a CO search" <<<"$out" && ok "cycle in another process: refused, naming the CO search (exit 2)" || bad "cycle: $rc $out"
kill -INT $P; wait $P; rc=$?; P=
[ $rc = 130 ] && ok "(stopped: 130)" || bad "rc=$rc"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "bench.lock released at the end" || bad "bench.lock left"

echo "== another benchmark (bench.lock): the same question names it"
fresh; sleep 60 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
out=$(co --cores 0 --floor -12); rc=$?
[ $rc = 2 ] && grep -q "Crypto Benchmark" <<<"$out" && ok "no terminal, no --yes: exit 2, naming it" || bad "bench-ask: $rc $out"
out=$(co --yes --cores 0 --floor -12); rc=$?
[ $rc = 0 ] && grep -q "Crypto Benchmark" <<<"$out" && ok "--yes: it starts (and still names it)" || bad "bench-ask --yes: $rc $out"
kill -9 $K; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== a Memory Test running: refused, naming it"
fresh
python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d memtest\n" % os.getpid()); f.flush()
fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/memtest.lock" "$TMP/lock.ready" & K=$!
for _ in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
out=$(co --yes --cores 0 --floor -12); rc=$?
[ $rc = 2 ] && grep -qi "Memory Test" <<<"$out" && ok "exit 2, naming the Memory Test" || bad "memtest: $rc $out"
[ "$(sets)" = 0 ] && ok "nothing written" || bad "a write"
kill $K; wait $K 2>/dev/null; K=; rm -f "$XDG_STATE_HOME/srs/memtest.lock"

echo "== usage"
want 2 "--floor" -- --floor -40 --yes
want 2 "does not exist" -- --cores 9 --yes
want 2 "nothing to resume" -- --resume --yes
want 2 "takes no" -- --resume --cores 0 --yes

srs_rt_check || fail=1
[ $fail = 0 ] && echo "co-search-cli: ALL OK" || echo "co-search-cli: FAILED"
exit $fail
