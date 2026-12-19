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
done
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

echo "== the Benchmark History view marks the busy run"
"$BIN" '-save=[bench-history]' >|"$TMP/view" 2>&1
grep -q 'Other programs' "$TMP/view" && ok "an Other programs column" || bad "no Other programs column"
grep 'prime' "$TMP/view" | grep -q 'BUSY: 6 % of the CPU, amiberry 58 % of one core' && ok "busy run: BUSY: 6 % of the CPU, amiberry 58 % of one core" \
    || bad "busy run not marked: $(grep prime "$TMP/view")"
[ "$(grep 'prime' "$TMP/view" | grep -c 'BUSY')" = 1 ] && ok "the quiet run is not marked" || bad "BUSY rows: $(grep -c BUSY "$TMP/view")"
grep 'prime' "$TMP/view" | grep -v BUSY | grep -q '0 % of the CPU' && ok "quiet run: 0 % of the CPU" || bad "quiet row: $(grep prime "$TMP/view" | grep -v BUSY)"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "busy-bench-test: all passed" || echo "busy-bench-test: SOME FAILED"
exit $fail
