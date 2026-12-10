#!/usr/bin/env bash
# tests/cpu-tune-cli-test.sh - sysreport-search cpu-tune (4.0 chain D Task 10): status, agree, set-co, set-boost (held in the foreground),
# profiles and the check-write helpers, against srs-burnerd's D TEST build (srs-burnerd-dtest, SRS_BURNERD_TEST_EXT=d) on the made-up SMU
# and the made-up cpufreq tree.
#
#   tests/cpu-tune-cli-test.sh SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ
#
# SAFETY: scratch ROOT, HOME, XDG_* and runtime folders under /tmp; the real service, SMU, /sys and /dev/kmsg are never touched; no sudo or
# pkexec; helper processes are ended by their own PID only. Holds use --for with SRS_TEST_CPUTUNE_MINUTE_S=1 (a "minute" is a second).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SBIN=${2:-}; SHIM=${3:-}; FCF=${4:-}
[ -x "$BIN" ] && [ -x "$SBIN" ] && [ -f "$SHIM" ] && [ -x "$FCF" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SBIN=$(abs "$SBIN"); SHIM=$(abs "$SHIM"); FCF=$(abs "$FCF")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d /tmp/srsct.XXXXXX) || exit 2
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
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; CF=$R/sys/devices/system/cpu/cpufreq
PROFDIR=$XDG_CONFIG_HOME/srs/cpu-profiles
SOCK=$TMP/run/srs-burnerd.sock; KM=$TMP/kmsg; KK=$TMP/kmsg-kept
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock SRS_TEST_CPUTUNE_MINUTE_S=1 SRS_TEST_CPUTUNE_HB_MS=500
export SRS_TEST_CPUTUNE_KMSG=$KM SRS_TEST_CPUTUNE_KMSG_KEPT=$KK SRS_TEST_CPUTUNE_QUIET_MS=4000
unset DBUS_SESSION_BUS_ADDRESS
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$("$SBIN" --cpu-agreement-version)" >| "$CPUC"; chmod 644 "$CPUC"
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
CFARGS=(governor=powersave epp=balance_performance)

machine() {
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf '1000.00 900.00\n' >"$R/proc/uptime"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "$MODEL" >"$R/proc/cpuinfo"
    local i t cpu
    for i in 0 1 2 3 4 5 6 7; do for t in 0 1; do
        cpu=$((i + t * 8))
        mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
        echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"
        echo "$i,$((i + 8))" >"$R/sys/devices/system/cpu/cpu$cpu/topology/thread_siblings_list"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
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
fakeco_core() { awk -v m="0x00$1""00000" -v v="$2" '$1 == m { $2 = v } { print }' "$SMU/fake_co" >|"$SMU/fake_co.new" && mv "$SMU/fake_co.new" "$SMU/fake_co"; }
cos() { awk '$1 ~ /^0x00[0-7]00000$/ { printf "%s ", $2 }' "$SMU/fake_co" | sed 's/ $//'; }
cpufreq() { "$FCF" "$R" "${CFARGS[@]}" "$@" || { bad "the made-up cpufreq tree could not be built"; exit 1; }; }
rd() { cat "$CF/$1" 2>/dev/null; }
sets() { grep -c 'set core-mask' "$LOG"; }
bwrites() { grep -c 'cpufreq/boost' "$LOG"; }
cfw() { grep -c 'cpufreq/' "$LOG"; }
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
svc() {
    stop; : >"$LOG"
    env SRS_BURNERD_TEST_EXT=d SRS_BURNERD_TEST_HEARTBEAT_MS=3000 "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$SBIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    local i
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
fresh() {   # fresh [VAR=VALUE ...]: every core -10, boost on, no records, no locks, quiet kernel log, a new service
    stop
    machine; cpufreq
    rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"
    rm -f "$XDG_STATE_HOME"/srs/*.lock "$SRS_TEST_BENCH_LOCK"
    : >"$KM"; : >"$KK"
    svc "$@"
}
tn() { timeout 90 "$BIN" cpu-tune "$@" </dev/null 2>&1; }
want() {   # want RC "text" -- cpu-tune ARGS   (no terminal)
    local rc=$1 txt=$2; shift 3
    out=$(tn "$@"); got=$?
    [ "$got" = "$rc" ] && grep -qiF -- "$txt" <<<"$out" && ok "$* -> $rc, \"$txt\"" || bad "$* -> $got (want $rc, \"$txt\"): $out"
}
has() { grep -qiF -- "$1" <<<"$out" && ok "$2" || bad "$2 (no \"$1\"): $out"; }
hasnt() { grep -qiF -- "$1" <<<"$out" && bad "$2 (found \"$1\"): $out" || ok "$2"; }
is() { [ "$1" = "$2" ] && ok "$3" || bad "$3 (got \"$1\", want \"$2\")"; }
waitfor() {   # waitfor FILE TEXT [SECONDS]: the text appears in the file
    local i; for i in $(seq 1 $(( ${3:-15} * 5 ))); do grep -qF -- "$2" "$1" 2>/dev/null && return 0; sleep 0.2; done; return 1
}
hold() {   # hold OUTFILE ARGS...: a hold in the background with default signals; P = its PID
    "$DFLSIG" INT,HUP,TERM "$BIN" cpu-tune "${@:2}" </dev/null >"$1" 2>&1 &
    P=$!
    waitfor "$1" "Holding these values" 15 || bad "the hold did not start: $(cat "$1")"
}
PTYRUN=$TMP/ptyrun.py
cat >"$PTYRUN" <<'EOF'
import os, pty, sys, select, time
answers = [l.rstrip("\n").split("\t") for l in open(sys.argv[1]) if l.strip()]   # KEY<TAB>ANSWER[<TAB>DELAY_S] (Task 12 fix round 1: a slow answer)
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
            if len(answers[i]) > 2: time.sleep(float(answers[i][2]))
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

echo "== setup: the made-up PC, the service"
fresh || exit 1

echo "== help"
out=$("$BIN" cpu-tune --help 2>&1); rc=$?
[ $rc = 0 ] && ok "--help exits 0" || bad "--help: $rc"
for f in set-co set-limits set-boost profile status agree check-write --for --ignore-smu-tool --ignore-pstate-tool --ack-crash --yes --accept-current-co --boost --epp --max-mhz --core --json \
         --ppt --tdc --edc --tctl --ignore-cooler --allow-raise --accept-current-limits "check-write limits"; do has "$f" "--help lists $f"; done
hasnt "later step" "--help no longer says limits come later"
for c in "Exit codes: 0 held" "; 1 refused" "; 2 not started" "3 a safety stop, or the start values are NOT confirmed back"; do has "$c" "--help has the exit-code row: $c"; done
hasnt "4 the start values" "--help has no exit code 4 any more (one code 3, as co-search)"
has "1440" "--help names the 24 h cap"

echo "== no agreement: exit 2, nothing written"
want 2 "cpu-tune agree" -- set-boost --boost off --yes --for 1
is "$(cfw)" 0 "no cpufreq write in the fake log"
echo "== agree needs a terminal; --yes never accepts it"
out=$("$BIN" cpu-tune agree </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -qi "terminal" <<<"$out" && ok "agree </dev/null refuses (exit 2)" || bad "agree </dev/null: $rc $out"
out=$("$BIN" cpu-tune agree --show </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "NOT accepted" "agree --show: not accepted yet" || bad "agree --show: $rc $out"
printf 'Type I ACCEPT\tI ACCEPT\n' >"$TMP/ans"
out=$(pty "$TMP/ans" "$BIN" cpu-tune agree); has "EXIT 0" "agree with I ACCEPT typed in a terminal: exit 0"
out=$("$BIN" cpu-tune agree --show </dev/null 2>&1); has "have accepted" "agree --show: accepted (the one CPU agreement)"
out=$("$BIN" co-search agree --show </dev/null 2>&1); has "have accepted" "co-search sees the same agreement"

echo "== status reads only"
out=$(tn status --json); rc=$?
[ $rc = 0 ] && ok "status --json exits 0" || bad "status --json: $rc $out"
python3 -I -c 'import json,sys; d=json.loads(sys.stdin.read()); assert "boost" in d["cpu"]; assert d["cpu"]["boost"] in (0,1); assert "write" in d' <<<"$out" && ok "status --json parses and has cpu.boost" || bad "status --json: $out"
out=$(tn status); rc=$?
[ $rc = 0 ] && has "Fmax, PBO scalar: not read" "status: Fmax / PBO scalar are not read (B3: no PM field)" || bad "status: $rc $out"
has "Tctl: only lower than its start value" "status: the Tctl rule instead of a fused maximum (no Tjmax is read)"
has "CO" "status names the CO gate"; has "boost" "status names the boost gate"; has "limits" "status names the limits gate"
is "$(cfw)" 0 "status: no cpufreq write"; is "$(sets)" 0 "status: no CO write"

echo "== usage"
want 2 "--for" -- set-boost --boost off --for 0 --yes
want 2 "--for" -- set-boost --boost off --for 1441 --yes
want 2 "nothing to change" -- set-boost --yes
want 2 "unknown option" -- set-boost --boost off --loads 1
want 2 "--ppt" -- set-limits ppt=100 --yes
want 2 "nothing to change" -- set-limits --yes
want 2 "--tctl" -- set-limits --tctl 20 --yes
is "$(cfw)" 0 "usage errors wrote nothing"

echo "== set-boost-hold: boost off for 2 minutes (2 s), then back"
fresh; out=$(tn set-boost --boost off --for 2 --yes); rc=$?
is "$rc" 0 "exit 0"
has "Holding these values" "the hold line"; has "Ctrl+C" "  ... and how to end it"
is "$(rd boost)" 1 "boost is back on afterwards"
b0=$(grep -n 'cpufreq/boost	0' "$LOG" | head -1 | cut -d: -f1); b1=$(grep -n 'cpufreq/boost	1' "$LOG" | tail -1 | cut -d: -f1)
[ -n "$b0" ] && [ -n "$b1" ] && [ "$b0" -lt "$b1" ] && ok "the log: boost 0, then 1" || bad "the log order: $(grep cpufreq/boost "$LOG")"
has "start values" "the end prints the values again"

echo "== hold-cap: without --for the first line names the 1440-minute cap"
fresh; hold "$TMP/h1" set-boost --boost off --yes
head -3 "$TMP/h1" | grep -q "1440" && ok "a line near the top names 1440 minutes" || bad "no cap line: $(cat "$TMP/h1")"
echo "== hold-sigterm: SIGTERM is the normal end: exit 0, start values back"
kill -TERM $P; wait $P; rc=$?; P=
is "$rc" 0 "SIGTERM -> 0"
is "$(rd boost)" 1 "boost back on"
echo "== SIGINT too"
fresh; hold "$TMP/h1b" set-boost --boost off --yes
kill -INT $P; wait $P; rc=$?; P=
is "$rc" 0 "SIGINT -> 0 (not 130)"; is "$(rd boost)" 1 "boost back on"
echo "== SIGHUP (not ignored) too"
fresh; hold "$TMP/h1c" set-boost --boost off --yes
kill -HUP $P; wait $P; rc=$?; P=
is "$rc" 0 "SIGHUP -> 0"; is "$(rd boost)" 1 "boost back on"

echo "== hold-sigkill: the service returns by itself within the heartbeat timeout"
fresh; hold "$TMP/h2" set-boost --boost off --yes
is "$(rd boost)" 0 "boost is off while held"
kill -9 $P; wait $P 2>/dev/null; P=
for i in $(seq 1 50); do [ "$(rd boost)" = 1 ] && break; sleep 0.2; done
is "$(rd boost)" 1 "SIGKILL: the service put boost back (no heartbeat)"

echo "== hold-sigstop (M17): a stopped command stops heartbeating; the service returns; SIGCONT shows it"
fresh; hold "$TMP/h3" set-boost --boost off --yes
kill -STOP $P
for i in $(seq 1 50); do [ "$(rd boost)" = 1 ] && break; sleep 0.2; done
is "$(rd boost)" 1 "SIGSTOP: the service put boost back"
kill -CONT $P; wait $P; rc=$?; P=
is "$rc" 3 "after SIGCONT: exit 3 (the service ended the hold; the start values are back)"
grep -q "the service put the start values back" "$TMP/h3" && ok "  ... and says the service put the start values back" || bad "  ... no such line: $(cat "$TMP/h3")"
grep -q "ended early" "$TMP/h3" && ok "  ... and says the hold ended early" || bad "  ... no 'ended early': $(cat "$TMP/h3")"
grep -q "Done: the start values are back" "$TMP/h3" && bad "  ... it must not print a plain Done" || ok "  ... no plain Done line"

echo "== nohup: a signal started ignored stays ignored"
fresh
( trap '' HUP; exec "$DFLSIG" INT,TERM "$BIN" cpu-tune set-boost --boost off --yes </dev/null >"$TMP/h4" 2>&1 ) &
P=$!
waitfor "$TMP/h4" "Holding these values" 15 || bad "no hold: $(cat "$TMP/h4")"
kill -HUP $P; sleep 1.5
kill -0 $P 2>/dev/null && is "$(rd boost)" 0 "SIGHUP while started with SIGHUP ignored: still held" || bad "the hold did not survive SIGHUP: $(cat "$TMP/h4")"
kill -TERM $P; wait $P; rc=$?; P=
is "$rc" 0 "  ... SIGTERM ends it, exit 0"; is "$(rd boost)" 1 "  ... boost back"

echo "== lock-held (M4) and co-search-refused (M4)"
fresh; hold "$TMP/h5" set-boost --boost off --yes
want 1 "another SRS window or command holds a live CPU session" -- set-boost --boost off --yes --for 1
is "$(grep -c 'cpufreq/boost	0' "$LOG")" 1 "the second command wrote nothing"
out=$(timeout 60 "$BIN" co-search --yes --cores 1 </dev/null 2>&1); rc=$?
grep -qi "live CPU setting session" <<<"$out" && [ "$rc" != 0 ] && ok "co-search during a hold: refused, naming a live CPU setting session ($rc)" || bad "co-search during a hold: $rc $out"
is "$(sets)" 0 "  ... no CO write from it"
kill -TERM $P; wait $P; P=
is "$(rd boost)" 1 "the hold ended cleanly"

echo "== bench-ask (M4): bench.lock held by another process"
fresh; sleep 60 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
want 2 "Crypto Benchmark" -- set-boost --boost off --for 1
is "$(cfw)" 0 "no write without YES"
out=$(tn set-boost --boost off --for 1 --yes); rc=$?
[ $rc = 0 ] && has "Crypto Benchmark" "--yes: it runs (and still names it)" || bad "bench-ask --yes: $rc $out"
kill -9 $K; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== set-boost-epp-locked: the performance governor locks EPP"
CFARGS=(governor=performance epp=performance); fresh
want 1 "governor" -- set-boost --epp power --yes --for 1
CFARGS=(governor=powersave epp=balance_performance)

echo "== set-co-positive: SRS never sets a CO above 0"
fresh; want 1 "SRS never sets a CO above 0" -- set-co 3=5 --yes --for 1
is "$(sets)" 0 "no CO write"

echo "== set-co-order: toward 0 first"
fresh; out=$(tn set-co 0=-5,1=-20 --for 1 --yes); rc=$?
is "$rc" 0 "exit 0"
first=$(grep 'set core-mask' "$LOG" | head -1)
grep -q 'core-mask 0x00000000 co -5' <<<"$first" && ok "the first write is Core 0 (-10 -> -5, toward 0)" || bad "first write: $first: $(grep 'set core-mask' "$LOG")"
grep -q 'core-mask 0x00100000 co -20' "$LOG" && ok "Core 1 -20 was written" || bad "no Core 1 -20 write"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "every core back at -10 afterwards"
has "read back" "the read-back is printed"

echo "== pstate-tool-noninteractive: --yes never passes a program warning"
fresh; mkdir -p "$R/proc/101"; printf 'power-profiles-\n' >"$R/proc/101/comm"; printf '/usr/lib/power-profiles-daemon\0' >"$R/proc/101/cmdline"
want 2 "power-profiles-daemon" -- set-boost --boost off --for 1 --yes
is "$(cfw)" 0 "nothing written"
out=$(tn set-boost --boost off --for 1 --yes --ignore-pstate-tool); rc=$?
is "$rc" 0 "with --ignore-pstate-tool it runs"
has "carried on with power-profiles-daemon running" "the report says so"
rm -rf "$R/proc/101"
echo "== an SMU program: --yes never passes it either; the flag answers exactly the question shown"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
want 2 "ZenTune" -- set-co 1=-8 --for 1 --yes
is "$(sets)" 0 "nothing written"
out=$(tn set-co 1=-8 --for 1 --yes --ignore-smu-tool); rc=$?
is "$rc" 0 "with --ignore-smu-tool it runs"; has "carried on with ZenTune running" "the report says so"
rm -rf "$R/proc/4242"
fresh; out=$(tn set-boost --boost off --for 1 --yes --ignore-smu-tool --ignore-pstate-tool); rc=$?
is "$rc" 0 "the flags with no program running: nothing carried on, exit 0"; hasnt "carried on" "no 'carried on' text"

echo "== load-running: a Memory Test holds memtest.lock"
fresh
python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d memtest\n" % os.getpid()); f.flush()
fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/memtest.lock" "$TMP/lock.ready" & K=$!
for _ in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
want 1 "change CPU settings between tests" -- set-boost --boost off --yes --for 1
has "Memory Test" "  ... the load is named"
is "$(cfw)" 0 "no write"
kill $K; wait $K 2>/dev/null; K=; rm -f "$XDG_STATE_HOME/srs/memtest.lock" "$TMP/lock.ready"

echo "== quiet-wait (M15): a machine check 3 s before the command started"
fresh
python3 -I - 3 "$HERE/fixtures/mce-amd-zen4-decode.txt" >"$KK" <<'PY'
import sys
age = float(sys.argv[1]); t = int((1000 - age) * 1e6)
lines = [l.rstrip("\n") for l in open(sys.argv[2]) if not l.startswith("#")][:8]
for i, l in enumerate(lines):
    print("6,%d,%d,-;%s" % (i + 1, t, l))
PY
t0=$(date +%s.%N); out=$(tn set-boost --boost off --for 1 --yes); rc=$?; t1=$(date +%s.%N)
is "$rc" 0 "exit 0"; has "waits" "the output says SRS waits"; has "machine-check" "  ... naming the machine-check error"
python3 -I -c 'import sys; sys.exit(0 if float(sys.argv[2]) - float(sys.argv[1]) >= 1.0 else 1)' "$t0" "$t1" && ok "the command waited before it changed anything" || bad "no wait ($t0 $t1)"
wl=$(grep -n -i "waits" <<<"$out" | head -1 | cut -d: -f1); hl=$(grep -n "Holding these values" <<<"$out" | head -1 | cut -d: -f1)
[ -n "$wl" ] && [ -n "$hl" ] && [ "$wl" -lt "$hl" ] && ok "  ... the wait line comes before the hold" || bad "  ... order: $out"
: >"$KK"
echo "== quiet unknown: the kernel log cannot be watched: warned, never counted as quiet"
fresh
out=$(env -u SRS_TEST_CPUTUNE_KMSG -u SRS_TEST_CPUTUNE_KMSG_KEPT timeout 60 "$BIN" cpu-tune set-boost --boost off --for 1 --yes </dev/null 2>&1); rc=$?
is "$rc" 2 "no terminal: exit 2 (the user decides, never answered by --yes)"; has "unknown" "  ... the warning says unknown"
is "$(cfw)" 0 "  ... nothing written"

echo "== crash-ack: an earlier boot's session is shown and acknowledged"
fresh; hold "$TMP/h6" set-boost --boost off --yes
kill -9 $P; wait $P 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004242\n' >"$R/proc/sys/kernel/random/boot_id"; fakeco_all -10; cpufreq
svc
want 2 "earlier" -- set-boost --boost off --for 1 --yes
is "$(cfw)" 0 "  ... nothing written"
hasnt "Core -1" "(final review M-1) a boost-only crash: the warning never says \"Core -1\""
hasnt "at CO -1" "  ... nor \"CO -1\""
has "boost off" "  ... it names what was set (boost off)"
out=$(tn status); has "An earlier boot's session was not ended" "  ... status says so too"; hasnt "Core -1" "  ... without \"Core -1\""
out=$(tn set-boost --boost off --for 1 --yes --ack-crash); rc=$?
is "$rc" 0 "with --ack-crash it runs"

echo "== not-reset: the CPU still holds the last session's boost values (a restart that kept them)"
fresh; hold "$TMP/h7" set-boost --boost off --yes
kill -9 $P; wait $P 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004243\n' >"$R/proc/sys/kernel/random/boot_id"; fakeco_all -10
svc
out=$(tn set-boost --boost off --for 1 --yes --ack-crash); rc=$?
is "$rc" 2 "without a flag: exit 2 (a question the user answers)"; has "--accept-current-boost" "  ... and the words name the flag for the BOOST question"
out=$(tn set-boost --boost off --for 1 --yes --ack-crash --accept-current-co); rc=$?
is "$rc" 2 "--accept-current-co answers only the CO question: the boost question stays open (exit 2)"
out=$(tn set-boost --boost off --for 1 --yes --ack-crash --accept-current-boost); rc=$?
is "$rc" 0 "with --accept-current-boost: it runs"

echo "== profile-cycle: save from now, show, compare, apply, delete"
fresh
out=$(tn profile save p1 --from now); rc=$?
is "$rc" 0 "save from now: exit 0"; [ -f "$PROFDIR/p1.srscpu" ] && ok "  ... the file is there" || bad "no profile file: $out"
out=$(tn profile list); has "p1" "list shows it"
out=$(tn profile show p1); has "[Curve Optimizer]" "show prints the file"
fresh; fakeco_core 1 -3; svc
out=$(tn profile compare p1); rc=$?
is "$rc" 0 "compare: exit 0"; has "Profile" "compare: Profile column"; has "BIOS" "compare: BIOS column"; has "Now" "compare: Now column"
is "$(sets)" 0 "compare wrote nothing"
out=$(tn profile apply p1 --for 1 --yes); rc=$?
is "$rc" 0 "apply --for 1: exit 0"
grep -q 'core-mask 0x00100000 co -10' "$LOG" && ok "  ... Core 1 was set back to -10 (a CO step)" || bad "  ... no Core 1 CO step: $out"
is "$(cos)" "-10 -3 -10 -10 -10 -10 -10 -10" "  ... the hold ended and the start values (Core 1 -3) are back"
out=$(tn profile rename p1 p2); rc=$?; is "$rc" 0 "rename: exit 0"
out=$(tn profile delete p2); rc=$?; is "$rc" 0 "delete: exit 0"
out=$(tn profile list); hasnt "p2" "  ... gone"
echo "== profile-other-cpu"
fresh; tn profile save p3 --from now >/dev/null
sed -i 's/^cpu = .*/cpu = AMD Ryzen 9 7950X 16-Core Processor/' "$PROFDIR/p3.srscpu"
want 1 "made on another CPU" -- profile apply p3 --for 1 --yes
is "$(cfw)" 0 "no write"; is "$(sets)" 0 "no CO write"
echo "== (Task 12) a limit step in a profile when the session has no limits part (no PM table): exit 2, nothing sent"
fresh; tn profile save p4 --from now >/dev/null
printf '[Limits]\nppt_w = 100\n' >>"$PROFDIR/p4.srscpu"
out=$(tn profile apply p4 --for 1 --yes); rc=$?
is "$rc" 2 "exit 2"; has "limits are not available in this session" "  ... in plain words"
is "$(sets)" 0 "no CO write"; is "$(cfw)" 0 "no cpufreq write"

echo "== check-write-co: one step toward 0 and back"
fresh; out=$(tn check-write co 1 --yes); rc=$?
is "$rc" 0 "exit 0"; is "$(sets)" 2 "exactly 2 CO sets"
grep -q 'core-mask 0x00100000 co -9' "$LOG" && grep -q 'core-mask 0x00100000 co -10' "$LOG" && ok "Core 1: -10 -> -9 -> -10" || bad "the sets: $(grep 'set core-mask' "$LOG")"
has "0xFFFFFFF7" "the raw word of the moved core is printed"
is "$(cos)" "-10 -10 -10 -10 -10 -10 -10 -10" "every core reads -10 afterwards"
fresh; fakeco_core 2 0; svc
want 2 "toward 0" -- check-write co 2 --yes
is "$(sets)" 0 "a core at 0 has no step toward 0: nothing written"

echo "== check-write-boost (M12): boost off/on, then the max clock - 100, then EPP"
CFARGS=(governor=performance epp=performance); fresh
out=$(tn check-write boost --yes); rc=$?
is "$rc" 0 "exit 0"
bl=$(grep 'cpufreq/boost' "$LOG" | awk -F'\t' '{printf "%s ", $2}')
[[ "$bl" == "0 1 "* ]] && ok "boost 0 then 1 ($bl)" || bad "boost writes: $bl"
is "$(grep -c 'policy0/scaling_max_freq	4953000' "$LOG")" 1 "one write of start - 100 MHz (4953000) to Core 0"
is "$(grep -c 'policy0/scaling_max_freq	5053000' "$LOG")" 1 "one write of the start clock (5053000) to Core 0"
has "governor" "EPP skipped with the reason (the performance governor)"
is "$(grep -c 'energy_performance_preference' "$LOG")" 0 "no EPP write"
is "$(allmax_ok=$(for p in $(seq 0 15); do rd policy$p/scaling_max_freq; done | sort -u | tr '\n' ' '); echo "$allmax_ok")" "5053000 " "every clock is back at 5053000"
CFARGS=(governor=powersave epp=balance_performance); fresh
out=$(tn check-write boost --core 3 --yes); rc=$?
is "$rc" 0 "powersave governor, --core 3: exit 0"
is "$(grep -c 'policy3/scaling_max_freq	4953000' "$LOG")" 1 "Core 3 got start - 100"
grep -q 'energy_performance_preference' "$LOG" && ok "an EPP change was made" || bad "no EPP write: $out"
is "$(rd policy5/energy_performance_preference)" balance_performance "EPP is back"
is "$(rd boost)" 1 "boost is back"

echo "== safety-stop-exit: sysfs-max-off-by-mhz-once"
fresh FAKE_SYSFS_FAULT=sysfs-max-off-by-mhz-once
out=$(tn set-boost --max-mhz 4000 --core 1 --for 1 --yes); rc=$?
is "$rc" 3 "exit 3"; has "start values are back" "the output says the start values are back"
is "$(rd policy1/scaling_max_freq)" 5053000 "the highest clock is back"
echo "== return-fails-exit: a failing return"
fresh FAKE_SYSFS_FAULT=sysfs-eio-unchanged-after-1 SRS_BURNERD_TEST_CPU_RETRY_MS=500
out=$(tn set-boost --boost off --for 1 --yes); rc=$?
is "$rc" 3 "exit 3 (final review R-1: one code, as co-search, for start values not confirmed back)"; has "restart the PC" "the output says restart the PC"; has "NOT confirmed back" "  ... and says NOT confirmed back (the words tell it from a safety stop)"
echo "== a command that was refused or ended clean has no 4"
fresh; out=$(tn set-boost --boost off --for 1 --yes); is "$?" 0 "clean run: 0"

echo "== read-only-cpu: two CCDs"
fresh; for i in 4 5 6 7 12 13 14 15; do echo 1 >"$R/sys/devices/system/cpu/cpu$i/cache/index3/id"; done
svc
want 2 "core numbering" -- set-co 0=-5 --yes --for 1
is "$(sets)" 0 "no write"
want 2 "core numbering" -- check-write co 1 --yes


echo "== C-1: a program that appears AFTER the first answer gets its own warning (never one standing answer)"
fresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
( timeout 40 bash -c 'until grep -q "set core-mask" "$0"; do sleep 0.05; done; mkdir -p "$1/proc/4343"; printf "ryzenadj\n" >"$1/proc/4343/comm"; printf "/usr/bin/ryzenadj\0" >"$1/proc/4343/cmdline"' "$LOG" "$R" ) & W=$!
out=$(SRS_TEST_CPUTUNE_STEP_MS=1500 tn set-co 0=-5,1=-8 --for 1 --yes --ignore-smu-tool); rc=$?
wait $W 2>/dev/null
has "RyzenAdj" "the second program's own warning was shown (it names RyzenAdj)"
has "carried on with" "the report names what was carried on"
rm -rf "$R/proc/4242" "$R/proc/4343"
echo "== C-1 (kernel-power): a program that appears after the pre-scan answer gets its own warning"
CFARGS=(governor=performance epp=performance); fresh
mkdir -p "$R/proc/101"; printf 'power-profiles-\n' >"$R/proc/101/comm"; printf '/usr/lib/power-profiles-daemon\0' >"$R/proc/101/cmdline"
( SRS_TEST_CPUTUNE_STEP_MS=1500 timeout 60 "$BIN" cpu-tune check-write boost --yes --ignore-pstate-tool </dev/null >"$TMP/c1" 2>&1 ) & W=$!
waitfor "$TMP/c1" "Session begun" 15 || bad "no session: $(cat "$TMP/c1")"
mkdir -p "$R/proc/102"; printf 'tuned\n' >"$R/proc/102/comm"; printf '/usr/sbin/tuned\0' >"$R/proc/102/cmdline"
wait $W 2>/dev/null
grep -q "WARNING.*tuned" "$TMP/c1" && ok "the second kernel-power program's own warning was shown (names tuned)" || bad "no warning for tuned: $(cat "$TMP/c1")"
rm -rf "$R/proc/101" "$R/proc/102"
CFARGS=(governor=powersave epp=balance_performance)

echo "== I-1: check-write boost never turns boost ON; EPP never moves toward performance; read-back lines name the chosen core"
CFARGS=(governor=performance epp=performance boost=0); fresh
out=$(tn check-write boost --yes); rc=$?
is "$rc" 0 "boost off at start: exit 0"; is "$(bwrites)" 0 "no boost write (turning boost on is not the safe direction)"
has "skipped" "the skipped step says so"; is "$(cfw)" 0 "nothing written at all (max clock and EPP skipped too)"
CFARGS=(governor=powersave epp=balance_power); fresh
out=$(tn check-write boost --yes); rc=$?
is "$rc" 0 "EPP balance_power start: exit 0"
fe=$(grep 'energy_performance_preference' "$LOG" | head -1 | awk -F'\t' '{print $2}')
is "$fe" power "the EPP step goes toward power (never to balance_performance)"
CFARGS=(governor=powersave epp=power); fresh
out=$(tn check-write boost --yes); rc=$?
is "$rc" 0 "EPP power start: exit 0"; is "$(grep -c 'energy_performance_preference' "$LOG")" 0 "no EPP write (nothing further toward power)"
has "EPP is not tried" "  ... with the reason"
CFARGS=(governor=powersave epp=balance_performance); fresh
out=$(tn check-write boost --core 3 --yes); has "Core 3 highest clock" "the read-back lines name Core 3"

echo "== I-2: profile apply refuses for a locked EPP only when an EPP step is planned"
CFARGS=(governor=performance epp=performance); fresh
tn profile save p5 --from now >/dev/null
fakeco_core 1 -3; svc
out=$(tn profile apply p5 --for 1 --yes); rc=$?
is "$rc" 0 "the profile holds the same EPP, only a CO differs: apply runs (exit 0)"
grep -q 'core-mask 0x00100000 co -10' "$LOG" && ok "  ... the CO step was applied" || bad "  ... no CO step: $out"
CFARGS=(governor=powersave epp=balance_performance)

echo "== I-3: profile save --from start goes through the same flags and questions"
fresh; fakeco_core 1 -3; svc
want 2 "YES" -- profile save s1 --from start
[ ! -f "$PROFDIR/s1.srscpu" ] && ok "nothing saved without YES" || bad "saved without YES"
out=$(tn profile save s1 --from start --yes); rc=$?
is "$rc" 0 "--yes: exit 0"; grep -q -- "-3" "$PROFDIR/s1.srscpu" 2>/dev/null && ok "the file holds the session's start values (Core 1 -3)" || bad "no start values in the file: $out"
is "$(sets)" 0 "no CO write"; is "$(cfw)" 0 "no cpufreq write"
out=$(tn profile save s2 --from start --yes); is "$?" 0 "a second one runs: the lock was released"
sleep 60 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
want 2 "Crypto Benchmark" -- profile save s3 --from start
out=$(tn profile save s3 --from start --yes); is "$?" 0 "--yes answers the benchmark question like everywhere else"
kill -9 $K; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
want 2 "ZenTune" -- profile save s4 --from start --yes
out=$(tn profile save s4 --from start --yes --ignore-smu-tool); is "$?" 0 "--ignore-smu-tool is honoured"
rm -rf "$R/proc/4242"

echo "== I-4: --no-mce-watch-ok answers only the unknown machine-check watch"
fresh
out=$(env -u SRS_TEST_CPUTUNE_KMSG -u SRS_TEST_CPUTUNE_KMSG_KEPT timeout 60 "$BIN" cpu-tune set-boost --boost off --for 1 --yes </dev/null 2>&1); rc=$?
is "$rc" 2 "without the flag: exit 2"; has "--no-mce-watch-ok" "  ... the refusal names the flag"
out=$(env -u SRS_TEST_CPUTUNE_KMSG -u SRS_TEST_CPUTUNE_KMSG_KEPT timeout 60 "$BIN" cpu-tune set-boost --boost off --for 1 --yes --no-mce-watch-ok </dev/null 2>&1); rc=$?
is "$rc" 0 "with the flag: it runs"; has "an unwatched kernel log" "  ... and the report says so"
fresh
printf 'Type YES\tYES\nType CARRY ON\tCARRY ON\n' >"$TMP/ans"
out=$(pty "$TMP/ans" /usr/bin/env -u SRS_TEST_CPUTUNE_KMSG -u SRS_TEST_CPUTUNE_KMSG_KEPT "$BIN" cpu-tune set-boost --boost off --for 1); has "EXIT 0" "a terminal: YES then CARRY ON typed: it runs"

echo "== I-5 / M-1: both pending questions need both answers; a declined question is exit 2"
fresh; cpufreq boost=0; fakeco_core 1 -20
out=$(tn profile save p6 --from now); is "$?" 0 "(setup) a profile with CO -20 on Core 1 and boost off"
fresh; hold "$TMP/h8" profile apply p6 --yes
kill -9 $P; wait $P 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004244\n' >"$R/proc/sys/kernel/random/boot_id"
svc   # a restart that kept the PC's values (CO and boost): both records are pending
out=$(tn set-co 2=-9 --for 1 --yes --ack-crash); rc=$?
is "$rc" 2 "the CO question unanswered: exit 2 (not 1)"
out=$(tn set-co 2=-9 --for 1 --yes --ack-crash --accept-current-co); rc=$?
is "$rc" 2 "only --accept-current-co: the boost answer is still missing (exit 2)"; has "boost" "  ... its text is shown"
is "$(sets)" 0 "  ... nothing written"
out=$(tn set-co 2=-9 --for 1 --yes --ack-crash --accept-current-co --accept-current-boost); rc=$?
is "$rc" 0 "both flags: it runs"; has "kept the CPU's present values as the start values" "  ... and the report says so"

echo "== M-12: a safety stop whose return then fails: still one code 3, and the words say NOT confirmed back"
fresh FAKE_SYSFS_FAULT=sysfs-max-off-by-mhz-once,sysfs-eio-unchanged-after-1 SRS_BURNERD_TEST_CPU_RETRY_MS=500
out=$(tn set-boost --max-mhz 4000 --core 1 --for 1 --yes); rc=$?
is "$rc" 3 "exit 3"; has "NOT confirmed back" "  ... the words say the start values are not confirmed back, not just a safety stop"

# ======================================================================================================== chain D Task 12: the PBO limits
# The made-up PM table (C's indexes: PPT 2, TDC 8, EDC 61, Tctl 10), rewritten by tests/fake_hw_d.c when the made-up SMU stores a limit.
# Only these cases have one (limfresh), so the begins above read no limits. The limiter's second is shortened for the service and the command.
PMT=$SMU/pm_table
export SRS_TEST_CPUSEE_PM_MIN_MS=0
pmtab() {   # pmtab PPT TDC EDC TCTL [VERSION]
    python3 -I - "$PMT" "$SMU/pm_table_version" "$1" "$2" "$3" "$4" "${5:-0x540104}" <<'EOF'
import struct, sys
t = [0.0] * 426
t[3], t[11], t[271], t[275] = 45.0, 52.0, 1.10, 1.10
# a value "w0x447A0001" is the float of that raw 32-bit word (the BIOS "Motherboard" 1000 W / 1000 A is 0x447A0001 = 1000.00006, release fix)
t[2], t[8], t[61], t[10] = (struct.unpack("<f", struct.pack("<I", int(x[1:], 16)))[0] if x.startswith("w0x") else float(x) for x in sys.argv[3:7])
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
limfresh() { fresh SRS_TEST_CPUSEE_PM_MIN_MS=0 "$@"; pmtab 88 75 150 89; }
S88="88 75 150 89"

echo "== (Task 12) status shows the limits: start / now / highest / lowest, and the Tctl rule"
limfresh
out=$(tn status); rc=$?
is "$rc" 0 "status: exit 0"
has "PPT 88 W, TDC 75 A, EDC 150 A, Tctl 89 C" "status: the limits now (the user's own read of the PM table)"
has "highest PPT 1000 W" "status: the administrator's highest values"; has "lowest PPT 40 W" "status: the lowest values"
has "Tctl: only lower than its start value" "status: the Tctl rule"; has "Fmax, PBO scalar: not read" "status: Fmax / PBO scalar not read"
out=$(tn status --json)
python3 -I -c 'import json,sys; d=json.loads(sys.stdin.read()); L=d["cpu"]["limits"]; assert L["now"] == {"ppt":88,"tdc":75,"edc":150,"tctl":89}; assert d["write"]["limits"]["ok"] is True; assert L["tjmax"] is None and L["tctl_rule"] == "only lower than its start value"' <<<"$out" \
    && ok "status --json: cpu.limits (now, tjmax null, the Tctl rule) and write.limits" || bad "status --json limits: $out"
is "$(lsets)" 0 "status: no limit write"

echo "== (Task 12) set-limits-hold: PPT 120 for 2 minutes (2 s), then back"
limfresh; out=$(tn set-limits --ppt 120 --for 2 --yes --allow-raise); rc=$?
is "$rc" 0 "exit 0"
has "Holding these values" "the hold line"; has "PPT 120 W" "the change is printed"; has "read back" "  ... with its read-back"
has "Tctl only lower than its start value" "the bounds that apply are printed (Tctl only lower)"
is "$(lsetl | tr '\n' ' ')" "ppt 120 ppt 88 " "the made-up SMU: PPT 120, then PPT 88 (the return)"
is "$(alllim)" "$S88" "every limit at its start value afterwards"
has "Limits: PPT 88 W, TDC 75 A, EDC 150 A, Tctl 89 C" "the end prints the limits again"
hasnt "MISMATCH" "no mismatch"

echo "== (release ruling 2026-12-10) raise-warning: a limit ABOVE its start value is warned about first (allowed: the user decides); lowering never asks"
limfresh; out=$(tn set-limits --ppt 120 --for 1 --yes); rc=$?
is "$rc" 2 "PPT 88 -> 120 without --allow-raise and no terminal: exit 2"
has "raises a limit ABOVE its start value" "  ... the warning"; has "PPT from 88 W (its start value) to 120 W" "  ... naming the start value and the new one"
has "--allow-raise" "  ... and the flag"; hasnt "Holding these values" "  ... no hold"
is "$(lsets)" 0 "  ... no limit written"; is "$(alllim)" "$S88" "  ... every limit at its start value"
out=$(tn set-limits --ppt 120 --tdc 70 --for 1 --yes --allow-raise); rc=$?
is "$rc" 0 "with --allow-raise: it runs"; has "PPT from 88 W (its start value) to 120 W" "  ... the warning is still shown"; hasnt "TDC from" "  ... it names only the raised limit (TDC 70 is a lowering)"
is "$(lsetl | head -2 | tr '\n' ' ')" "ppt 120 tdc 70 " "  ... PPT 120 and TDC 70 written"
: >"$LOG"; out=$(tn set-limits --ppt 80 --tdc 70 --edc 140 --tctl 85 --for 1 --yes); rc=$?
is "$rc" 0 "lowering all four: no question, exit 0"; hasnt "ABOVE its start value" "  ... and no warning"
printf 'Type YES\tYES\nType CARRY ON to raise it\tCARRY ON\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --edc 160 --for 1)
has "EXIT 0" "a terminal: CARRY ON typed to the raise question: exit 0"; has "EDC from 150 A (its start value) to 160 A" "  ... the question named EDC 150 -> 160"
is "$(lsetl | head -1)" "edc 160" "  ... EDC 160 written after the answer"
printf 'Type YES\tYES\nType CARRY ON to raise it\tno\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --edc 160 --for 1)
has "EXIT 2" "a terminal: the raise question declined: exit 2"; has "was not sent" "  ... said"; is "$(lsets)" 0 "  ... no limit written"
tn profile save pr --from now >/dev/null
sed -i -e 's/^ppt_w = .*/ppt_w = 120/' -e 's/^tdc_a = .*/tdc_a = 80/' "$PROFDIR/pr.srscpu"
: >"$LOG"; out=$(tn profile apply pr --for 1 --yes); rc=$?
is "$rc" 2 "a profile raising PPT and TDC without --allow-raise: exit 2"; has "PPT from 88 W (its start value) to 120 W, TDC from 75 A (its start value) to 80 A" "  ... ONE warning naming both"
has "Nothing was sent" "  ... nothing sent"; is "$(lsets)" 0 "  ... no limit written"; is "$(sets)" 0 "  ... no CO written either (asked before the first step)"
: >"$LOG"; out=$(tn profile apply pr --for 1 --yes --allow-raise); rc=$?
is "$rc" 0 "the same profile with --allow-raise: exit 0"; is "$(grep -c 'raises a limit ABOVE' <<<"$out")" 1 "  ... the warning once, not once per step"
is "$(lsetl | head -2 | tr '\n' ' ')" "ppt 120 tdc 80 " "  ... PPT 120 and TDC 80 written"
is "$(alllim)" "$S88" "  ... and all back at the end"

echo "== (Task 12) cooler-raise (R-11): CoolerControl running, PPT raised above its start value"
limfresh; mkdir -p "$R/proc/102"; printf 'coolercontrold\n' >"$R/proc/102/comm"; printf '/usr/bin/coolercontrold\0' >"$R/proc/102/cmdline"
out=$(tn set-limits --ppt 120 --for 1 --yes --allow-raise); rc=$?
is "$rc" 2 "without --ignore-cooler and no terminal: exit 2"
has "CoolerControl controls your CPU fans. Higher limits make more heat; check that its CPU fan curve follows the CPU temperature." "  ... the warning, in the brief's words"
has "--ignore-cooler" "  ... and it names the flag"
is "$(lsets)" 0 "  ... no limit written"; is "$(alllim)" "$S88" "  ... every limit at its start value"
out=$(tn set-limits --ppt 120 --for 1 --yes --ignore-cooler --allow-raise); rc=$?
is "$rc" 0 "with --ignore-cooler: it runs"; has "carried on with" "  ... the report says what was carried on with"
: >"$LOG"; out=$(tn set-limits --ppt 80 --for 1 --yes); rc=$?
is "$rc" 0 "lowering PPT needs nothing: exit 0"; hasnt "CoolerControl controls" "  ... and no CoolerControl warning"
is "$(lsetl | head -1)" "ppt 80" "  ... PPT 80 was written"
rm -rf "$R/proc/102"
limfresh; mkdir -p "$R/etc/systemd/system/multi-user.target.wants"; ln -s /usr/lib/systemd/system/coolercontrold.service "$R/etc/systemd/system/multi-user.target.wants/coolercontrold.service"
want 2 "CoolerControl controls your CPU fans" -- set-limits --tdc 80 --for 1 --yes --allow-raise
is "$(lsets)" 0 "CoolerControl only enabled at boot: asked too, nothing written"
rm -rf "$R/etc/systemd/system/multi-user.target.wants"

echo "== (Task 12) check-write-limits (M12): each limit one small step DOWN, one at a time, all four read after each, 2 s idle, all back"
limfresh; out=$(tn check-write limits --yes); rc=$?
is "$rc" 0 "exit 0"
is "$(lsetl | head -4 | tr '\n' ' ')" "ppt 78 tdc 70 edc 145 tctl 88 " "4 lowering sets, one at a time: PPT -10 W, TDC -5 A, EDC -5 A, Tctl -1 C"
is "$(lsetl | tail -n +5 | tr '\n' ' ')" "ppt 88 tdc 75 edc 150 tctl 89 " "then 4 returns, back to the start values"
is "$(lsets)" 8 "exactly 8 limit writes"
is "$(grep -c 'Read back (all four)' <<<"$out")" 5 "all four limits read back after each of the 4 steps and after the way back"
has "Read back (all four): PPT 78 W, TDC 75 A, EDC 150 A, Tctl 89 C" "  ... after the PPT step"
has "Read back (all four): PPT 78 W, TDC 70 A, EDC 145 A, Tctl 88 C" "  ... after the Tctl step"
has "Raw answer" "the raw words are printed"; has "Waiting 2 s" "the 2 s idle"
has "PPT 78.000 W (0x429C0000)" "(I-5) the raw PM table words after each step: not rounded, with the float's 32-bit word"
is "$(grep -c 'Raw PM table limits' <<<"$out")" 5 "(I-5) the raw PM table limits after each of the 4 steps and after the way back"
has '{"ok":true,"result":{"limits":{"ppt":78' "(I-5) the service's whole answer, as it came"
is "$(alllim)" "$S88" "every limit at its start value afterwards"
limfresh; pmtab 45 75 150 89
out=$(tn check-write limits --yes); rc=$?
is "$rc" 0 "PPT 45 W at the start (10 W above its lowest, 40 W): exit 0"
has "PPT is not tried" "  ... PPT is skipped with the reason (below its lowest)"
is "$(lsetl | head -3 | tr '\n' ' ')" "tdc 70 edc 145 tctl 88 " "  ... the other three are lowered"
is "$(alllim)" "45 75 150 89" "  ... and all back"
limfresh; pmtab 45 32 42 60
out=$(tn check-write limits --yes); rc=$?
is "$rc" 2 "(M1) every limit at or near its lowest value: nothing checked, exit 2 (not a pass)"; has "nothing was checked" "  ... said in words"
is "$(lsets)" 0 "  ... no limit written"
limfresh FAKE_SYSFS_FAULT=smu-lim-ignore
out=$(tn check-write limits --yes); rc=$?
is "$rc" 3 "(I-5) a step that fails (the made-up SMU ignores it): exit 3"
has "Raw PM table limits (not rounded" "  ... the raw PM table words are printed after the failure"
has '"code":"readback-mismatch"' "  ... and the service's whole answer"
is "$(alllim)" "$S88" "  ... every limit at its start value"

echo "== (release fix) BIOS \"Motherboard\" limits: PPT / TDC / EDC start at the raw word 0x447A0001 (1000.00006), Tctl 89 C; default maxima 1000 W / 500 A / 500 A"
MB=w0x447A0001
limfresh; pmtab $MB $MB $MB 89
out=$(tn status); rc=$?
is "$rc" 0 "status: exit 0"
has "Limits now: PPT 1000 W, TDC 1000 A, EDC 1000 A, Tctl 89 C" "status: 0x447A0001 reads as 1000 (in range, not \"not read\")"
has "also up to a session's start value when that is higher" "status: the start-value rule for PPT, TDC, EDC is said"
out=$(tn check-write limits --yes); rc=$?
is "$rc" 0 "check-write limits from 1000 W / 1000 A / 1000 A: exit 0 (lowering from the start is allowed above the 500 A maximum)"
has "PPT 1000 W, TDC 1000 A, EDC 1000 A, Tctl 89 C" "  ... the start values read as 1000"
has "TDC 30 to 1000 A, EDC 40 to 1000 A" "  ... the begin answer's highest TDC / EDC is the start value (1000 A), not the 500 A maximum"
is "$(lsetl | head -4 | tr '\n' ' ')" "ppt 990 tdc 995 edc 995 tctl 88 " "  ... 4 lowering sets, one at a time: PPT -10 W, TDC -5 A, EDC -5 A, Tctl -1 C"
is "$(lsetl | tail -n +5 | tr '\n' ' ')" "ppt 1000 tdc 1000 edc 1000 tctl 89 " "  ... then 4 returns, back to the start values"
hasnt "outside-limits" "  ... no step was refused"
is "$(alllim)" "1000 1000 1000 89" "  ... every limit at its start value afterwards"
limfresh; pmtab $MB $MB $MB 89
out=$(tn set-limits --tdc 700 --for 1 --yes); rc=$?
is "$rc" 0 "set-limits TDC 700 A from a start of 1000 A (above the 500 A maximum, below the start): exit 0"
is "$(lsetl | tr '\n' ' ')" "tdc 700 tdc 1000 " "  ... TDC 700, then the return to 1000"

echo "== (final review I-1) check-write limits: the service gives no answer to the TDC step after PPT worked - never PPT's raw answer under TDC"
cat >"$TMP/dropproxy.py" <<'EOF'
import os, socket, sys, threading
listen, real, drop_nth = sys.argv[1], sys.argv[2], int(sys.argv[3])
cnt = [0]; lock = threading.Lock()
if os.path.exists(listen): os.unlink(listen)
srv = socket.socket(socket.AF_UNIX); srv.bind(listen); srv.listen(8)
def one(c):
    try:
        f = c.makefile("rb"); req = f.readline()
        r = socket.socket(socket.AF_UNIX); r.connect(real); r.sendall(req)
        rf = r.makefile("rb"); ans = rf.readline(); r.close()
        drop = False
        if b"cpu_limits_set" in req:
            with lock:
                cnt[0] += 1; drop = cnt[0] == drop_nth
        if not drop: c.sendall(ans)
    except Exception: pass
    finally: c.close()
while True:
    c, _ = srv.accept(); threading.Thread(target=one, args=(c,), daemon=True).start()
EOF
limfresh
python3 "$TMP/dropproxy.py" "$TMP/run/proxy.sock" "$SOCK" 2 & XP=$!
for _ in $(seq 1 50); do [ -S "$TMP/run/proxy.sock" ] && break; sleep 0.1; done
out=$(SRS_BURNERD_SOCKET="$TMP/run/proxy.sock" tn check-write limits --yes); rc=$?
kill -9 $XP 2>/dev/null; wait $XP 2>/dev/null
[ "$rc" != 0 ] && ok "a step with no answer: not exit 0 (exit $rc)" || bad "exit 0 after a dropped answer: $out"
is "$(grep -c '^Raw answer: {' <<<"$out")" 1 "  ... only ONE raw answer is printed (PPT's, which came)"
has "Raw answer: (no answer)" "  ... the TDC step says there was no answer, not PPT's words"
tdc_at=$(grep -n 'TDC .* -> ' <<<"$out" | head -1 | cut -d: -f1); first_raw=$(grep -n '^Raw answer: {' <<<"$out" | head -1 | cut -d: -f1)
[ -n "$tdc_at" ] && [ -n "$first_raw" ] && [ "$first_raw" -lt "$tdc_at" ] && ok "  ... the one raw answer comes before the TDC step began" || bad "  ... raw answer order: $out"
is "$(alllim)" "$S88" "  ... every limit at its start value afterwards (the session's return)"

echo "== (Task 12) lim-tool-again (M13): a ZenTune carried on with at begin; every limit change asks again"
limfresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
want 2 "can restart the PC at once" -- set-limits --ppt 80 --for 1 --yes
is "$(lsets)" 0 "  ... no limit written"
out=$(tn set-limits --ppt 80 --for 1 --yes --ignore-smu-tool); rc=$?
is "$rc" 0 "with --ignore-smu-tool: it runs"; has "carried on with ZenTune running" "  ... the report says so"
has "Another SMU program is running (ZenTune). A limit change while it runs can restart the PC at once. Stop it first, or carry on?" "  ... the warning before the change, in the brief's words"
: >"$LOG"; d0=$(grep -c 'a limit change while' "$TMP/daemon.log"); out=$(tn check-write limits --yes --ignore-smu-tool); rc=$?
is "$rc" 0 "check-write limits beside ZenTune with the flag: exit 0"
is "$(grep -c 'A limit change while it runs can restart the PC at once. Stop it first, or carry on?' <<<"$out")" 5 "  ... the question came before EVERY limit change (4 steps + the way back)"
is "$(( $(grep -c 'a limit change while' "$TMP/daemon.log") - d0 ))" 5 "  ... and the service asked each time too (5 changes carried on, in its log)"
printf 'Type YES\tYES\nnot started)\tCARRY ON\nType CARRY ON to make this limit change\tCARRY ON\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --ppt 80 --for 1)
has "EXIT 0" "a terminal: YES, CARRY ON at the start, CARRY ON again for the limit change: exit 0"
is "$(grep -c 'Type CARRY ON to make this limit change' <<<"$out")" 1 "  ... the limit change had its own question"
is "$(lsetl | head -1)" "ppt 80" "  ... PPT 80 was written after the answer"
rm -rf "$R/proc/4242"

echo "== (Task 12) profile-limits: a profile with PPT 70 applies in plan order (CO toward 0, limits lowered, CO away)"
limfresh; tn profile save p7 --from now >/dev/null
grep -q '^ppt_w = 88' "$PROFDIR/p7.srscpu" && grep -q '^tctl_c = 89' "$PROFDIR/p7.srscpu" && ok "(fix round 1) profile save --from now writes the limits" || bad "no limits in the saved profile: $(cat "$PROFDIR/p7.srscpu")"
sed -i 's/^ppt_w = .*/ppt_w = 70/' "$PROFDIR/p7.srscpu"
stop; fakeco_core 1 -3; fakeco_core 2 -20; svc SRS_TEST_CPUSEE_PM_MIN_MS=0
out=$(tn profile apply p7 --for 1 --yes); rc=$?
is "$rc" 0 "apply --for 1: exit 0"
l2=$(grep -n 'core-mask 0x00200000 co -10' "$LOG" | head -1 | cut -d: -f1); lp=$(grep -n 'set ppt 70' "$LOG" | head -1 | cut -d: -f1); l1=$(grep -n 'core-mask 0x00100000 co -10' "$LOG" | head -1 | cut -d: -f1)
[ -n "$l2" ] && [ -n "$lp" ] && [ -n "$l1" ] && [ "$l2" -lt "$lp" ] && [ "$lp" -lt "$l1" ] && ok "the log: Core 2 toward 0, then PPT 70, then Core 1 away from 0" || bad "plan order: $l2 $lp $l1: $(grep -E 'core-mask|set ppt' "$LOG")"
hasnt "CoolerControl" "lowering in a profile: no CoolerControl question"
is "$(alllim)" "$S88" "every limit back"; is "$(cos)" "-10 -3 -20 -10 -10 -10 -10 -10" "every CO back"

echo "== (Task 12) lim-safety-exit: the made-up SMU ignores the limit message (smu-lim-ignore)"
limfresh FAKE_SYSFS_FAULT=smu-lim-ignore
out=$(tn set-limits --ppt 80 --for 1 --yes); rc=$?
is "$rc" 3 "exit 3 (a safety stop)"; has "start values are back" "  ... the start values are back"
is "$(alllim)" "$S88" "every limit at its start value"

echo "== (Task 12) limits not available in the session (no PM table): exit 2, never sent"
fresh; out=$(tn set-limits --ppt 80 --for 1 --yes); rc=$?
is "$rc" 2 "exit 2"; has "limits are not available in this session" "  ... in plain words"; has "PM table" "  ... with the service's why"
is "$(lsets)" 0 "no limit written"

echo "== (Task 12) a request cut short: PPT written, TDC refused (state-unwritable): what WAS applied is printed"
limfresh SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=5
out=$(tn set-limits --ppt 120 --tdc 80 --for 1 --yes --allow-raise); rc=$?
is "$rc" 1 "exit 1 (refused)"
has "Applied before it stopped (it goes back with the session's return): PPT 120 W" "the applied limit is printed"
has "Nothing more was sent" "  ... and the service's words"
is "$(lsetl | head -1)" "ppt 120" "  ... PPT 120 was written, TDC was not"
is "$(alllim)" "$S88" "  ... and the return put PPT back"

echo "== (Task 12) cpu-limits-not-reset: the PC kept the last session's limit after a restart (kexec)"
limfresh; hold "$TMP/hl" set-limits --ppt 120 --yes --allow-raise
kill -9 $P; wait $P 2>/dev/null; P=
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
printf '0123abcd-4567-89ab-cdef-000000004245\n' >"$R/proc/sys/kernel/random/boot_id"
svc SRS_TEST_CPUSEE_PM_MIN_MS=0   # PPT still reads 120 (nothing reset it)
is "$(pmv ppt)" 120 "(PPT still reads 120)"
out=$(tn set-limits --ppt 80 --for 1 --yes --ack-crash); rc=$?
is "$rc" 2 "the question unanswered: exit 2"; has "--accept-current-limits" "  ... the words name the flag"; has "PPT reads 120" "  ... and what the service found"
is "$(lsets)" 0 "  ... no limit written"
out=$(tn set-limits --ppt 80 --for 1 --yes --ack-crash --accept-current-co --accept-current-boost); rc=$?
is "$rc" 2 "the CO and boost flags do not answer the limits question (exit 2)"; is "$(lsets)" 0 "  ... and no limit was written"
out=$(tn set-limits --ppt 80 --for 1 --yes --ack-crash --accept-current-limits); rc=$?
is "$rc" 0 "with --accept-current-limits: it runs"; has "kept the CPU's present PBO limits as the start values" "  ... the report says so"
is "$(lsetl | tr '\n' ' ')" "ppt 80 ppt 120 " "  ... PPT 80, then back to 120 (the present value taken as start)"

echo "== (Task 12 fix round 1) profile save --from start and compare carry the limits"
limfresh; out=$(tn profile save ps --from start --yes); rc=$?
is "$rc" 0 "save --from start: exit 0"
grep -q '^ppt_w = 88' "$PROFDIR/ps.srscpu" && grep -q '^edc_a = 150' "$PROFDIR/ps.srscpu" && ok "  ... the session's start limits are in the file" || bad "no limits: $(cat "$PROFDIR/ps.srscpu")"
hold "$TMP/hc" set-limits --ppt 120 --yes --allow-raise
out=$(tn profile compare ps); rc=$?
is "$rc" 0 "compare during a hold: exit 0"
grep -qE '^PPT \(W\) +88 +88 +120' <<<"$out" && ok "  ... PPT: profile 88, BIOS (the open session's start) 88, now 120" || bad "compare: $out"
kill -TERM $P; wait $P; P=
is "$(alllim)" "$S88" "  ... the hold ended, every limit back"

echo "== (Task 12 fix round 1, I-1) a safety stop whose return inside the answer outlasts the old wait still exits 3"
# A profile: Core 1 -12 -> -10 (toward 0, first), then PPT 80 (lowered). The made-up SMU ignores the limit message (a safety stop) and holds every
# CO write 4 s (smu-set-pause-ms), so the stop's own return - Core 1 back to -12 - takes over 4 s INSIDE the cpu_limits_set answer.
limfresh; tn profile save p8 --from now >/dev/null
sed -i 's/^ppt_w = .*/ppt_w = 80/' "$PROFDIR/p8.srscpu"
stop; fakeco_core 1 -12; svc SRS_TEST_CPUSEE_PM_MIN_MS=0 FAKE_SYSFS_FAULT=smu-lim-ignore,smu-set-pause-ms:4000
out=$(SRS_TEST_CPUTUNE_WAIT_PCT=6 tn profile apply p8 --for 1 --yes); rc=$?
is "$rc" 3 "WAIT_PCT=6 (the old one-limit wait, 30 s, would be 1.8 s; the new 119 s is 7.1 s): exit 3, a safety stop - not 1 \"not confirmed\""
has "stopped by the service (a safety stop)" "  ... the limit step was a safety stop"
is "$(alllim)" "$S88" "  ... every limit at its start value"; is "$(cos)" "-10 -12 -10 -10 -10 -10 -10 -10" "  ... Core 1 back at -12"

echo "== (Task 12 fix round 1, I-4) a slow answer to a question in the session keeps the session (the heartbeat goes on)"
limfresh; mkdir -p "$R/proc/102"; printf 'coolercontrold\n' >"$R/proc/102/comm"; printf '/usr/bin/coolercontrold\0' >"$R/proc/102/cmdline"
printf 'Type YES\tYES\nType CARRY ON to raise it\tCARRY ON\nType CARRY ON to raise the limit\tCARRY ON\t5\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --ppt 120 --for 1)
has "EXIT 0" "CoolerControl's question answered after 5 s (the service gives a session up after 3 s here): exit 0"
is "$(lsetl | tr '\n' ' ')" "ppt 120 ppt 88 " "  ... PPT 120 was applied, then put back"
hasnt "session ended while waiting" "  ... the session was never lost"

echo "== (Task 12 fix round 1, I-6) declining a question in the session sends nothing and the session still returns"
printf 'Type YES\tYES\nType CARRY ON to raise it\tCARRY ON\nType CARRY ON to raise the limit\tno\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --ppt 120 --for 1)
has "EXIT 2" "CoolerControl's question declined in a terminal: exit 2"; has "was not sent" "  ... said"
is "$(lsets)" 0 "  ... no limit written"; has "The service confirmed the start values are back" "  ... and the session ended and returned"
hasnt "CoolerControl (a limit raised)" "  ... (M4) and the report does not claim a carry-on with CoolerControl"
rm -rf "$R/proc/102"
limfresh; mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
printf 'Type YES\tYES\nnot started)\tCARRY ON\nType CARRY ON to make this limit change\tno\n' >"$TMP/ans"
: >"$LOG"; out=$(pty "$TMP/ans" "$BIN" cpu-tune set-limits --ppt 80 --for 1)
has "EXIT 2" "the per-change SMU question (M13) declined: exit 2"; has "was not sent" "  ... said"
is "$(lsets)" 0 "  ... no limit written"; has "The service confirmed the start values are back" "  ... and the session ended and returned"
rm -rf "$R/proc/4242"

echo "== (Task 16) the live CPU settings note ends the other loads' reports (a held session, then a tiny made-up benchmark: the real chain)"
limfresh
PR=(prime --limit 100000 --threads 1 --yes)
out=$("$BIN" "${PR[@]}" </dev/null 2>&1); rc=$?
is "$rc" 0 "no session: the benchmark runs"; hasnt "live CPU settings" "  ... and its report has no note"
nolive=$(printf '%s\n' "$out" | wc -l)
tn profile save p16 --from now >/dev/null
sed -i -e 's/^ppt_w = .*/ppt_w = 120/' -e 's/^core3 = .*/core3 = -28/' "$PROFDIR/p16.srscpu"
grep -q '^core3 = -28' "$PROFDIR/p16.srscpu" && ok "a profile with core 3 CO -28 and PPT 120 W" || bad "the profile has no core3 line: $(cat "$PROFDIR/p16.srscpu")"
hold "$TMP/h16" profile apply p16 --for 60 --yes --allow-raise
out=$("$BIN" "${PR[@]}" </dev/null 2>&1); rc=$?
is "$rc" 0 "a held session: the benchmark runs beside it"
has "live CPU settings in effect: core 3 CO -28, PPT 120 W" "  ... its report ends with the note (the service's own words)"
[ "$(printf '%s\n' "$out" | tail -n 1 | grep -c 'live CPU settings in effect')" = 1 ] && ok "  ... as its last line" || bad "  ... the note is not the last line: $(printf '%s\n' "$out" | tail -n 2)"
is "$(printf '%s\n' "$out" | wc -l)" "$((nolive + 1))" "  ... and it is the only line added"
grep -q 'live CPU settings in effect: core 3 CO -28, PPT 120 W' "$XDG_CACHE_HOME/srs/bench-prime.txt" && ok "  ... the saved report file (bench-prime.txt) carries it too" || bad "  ... the saved report: $(tail -n 3 "$XDG_CACHE_HOME/srs/bench-prime.txt")"
kill -TERM $P; wait $P; P=
out=$("$BIN" "${PR[@]}" </dev/null 2>&1)
hasnt "live CPU settings" "the session ended: the next report has no note again"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "cpu-tune-cli: ALL OK" || echo "cpu-tune-cli: FAILED"
exit $fail
