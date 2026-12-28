#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/core-cycler-cli-test.sh - sysreport-search cycle (the Core Cycler on the command line, SRS 3.2).
# Made-up topology only: 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3), 1 s per load, one load, core 0.
# Never a real Quick / Standard run. Throw-away HOME and state folder. Background runs start with SIGINT / SIGHUP / SIGTERM
# back to their default (tests/dflsig INT,HUP,TERM cmd, which resets only the listed signals: a background job of a script inherits SIGINT ignored, and since the 3.2
# release check S4 a signal cycle was started with ignored stays ignored - also tested below with trap '' HUP).
# 3.2, the CO line (design 13): "CO: needs the ryzen_smu driver" on the plain made-up tree; with srs-burnerd's TEST build
# and tests/fake_sysfs.c (next to SYSREPORT-SEARCH in DIST/test, or BURNERD_TEST_BIN / FAKE_SYSFS_SO) a made-up ryzen_smu
# driver: "CO (read from the CPU): all-core -25", the CO column, "core 0 failed at CO -25", and at --resume after a crash a
# CO that changed since the run began. Never the real driver, never the installed service.
#
#   tests/core-cycler-cli-test.sh SYSREPORT-SEARCH
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
DFLSIG=$(cd "$(dirname "$0")" && pwd)/dflsig   # dflsig LIST cmd...: LIST back to default for cmd only (no GNU env needed)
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

echo "== tests/dflsig resets only the signals it is given (and never leaves Python's SIGPIPE / SIGXFSZ ignored)"
sig=$("$DFLSIG" INT,TERM sh -c 'grep SigIgn /proc/self/status')
[ "${sig##*[[:space:]]}" = 0000000000000000 ] && ok "caller ignored nothing: nothing ignored in the program (no PIPE, no XFSZ)" || bad "dflsig, default caller: $sig"
sig=$( trap '' HUP; "$DFLSIG" INT,TERM sh -c 'grep SigIgn /proc/self/status')
[ "${sig##*[[:space:]]}" = 0000000000000001 ] && ok "caller ignored HUP: only HUP is ignored in the program" || bad "dflsig, HUP ignored: $sig"
sig=$( trap '' HUP; "$DFLSIG" INT,HUP,TERM sh -c 'grep SigIgn /proc/self/status')
[ "${sig##*[[:space:]]}" = 0000000000000000 ] && ok "HUP in the list: reset to the default" || bad "dflsig INT,HUP,TERM: $sig"

echo "== passes"
want 0 "Core 0" -- --cores 0 --loads int --skip-late-wait
grep -q "Pass" <<<"$out" && ok "report says Pass" || bad "no Pass: $out"
grep -q "Summary saved to" <<<"$out" && ok "summary path printed" || bad "no summary line"
grep -q "Verdict  every tested core passed at its present CO. The wait for late errors was cut short: a core may still fail later." <<<"$out" \
    && ok "--skip-late-wait: the pass says the wait was cut short (the window draws that verdict orange, not green)" || bad "the cut-short note: $out"
[ "$(grep -c '^CO: needs the ryzen_smu driver$' <<<"$out")" = 2 ] && ok "the CO line before the run and in the report: CO: needs the ryzen_smu driver" || bad "no CO line: $out"
[ "$(grep -c 'ryzen_smu driver is not loaded' <<<"$out")" = 1 ] && ok "the reason the CO was not read is printed once (3.2.1 D6), under the CO line" || bad "the CO reason is not printed exactly once: $out"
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
SRS_TEST_CYCLER_SECS=20 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o1" 2>&1 &
P=$!
sleep 2; kill -INT $P; wait $P; rc=$?
[ $rc = 130 ] && ok "SIGINT -> 130" || bad "rc=$rc: $(cat "$TMP/o1")"
grep -q '"state":"stopped"' "$XDG_STATE_HOME/srs/core-cycler-run.json" && ok "record says stopped" || bad "record: $(cat "$XDG_STATE_HOME/srs/core-cycler-run.json")"
want 2 "nothing to resume" -- --resume

echo "== a quit signal cycle was started with ignored stays ignored (nohup, trap '' HUP: release check S4)"
( trap '' HUP; SRS_TEST_CYCLER_SECS=20 exec "$DFLSIG" INT,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o9" 2>&1 ) &
P=$!
for _ in $(seq 1 40); do grep -q "^Core 0 " "$TMP/o9" && break; sleep 0.25; done
grep -q "^Core 0 " "$TMP/o9" && ok "the run is live (its first step line is out)" || bad "no live line yet: $(cat "$TMP/o9")"
kill -HUP $P; sleep 1.5
kill -0 $P 2>/dev/null && grep -q '"state":"running"' "$XDG_STATE_HOME/srs/core-cycler-run.json" \
    && ok "SIGHUP while started with SIGHUP ignored: the run is still going 1.5 s later (record running)" || bad "the run did not survive SIGHUP: $(cat "$TMP/o9")"
kill -TERM $P; wait $P; rc=$?
[ $rc = 130 ] && grep -q '"state":"stopped"' "$XDG_STATE_HOME/srs/core-cycler-run.json" \
    && ok "  ... and it ended BY the signal that is not ignored (SIGTERM: exit 130, record stopped), not by finishing first" || bad "  ... rc=$rc: $(cat "$TMP/o9")"
( trap '' HUP; SRS_TEST_CYCLER_SECS=20 exec "$DFLSIG" INT,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o10" 2>&1 ) &
P=$!
for _ in $(seq 1 40); do grep -q "^Core 0 " "$TMP/o10" && break; sleep 0.25; done
kill -TERM $P; wait $P; rc=$?
[ $rc = 130 ] && ok "  ... SIGTERM still stops it (130)" || bad "  ... SIGTERM: rc=$rc"

echo "== a failed core is not hidden by Ctrl+C"
SRS_TEST_CYCLER_FAULT=int SRS_TEST_CYCLER_SECS=6 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0,1 --loads int --skip-late-wait </dev/null >"$TMP/o5" 2>&1 &
P=$!
for _ in $(seq 1 40); do grep -q "^Core 1 " "$TMP/o5" && break; sleep 0.5; done
kill -INT $P; wait $P; rc=$?
[ $rc = 1 ] && ok "FAIL on core 0 + SIGINT during core 1 -> 1" || bad "rc=$rc: $(cat "$TMP/o5")"
want 2 "threads" -- --resume --threads one

echo "== killed run: abort, then crash"
SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o2" 2>&1 &
P=$!
sleep 2; kill -9 $P; wait $P 2>/dev/null
out=$(run --cores 1 --loads int --skip-late-wait); rc=$?
grep -qi -- "--resume" <<<"$out" && grep -qi "without Stop being pressed" <<<"$out" && ok "plain cycle warns about the old record" || bad "no warning: $out"
# killed again, then pretend the PC restarted (another boot)
SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o3" 2>&1 &
P=$!
sleep 2; kill -9 $P; wait $P 2>/dev/null
sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$XDG_STATE_HOME/srs/core-cycler-run.json"
want 1 "crash" -- --resume --skip-late-wait
grep -qi "FAIL" <<<"$out" && ok "crashed core is a FAIL row" || bad "no FAIL: $out"

echo "== an SRS Burner search does not start while a Core Cycler run goes (another process; the run lock)"
SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o6" 2>&1 &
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

echo "== 4.0: a CO search or a Memory Test run (its run lock held by another process): cycle and burner search refuse, naming it (load_gate.c)"
mkdir -p "$XDG_STATE_HOME/srs"
for lk in "co-search:CO search" "memtest:Memory Test"; do
    name=${lk%%:*}; word=${lk#*:}
    rm -f "$TMP/lock.ready"
    python3 -I -c 'import fcntl, sys, time
f = open(sys.argv[1], "a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/$name.lock" "$TMP/lock.ready" & LP=$!
    for _ in $(seq 1 50); do [ -e "$TMP/lock.ready" ] && break; sleep 0.1; done
    want 2 "$word" -- --cores 0 --loads int --skip-late-wait
    out=$("$BIN" burner search undervolt --yes </dev/null 2>&1); rc=$?
    [ $rc = 2 ] && grep -qE "burner search: not started - a.* $word .*is (running|in progress) in this or another SRS window" <<<"$out" \
        && ok "burner search undervolt during a $word run -> 2, names the $word (the CLI pre-check)" \
        || bad "burner search during a $word run -> $rc: $out"
    out=$("$BIN" burner search undervolt --plan </dev/null 2>&1)
    grep -q "$word" <<<"$out" && bad "burner search --plan is refused during a $word run: $out" || ok "  ... --plan (changes nothing) is not refused for it"
    kill $LP; wait $LP 2>/dev/null
done

echo "== the report item of a run cut short on its LAST core (core 0 Pass): never \"every tested core passed\""
SRS_TEST_CYCLER_SECS=4 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0,1 --loads int --skip-late-wait </dev/null >"$TMP/o7" 2>&1 &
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
SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0 --loads int --skip-late-wait </dev/null >"$TMP/o4" 2>&1 &
P=$!; K=$P
sleep 2
out=$(SRS_TEST_BENCH_LOCK=$TMP/bench2.lock run --resume); rc=$?
[ $rc = 2 ] && grep -q "another SRS window" <<<"$out" && ok "live run: plain message, exit 2" || bad "rc=$rc: $out"
out=$("$BIN" '-save=[core-cycler]' 2>&1)
grep -q "not yet - the run is in progress in another SRS window" <<<"$out" && grep -q "testing (another SRS window)" <<<"$out" && ! grep -q "interrupted" <<<"$out" \
    && ok "-save=[core-cycler] during that run: \"testing (another SRS window)\", verdict \"not yet\"" || bad "the item during a live run: $out"
kill -INT $P; wait $P 2>/dev/null; K=

echo "== the CO (3.2): read through srs-burnerd's test build and a made-up ryzen_smu driver"
BD=${BURNERD_TEST_BIN:-$(dirname "$BIN")/../test/srs-burnerd-test}; SHIM=${FAKE_SYSFS_SO:-$(dirname "$BIN")/../test/fake-sysfs.so}
if [ -x "$BD" ] && [ -f "$SHIM" ]; then
    abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
    BD=$(abs "$BD"); SHIM=$(abs "$SHIM"); HERE=$(cd "$(dirname "$0")" && pwd)
    SMU=$R/sys/kernel/ryzen_smu_drv
    mkdir -p "$SMU" "$TMP/bd/etc"
    for i in 0 1 2 3; do mkdir -p "$R/sys/devices/system/cpu/cpu$i/cache/index3"; echo 0 >|"$R/sys/devices/system/cpu/cpu$i/cache/index3/id"; done
    echo 20 >|"$SMU/codename"; head -c 24 /dev/zero >|"$SMU/smu_args"; head -c 4 /dev/zero >|"$SMU/rsmu_cmd"
    printf '0x00000000 -25\n0x00100000 -25\n' >|"$SMU/fake_co"
    BSOCK=$TMP/bd/srs-burnerd.sock BCONF=$TMP/bd/etc/srs-burnerd.conf
    printf 'allowed_uids = %s\n' "$(id -u)" >|"$BCONF"; chmod 644 "$BCONF"
    env SRS_BURNERD_SOCKET="$BSOCK" SRS_BURNERD_CONFIG="$BCONF" SRS_BURNERD_STATE="$TMP/bd/state" SRS_BURNERD_SYSTEMCTL="$HERE/fake-systemctl.sh" \
        FAKE_SYSTEMCTL_LOG="$TMP/bd/systemctl.log" FAKE_SYSTEMCTL_DIR="$TMP/bd/nonexistent" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 \
        LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/bd/writes.log" "$BD" >"$TMP/bd/daemon.log" 2>&1 & K=$!
    for _ in $(seq 1 100); do [ -S "$BSOCK" ] && grep -q "srs-burnerd: ready" "$TMP/bd/daemon.log" && break; sleep 0.05; done
    out=$(SRS_BURNERD_SOCKET="$BSOCK" SRS_TEST_CYCLER_FAULT=int run --cores 0 --loads int --skip-late-wait); rc=$?
    [ $rc = 1 ] && grep -q '^CO (read from the CPU): all-core -25$' <<<"$out" && ok "a failed core: exit 1, \"CO (read from the CPU): all-core -25\"" || bad "rc=$rc: $out"
    grep -qE '^0 +0,2 +-25 +FAIL' <<<"$out" && ok "  ... the CO column: -25" || bad "  ... no CO -25 in the table: $out"
    grep -q "Verdict  core 0 failed at CO -25 under Integer (wrong result)" <<<"$out" && ok "  ... \"core 0 failed at CO -25 under Integer\"" || bad "  ... the verdict: $out"
    grep -q '"co":-25' "$XDG_STATE_HOME/srs/core-cycler-run.json" && ok "  ... the run record keeps the CO" || bad "  ... the record has no CO"
    out=$(SRS_BURNERD_SOCKET="$BSOCK" SRS_DEBUG_CO=1 run --cores 0 --loads int --skip-late-wait)
    grep -q '^CO raw answers: core 0 0xFFFFFFE7, core 1 0xFFFFFFE7$' <<<"$out" && ok "SRS_DEBUG_CO=1: each core's raw answer word" || bad "SRS_DEBUG_CO=1: $out"
    mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >|"$R/proc/4242/cmdline"
    out=$(SRS_BURNERD_SOCKET="$BSOCK" run --cores 0 --loads int --skip-late-wait); rc=$?
    [ $rc = 0 ] && grep -q '^CO (read from the CPU): all-core -25 - read while ZenTune runs (it shares the SMU buffer; two passes agreed)$' <<<"$out" \
        && ok "ZenTune running: cycle still reads (warn, don't refuse) and says so" || bad "with ZenTune: rc=$rc: $out"
    rm -rf "$R/proc/4242"
    SRS_BURNERD_SOCKET="$BSOCK" SRS_TEST_CYCLER_SECS=30 "$DFLSIG" INT,HUP,TERM "$BIN" cycle --cores 0,1 --loads int --skip-late-wait </dev/null >"$TMP/o8" 2>&1 &
    P=$!
    for _ in $(seq 1 40); do grep -q '"cur_core":0' "$XDG_STATE_HOME/srs/core-cycler-run.json" 2>/dev/null && break; sleep 0.25; done
    sleep 0.5; kill -9 $P; wait $P 2>/dev/null
    sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-other-boot"/; s/"btime":"[^"]*"/"btime":"1"/' "$XDG_STATE_HOME/srs/core-cycler-run.json"
    printf '0x00000000 -22\n0x00100000 -25\n' >|"$SMU/fake_co"
    out=$(SRS_BURNERD_SOCKET="$BSOCK" run --resume --skip-late-wait); rc=$?
    [ $rc = 1 ] && grep -q '^CO changed since the run began: core 0 -25 -> -22\.$' <<<"$out" && grep -q "core 0 failed at CO -25 under Integer (crash)" <<<"$out" \
        && ok "--resume after a crash, the BIOS CO changed meanwhile: \"CO changed since the run began: core 0 -25 -> -22.\", core 0 failed at CO -25 (its CO at run start)" \
        || bad "resume with a changed CO: rc=$rc: $out"
    out=$(SRS_BURNERD_SOCKET="$TMP/bd/none.sock" run --cores 0 --loads int --skip-late-wait)
    grep -q '^CO: needs the SRS GPU service (Setup on the SRS Burner page)$' <<<"$out" && grep -qE '^0 +0,2 +needs the SRS GPU service +Pass' <<<"$out" \
        && ok "no service: \"CO: needs the SRS GPU service (Setup on the SRS Burner page)\", the column says so" || bad "no service: $out"
    echo 21 >|"$SMU/codename"
    out=$(SRS_BURNERD_SOCKET="$BSOCK" run --cores 0 --loads int --skip-late-wait)
    grep -q '^CO: not read on this CPU yet$' <<<"$out" && ok "Phoenix (not verified): \"CO: not read on this CPU yet\"" || bad "Phoenix: $out"
    kill $K; wait $K 2>/dev/null; K=
    grep -q . "$TMP/bd/writes.log" && ! grep -q -e BLOCKED -e DENIED "$TMP/bd/writes.log" && ok "the service wrote only to the made-up driver (nothing BLOCKED)" \
        || bad "the service's writes: $(cat "$TMP/bd/writes.log")"
    ! grep -q 'arg.*status' <(grep -v '0xD5' "$TMP/bd/writes.log" | grep rsmu_cmd) && ok "  ... and sent no message but 0xD5" || bad "another message was sent"
    rm -rf "$SMU"
else echo "  skip  the CO through the test service (no srs-burnerd test build / fake-sysfs.so next to SYSREPORT-SEARCH)"; fi

echo "== 4.3 final review X2/C9: a network device named after its MAC in the interrupt note - hidden unless --no-redact"
# a record cut short on the last core (another boot); core 0 passed with a note that names enx<MAC> (made up). --resume
# marks core 1 failed and ends: the printed report, the summary it saves and the [core-cycler] item of a saved report
x2rec() {
cat >|"$XDG_STATE_HOME/srs/core-cycler-run.json" <<'J'
{"srs_core_cycler":1,"state":"running","pid":999999,"boot_id":"00000000-0000-0000-0000-000000000000","btime":"1","end_why":"","preset":0,"minutes":10,"loads":1,"threads":0,"ncores":0,"cores":[],"round":1,"phase":0,"cur_core":1,"cur_load":0,"cur_thread_step":0,"shared_mce":0,"other_mce":0,"errors_checked":1,"late_skipped":0,"errors_why":"","rows":[
{"core":0,"state":2,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":5000,"max_temp_c":60,"late":0,"aborts":0,"why":"","irq_note":"core 0 also handled most of the enx02005e123456 interrupts during this test (41,000) - results on this core can be a little lower"},
{"core":1,"state":1,"failed_load":-1,"failed_after_ms":-1,"mce":0,"top_mhz":4900,"max_temp_c":61,"late":0,"aborts":0,"why":""}]}
J
}
mkdir -p "$XDG_STATE_HOME/srs"
x2rec; out=$(run --resume --skip-late-wait); rc=$?
sum=$(sed -n 's/^Summary saved to //p' <<<"$out" | head -1)
[ $rc = 1 ] && grep -qF "Interrupts: core 0 also handled most of the enx02005eXXXXXX interrupts" <<<"$out" && ! grep -qF 123456 <<<"$out" \
    && ok "cycle (no switch): the printed note keeps only the maker's half (enx02005eXXXXXX)" || bad "cycle, default: rc=$rc: $(grep -F Interrupts <<<"$out")"
[ -n "$sum" ] && grep -qF "most of the enx02005eXXXXXX interrupts" "$sum" && ! grep -qF 123456 "$sum" \
    && ok "  ... and so does the summary it saved" || bad "cycle, default: the summary: $(grep -F Interrupts "$sum" 2>/dev/null)"
out=$("$BIN" '-save=[core-cycler]=STDOUT' 2>&1 </dev/null)
grep -qF "most of the enx02005eXXXXXX interrupts" <<<"$out" && ! grep -qF 123456 <<<"$out" && ok "the [core-cycler] item of a saved report: masked" || bad "[core-cycler] saved: $(grep -F Interrupts <<<"$out")"
out=$("$BIN" '-save=[core-cycler]=STDOUT' --no-redact 2>&1 </dev/null)
grep -qF "most of the enx02005e123456 interrupts" <<<"$out" && ok "  ... with --no-redact: the full name" || bad "[core-cycler] saved --no-redact: $(grep -F Interrupts <<<"$out")"
x2rec; out=$(run --resume --skip-late-wait --no-redact); rc=$?
sum=$(sed -n 's/^Summary saved to //p' <<<"$out" | head -1)
[ $rc = 1 ] && grep -qF "Interrupts: core 0 also handled most of the enx02005e123456 interrupts" <<<"$out" \
    && ok "cycle --no-redact: the device's full name (the user decides)" || bad "cycle --no-redact: rc=$rc: $(grep -F Interrupts <<<"$out")"
[ -n "$sum" ] && grep -qF "most of the enx02005e123456 interrupts" "$sum" && ok "  ... and in the summary it saved" || bad "cycle --no-redact: the summary: $(grep -F Interrupts "$sum" 2>/dev/null)"
out=$(run --help)
grep -qF -- "[--skip-late-wait] [--no-redact] [--yes]" <<<"$out" && grep -qF -- "--no-redact" <<<"$(grep -v '^usage\|^   ' <<<"$out")" \
    && ok "cycle --help lists --no-redact and says what it does" || bad "cycle --help: $(grep -F -- redact <<<"$out")"
rm -f "$XDG_STATE_HOME/srs/core-cycler-run.json"

[ $fail = 0 ] && echo "ALL OK" || echo "FAILED"
exit $fail
