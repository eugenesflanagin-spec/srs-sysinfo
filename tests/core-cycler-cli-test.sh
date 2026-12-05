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

echo "== long lists are read whole (never cut short), and --help's exit codes"
long=$(printf '0,%.0s' $(seq 1 150))   # 300 characters of valid cores, then one that does not exist
cp "$XDG_STATE_HOME/srs/core-cycler-run.json" "$TMP/rec.before"
want 2 'core "9" does not exist' -- --cores "${long}9" --loads int --skip-late-wait
longl=$(printf 'int,%.0s' $(seq 1 80))
want 2 'unknown load "nosuch"' -- --cores 0 --loads "${longl}nosuch" --skip-late-wait
cmp -s "$XDG_STATE_HOME/srs/core-cycler-run.json" "$TMP/rec.before" && ok "  ... no run was started (the record unchanged)" || bad "  ... a run was started"
out=$("$BIN" cycle --help 2>&1)
grep -q "Exit codes: 0 no core failed, 1 a core failed" <<<"$out" && ok "cycle --help: exit 0 = no core failed" || bad "cycle --help: $out"
grep -q "every core passed" <<<"$out" && bad "cycle --help still says 'every core passed'" || ok "  ... not 'every core passed'"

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

echo "== an SRS Burner search does not start while a Core Cycler run goes (another process; the run lock)"
SRS_TEST_CYCLER_SECS=30 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o6" 2>&1 &
P=$!; K=$P
for _ in $(seq 1 40); do grep -q '"state":"running"' "$XDG_STATE_HOME/srs/core-cycler-run.json" 2>/dev/null && grep -q '"cur_core":0' "$XDG_STATE_HOME/srs/core-cycler-run.json" && break; sleep 0.25; done
for ax in undervolt overclock efficiency; do
    out=$("$BIN" burner search $ax --yes </dev/null 2>&1); rc=$?
    [ $rc = 2 ] && grep -q "burner search: not started - the Core Cycler is running; wait for it or stop it in its window or terminal" <<<"$out" \
        && ok "burner search $ax during a cycle run -> 2, \"the Core Cycler is running; wait for it or stop it in its window or terminal\"" \
        || bad "burner search $ax during a cycle run -> $rc: $out"
done
out=$("$BIN" burner search undervolt --plan </dev/null 2>&1)
grep -q "Core Cycler" <<<"$out" && bad "burner search --plan is refused during a cycle run: $out" || ok "  ... --plan (changes nothing) is not refused for it"
kill -INT $P; wait $P 2>/dev/null; K=
out=$("$BIN" burner search undervolt --yes </dev/null 2>&1)
grep -q "Core Cycler" <<<"$out" && bad "after the run: still refused for the Core Cycler: $out" || ok "  ... after the run ends, a search is no longer refused for it"

echo "== the report item of a run cut short on its LAST core (core 0 Pass): never \"every tested core passed\""
SRS_TEST_CYCLER_SECS=4 "$BIN" cycle --cores 0,1 --loads int --skip-late-wait </dev/null >"$TMP/o7" 2>&1 &
P=$!
for _ in $(seq 1 60); do grep -q "^Core 1 " "$TMP/o7" && break; sleep 0.25; done
sleep 0.5; kill -9 $P; wait $P 2>/dev/null
out=$("$BIN" '-save=[core-cycler]' 2>&1)
grep -q "core 1 was not finished; Resume tests it again" <<<"$out" && ! grep -q "every tested core passed" <<<"$out" \
    && ok "-save=[core-cycler]: \"core 1 was not finished; Resume tests it again\"" || bad "the item after a cut on core 1: $out"
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$XDG_STATE_HOME/srs/core-cycler-run.json"
out=$("$BIN" '-save=[core-cycler]' 2>&1)
grep -q "core 1: the PC went down during its turn - probably not stable; Resume marks it failed" <<<"$out" && ! grep -q "every tested core passed" <<<"$out" \
    && ok "  ... after a restart: \"core 1: the PC went down during its turn - probably not stable; Resume marks it failed\"" || bad "  ... after a restart: $out"

echo "== resume while a run is live"
SRS_TEST_CYCLER_SECS=30 "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o4" 2>&1 &
P=$!; K=$P
sleep 2
out=$(SRS_TEST_BENCH_LOCK=$TMP/bench2.lock run --resume); rc=$?
[ $rc = 2 ] && grep -q "another SRS window" <<<"$out" && ok "live run: plain message, exit 2" || bad "rc=$rc: $out"
out=$("$BIN" '-save=[core-cycler]' 2>&1)
grep -q "not yet - the run is going in another SRS window" <<<"$out" && grep -q "testing (another SRS window)" <<<"$out" && ! grep -q "interrupted" <<<"$out" \
    && ok "-save=[core-cycler] during that run: \"testing (another SRS window)\", verdict \"not yet\"" || bad "the item during a live run: $out"
kill -INT $P; wait $P 2>/dev/null; K=

[ $fail = 0 ] && echo "ALL OK" || echo "FAILED"
exit $fail
