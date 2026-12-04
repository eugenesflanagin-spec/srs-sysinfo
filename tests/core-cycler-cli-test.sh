#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/core-cycler-cli-test.sh - sysreport-search cycle (the Core Cycler on the command line, SRS 3.2).
# Made-up topology only: 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3), 1 s per load, one load, core 0.
# Never a real Quick / Standard run. Throw-away HOME and state folder.
#
#   tests/core-cycler-cli-test.sh SYSREPORT-SEARCH
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d)
cleanup() { [ -n "${K:-}" ] && kill -9 "$K" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock
. "$(dirname "$0")/private-runtime.sh" "$TMP"
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME"
R=$TMP/sysfs
for i in 0 1 2 3; do
    d=$R/sys/devices/system/cpu/cpu$i
    mkdir -p "$d/topology"
    echo $((i % 2)) >|"$d/topology/core_id"; echo 0 >|"$d/topology/physical_package_id"; echo 0 >|"$d/topology/die_id"
    echo "$((i % 2)),$((i % 2 + 2))" >|"$d/topology/thread_siblings_list"
done
: >|"$TMP/kmsg"
export SRS_TESTING=1 SRS_TEST_CYCLER_SECS=1 SRS_TEST_SYSFS_ROOT=$R SRS_TEST_CYCLER_KMSG=$TMP/kmsg
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
run() { "$BIN" cycle "$@" </dev/null 2>&1; }
want() { # want RC "text" -- run args
    local rc=$1 txt=$2; shift 3
    out=$(run "$@"); got=$?
    [ "$got" = "$rc" ] && grep -qi -- "$txt" <<<"$out" && ok "$* -> $rc, \"$txt\"" || bad "$* -> $got (want $rc, \"$txt\"): $out"
}

echo "== passes"
want 0 "Core 0" -- --cores 0 --loads int --skip-late-wait
grep -q "Pass" <<<"$out" && ok "report says Pass" || bad "no Pass: $out"
grep -q "Summary saved to" <<<"$out" && ok "summary path printed" || bad "no summary line"
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "no bench.lock left" || bad "bench.lock left"

echo "== a wrong result fails"
SRS_TEST_CYCLER_FAULT=int want 1 "wrong result" -- --cores 0 --loads int --skip-late-wait

echo "== usage errors"
want 2 "threads must be" -- --threads triple
want 2 "minutes must be" -- --minutes 121
want 2 "unknown load" -- --loads nosuch
want 2 "preset must be" -- --preset huge
want 2 "does not exist" -- --cores 9 --loads int
want 2 "nothing to resume" -- --resume

echo "== another load running"
sleep 30 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
out=$(run --cores 0 --loads int --skip-late-wait); rc=$?
[ $rc = 2 ] && ok "refused with a live other load" || bad "rc=$rc: $out"
kill -9 $K; wait $K 2>/dev/null; K=; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== an SRS Burner search running (its run lock held): not started, exit 2"
mkdir -p "$XDG_STATE_HOME/srs"
python3 -I -c 'import fcntl, os, sys, time
f = open(sys.argv[1], "w"); f.write("%d voltage-test-run voltage\n" % os.getpid()); f.flush()
fcntl.lockf(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/burner-search.lock" "$TMP/lock.ready" & K=$!
for _ in $(seq 1 40); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
want 2 "An SRS Burner search is running - wait for it or press Stop on its page." -- --cores 0 --loads int --skip-late-wait
kill $K; wait $K 2>/dev/null; K=; rm -f "$XDG_STATE_HOME/srs/burner-search.lock"

echo "== Ctrl+C is a stop, not a crash"
SRS_TEST_CYCLER_SECS=20 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o1" 2>&1 &
P=$!
sleep 2; kill -INT $P; wait $P; rc=$?
[ $rc = 130 ] && ok "SIGINT -> 130" || bad "rc=$rc: $(cat "$TMP/o1")"
grep -q '"state":"stopped"' "$XDG_STATE_HOME/srs/core-cycler-run.json" && ok "record says stopped" || bad "record: $(cat "$XDG_STATE_HOME/srs/core-cycler-run.json")"
want 2 "nothing to resume" -- --resume

echo "== a failed core is not hidden by Ctrl+C"
SRS_TEST_CYCLER_FAULT=int SRS_TEST_CYCLER_SECS=6 "$BIN" cycle --cores 0,1 --loads int --skip-late-wait </dev/null >"$TMP/o5" 2>&1 &
P=$!
for _ in $(seq 1 40); do grep -q "^Core 1 " "$TMP/o5" && break; sleep 0.5; done
kill -INT $P; wait $P; rc=$?
[ $rc = 1 ] && ok "FAIL on core 0 + SIGINT during core 1 -> 1" || bad "rc=$rc: $(cat "$TMP/o5")"
want 2 "threads" -- --resume --threads one

echo "== killed run: abort, then crash"
SRS_TEST_CYCLER_SECS=30 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o2" 2>&1 &
P=$!
sleep 2; kill -9 $P; wait $P 2>/dev/null
out=$(run --cores 1 --loads int --skip-late-wait); rc=$?
grep -qi -- "--resume" <<<"$out" && grep -qi "stopped without Stop" <<<"$out" && ok "plain cycle warns about the old record" || bad "no warning: $out"
# killed again, then pretend the PC restarted (another boot)
SRS_TEST_CYCLER_SECS=30 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o3" 2>&1 &
P=$!
sleep 2; kill -9 $P; wait $P 2>/dev/null
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$XDG_STATE_HOME/srs/core-cycler-run.json"
want 1 "crash" -- --resume --skip-late-wait
grep -qi "FAIL" <<<"$out" && ok "crashed core is a FAIL row" || bad "no FAIL: $out"

echo "== resume while a run is live"
SRS_TEST_CYCLER_SECS=30 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o4" 2>&1 &
P=$!; K=$P
sleep 2
out=$(SRS_TEST_BENCH_LOCK=$TMP/bench2.lock run --resume); rc=$?
[ $rc = 2 ] && grep -q "another SRS window" <<<"$out" && ok "live run: plain message, exit 2" || bad "rc=$rc: $out"
kill -INT $P; wait $P 2>/dev/null; K=

[ $fail = 0 ] && echo "ALL OK" || echo "FAILED"
exit $fail
