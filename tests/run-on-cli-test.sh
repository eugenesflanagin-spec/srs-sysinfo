#!/usr/bin/env bash
# tests/run-on-cli-test.sh - SRS 4.3 Task 33: "Run on" on the command line - `--run-on all|ccd0|ccd1` on `bench` (the CPU
# Benchmark modes) and `cachemem` (Cache & Memory). Run it under the GPU-hiding wrapper:
#
#   tests/run-on-cli-test.sh SYSREPORT-SEARCH
#
# What runs, all on MADE-UP CPUs (tests/x3d_fixtures, through SRS_TEST_SYSFS_ROOT with SRS_TESTING=1; this PC's own /sys and
# /proc/cpuinfo are never read for the choice):
#   - the help texts name --run-on; ipi / latency do not take it (unknown option, exit 2);
#   - a bad value (--run-on bogus, ccd2, CCD1) is refused with exit 2 before anything else, on every tree;
#   - ccd0 / ccd1 on CPUs where Run on is not offered are refused with exit 2 and a plain sentence that fits the CPU: one CCD
#     (the 7800X3D tree: "this CPU has one CCD: --run-on is for two-CCD chips"; the Intel tree, one L3, says the same), two L3
#     caches but not AMD (the two-socket Xeon tree), and no L3 cache in /sys at all (an empty tree). Nothing runs: no result
#     file, no Benchmark History line, no pinned thread;
#   - --run-on all is accepted on every CPU (it means "pin nothing"): ONE short Cache & Memory run on the one-CCD tree, with
#     no "Ran on" line and no " ccd=" word in the history;
#   - on the made-up two-CCD 9950X3D tree (CCD 1 = CPUs 8-15,24-30): the start question (no --yes, stdin not a terminal)
#     counts CCD 1's CPU threads, not the whole CPU's; ONE short Cache & Memory run on CCD 1 (L1 only, 0.1 s, 2 threads, the
#     smallest RAM block) and ONE short CPU Benchmark (mode as, 0.1 s, stopped after one CPU by SRS_TEST_BENCH_STOP_ROWS)
#     say "Ran on: CCD 1", the history settings end in " ccd=1", and every pinned thread (SRS_TEST_BENCH_AFFINITY_DUMP)
#     is on CPU 8 or 9 - skipped with a message when this runner may not use CPUs 8 and 9;
#   (cmd_cpu_checks' last-warning buffer, Task 17's request, is tested by behaviour in tests/cpu-cli-test.sh.)
#
# SAFETY: a scratch HOME and all four XDG folders (results and the history go to $HOME/.cache/srs there); a private runtime
# folder (tests/private-runtime.sh: the real /run/user/UID/srs is checked untouched); SRS_TESTING=1 with a quiet made-up
# /proc for the busy figures (SRS_TEST_BUSY_PROC) and the made-up /sys; SRS's GPU service socket points at nothing. The
# only loads are the two runs above (well under a second each) and the --run-on all run, all at nice 19.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
BIN=$(readlink -f "$BIN")
[ -x "$BIN" ] || { echo "no binary: $BIN (run make native)"; exit 2; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srs-runon.XXXXXX") || exit 2
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
. "$SRC/tests/private-runtime.sh" "$TMP"
export LC_ALL=C SRS_TESTING=1 SRS_TEST_BUSY_PROC=$SRC/tests/busy_fixtures/quiet SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
unset SRS_TEST_BENCH_CCD SRS_TEST_BENCH_STOP_ROWS SRS_TEST_BENCH_AFFINITY_DUMP SRS_TEST_SYSFS_ROOT
X3D=$SRC/tests/x3d_fixtures
H=$HOME/.cache/srs/bench-history.tsv
C=$HOME/.cache/srs/bench-cachemem.txt
DUMP=$TMP/affinity
mkdir -p "$TMP/empty-sys"
nok=0 nbad=0
ok()  { printf '  ok    %s\n' "$*"; nok=$((nok + 1)); }
bad() { printf '  FAIL  %s\n' "$*"; nbad=$((nbad + 1)); }
nhist() { [ -f "$H" ] && grep -vc '^time' "$H" || echo 0; }
CM=(cachemem --only l1 --seconds 0.1 --threads 2 --mem-mib 1)
ONE='this CPU has one CCD: --run-on is for two-CCD chips'
NOTAMD='this CPU is not an AMD chip (or /proc/cpuinfo could not be read): --run-on is for two-CCD AMD chips'
NOL3="this CPU's CCDs (its L3 caches) could not be read: --run-on is for two-CCD chips"
# 4.3 final review F1: Zen / Zen+ / Zen 2 (cpu family 23) - the L3 caches are not the CCDs there
OLDAMD='--run-on needs a Ryzen 5000 or newer AMD CPU with two CCDs: on older AMD CPUs the L3 caches are not the CCDs, so SRS cannot tell the CCDs apart'

echo "== help and usage"
"$BIN" bench --help >|"$TMP/h1" 2>&1
grep -qF -- '--run-on all|ccd0|ccd1' "$TMP/h1" && ok "bench --help names --run-on all|ccd0|ccd1" || { bad "bench --help:"; sed 's/^/        /' "$TMP/h1"; }
"$BIN" cachemem --help >|"$TMP/h2" 2>&1
grep -qF -- '--run-on all|ccd0|ccd1' "$TMP/h2" && ok "cachemem --help names it" || { bad "cachemem --help:"; sed 's/^/        /' "$TMP/h2"; }
"$BIN" --help >|"$TMP/h3" 2>&1
[ "$(grep -cF -- '[--run-on all|ccd0|ccd1]' "$TMP/h3")" = 2 ] && ok "the main help names it for bench and cachemem" || bad "main help: $(grep -c -- '--run-on' "$TMP/h3") --run-on lines"
for c in "ipi --run-on all" "latency --run-on all"; do
    # shellcheck disable=SC2086
    "$BIN" $c --yes >|"$TMP/o" 2>&1; rc=$?
    [ $rc = 2 ] && grep -qF "unknown option '--run-on'" "$TMP/o" && ok "$c: unknown option, exit 2" || { bad "$c: exit $rc"; sed 's/^/        /' "$TMP/o"; }
done

echo "== a bad value: exit 2 before anything runs (every tree)"
for tree in 1ccd-7800x3d 2ccd-9950x3d; do
    for v in bogus ccd2 CCD1 ''; do
        for cmd in "bench as" "${CM[*]}"; do
            n0=$(nhist)
            # shellcheck disable=SC2086
            SRS_TEST_SYSFS_ROOT=$X3D/$tree SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP nice -n 19 "$BIN" $cmd --run-on "$v" --yes >|"$TMP/o" 2>&1; rc=$?
            [ $rc = 2 ] && grep -qF "unknown --run-on value '$v' (valid: all, ccd0, ccd1)" "$TMP/o" && [ ! -e "$DUMP" ] && [ "$(nhist)" = "$n0" ] \
                && ok "$tree: ${cmd%% *} --run-on '$v': exit 2, refused, nothing ran" || { bad "$tree: ${cmd%% *} --run-on '$v': exit $rc"; sed 's/^/        /' "$TMP/o"; }
        done
    done
done
"$BIN" bench as --yes --run-on >|"$TMP/o" 2>&1; rc=$?
[ $rc = 2 ] && grep -qF -- '--run-on needs a value' "$TMP/o" && ok "--run-on with no value: exit 2" || { bad "--run-on with no value: exit $rc"; sed 's/^/        /' "$TMP/o"; }

echo "== ccd0 / ccd1 where Run on is not offered: exit 2, a sentence that fits the CPU, nothing ran"
refuse() {   # TREE-ROOT WANT-SENTENCE LABEL
    local root=$1 want=$2 lab=$3 v cmd n0 rc
    for v in ccd1 ccd0; do
        for cmd in "bench as" "${CM[*]}"; do
            n0=$(nhist); rm -f "$DUMP" "$C"
            # shellcheck disable=SC2086
            SRS_TEST_SYSFS_ROOT=$root SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP SRS_TEST_BENCH_STOP_ROWS=1 nice -n 19 "$BIN" $cmd --run-on $v --yes >|"$TMP/o" 2>&1; rc=$?
            [ $rc = 2 ] && grep -qxF "${cmd%% *}: $want" "$TMP/o" && [ ! -e "$DUMP" ] && [ ! -e "$C" ] && [ "$(nhist)" = "$n0" ] && ! grep -q 'Ran on' "$TMP/o" \
                && ok "$lab: ${cmd%% *} --run-on $v: exit 2, '$want'" || { bad "$lab: ${cmd%% *} --run-on $v: exit $rc"; sed 's/^/        /' "$TMP/o"; }
        done
    done
}
refuse "$X3D/1ccd-7800x3d" "$ONE" "one-CCD 7800X3D"
refuse "$X3D/intel" "$ONE" "Intel, one L3"
refuse "$X3D/xeon-2socket" "$NOTAMD" "two-socket Xeon (two L3, not AMD)"
refuse "$TMP/empty-sys" "$NOL3" "no L3 cache in /sys"
refuse "$X3D/zen2-1ccd-2l3" "$OLDAMD" "Ryzen 5 3600 shape (family 23: one CCD, two L3 caches)"
refuse "$X3D/zen2-2ccd-4l3" "$OLDAMD" "Ryzen 9 3900X shape (family 23: two CCDs, four L3 caches)"

echo "== --run-on all: accepted on a one-CCD CPU (pin nothing)"
rm -f "$DUMP" "$C"
SRS_TEST_SYSFS_ROOT=$X3D/1ccd-7800x3d nice -n 19 "$BIN" "${CM[@]}" --run-on all --yes >|"$TMP/all" 2>&1; rc=$?
s=$(tail -1 "$H" 2>/dev/null | cut -f3)
[ $rc = 0 ] && grep -q '^L1 cache' "$TMP/all" && ! grep -q 'Ran on' "$TMP/all" && [[ "$s" == threads=2* && "$s" != *ccd=* ]] \
    && ok "cachemem --run-on all: exit 0, a result, no 'Ran on' line, settings '$s'" || { bad "cachemem --run-on all: exit $rc, settings '$s'"; sed 's/^/        /' "$TMP/all"; }

echo "== the made-up two-CCD 9950X3D tree"
T2=$X3D/2ccd-9950x3d
# the start question (stdin not a terminal: printed, nothing started) counts CCD 1's CPU threads that this process may use
k=$(python3 -I -c 'import os; print(len({8,9,10,11,12,13,14,15,24,25,26,27,28,29,30} & os.sched_getaffinity(0)))')
SRS_TEST_SYSFS_ROOT=$T2 "$BIN" bench as --seconds 1 --run-on ccd1 </dev/null >|"$TMP/ask" 2>&1; rc=$?
if [ "$k" -gt 0 ]; then
    want="on $k CPU thread$([ "$k" = 1 ] || echo s) of CCD 1, 1.0 s per measurement"
    # (the question is wrapped at about 100 columns: joined into one line first; one CPU at a time: 8 x 2 x 1 s + 0.5 s)
    [ $rc = 2 ] && tr '\n' ' ' <"$TMP/ask" | sed 's/  */ /g' | grep -qF "$want" && grep -qF 'not started' "$TMP/ask" \
        && { [ "$k" != 8 ] || tr '\n' ' ' <"$TMP/ask" | grep -qF 'about 16 seconds'; } \
        && ok "bench as, no --yes: the question says '$want'" || { bad "bench question (want '$want'), exit $rc:"; sed 's/^/        /' "$TMP/ask"; }
else
    grep -qF 'SRS may not use the CPUs of CCD 1' "$TMP/ask" && ok "bench as, no --yes: CCD 1's CPUs are not this runner's - refused" || bad "no refusal: $(cat "$TMP/ask")"
fi
SRS_TEST_SYSFS_ROOT=$T2 "$BIN" "${CM[@]}" --run-on ccd0 </dev/null >|"$TMP/ask2" 2>&1; rc=$?
[ $rc = 2 ] && grep -qF 'CCD 0 (V-Cache)' "$TMP/ask2" && ok "cachemem --run-on ccd0, no --yes: the question names CCD 0 (V-Cache)" || { bad "cachemem question, exit $rc:"; sed 's/^/        /' "$TMP/ask2"; }
if ! python3 -I -c 'import os, sys; sys.exit(not {8, 9} <= os.sched_getaffinity(0))'; then
    echo "  skip  CCD 1 of the made-up 2ccd-9950x3d is CPUs 8-15: this runner may not use CPUs 8 and 9 ($(nproc) CPUs allowed)"
else
    rm -f "$DUMP"
    SRS_TEST_SYSFS_ROOT=$T2 SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP nice -n 19 "$BIN" "${CM[@]}" --run-on ccd1 --yes >|"$TMP/cm1" 2>&1; rc=$?
    s=$(tail -1 "$H" | cut -f3)
    [ $rc = 0 ] && grep -qx 'Ran on: CCD 1' "$TMP/cm1" && grep -qx 'Ran on: CCD 1' "$C" && [[ "$s" == *" ccd=1" ]] \
        && ok "cachemem --run-on ccd1: exit 0, 'Ran on: CCD 1' (output and saved result), settings '$s'" || { bad "cachemem --run-on ccd1: exit $rc, settings '$s'"; sed 's/^/        /' "$TMP/cm1"; }
    cpus=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$DUMP" 2>/dev/null | sort -u | tr '\n' ' ')
    [ -n "$cpus" ] && [ -z "$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$DUMP" | grep -vxE '8|9')" ] \
        && ok "every pinned Cache & Memory thread is on CPU 8 or 9: $cpus" || { bad "pinned threads: '$cpus'"; cat "$DUMP" 2>/dev/null | sed 's/^/        /'; }
    rm -f "$DUMP"
    SRS_TEST_SYSFS_ROOT=$T2 SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP SRS_TEST_BENCH_STOP_ROWS=1 nice -n 19 "$BIN" bench as --seconds 0.1 --run-on ccd1 --yes >|"$TMP/b1" 2>&1; rc=$?
    s=$(tail -1 "$H" | cut -f3)
    # (exit 1: SRS_TEST_BENCH_STOP_ROWS stops the run after one CPU, which the CPU Benchmark reports as Stopped)
    [ $rc = 1 ] && grep -qx 'Ran on: CCD 1' "$TMP/b1" && [[ "$s" == "mode=benchmark-as seconds=0.1 cpus=1 ccd=1" ]] \
        && ok "bench as --run-on ccd1: 'Ran on: CCD 1', settings '$s' (exit $rc: stopped after one CPU)" || { bad "bench as --run-on ccd1: exit $rc, settings '$s'"; sed 's/^/        /' "$TMP/b1"; }
    cpus=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$DUMP" 2>/dev/null | sort -u | tr '\n' ' ')
    [ "$cpus" = "8 " ] && ok "the CPU Benchmark's one measured thread was pinned to CPU 8 (CCD 1's first)" || { bad "pinned threads: '$cpus'"; cat "$DUMP" 2>/dev/null | sed 's/^/        /'; }
fi

echo "== a CCD this process may not use (taskset -c 0-7 keeps it off CCD 1's CPUs 8-15,24-30): exit 1, nothing ran"
if ! command -v taskset >/dev/null; then bad "no taskset on this runner"
elif ! python3 -I -c 'import os, sys; sys.exit(not set(range(8)) <= os.sched_getaffinity(0))'; then
    echo "  skip  this runner may not use CPUs 0-7 itself"
else
    for cmd in "bench as" "${CM[*]}"; do
        n0=$(nhist); rm -f "$DUMP" "$C" "$HOME/.cache/srs/bench-benchmark-as.txt"
        before=$(ls -l --time-style=+%s.%N "$HOME/.cache/srs" 2>/dev/null | md5sum)
        # shellcheck disable=SC2086
        SRS_TEST_SYSFS_ROOT=$T2 SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP SRS_TEST_BENCH_STOP_ROWS=1 nice -n 19 taskset -c 0-7 "$BIN" $cmd --run-on ccd1 --yes >|"$TMP/ts" 2>&1; rc=$?
        [ $rc = 1 ] && grep -qF 'SRS may not use the CPUs of CCD 1 (taskset or a cgroup keeps it off them). Run it on the whole CPU.' "$TMP/ts" \
            && ! grep -q 'could not allocate' "$TMP/ts" && ! grep -q 'Ran on' "$TMP/ts" && [ ! -e "$DUMP" ] && [ ! -e "$C" ] && [ ! -e "$HOME/.cache/srs/bench-benchmark-as.txt" ] && [ "$(nhist)" = "$n0" ] \
            && [ "$(ls -l --time-style=+%s.%N "$HOME/.cache/srs" 2>/dev/null | md5sum)" = "$before" ] \
            && ok "${cmd%% *} --run-on ccd1 under taskset -c 0-7: exit 1, 'SRS may not use the CPUs of CCD 1', no result, no history line, nothing pinned" \
            || { bad "${cmd%% *} under taskset: exit $rc"; sed 's/^/        /' "$TMP/ts"; }
    done
fi

echo "== the question only (no --yes, stdin not a terminal: nothing runs) for modes pc and dd: count and time follow CCD 1"
# expected values from the whole-CPU question on the same runner: pc keeps the CCD's share of the physical cores and the
# same time (all at once); dd takes all of CCD 1's k threads and one core (two threads) at a time: time = cores x 2 x 1 s + 0.5
q() { "$BIN" bench "$1" --seconds 1 ${2:+--run-on $2} </dev/null 2>&1 | tr '\n' ' ' | sed 's/  */ /g'; }
if [ "$k" -gt 0 ]; then
    for m in pc dd; do
        SRS_TEST_SYSFS_ROOT=$T2 q $m >|"$TMP/qw"; SRS_TEST_SYSFS_ROOT=$T2 q $m ccd1 >|"$TMP/qc"
        want=$(python3 -I - "$m" "$k" "$TMP/qw" <<'PY'
import os, re, sys
m, k, w = sys.argv[1], int(sys.argv[2]), open(sys.argv[3]).read()
n = int(re.search(r" on (\d+) CPU thread", w).group(1)); ncpu = os.cpu_count()
nk = k if n >= ncpu else max(1, (n * k + ncpu // 2) // ncpu)
if m == "pc":
    t = re.search(r"per measurement: (.*?)\. ", w).group(1)
else:
    cores = (k + 1) // 2 if "two halves of one core" in w else k
    s = cores * 2 * 1.0 + 0.5
    t = "under a second" if s < 1 else "about a second" if s < 1.5 else "about %.0f seconds" % s if s < 90 else "about %.0f minutes" % (s / 60)
print("on %d CPU thread%s of CCD 1, 1.0 s per measurement: %s." % (nk, "" if nk == 1 else "s", t))
PY
)
        grep -qF "$want" "$TMP/qc" && grep -qF 'not started' "$TMP/qc" && ok "bench $m --run-on ccd1, the question: '$want'" \
            || { bad "bench $m question, want '$want':"; sed 's/^/        /' "$TMP/qc"; }
    done
else
    echo "  skip  this runner may not use any CPU of CCD 1 (8-15,24-30)"
fi

# (cmd_cpu_checks keeps its last warning in a buffer as long as the warning itself: this was a source check here; since the
# 4.3 review (M5) it is a behaviour test on the made-up CPU - tests/cpu-cli-test.sh, "a joined warning ... is printed once")

srs_rt_check && nok=$((nok + 1)) || bad "the real runtime folder changed"
echo "run-on-cli: $nok ok, $nbad bad"
[ "$nbad" = 0 ] && echo "ALL OK" || exit 1
