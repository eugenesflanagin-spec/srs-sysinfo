#!/usr/bin/env bash
# tests/busy-bench-test.sh - 4.3 (spec 8): every benchmark result says when another program was busy during the run, and
# the Benchmark History file carries the figures (five more columns after "build").
#
#   tests/busy-bench-test.sh SYSREPORT-SEARCH          (make test-busy; run it under the GPU-hiding wrapper)
#
# What runs: a structural check of the source (every benchmark engine that writes a result starts the busy sampler, with
# the right kind), then the shortest CLI benchmark (prime --limit 1e8 --threads 2, well under a second) twice with
# SRS_TESTING=1 and a MADE-UP /proc for the busy figures (SRS_TEST_BUSY_PROC, tests/busy_fixtures/): "run" has a program
# using 58 % of one core, "quiet" has none. The real /proc is never read for the figures. HOME, XDG_CACHE_HOME and
# XDG_CONFIG_HOME are a throw-away folder (the result files and the run history are written under $HOME/.cache/srs), so the
# real run history is never touched; tests/private-runtime.sh keeps the run's lock out of the real runtime folder.
# 4.3 Task 20: the same two runs check "vs last" / "vs best": between them an earlier, quiet run of the same options and
# build is made up in the rows file ($HOME/.cache/srs/bench-rows.tsv, the throw-away folder), so the second result
# compares with the first (busy: marked) and with that made-up best; the Benchmark History item's JSON
# ('-save=[bench-history:json]') has vs_last_pct and vs_best_pct for the newest run; Efficiency's old line is gone.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
BIN=$(readlink -f "$BIN")
[ -x "$BIN" ] || { echo "no binary: $BIN (run make native)"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"
mkdir -p "$HOME"
H=$HOME/.cache/srs/bench-history.tsv
P=$HOME/.cache/srs/bench-prime.txt
FX=$SRC/tests/busy_fixtures
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
last() { tail -1 "$H" | cut -f"$1"; }
WARN='Warning: another program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower'

echo "== source: every engine that writes a result starts the busy sampler (one busy_begin per bench_save_render call)"
cd "$SRC" || exit 2
for f in bench.c bench_*.c; do
    [ "$f" = bench_cmp.c ] && continue
    nr=$(grep -v '^ *\(/\*\|\*\)' "$f" | grep -E 'bench_save_render\(' | grep -vc 'const char \*name')
    [ "$nr" -gt 0 ] || continue
    nb=$(grep -cE 'busy_begin\(BUSY_(CPU|IO)_RUN\)' "$f")
    case $f in bench_storage.c|bench_net.c|bench_gpu.c|bench_gpuburn.c|bench_gpucompare.c) want=IO no=CPU;; *) want=CPU no=IO;; esac
    nw=$(grep -c "busy_begin(BUSY_${want}_RUN)" "$f")
    if [ "$nb" -ge "$nr" ] && [ "$nw" = "$nb" ]; then ok "$f: $nr result(s), $nb busy_begin(BUSY_${want}_RUN)"
    else bad "$f: $nr bench_save_render call(s), $nb busy_begin call(s), $nw of them BUSY_${want}_RUN (none may be BUSY_${no}_RUN)"; fi
    # the warning goes under each result's title: every title (so_siv_header; the Network benchmark prints its own) is
    # followed at once by bench_busy_note(o)
    nt=$(grep -cE 'so_siv_header\(o,|"srs-gui - Network benchmark' "$f")
    nn=$(grep -cE '^ *bench_busy_note\(o\);' "$f")
    na=$(grep -A4 -E 'so_siv_header\(o,|"srs-gui - Network benchmark' "$f" | grep -cE '^ *bench_busy_note\(o\);')
    [ "$nt" -gt 0 ] && [ "$nn" = "$nt" ] && [ "$na" = "$nt" ] && ok "$f: $nt title(s), each followed by bench_busy_note" \
        || bad "$f: $nt title(s), $nn bench_busy_note call(s), $na right after a title"
    # 4.3 Task 20: every result compares its rows (bench_cmp_run, before the result is rendered) and shows them (bench_cmp_show)
    nc=$(grep -v '^ *\(/\*\|\*\)' "$f" | grep -cE '^ *bench_cmp_run\(')
    ns=$(grep -v '^ *\(/\*\|\*\)' "$f" | grep -cE '^ *bench_cmp_show\(o,')
    [ "$nc" -ge "$nr" ] && [ "$ns" -ge "$nt" ] && ok "$f: $nc bench_cmp_run, $ns bench_cmp_show" \
        || bad "$f: $nr result(s), $nt title(s): $nc bench_cmp_run call(s), $ns bench_cmp_show call(s)"
    # fix round 1 (I1): no result saves its rows unconditionally - every save flag names the run's Stop (and error) state, so
    # a Stopped run is compared but never saved (busy_unit.c's t_cmp_rows checks that save 0 writes nothing)
    n1=$(grep -v '^ *\(/\*\|\*\)' "$f" | grep -E '^ *bench_cmp_run\(' | grep -cE ', *1\);')
    nstop=$(grep -v '^ *\(/\*\|\*\)' "$f" | grep -E '^ *bench_cmp_run\(' | grep -ciE 'cancel|stop|rc == 0')
    [ "$n1" = 0 ] && [ "$nstop" = "$nc" ] && ok "$f: every bench_cmp_run's save flag depends on the run's Stop state" \
        || bad "$f: $n1 bench_cmp_run with save 1, $nstop of $nc name the Stop state"
done
n=$(grep -c "Compared with the run before" cpu_checks.c)
[ "$n" = 0 ] && ok "cpu_checks.c: Efficiency's \"Compared with the run before\" line is gone (vs last / vs best instead)" || bad "cpu_checks.c: $n \"Compared with the run before\""
grep -q 'bcmp_save("efficiency"' cpu_checks.c && ok "cpu_checks.c: Efficiency saves its work-per-joule row" || bad "cpu_checks.c: no bcmp_save of Efficiency's row"
cd - >/dev/null || exit 2

echo "== prime under a made-up /proc where amiberry used 58 % of one core"
SRS_TESTING=1 SRS_TEST_BUSY_PROC=$FX/run "$BIN" prime --limit 1e8 --threads 2 --yes >|"$TMP/out1" 2>&1
grep -qF "$WARN" "$TMP/out1" && ok "the result says so: $WARN" || { bad "no busy line in the output:"; sed 's/^/        /' "$TMP/out1"; }
[ -f "$P" ] && grep -qF "$WARN" "$P" && ok "... and so does the saved result (bench-prime.txt)" || bad "no busy line in $P"
# under the title: line 1 the title, line 2 empty, line 3 the warning, line 4 empty; exactly once
for w in "$TMP/out1" "$P"; do
    [ -f "$w" ] || continue
    [[ "$(sed -n 1p "$w")" == *"Prime sieve"* ]] && [ -z "$(sed -n 2p "$w")" ] && [ "$(sed -n 3p "$w")" = "$WARN" ] && [ -z "$(sed -n 4p "$w")" ] \
        && ok "$(basename "$w"): the line is right under the title" || bad "$(basename "$w"): lines 1-4: $(sed -n 1,4p "$w" | tr '\n' '|')"
    [ "$(grep -c 'another program' "$w")" = 1 ] && ok "$(basename "$w"): exactly once" || bad "$(basename "$w"): $(grep -c 'another program' "$w") busy lines"
done
hdr=$(head -1 "$H" 2>/dev/null)
[ "$hdr" = "$(printf 'time\ttest\tsettings\tresult\tbuild\tother_cpu_pct\tbusiest\tbusiest_core_pct\tmem_mts\tmb_bytes')" ] \
    && ok "history header: 10 names" || bad "history header: '$hdr'"
nf=$(tail -1 "$H" | awk -F'\t' '{print NF}')
[ "$nf" = 10 ] && ok "history row: 10 columns" || bad "history row: $nf columns: $(tail -1 "$H")"
tail -1 "$H" | grep -qP '\t\t|^\t|\t$' && bad "history row has an empty field" || ok "no empty field"
[ "$(last 2)" = prime ] && ok "test prime" || bad "test '$(last 2)'"
[ "$(last 6)" = 6 ] && ok "other_cpu_pct 6 (6.125 % from the made-up /proc/stat)" || bad "other_cpu_pct '$(last 6)'"
[ "$(last 7)" = amiberry ] && ok "busiest amiberry" || bad "busiest '$(last 7)'"
[ "$(last 8)" = 58 ] && ok "busiest_core_pct 58" || bad "busiest_core_pct '$(last 8)'"
[ "$(last 9)" = - ] && [ "$(last 10)" = - ] && ok "mem_mts and mb_bytes '-' (not a Cache & Memory run)" || bad "mem_mts '$(last 9)' mb_bytes '$(last 10)'"

R=$HOME/.cache/srs/bench-rows.tsv
echo "== the rows file after the first run (4.3 Task 20)"
[ "$(head -1 "$R" 2>/dev/null)" = "$(printf 'time\ttest\toptions\tflavour\tboot_id\tbusy\trow\tvalue\tdir')" ] && ok "rows header" || bad "rows header: '$(head -1 "$R" 2>/dev/null)'"
r1=$(grep -P '^[^\t]*\tprime\t' "$R" 2>/dev/null)
[ "$(printf '%s\n' "$r1" | grep -c .)" = 1 ] && ok "one prime row: $(printf '%s' "$r1" | tr '\t' '|')" || bad "prime rows: '$r1'"
[ "$(printf '%s' "$r1" | cut -f3)" = "limit=100000000 threads=2" ] && ok "options = the history's settings" || bad "options '$(printf '%s' "$r1" | cut -f3)'"
[ "$(printf '%s' "$r1" | cut -f6)" = 1 ] && [ "$(printf '%s' "$r1" | cut -f7)" = time ] && [ "$(printf '%s' "$r1" | cut -f9)" = -1 ] \
    && ok "busy 1 (the made-up busy /proc), row time, dir -1 (lower is better)" || bad "busy/row/dir: $(printf '%s' "$r1" | cut -f6-9)"
grep -q 'vs last' "$TMP/out1" && grep -qE '^Time +[0-9.]+ s +- +-$' "$TMP/out1" && ok "first run: the table is there, nothing to compare with yet (-)" \
    || { bad "first run's comparison table:"; grep -A3 'Compared with' "$TMP/out1" | sed 's/^/        /'; }
# a made-up earlier quiet run of the same options and build: 4 x as slow as run 1 (a sub-second run's own spread stays well
# inside that), before it in the file
v1=$(printf '%s' "$r1" | cut -f8)
seed=$(printf '%s' "$r1" | awk -F'\t' -v OFS='\t' '{ $1 = "2026-01-01 00:00:00.000"; $6 = 0; $8 = $8 * 4; print }')
{ head -1 "$R"; printf '%s\n' "$seed"; tail -n +2 "$R"; } >|"$TMP/rows" && cp "$TMP/rows" "$R"

echo "== prime under a quiet made-up /proc"
SRS_TESTING=1 SRS_TEST_BUSY_PROC=$FX/quiet "$BIN" prime --limit 1e8 --threads 2 --yes >|"$TMP/out2" 2>&1
grep -q 'Primes found' "$TMP/out2" && ok "the run gave a result" || bad "no result: $(head -5 "$TMP/out2")"
grep -q 'another program' "$TMP/out2" && bad "a busy line on a quiet PC: $(grep 'another program' "$TMP/out2")" || ok "no busy line"
grep -q 'another program' "$P" && bad "a busy line in the saved result of a quiet run" || ok "... and none in the saved result"
nf=$(tail -1 "$H" | awk -F'\t' '{print NF}')
[ "$nf" = 10 ] && ok "history row: 10 columns" || bad "history row: $nf columns: $(tail -1 "$H")"
[ "$(last 6)" = 0 ] && ok "other_cpu_pct 0 (measured, nothing else ran)" || bad "other_cpu_pct '$(last 6)'"
[ "$(last 7)" = - ] && [ "$(last 8)" = - ] && ok "busiest and busiest_core_pct '-'" || bad "busiest '$(last 7)' busiest_core_pct '$(last 8)'"
[ "$(grep -vc '^time' "$H")" = 2 ] && [ "$(grep -c '^time' "$H")" = 1 ] && ok "two runs, one header" || bad "lines: $(wc -l <"$H")"

echo "== the second result: vs last (the busy first run) and vs best (the made-up quiet run) with numbers (4.3 Task 20)"
PCT='[-+]?[0-9]+[.,][0-9] %'
for w in "$TMP/out2" "$P"; do
    grep -qE '^Compared with earlier runs' "$w" && grep -qE '^Row +This run +vs last +vs best$' "$w" \
        && ok "$(basename "$w"): a Compared with earlier runs table (Row, This run, vs last, vs best)" || { bad "$(basename "$w"): no comparison table"; sed 's/^/        /' "$w"; }
    row=$(grep -E '^Time .* %' "$w")   # the comparison row (the result's own table has a "Time" line too)
    printf '%s' "$row" | grep -qE "^Time +[0-9.]+ s +$PCT( ~)? \(busy\) +$PCT( ~)?$" && ok "$(basename "$w"): $row" || bad "$(basename "$w"): time row '$row'"
    grep -q 'vs last: that run was marked busy' "$w" && ok "$(basename "$w"): the busy last run is named in words" || bad "$(basename "$w"): no busy-last note"
done
best=$(grep -E '^Time .* %' "$TMP/out2" | awk '{ print $(NF-1) }')
awk -v b="${best/,/.}" 'BEGIN { exit !(b + 0 < -30 && b + 0 > -95) }' && ok "vs best $best % (against the made-up run 4 x as slow: about -75 %)" || bad "vs best '$best'"
[ "$(grep -cP '^[^\t]*\tprime\t' "$R")" = 3 ] && [ "$(tail -1 "$R" | cut -f6)" = 0 ] && ok "rows file: 3 prime rows, the newest not busy" || bad "rows: $(cat "$R")"

echo "== the Benchmark History item's JSON: vs_last_pct / vs_best_pct of the newest run of each test"
"$BIN" '-save=[bench-history:json]' >|"$TMP/json" 2>&1
grep -E '^\{' "$TMP/json" >|"$TMP/json1"
python3 -I - "$TMP/json1" <<'PY' && ok "JSON: prime's newest run has vs_last_pct and vs_best_pct (numbers), options and row" || { bad "JSON:"; sed 's/^/        /' "$TMP/json"; }
import json, sys
d = json.loads(open(sys.argv[1]).read())
t = [x for x in d["newest_runs"] if x["test"] == "prime"]
assert len(t) == 1, t
r = t[0]["rows"][0]
assert t[0]["options"] == "limit=100000000 threads=2", t[0]
assert r["row"] == "time" and r["dir"] == -1 and r["value"] > 0, r
assert isinstance(r["vs_last_pct"], (int, float)) and isinstance(r["vs_best_pct"], (int, float)), r
assert r["last_busy"] is True and r["older_run"] is False and -95 < r["vs_best_pct"] < -30, r
PY
"$BIN" '-save=[bench-history]' >|"$TMP/view" 2>&1
grep -E '^prime +limit=100000000 threads=2 +time ' "$TMP/view" | grep -qE "$PCT.*$PCT" && ok "text view: the newest prime run with its options key and both cells" \
    || { bad "text view: no compared newest run"; grep -A4 'Newest run' "$TMP/view" | sed 's/^/        /'; }

echo "== the Benchmark History view marks the busy run"
"$BIN" '-save=[bench-history]' >|"$TMP/view" 2>&1
grep -q 'Other programs' "$TMP/view" && ok "an Other programs column" || bad "no Other programs column"
grep 'prime' "$TMP/view" | grep -q 'BUSY: 6 % of the CPU, amiberry 58 % of one core' && ok "busy run: BUSY: 6 % of the CPU, amiberry 58 % of one core" \
    || bad "busy run not marked: $(grep prime "$TMP/view")"
[ "$(grep 'prime' "$TMP/view" | grep -c 'BUSY')" = 1 ] && ok "the quiet run is not marked" || bad "BUSY rows: $(grep -c BUSY "$TMP/view")"
grep 'prime' "$TMP/view" | grep -v BUSY | grep -q '0 % of the CPU' && ok "quiet run: 0 % of the CPU" || bad "quiet row: $(grep prime "$TMP/view" | grep -v BUSY)"

# 4.3 Task 31 (spec F4): "Run on" one CCD. The CLI's choice is the test hook SRS_TEST_BENCH_CCD until Task 33's --run-on;
# the made-up two-CCD 9950X3D tree (tests/x3d_fixtures/2ccd-9950x3d: CCD 1 = CPUs 8-15,24-30) via SRS_TEST_SYSFS_ROOT.
# ONE short Cache & Memory run (L1 only, 0.1 s a test, 2 threads, the smallest RAM block) on CCD 1: Ran on: CCD 1, ccd=1 in
# the history and the rows file, and every pinned thread's Cpus_allowed_list (SRS_TEST_BENCH_AFFINITY_DUMP: the workers, and
# the calling thread while it measures the clock and runs Latency) on CCD 1's CPUs only.
# Then the one-CCD 7800X3D tree with CCD 1 / CCD 0 chosen (settings from another PC): refused before anything starts.
echo "== Run on one CCD (Task 31)"
X3D=$SRC/tests/x3d_fixtures
DUMP=$TMP/affinity
if ! grep -q SRS_TEST_BENCH_CCD "$BIN"; then
    bad "the binary has no Run on test hook (SRS_TEST_BENCH_CCD) - nothing run"   # never a real whole-CPU run in its place
else
  # the CCD 1 run needs CPUs 8 and 9 that this process may use (the engine leaves out CPUs taskset / a cgroup forbid)
  if ! python3 -I -c 'import os, sys; sys.exit(not {8, 9} <= os.sched_getaffinity(0))'; then
    echo "  skip  CCD 1 of the made-up 2ccd-9950x3d is CPUs 8-15: this runner may not use CPUs 8 and 9 ($(nproc) CPUs allowed)"
  else
    nh=$(grep -vc '^time' "$H")
    SRS_TESTING=1 SRS_TEST_BUSY_PROC=$FX/quiet SRS_TEST_SYSFS_ROOT=$X3D/2ccd-9950x3d SRS_TEST_BENCH_CCD=1 SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP \
        "$BIN" cachemem --only l1 --seconds 0.1 --threads 2 --mem-mib 1 --yes >|"$TMP/ccd1" 2>&1
    rc=$?
    C=$HOME/.cache/srs/bench-cachemem.txt
    [ $rc = 0 ] && grep -q '^L1 cache' "$TMP/ccd1" && ok "the CCD 1 run gave a result (exit 0)" || { bad "CCD 1 run: exit $rc"; sed 's/^/        /' "$TMP/ccd1"; }
    grep -qx 'Ran on: CCD 1' "$TMP/ccd1" && ok "the result says: Ran on: CCD 1" || bad "no 'Ran on: CCD 1' line in the output"
    [ -f "$C" ] && grep -qx 'Ran on: CCD 1' "$C" && ok "... and so does the saved result (bench-cachemem.txt)" || bad "no 'Ran on: CCD 1' in $C"
    [ "$(grep -vc '^time' "$H")" = $((nh + 1)) ] && [ "$(last 2)" = cachemem ] && ok "one more history line, test cachemem" || bad "history: $(tail -1 "$H")"
    s=$(last 3)
    [[ "$s" == "threads=2 seconds=0.1 code="*" mem=1MiB partial ccd=1" ]] && ok "history settings end with ccd=1: $s" || bad "history settings '$s'"
    ro=$(grep -P '^[^\t]*\tcachemem\t' "$R" | tail -1 | cut -f3)
    [ "$ro" = "$s" ] && ok "the rows file's options = the history's settings (ccd=1: compared only with CCD 1 runs)" || bad "rows options '$ro' vs '$s'"
    if [ -s "$DUMP" ]; then
        nw=$(grep -c '^Cpus_allowed_list:' "$DUMP")
        cpus=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$DUMP" | sort -u | tr '\n' ' ')
        outside=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$DUMP" | grep -vxE '(8|9|1[0-5]|2[4-9]|30)')
        [ "$nw" -ge 2 ] && [ -z "$outside" ] && ok "$nw pinned-thread affinities (the 2 workers, the clock and the Latency thread), each one CPU of CCD 1 (8-15,24-30): $cpus" \
            || { bad "pinned-thread affinities outside CCD 1 ($nw lines):"; sed 's/^/        /' "$DUMP"; }
        grep -q '^Cpus_allowed_list:[[:space:]]*8$' "$DUMP" && grep -q '^Cpus_allowed_list:[[:space:]]*9$' "$DUMP" \
            && ok "2 threads (--threads 2) on CCD 1's first two CPUs, 8 and 9" || bad "not on CPUs 8 and 9: $cpus"
    else bad "no pinned thread wrote its affinity to $DUMP"; fi
  fi

    # needs no particular CPUs: runs on every runner
    echo "== Run on a CCD the CPU does not have (one-CCD 7800X3D tree): refused before it starts"
    for k in 1 0; do
        nh=$(grep -vc '^time' "$H"); rm -f "$DUMP"; nr=$(grep -c . "$R")
        SRS_TESTING=1 SRS_TEST_BUSY_PROC=$FX/quiet SRS_TEST_SYSFS_ROOT=$X3D/1ccd-7800x3d SRS_TEST_BENCH_CCD=$k SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP \
            "$BIN" cachemem --only l1 --seconds 0.1 --threads 2 --mem-mib 1 --yes >|"$TMP/ref" 2>&1
        rc=$?
        [ $rc != 0 ] && grep -q "CCD $k is not on this CPU" "$TMP/ref" && ok "cachemem on CCD $k: exit $rc, '$(grep -o "CCD $k is not on this CPU[^.]*" "$TMP/ref" | head -1)'" \
            || { bad "cachemem on CCD $k: exit $rc"; sed 's/^/        /' "$TMP/ref"; }
        grep -q 'could not allocate' "$TMP/ref" && bad "cachemem on CCD $k: the CLI blames memory" || ok "... no 'could not allocate' message"
        ! grep -q '^L1 cache' "$TMP/ref" && [ ! -e "$DUMP" ] && [ "$(grep -vc '^time' "$H")" = "$nh" ] && [ "$(grep -c . "$R")" = "$nr" ] \
            && ok "... nothing ran: no result, no worker, no history line, no rows" || bad "cachemem on CCD $k ran or wrote something"
    done
    nh=$(grep -vc '^time' "$H")
    SRS_TESTING=1 SRS_TEST_BUSY_PROC=$FX/quiet SRS_TEST_SYSFS_ROOT=$X3D/1ccd-7800x3d SRS_TEST_BENCH_CCD=1 SRS_TEST_BENCH_AFFINITY_DUMP=$DUMP \
        SRS_TEST_BENCH_STOP_ROWS=1 "$BIN" bench as --seconds 0.1 --yes >|"$TMP/refb" 2>&1   # (STOP_ROWS: a safety net only)
    rc=$?
    [ $rc != 0 ] && grep -q 'CCD 1 is not on this CPU' "$TMP/refb" && ! grep -q 'DMIPS' "$TMP/refb" && [ ! -e "$DUMP" ] && [ "$(grep -vc '^time' "$H")" = "$nh" ] \
        && ok "CPU Benchmark on CCD 1: exit $rc, refused, nothing ran, no history line" || { bad "CPU Benchmark on CCD 1: exit $rc"; sed 's/^/        /' "$TMP/refb"; }
fi
# structural: both engines refuse before the busy sampler starts (the refusal is the first thing after the hook)
for f in bench.c:bench_run_cfg bench_cachemem.c:bench_cachemem; do
    fn=${f#*:}; f=${f%%:*}
    body=$(awk -v fn="$fn" '$0 ~ "^int "fn"\\(" { on = 1 } on { print } on && /^}/ { exit }' "$SRC/$f")
    lc=$(printf '%s\n' "$body" | grep -n 'bench_ccd_cpus(' | head -1 | cut -d: -f1)
    lb=$(printf '%s\n' "$body" | grep -n 'busy_begin(' | head -1 | cut -d: -f1)
    [ -n "$lc" ] && [ -n "$lb" ] && [ "$lc" -lt "$lb" ] && ok "$f $fn: the CCD check (line $lc) comes before busy_begin (line $lb)" \
        || bad "$f $fn: CCD check line '$lc', busy_begin line '$lb'"
done

srs_rt_check || fail=1
[ $fail = 0 ] && echo "busy-bench-test: all passed" || echo "busy-bench-test: SOME FAILED"
exit $fail
