#!/usr/bin/env bash
# tests/load-gate-test.sh - load_gate.c, the one cross-chain load gate (SRS 4.0, contract section 7), through
# tests/load_gate_harness.c. Every lock-file row with a fake lock: a child process (the harness, "hold") holds
# core-cycler.lock / co-search.lock / memtest.lock / cpu-check.lock / cpu-write.lock in a scratch $XDG_STATE_HOME, and for
# every kind of load the harness prints lg_blocked, lg_ask and both whys. Asserted:
#   - the matrix, cell by cell (the whole nine-kind vector of lg_blocked and of lg_ask for each running load, zeros too);
#   - a lock of self's own kind is never reported by lg_blocked(self) (the caller took it first);
#   - a bench.lock of another live process gives Ask, never R, to the heavy loads; a stale one (dead PID) nothing;
#   - bench-why (chain B's R2): "another SRS benchmark (cachemem, PID <child pid>)";
#   - own-process-lock (chain B's R1): this process's own memtest.lock refuses Stress & Burnin and a benchmark here too;
#   - every why names the load; the order: this process's rows, then the lock files;
#   - the live CPU session (AM-3): cpu-write.lock refuses only the CO search; co-search.lock and core-cycler.lock refuse
#     LG_CPU_WRITE.
# The in-process probes and the SRS Burner search are stand-ins in the harness (LG_FAKE_BURN / LG_FAKE_GPU /
# LG_FAKE_SEARCH); their own tests cover the real ones. Nothing here starts a load. A private runtime folder and
# bench.lock (SRS_TEST_BENCH_LOCK); only processes this script started are stopped, by their PID.
#
#   tests/load-gate-test.sh LOAD-GATE-HARNESS
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
H=${1:-}
[ -x "$H" ] || { echo "usage: $0 LOAD-GATE-HARNESS"; exit 2; }
TMP=$(mktemp -d)
HP=; HP2=; BP=
cleanup() {
    [ -n "$HP" ] && kill "$HP" 2>/dev/null
    [ -n "$HP2" ] && kill "$HP2" 2>/dev/null
    [ -n "$BP" ] && kill "$BP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock SRS_TESTING=1
unset LG_FAKE_BURN LG_FAKE_GPU LG_FAKE_SEARCH
. "$(dirname "$0")/private-runtime.sh" "$TMP"
mkdir -p "$HOME" "$XDG_STATE_HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
KINDS=(STRESS GPU BENCH BURNER_SEARCH CYCLER CO_SEARCH MEMTEST CPU_CHECK CPU_WRITE)

# hold NAME [2]: a child process takes the run lock NAME and keeps it (HP, or HP2 with 2)
hold() {
    local r=$TMP/ready.$1 p i
    rm -f "$r"
    "$H" hold "$1" "$r" & p=$!
    if [ "${2:-}" = 2 ]; then HP2=$p; else HP=$p; fi
    for i in $(seq 1 100); do
        [ -e "$r" ] && return 0
        kill -0 "$p" 2>/dev/null || break
        sleep 0.05
    done
    bad "the holder of $1 did not start"
    return 1
}
release() {
    [ -n "$HP" ] && { kill "$HP" 2>/dev/null; wait "$HP" 2>/dev/null; }
    [ -n "$HP2" ] && { kill "$HP2" 2>/dev/null; wait "$HP2" 2>/dev/null; }
    HP=; HP2=
}

M=
# matrix [OWN-LOCK]: the harness's table into M
matrix() { M=$("$H" matrix "$@"); }
# field KIND N: column N (2 = blocked, 3 = ask, 4 = blocked why, 5 = ask why) of KIND's line
field() { awk -F'\t' -v k="$1" -v n="$2" '$1 == k { print $n }' <<<"$M"; }

# expect LABEL BLOCKED-VECTOR ASK-VECTOR NAME: the vectors are nine 0/1, in the order of KINDS; every 1 has a why that
# names NAME, every 0 an empty why
expect() {
    local label=$1 bv=$2 av=$3 name=$4 i k b a bw aw err=
    for i in "${!KINDS[@]}"; do
        k=${KINDS[$i]}
        b=$(field "$k" 2); a=$(field "$k" 3); bw=$(field "$k" 4); aw=$(field "$k" 5)
        [ "$b" = "${bv:$i:1}" ] || err+=" $k:blocked=$b(want ${bv:$i:1})"
        [ "$a" = "${av:$i:1}" ] || err+=" $k:ask=$a(want ${av:$i:1})"
        if [ "$b" = 1 ]; then grep -qF -- "$name" <<<"$bw" || err+=" $k:blocked-why='$bw'"
        else [ -z "$bw" ] || err+=" $k:blocked-why-not-empty='$bw'"; fi
        if [ "$a" = 1 ]; then grep -qF -- "$name" <<<"$aw" || err+=" $k:ask-why='$aw'"
        else [ -z "$aw" ] || err+=" $k:ask-why-not-empty='$aw'"; fi
    done
    if [ -z "$err" ]; then ok "$label: blocked $bv, ask $av, each why names \"$name\""; else bad "$label:$err"; fi
}
#                    S G B B C C M C W        S = STRESS, G = GPU, B = BENCH, B = BURNER_SEARCH, C = CYCLER,
#                    T P E S Y O E H R            C = CO_SEARCH, M = MEMTEST, C = CPU_CHECK, W = CPU_WRITE

echo "== nothing runs"
matrix
expect "nothing runs" 000000000 000000000 ""
[ "$(field BADKIND 2)$(field BADKIND 3)" = 00 ] && [ -z "$(field BADKIND 4)$(field BADKIND 5)" ] \
    && ok "a kind that does not exist: neither refused nor asked, empty why" || bad "bad kind: $(grep BADKIND <<<"$M")"
[ ! -e "$XDG_STATE_HOME/srs" ] && ok "probing made no file or folder (no lock file = no run)" || bad "made: $(ls -la "$XDG_STATE_HOME/srs")"

echo "== this process's rows (stand-ins): Stress & Burnin, a GPU test"
LG_FAKE_BURN=1 matrix
expect "Stress & Burnin running here" 000011111 000000000 "Stress & Burnin"
LG_FAKE_GPU=1 matrix
expect "a GPU test running here" 000011111 000000000 "a GPU test"

echo "== an SRS Burner search (stand-in for gtr_running)"
LG_FAKE_SEARCH=1 matrix
expect "an SRS Burner search runs (its own row skipped for LG_BURNER_SEARCH)" 000011111 000000000 "an SRS Burner search"

echo "== the lock-file rows: a child process holds each lock"
hold core-cycler.lock && { matrix; release; }
expect "core-cycler.lock held" 111101111 000000000 "a Core Cycler run"
hold co-search.lock && { matrix; release; }
expect "co-search.lock held" 111110111 000000000 "a CO search"
hold memtest.lock && { matrix; release; }
expect "memtest.lock held" 111111011 000000000 "a Memory Test run"
hold cpu-check.lock && { matrix; release; }
expect "cpu-check.lock held" 111111101 000000000 "a CPU check"
hold cpu-write.lock && { matrix; release; }
expect "cpu-write.lock held (AM-3)" 000001000 000000000 "a live CPU setting session"
matrix
expect "every lock let go again (lock files left, nobody holds them)" 000000000 000000000 ""

echo "== the live CPU session (AM-3), the brief's cells one by one"
hold cpu-write.lock && { matrix; release; }
[ "$(field CO_SEARCH 2)" = 1 ] && grep -qF "a live CPU setting session" <<<"$(field CO_SEARCH 4)" \
    && ok "cpu-write.lock: lg_blocked(LG_CO_SEARCH) = 1, why: $(field CO_SEARCH 4)" || bad "CO_SEARCH: $(grep ^CO_SEARCH <<<"$M")"
[ "$(field CYCLER 2)$(field MEMTEST 2)$(field CPU_CHECK 2)$(field BURNER_SEARCH 2)$(field STRESS 2)" = 00000 ] \
    && ok "cpu-write.lock: lg_blocked of CYCLER, MEMTEST, CPU_CHECK, BURNER_SEARCH, STRESS = 0" || bad "cpu-write others: $M"
[ "$(field CPU_WRITE 2)" = 0 ] && ok "cpu-write.lock alone: lg_blocked(LG_CPU_WRITE) = 0 (its own row skipped)" || bad "CPU_WRITE own: $M"
hold co-search.lock && { matrix; release; }
[ "$(field CPU_WRITE 2)" = 1 ] && grep -qF "a CO search" <<<"$(field CPU_WRITE 4)" \
    && ok "co-search.lock: lg_blocked(LG_CPU_WRITE) = 1, why: $(field CPU_WRITE 4)" || bad "CPU_WRITE vs co-search: $M"
hold core-cycler.lock && { matrix; release; }
[ "$(field CPU_WRITE 2)" = 1 ] && grep -qF "a Core Cycler run" <<<"$(field CPU_WRITE 4)" \
    && ok "core-cycler.lock: lg_blocked(LG_CPU_WRITE) = 1 (section 7's heavy-load cell)" || bad "CPU_WRITE vs cycler: $M"

echo "== bench.lock of another process: Ask, never R"
sleep 60 & BP=$!
echo "$BP cachemem" >"$SRS_TEST_BENCH_LOCK"
matrix
expect "bench.lock of a live other process" 000000000 111011111 "another SRS benchmark (cachemem, PID $BP)"
[ "$(field MEMTEST 3)" = 1 ] && grep -qF "another SRS benchmark (cachemem, PID $BP)" <<<"$(field MEMTEST 5)" \
    && ok "bench-why (B's R2): lg_ask(LG_MEMTEST) = 1, why: $(field MEMTEST 5)" || bad "bench-why: $(grep ^MEMTEST <<<"$M")"
for k in CYCLER CO_SEARCH MEMTEST CPU_CHECK; do
    [ "$(field $k 2)" = 0 ] || bad "$k is refused (R) by bench.lock: it must only ask"
done
[ "$(field CYCLER 2)$(field CO_SEARCH 2)$(field MEMTEST 2)$(field CPU_CHECK 2)" = 0000 ] && ok "the heavy loads are asked, never refused, by bench.lock"
hold core-cycler.lock && { matrix; release; }
[ "$(field MEMTEST 2)$(field MEMTEST 3)" = 11 ] && grep -qF "a Core Cycler run" <<<"$(field MEMTEST 4)" \
    && grep -qF "another SRS benchmark (cachemem" <<<"$(field MEMTEST 5)" \
    && ok "core-cycler.lock and bench.lock together: MEMTEST refused for the Core Cycler and asked for the benchmark" || bad "both: $M"
kill "$BP"; wait "$BP" 2>/dev/null; dead=$BP; BP=
echo "$dead cachemem" >"$SRS_TEST_BENCH_LOCK"
matrix
expect "a stale bench.lock (its process is gone)" 000000000 000000000 ""
rm -f "$SRS_TEST_BENCH_LOCK"

echo "== own-process-lock (B's R1): this process holds memtest.lock itself"
matrix memtest.lock
[ "$(field STRESS 2)" = 1 ] && grep -qF "a Memory Test run" <<<"$(field STRESS 4)" \
    && ok "lg_blocked(LG_STRESS) = 1 in the lock's own process, why: $(field STRESS 4)" || bad "own STRESS: $(grep ^STRESS <<<"$M")"
[ "$(field BENCH 2)" = 1 ] && grep -qF "a Memory Test run" <<<"$(field BENCH 4)" \
    && ok "lg_blocked(LG_BENCH) = 1 in the lock's own process, why names the Memory Test" || bad "own BENCH: $(grep ^BENCH <<<"$M")"
expect "memtest.lock held by this process" 111111011 000000000 "a Memory Test run"
matrix co-search.lock
expect "co-search.lock taken first by this process (take, then check)" 111110111 000000000 "a CO search"

echo "== the order: this process's rows before the lock files; lock files in their order"
hold core-cycler.lock && { LG_FAKE_BURN=1 matrix; release; }
grep -qF "Stress & Burnin" <<<"$(field MEMTEST 4)" && ok "Stress & Burnin here and core-cycler.lock: the why names Stress & Burnin first" \
    || bad "order 1: $(grep ^MEMTEST <<<"$M")"
hold memtest.lock && hold core-cycler.lock 2 && { matrix; release; }
grep -qF "a Core Cycler run" <<<"$(field CO_SEARCH 4)" && ok "core-cycler.lock and memtest.lock: the CO search's why names the Core Cycler" \
    || bad "order 2: $(grep ^CO_SEARCH <<<"$M")"
release

echo "== why says where to stop the other load"
hold co-search.lock && { matrix; release; }
grep -qF "press Stop on its page" <<<"$(field MEMTEST 4)" && ok "lock rows: \"$(field MEMTEST 4)\"" || bad "where: $(field MEMTEST 4)"
LG_FAKE_BURN=1 matrix
grep -qiF "stop it" <<<"$(field CYCLER 4)" && ok "this process's rows: \"$(field CYCLER 4)\"" || bad "where: $(field CYCLER 4)"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "load-gate test: ALL OK" || echo "load-gate test: FAILED"
exit $fail
