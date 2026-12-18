#!/usr/bin/env bash
# tests/memtest-cli-test.sh - sysreport-search memtest (the Memory Test on the command line, SRS 4.0).
# Made-up root (4 CPUs, a 16-CPU one for the TestMem5 sheets), SRS_TESTING=1 and SRS_TEST_MEMTEST_MB=32 for every run (through
# mt_run, tests/memtest-lib.sh): the areas are 32 MB, each run a few seconds; never a real-size test. Scratch HOME, XDG_*,
# TMPDIR. Processes this script starts are reaped and killed only by their recorded PID.
#
#   tests/memtest-cli-test.sh SYSREPORT-SEARCH [SRS-GUI]
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/memtest-lib.sh"
TMP=$(mktemp -d)
PIDS=()
cleanup() { local p; for p in "${PIDS[@]:-}"; do [ -n "$p" ] && kill -9 "$p" 2>/dev/null; done; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export TMPDIR=$TMP/tmp
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock
. "$HERE/private-runtime.sh" "$TMP"
mkdir -p "$XDG_CONFIG_HOME/srs/memtest" "$XDG_STATE_HOME/srs" "$HOME/.cache/srs" "$TMPDIR"
ST=$XDG_STATE_HOME/srs
mkroot() {   # mkroot DIR NCPU: NCPU CPUs, one thread per core
    local r=$1 n=$2 i d
    for ((i = 0; i < n; i++)); do
        d=$r/sys/devices/system/cpu/cpu$i
        mkdir -p "$d/topology"
        echo "$i" >|"$d/topology/core_id"; echo 0 >|"$d/topology/physical_package_id"; echo 0 >|"$d/topology/die_id"
        echo "$i" >|"$d/topology/thread_siblings_list"
    done
    mkdir -p "$r/etc"; echo "0123456789abcdef0123456789abcdef" >|"$r/etc/machine-id"   # the record's "this PC" check needs one
    mkdir -p "$r/sys/devices/system/machinecheck/machinecheck0"
    echo 2 >|"$r/sys/devices/system/machinecheck/machinecheck0/check_interval"
}
mkroot "$TMP/root4" 4
mkroot "$TMP/root16" 16
: >|"$TMP/kmsg"
echo 8388608 >|"$TMP/memavail"
export SRS_TEST_SYSFS_ROOT=$TMP/root4 SRS_TEST_CYCLER_KMSG=$TMP/kmsg SRS_TEST_MEMTEST_MEMAVAIL=$TMP/memavail
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
skip() { printf '  skip  %s\n' "$*"; }
mt() { mt_run "$BIN" memtest "$@" </dev/null 2>&1; }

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
# the lock limit: tests that assert "fully locked" need a hard limit of at least the area (32 MB = 32768 KB)
HL=$(ulimit -Hl)
lock_ok() { [ "$HL" = unlimited ] || [ "$HL" -ge 65536 ]; }
rec() { cat "$ST/memtest-run.json" 2>/dev/null; }
clear_rec() { rm -f "$ST/memtest-run.json" "$ST/memtest-run.json.new"; }
# child PID of a background job's process (the job is a subshell running mt_run -> dflsig -> the program)
kid() { ps -o pid= --ppid "$1" 2>/dev/null | head -1 | tr -d ' '; }
waitfor() {   # waitfor FILE TEXT SECONDS
    local i; for ((i = 0; i < $3 * 10; i++)); do grep -q -- "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done; return 1
}

echo "== list-profiles"
out=$(mt --list-profiles); rc=$?
[ $rc = 0 ] && ok "rc 0" || bad "list-profiles rc $rc"
for id in quick light standard heavy extreme; do grep -q "^  $id " <<<"$out" && ok "built-in $id listed" || bad "no $id: $out"; done
grep -q "MyMini.srsmt.*My own mini - made by the test" <<<"$out" && ok "the user's .srsmt listed with its name" || bad "no user profile: $out"

echo "== import-print (runs nothing; the same on any host CPU)"
for g in tm5-quirks tm5-wide-hex tm5-unknown-fn tm5-zero-params; do
    out=$(SRS_TEST_SYSFS_ROOT=$TMP/root16 mt_run env SRS_TEST_MEMTEST_ISA=AVX-512 SRS_TEST_SYSFS_ROOT=$TMP/root16 "$BIN" memtest --import "$HERE/memtest_fixtures/$g.cfg" --print </dev/null 2>/dev/null); rc=$?
    [ $rc = 0 ] && [ "$out" = "$(cat "$HERE/memtest_fixtures/$g.golden")" ] && ok "$g: rc 0 and the golden sheet" || { bad "$g: rc $rc, differs from the golden"; diff <(echo "$out") "$HERE/memtest_fixtures/$g.golden" | head -5; }
done
out=$(mt_run env SRS_TEST_MEMTEST_ISA=AVX-512 "$BIN" memtest --import "$HERE/memtest_fixtures/tm5-quirks.cfg" --print </dev/null 2>/dev/null)
[ "$out" = "$(cat "$HERE/memtest_fixtures/tm5-quirks.golden")" ] && ok "tm5-quirks on the 4-CPU root too (Cores is pinned in the file)" || bad "tm5-quirks on 4 CPUs differs"
[ ! -e "$ST/memtest-run.json" ] && [ ! -e "$ST/memtest.lock" ] && [ ! -e "$HOME/.cache/srs/memtest-engine.log" ] && ok "nothing ran: no record, no lock, no engine log" || bad "import --print left traces: $(ls "$ST" "$HOME/.cache/srs")"
want_rc() { # want_rc RC "text" -- args
    local rc=$1 txt=$2; shift 3
    out=$(mt "$@"); got=$?
    [ "$got" = "$rc" ] && grep -qi -- "$txt" <<<"$out" && ok "$* -> $rc, \"$txt\"" || bad "$* -> $got (want $rc, \"$txt\"): $out"
}
want_rc 2 "needs --print" -- --import "$HERE/memtest_fixtures/tm5-quirks.cfg"
want_rc 2 "can't read" -- --import "$TMP/nonexistent.cfg" --print

echo "== usage"
want_rc 2 "unknown option" -- --bogus
want_rc 2 "not both" -- --memory-gb 1 --per-worker-mb 8
want_rc 2 "--cycles must be" -- --cycles x
want_rc 2 "takes no --profile" -- --resume --profile quick
want_rc 2 "nothing to resume" -- --resume

echo "== interlock"
out=$(SRS_TESTING=1 env -u SRS_TEST_MEMTEST_MB "$BIN" memtest --profile "$TMP/mini.srsmt" --yes </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -q "made-up size" <<<"$out" && ok "test mode without SRS_TEST_MEMTEST_MB: 2, made-up size" || bad "interlock inside: $rc $out"
out=$(env -u SRS_TESTING SRS_TEST_MEMTEST_MB=32 "$BIN" memtest --profile "$TMP/mini.srsmt" --yes </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -q "test settings found outside test mode - not started" <<<"$out" && ok "test settings outside test mode: 2, not started" || bad "interlock outside: $rc $out"
[ ! -e "$ST/memtest-run.json" ] && [ ! -e "$HOME/.cache/srs/memtest-engine.log" ] && ok "no record and no engine after either refusal" || bad "a refused start left files"

echo "== clean-run"
clear_rec
if lock_ok; then
    out=$(mt --profile "$TMP/mini.srsmt"); rc=$?
    [ $rc = 0 ] && ok "mini profile: exit 0 (no --yes needed in test mode)" || bad "clean-run rc $rc: $out"
    grep -q "^Step 1 of 2:" <<<"$out" && grep -q "^Step 2 of 2:" <<<"$out" && ok "one progress line per step" || bad "progress lines: $out"
    grep -qx "Memory Test" <<<"$out" && grep -q "Processor" <<<"$out" && grep -q "Tests " <<<"$out" && ok "the boxes at Start" || bad "no boxes"
    f=$(ls "$HOME"/.cache/srs/memtest-*.txt 2>/dev/null | head -1)
    [ -n "$f" ] && grep -q "Verdict" "$f" && grep -q "Report saved to $f" <<<"$out" && ok "the report file exists and is named" || bad "no report file"
else
    skip "clean-run exit 0 (lock limit $HL KB is below the 32 MB area)"
fi
[ ! -e "$SRS_TEST_BENCH_LOCK" ] && ok "no bench.lock left" || bad "bench.lock left"
clear_rec
out=$( (ulimit -l 1024; mt_run "$BIN" memtest --profile "$TMP/mini.srsmt" --yes </dev/null 2>&1) ); rc=$?
[ $rc = 3 ] && grep -qi "not fully locked" <<<"$out" && ok "low lock limit: exit 3, not fully locked" || bad "low lock limit: $rc $out"

echo "== fault-run"
clear_rec
out=$(mt_run env SRS_TEST_MEMTEST_FAULT=stuck:1000:46:0 "$BIN" memtest --profile "$TMP/mini.srsmt" --yes </dev/null 2>&1); rc=$?
[ $rc = 1 ] && grep -q "ERROR" <<<"$out" && grep -q "bit 46" <<<"$out" && ok "stuck bit: exit 1, ERROR line with bit 46" || bad "fault-run: $rc $out"
clear_rec
out=$(mt_run env SRS_TEST_MEMTEST_FAULT=stuck:1000:46:0 "$BIN" memtest --profile "$TMP/mini.srsmt" --stop-on-error --yes </dev/null 2>&1); rc=$?
[ $rc = 1 ] && ok "--stop-on-error with an error: exit 1 (red), never 130" || bad "stop-on-error: $rc"

echo "== the saved report is redacted by default; --no-redact keeps the identifiers"
HN=$(uname -n)
sed "s/^Name=CLI mini/Name=host-$HN-end/" "$TMP/mini.srsmt" >|"$TMP/hostmini.srsmt"
clear_rec; rm -f "$HOME"/.cache/srs/memtest-*.txt
out=$(mt --profile "$TMP/hostmini.srsmt" --yes); rc=$?
f=$(ls "$HOME"/.cache/srs/memtest-*.txt 2>/dev/null | head -1)
[ -n "$f" ] && grep -q "^Profile" "$f" && ! grep -qF "$HN" "$f" && ok "default: the saved report has the host-name-like string masked" || bad "default save: '$f' $(grep -F "$HN" "$f" 2>/dev/null | head -1)"
grep -qF "$HN" <<<"$out" && ok "  ... the run's own output on the terminal is unchanged" || bad "  ... terminal output lost the string"
clear_rec; rm -f "$HOME"/.cache/srs/memtest-*.txt
out=$(mt --profile "$TMP/hostmini.srsmt" --yes --no-redact); rc=$?
f=$(ls "$HOME"/.cache/srs/memtest-*.txt 2>/dev/null | head -1)
[ -n "$f" ] && grep -qF "$HN" "$f" && ok "--no-redact: the saved report keeps it" || bad "--no-redact save: '$f'"
clear_rec; rm -f "$HOME"/.cache/srs/memtest-*.txt

echo "== orange-skip and yes-gate"
clear_rec
out=$(mt --profile "$HERE/memtest_fixtures/unknown-test.srsmt" --yes); rc=$?
[ $rc = 3 ] && grep -qi "not available" <<<"$out" && ok "an unknown test with --yes: warning printed, exit 3" || bad "orange-skip: $rc $out"
clear_rec
out=$(mt --profile "$HERE/memtest_fixtures/unknown-test.srsmt"); rc=$?
[ $rc = 2 ] && grep -q "not started" <<<"$out" && ok "without --yes and without a terminal: exit 2, not started" || bad "yes-gate: $rc $out"
[ ! -e "$ST/memtest-run.json" ] && ok "nothing started: no record" || bad "a record exists after not started"

echo "== the load gate"
sleep 120 & BP=$!; PIDS+=("$BP")
echo "$BP test-bench" >|"$SRS_TEST_BENCH_LOCK"
clear_rec
out=$(mt --profile "$TMP/mini.srsmt"); rc=$?
[ $rc = 2 ] && grep -q "not started" <<<"$out" && grep -q "test-bench" <<<"$out" && ok "gate-ask: bench.lock of another process, no terminal, no --yes: exit 2, not started, the benchmark named" || bad "gate-ask: $rc $out"
out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
{ [ $rc = 0 ] || [ $rc = 3 ]; } && grep -qi "warning.*test-bench" <<<"$out" && ok "gate-ask --yes: starts (rc $rc) and warns, naming the benchmark" || bad "gate-ask --yes: $rc $out"
grep -q "^$BP test-bench" "$SRS_TEST_BENCH_LOCK" && ok "the other holder's bench.lock is put back" || bad "bench.lock: $(cat "$SRS_TEST_BENCH_LOCK" 2>/dev/null)"
kill "$BP" 2>/dev/null; wait "$BP" 2>/dev/null; rm -f "$SRS_TEST_BENCH_LOCK"
rm -f "$TMP/ready"
python3 -I -c 'import fcntl,sys,time; f=open(sys.argv[1],"a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2],"w").close(); time.sleep(120)' "$ST/core-cycler.lock" "$TMP/ready" & HP=$!; PIDS+=("$HP")
for i in $(seq 1 50); do [ -e "$TMP/ready" ] && break; sleep 0.1; done
clear_rec
out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
[ $rc = 2 ] && grep -qi "Core Cycler" <<<"$out" && grep -q "not started" <<<"$out" && ok "gate-refuse: a Core Cycler run refuses, even with --yes (exit 2, the gate's reason)" || bad "gate-refuse: $rc $out"
kill "$HP" 2>/dev/null; wait "$HP" 2>/dev/null

echo "== ctrl-c"
clear_rec
mt_run dflsig INT,HUP,TERM "$BIN" memtest --profile "$TMP/hold.srsmt" --yes </dev/null >"$TMP/c.out" 2>&1 &
K=$!; PIDS+=("$K")
if waitfor "$TMP/c.out" "^Step 1 of 2" 15; then
    sleep 1
    SP=$(kid "$K"); EP=$(kid "$SP"); PIDS+=("$SP" "$EP")
    t0=$(date +%s.%N)
    kill -INT "$SP" 2>/dev/null
    wait "$K"; rc=$?
    t1=$(date +%s.%N)
    [ $rc = 130 ] && ok "SIGINT: exit 130" || bad "ctrl-c rc $rc: $(cat "$TMP/c.out")"
    grep -qi "stopped" <<<"$(rec)" && ok "the record says stopped" || bad "record: $(rec | head -c 300)"
    awk -v a="$t0" -v b="$t1" 'BEGIN{exit !(b-a < 8)}' && ok "stopped in under 8 s (the worst case is about 6.5 s)" || bad "slow stop: $(echo "$t1 - $t0" | bc) s"
    grep -q "at most about 6.5 s" "$TMP/c.out" && ok "the stop line is honest about the worst case" || bad "no stop line"
    [ -n "$EP" ] && ! kill -0 "$EP" 2>/dev/null && ok "no engine left" || bad "engine $EP still alive"
else
    bad "ctrl-c: the run did not reach step 1: $(cat "$TMP/c.out")"; kill -9 "$K" 2>/dev/null; wait "$K" 2>/dev/null
fi

echo "== estimate (the Run line counts the cycles once)"
for cy in 1 3; do
    clear_rec
    mt_run dflsig INT,HUP,TERM "$BIN" memtest --profile "$TMP/hold.srsmt" --cycles $cy --yes </dev/null >"$TMP/e.out" 2>&1 &
    K=$!; PIDS+=("$K")
    if waitfor "$TMP/e.out" "^Step 1 of 2" 15; then
        SP=$(kid "$K"); EP=$(kid "$SP"); PIDS+=("$SP" "$EP")
        kill -INT "$SP" 2>/dev/null; wait "$K" 2>/dev/null
        want=$((cy * 2)); line=$(grep "^  Run " "$TMP/e.out")
        grep -q "about $want min (an estimate)" <<<"$line" && ok "$cy cycle(s) of a 2 x 60 s hold: about $want min" || bad "estimate for $cy cycles: $line"
    else
        bad "estimate: the run did not reach step 1: $(cat "$TMP/e.out")"; kill -9 "$K" 2>/dev/null; wait "$K" 2>/dev/null
    fi
done

echo "== resume-needed (a PC restart: the record's boot changed)"
clear_rec
mt_run dflsig INT,HUP,TERM "$BIN" memtest --profile "$TMP/hold.srsmt" --yes </dev/null >"$TMP/r.out" 2>&1 &
K=$!; PIDS+=("$K")
if waitfor "$TMP/r.out" "^Step 1 of 2" 15; then
    sleep 1
    SP=$(kid "$K"); EP=$(kid "$SP"); PIDS+=("$SP" "$EP")
    kill -9 "$SP" 2>/dev/null; wait "$K" 2>/dev/null
    for i in $(seq 1 50); do kill -0 "$EP" 2>/dev/null || break; sleep 0.1; done
    kill -0 "$EP" 2>/dev/null && { bad "the engine outlived SRS"; kill -9 "$EP"; }
    sed -i 's/"boot_id":"[^"]*"/"boot_id":"00000000-0000-0000-0000-000000000000"/' "$ST/memtest-run.json"
    out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
    [ $rc = 2 ] && grep -q "sysreport-search memtest --resume" <<<"$out" && ok "a crash record without --resume: exit 2 and the hint" || bad "no --resume: $rc $out"
    cp "$ST/memtest-run.json" "$TMP/crash.json"
    # I-2: a Resume shows the warnings a Start would, and asks (or needs --yes) like a Start
    WR=$TMP/rootresume; cp -r "$TMP/root4" "$WR"
    mkdir -p "$WR/sys/class/power_supply/BAT0"
    echo Battery >|"$WR/sys/class/power_supply/BAT0/type"; echo Discharging >|"$WR/sys/class/power_supply/BAT0/status"
    out=$(mt_run env SRS_TEST_SYSFS_ROOT="$WR" "$BIN" memtest --resume --skip-late-wait </dev/null 2>&1); rc=$?
    [ $rc = 2 ] && grep -q "^Warning: .*battery" <<<"$out" && ok "--resume with a warning and no --yes and no terminal: exit 2, the warning listed" || bad "--resume warned, no --yes: $rc $out"
    cmp -s "$ST/memtest-run.json" "$TMP/crash.json" && ok "  ... and the record is untouched (nothing started)" || bad "  ... the record changed"
    out=$(mt_run env SRS_TEST_SYSFS_ROOT="$WR" "$BIN" memtest --resume --yes --skip-late-wait </dev/null 2>&1); rc=$?
    [ $rc = 1 ] && grep -q "^Warning: .*battery" <<<"$out" && grep -q "starting anyway (--yes)" <<<"$out" && ok "--resume --yes: the warning is printed, then it goes on (exit 1)" || bad "--resume --yes: $rc $out"
    cp "$TMP/crash.json" "$ST/memtest-run.json"
    if lock_ok; then
        out=$(mt --resume --skip-late-wait); rc=$?
        [ $rc = 1 ] && grep -qi "restarted" <<<"$out" && ! grep -q "^Warning:" <<<"$out" && ok "--resume continues: the crash row is red, exit 1 (no warnings, no question)" || bad "--resume: $rc $out"
    else
        # 4.2.3 (CI): below the 32 MB area (a GitHub runner's lock limit is 8 MB) a Resume warns about the lock limit like a
        # Start (I-2) and, with no terminal, needs --yes; with --yes it goes on and the crash row is still red
        out=$(mt --resume --skip-late-wait); rc=$?
        [ $rc = 2 ] && [ "$(grep -c '^Warning:' <<<"$out")" = 1 ] && grep -q "^Warning: The area can't be fully locked" <<<"$out" \
            && ok "--resume below the lock limit ($HL KB): only the lock-limit warning, and it asks (exit 2)" || bad "--resume, lock limit $HL KB: $rc $out"
        cmp -s "$ST/memtest-run.json" "$TMP/crash.json" && ok "  ... and the record is untouched (nothing started)" || bad "  ... the record changed"
        out=$(mt --resume --yes --skip-late-wait); rc=$?
        [ $rc = 1 ] && grep -qi "restarted" <<<"$out" && ok "--resume --yes below the lock limit: it goes on, the crash row is red, exit 1" || bad "--resume --yes, lock limit $HL KB: $rc $out"
        skip "--resume with no warning and no question (lock limit $HL KB is below the 32 MB area)"
    fi
else
    bad "resume: the run did not reach step 1: $(cat "$TMP/r.out")"; kill -9 "$K" 2>/dev/null; wait "$K" 2>/dev/null
fi

echo "== damaged and foreign records"
clear_rec
printf '{"srs_memtest":1,"state":"running"' >|"$ST/memtest-run.json"
out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
[ $rc = 2 ] && grep -qi "damaged" <<<"$out" && grep -q "discard-record" <<<"$out" && ok "damaged: exit 2, the plain reason, the way out" || bad "damaged start: $rc $out"
out=$(mt --resume); rc=$?
[ $rc = 2 ] && grep -qi "damaged\|nothing to resume" <<<"$out" && ok "a damaged record is never resumed" || bad "damaged resume: $rc $out"
out=$(mt --discard-record); rc=$?
[ $rc = 0 ] && [ ! -e "$ST/memtest-run.json" ] && ok "--discard-record removes a damaged record" || bad "discard: $rc $out"
if lock_ok; then
    out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
    sed -i 's/"machine":[0-9]*/"machine":1234567/' "$ST/memtest-run.json"
    cp "$ST/memtest-run.json" "$TMP/foreign.json"
    out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
    [ $rc = 2 ] && grep -qi "another PC or user" <<<"$out" && ok "foreign: a start is refused with the plain reason" || bad "foreign start: $rc $out"
    out=$(mt --resume); rc=$?
    [ $rc = 2 ] && grep -qi "another PC or user" <<<"$out" && ok "foreign: --resume refused with the reason" || bad "foreign resume: $rc $out"
    out=$(mt --discard-record --yes); rc=$?
    [ $rc = 2 ] && grep -q "not touched" <<<"$out" && cmp -s "$ST/memtest-run.json" "$TMP/foreign.json" && ok "foreign: --discard-record refuses and leaves the file as it was" || bad "foreign discard: $rc $out"
else
    skip "foreign-record rows need a finished run (lock limit $HL KB)"
fi
clear_rec
printf 'x' >|"$ST/memtest-run.json"; rm -f "$ST/memtest-run.json"

echo "== --discard-record: never races a run, never touches what is not SRS's own file"
clear_rec
if lock_ok; then
    out=$(mt --profile "$TMP/mini.srsmt" --yes); rc=$?
    cp "$ST/memtest-run.json" "$TMP/done.json"
    rm -f "$TMP/ready"
    python3 -I -c 'import fcntl,sys,time; f=open(sys.argv[1],"a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2],"w").close(); time.sleep(120)' "$ST/memtest.lock" "$TMP/ready" & HP=$!; PIDS+=("$HP")
    for i in $(seq 1 50); do [ -e "$TMP/ready" ] && break; sleep 0.1; done
    out=$(mt --discard-record); rc=$?
    [ $rc = 2 ] && cmp -s "$ST/memtest-run.json" "$TMP/done.json" && ok "discard while the run lock is held: exit 2, the record intact" || bad "discard with the lock held: $rc $out"
    kill "$HP" 2>/dev/null; wait "$HP" 2>/dev/null
    out=$(mt --discard-record); rc=$?
    [ $rc = 0 ] && [ ! -e "$ST/memtest-run.json" ] && ok "the lock free again: a finished record is removed (exit 0)" || bad "discard after release: $rc $out"
else
    skip "discard with the lock held (lock limit $HL KB)"
fi
clear_rec
mt_run dflsig INT,HUP,TERM "$BIN" memtest --profile "$TMP/hold.srsmt" --yes </dev/null >"$TMP/d.out" 2>&1 &
K=$!; PIDS+=("$K")
if waitfor "$TMP/d.out" "^Step 1 of 2" 15; then
    cp "$ST/memtest-run.json" "$TMP/live.json" 2>/dev/null
    out=$(mt --discard-record --yes); rc=$?
    [ $rc = 2 ] && [ -e "$ST/memtest-run.json" ] && ok "discard while a run is live: exit 2, the record still there" || bad "discard while live: $rc $out"
    SP=$(kid "$K"); EP=$(kid "$SP"); PIDS+=("$SP" "$EP")
    kill -INT "$SP" 2>/dev/null; wait "$K"; rc=$?
    [ $rc = 130 ] && ok "the live run was not disturbed: it stopped on Ctrl+C (130)" || bad "live run after discard attempt: rc $rc"
else
    bad "discard-live: the run did not reach step 1"; kill -9 "$K" 2>/dev/null; wait "$K" 2>/dev/null
fi
clear_rec
echo '{"srs_memtest":1' >|"$TMP/target.json"; ln -s "$TMP/target.json" "$ST/memtest-run.json"
out=$(mt --discard-record --yes); rc=$?
[ $rc = 2 ] && grep -q "not touched" <<<"$out" && [ -L "$ST/memtest-run.json" ] && [ -e "$TMP/target.json" ] && ok "a symbolic link is refused (exit 2), link and target untouched" || bad "symlink: $rc $out"
rm -f "$ST/memtest-run.json"; mkdir "$ST/memtest-run.json"
out=$(mt --discard-record --yes); rc=$?
[ $rc = 2 ] && grep -q "not touched" <<<"$out" && [ -d "$ST/memtest-run.json" ] && ok "a directory in its place is refused (exit 2)" || bad "directory: $rc $out"
rmdir "$ST/memtest-run.json"

echo "== every warning is printed (7 at once in a made-up PC: none dropped)"
W=$TMP/rootw; cp -r "$TMP/root4" "$W"
mkdir -p "$W/sys/class/power_supply/BAT0" "$W/sys/class/hwmon/hwmon0" "$W/proc/4242"
echo Battery >|"$W/sys/class/power_supply/BAT0/type"; echo Discharging >|"$W/sys/class/power_supply/BAT0/status"
echo spd5118 >|"$W/sys/class/hwmon/hwmon0/name"; echo 75000 >|"$W/sys/class/hwmon/hwmon0/temp1_input"
echo memtester >|"$W/proc/4242/comm"; printf 'Name:\tmemtester\nVmRSS:\t2000000 kB\n' >|"$W/proc/4242/status"
cat >|"$TMP/warn.srsmt" <<'P'
[Profile]
Format=srs-memtest-1
Name=Warnings
Cycles=1
Sequence=0,1
Bogus=1

[Step0]
Test=random
Time=1

[Step1]
Test=hammer
P
clear_rec
out=$( (ulimit -l 1024; mt_run env SRS_TEST_SYSFS_ROOT="$W" "$BIN" memtest --profile "$TMP/warn.srsmt" --workers 8 --yes </dev/null 2>&1) ); rc=$?
n=$(grep -c "^Warning: " <<<"$out")
[ "$n" = 7 ] && ok "7 warnings (workers, lock limit, battery, DIMM temperature, programs, step, note) all printed" || { bad "warnings printed: $n (want 7): $(grep '^Warning' <<<"$out" | cut -c1-70)"; }
[ $rc = 3 ] && ok "and the run is orange (3)" || bad "warnings run rc $rc"
grep -q "MT_CLI_MAXW >= 8 + 5" "$HERE/../memtest_cli.c" && ok "room for 13 (the controller's most) is a compile-time check" || bad "no static room check"

echo "== the engine argument reaches the engine in both binaries"
env -u DISPLAY -u WAYLAND_DISPLAY timeout 3 "$BIN" --memtest-engine </dev/null >"$TMP/e.out" 2>&1; rc=$?; out=$(tr -d '\0' <"$TMP/e.out")
{ [ $rc != 0 ] && [ $rc != 124 ] && ! grep -q "invalid choice" <<<"$out"; } && ok "sysreport-search --memtest-engine with a closed stdin: exit $rc, no hang" || bad "cli engine arg: rc $rc"
if [ -n "$GUI" ] && [ -x "$GUI" ]; then
    t0=$(date +%s.%N)
    env -u DISPLAY -u WAYLAND_DISPLAY timeout 3 "$GUI" --memtest-engine </dev/null >"$TMP/e.out" 2>&1; rc=$?
    t1=$(date +%s.%N); out=$(tr -d '\0' <"$TMP/e.out")
    { [ $rc != 0 ] && [ $rc != 124 ] && ! grep -q "invalid choice" <<<"$out"; } && awk -v a="$t0" -v b="$t1" 'BEGIN{exit !(b-a < 1.5)}' && ok "t_gui_binary_engine: srs-gui --memtest-engine, closed stdin, no DISPLAY: exit $rc within 1.5 s, no window" || bad "t_gui_binary_engine: rc $rc"
else
    skip "t_gui_binary_engine (no srs-gui)"
fi

srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "FAILURES"
exit $fail
