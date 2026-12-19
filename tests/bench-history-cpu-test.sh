#!/usr/bin/env bash
# tests/bench-history-cpu-test.sh - 4.2.2: CPU Benchmark and CPU IPI Delay write one Benchmark History line per run.
# Real runs through the CLI (1 s, 2 CPUs), then a small test program that includes bench.c to check the line text
# for a Stopped run, a CPU without SMT, one-kind-only runs and a run that measured nothing. 4.3: a history file written
# before 4.3 (5 columns) is appended to as it is, and the Benchmark History view still reads it.
# Short runs only (a few seconds in all). Results go to a throw-away HOME, so the real run history is not touched.
#
#   tests/bench-history-cpu-test.sh [BINARY]     default: dist/native/sysreport-search (make native)
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
BIN=$(readlink -f "$BIN")
[ -x "$BIN" ] || { echo "no binary: $BIN (run make native)"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
# 4.3: every benchmark samples other programs' CPU use; here a made-up quiet /proc stands in, so the real one is never read
export SRS_TESTING=1 SRS_TEST_BUSY_PROC=$SRC/tests/busy_fixtures/quiet
. "$SRC/tests/private-runtime.sh" "$TMP"
mkdir -p "$HOME"
H=$HOME/.cache/srs/bench-history.tsv
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
lines() { [ -f "$H" ] && grep -vc '^time' "$H" || echo 0; }
last() { tail -1 "$H" | cut -f"$1"; }

echo "== CLI: bench ac --seconds 1"
n0=$(lines)
"$BIN" bench ac --seconds 1 --yes >/dev/null 2>&1
[ "$(lines)" = $((n0 + 1)) ] && ok "one new history line" || bad "lines $n0 -> $(lines)"
[ "$(last 2)" = benchmark-ac ] && ok "test name benchmark-ac" || bad "test name '$(last 2)'"
grep -qE '^mode=benchmark-ac seconds=1 cpus=[0-9]+$' <<<"$(last 3)" && ok "settings: $(last 3)" || bad "settings '$(last 3)'"
grep -qE '^[0-9]+ DMIPS, [0-9]+ MWIPS; lowest CPU-[0-9]+ [0-9]+ DMIPS / [0-9]+ MWIPS, highest CPU-[0-9]+ [0-9]+ DMIPS / [0-9]+ MWIPS$' <<<"$(last 4)" \
    && ok "result: $(last 4)" || bad "result '$(last 4)'"

echo "== CLI: ipi --cpus 2 --rounds 2000"
n0=$(lines)
"$BIN" ipi --cpus 2 --rounds 2000 --yes >/dev/null 2>&1
[ "$(lines)" = $((n0 + 1)) ] && ok "one new history line" || bad "lines $n0 -> $(lines)"
[ "$(last 2)" = ipi-delay ] && ok "test name ipi-delay" || bad "test name '$(last 2)'"
[ "$(last 3)" = "cpus=2 rounds=2000" ] && ok "settings: $(last 3)" || bad "settings '$(last 3)'"
grep -qE '^(sibling min/avg/max [0-9]+/[0-9]+/[0-9]+ ns|sibling n/a); (cross-core min/avg/max [0-9]+/[0-9]+/[0-9]+ ns|cross-core n/a)$' <<<"$(last 4)" \
    && ok "result: $(last 4)" || bad "result '$(last 4)'"

echo "== CLI: ipi --cpus 1 writes no line"
n0=$(lines)
"$BIN" ipi --cpus 1 --rounds 2000 --yes >/dev/null 2>&1
[ "$(lines)" = "$n0" ] && ok "no line for one CPU" || bad "a line was written"

echo "== line text: Stopped run, no SMT, one kind only, nothing measured"
cat >"$TMP/harness.c" <<'C'
#include "bench.c"
#include <unistd.h>
static volatile int cancel;
static int none(int c) { (void)c; return -1; }
static int pairs(int c) { return c ^ 1; }   /* 0-1, 2-3 are siblings */
int main(void)
{
    char b[400];
    {   /* 4.3: an old 5-column history file (OLD_HOME, written before 4.3) is appended to as it is; first, so no busy run is known */
        const char *old = getenv("OLD_HOME");
        char home[1024];
        snprintf(home, sizeof home, "%s", getenv("HOME"));
        if (old) { setenv("HOME", old, 1); bench_history_add("prime", "limit=100 threads=1", "0.001 s count=25 unchecked"); setenv("HOME", home, 1); }
        /* an empty result (CPU Compute with every test skipped) and a tab inside a field: never an empty or an extra field */
        if ((old = getenv("EMPTY_HOME"))) { setenv("HOME", old, 1); bench_history_add("compute", "a\tb", ""); setenv("HOME", home, 1); }
    }
    /* 4.3: the history's whole numbers are rounded down, so a stored 10 / 50 always means the result line warned */
    printf("W|%.0f %.0f %.0f %.0f %.0f %.0f %.0f\n", hist_whole(9.99, 10), hist_whole(10, 10), hist_whole(9.9999999, 10),
           hist_whole(57.99999999999999, 50), hist_whole(49.6, 50), hist_whole(-0.0, 10), hist_whole(6.125, 10));
    brow r[3] = { { 0, 100, 10 }, { 1, 300, 30 }, { 2, 200, 20 } };
    double m4[16] = { 0, 10, 50, 60, 10, 0, 70, 80, 50, 70, 0, 20, 60, 80, 20, 0 };
    double m2[4] = { 0, 40, 40, 0 };
    cpu_hist_text(b, sizeof b, r, 3, 0);                printf("T1|%s\n", b);
    cpu_hist_text(b, sizeof b, r, 3, 1);                printf("T2|%s\n", b);
    r[0].w = r[1].w = r[2].w = 0;
    cpu_hist_text(b, sizeof b, r, 3, 1);                printf("T3|%s\n", b);
    cpu_hist_text(b, sizeof b, r, 0, 1);                printf("T4|%s\n", b);
    cpu_hist_text(b, sizeof b, r, 1, 0);                printf("T5|%s\n", b);
    ipi_hist_text(b, sizeof b, m4, 4, none);            printf("T6|%s\n", b);
    ipi_hist_text(b, sizeof b, m4, 4, pairs);           printf("T7|%s\n", b);
    ipi_hist_text(b, sizeof b, m2, 2, pairs);           printf("T8|%s\n", b);
    /* a real run stopped part-way: the test hook SRS_TEST_BENCH_STOP_ROWS=2 stops it after exactly two CPUs, whatever the machine */
    printf("RC|%d\n", bench_run(BM_AS, 0.1, NULL));
    /* a run Stopped before any CPU was measured: no history line */
    bench_set_cancel(&cancel);
    cancel = 1;
    unsetenv("SRS_TEST_BENCH_STOP_ROWS");
    printf("RC0|%d\n", bench_run(BM_PP, 0.1, NULL));
    return 0;
}
C
SECS=$(make -s -C "$SRC" --no-print-directory --eval 'srs-print-secs:; @echo $(SECS)' srs-print-secs | tr ' ' '\n' | grep -vx 'bench.c' | tr '\n' ' ')
( cd "$SRC" && /usr/bin/gcc -std=c11 -Wall -Wextra -Wno-format-truncation -O2 -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread \
    -DSRS_NO_MAIN -I"$SRC" -o "$TMP/harness" "$TMP/harness.c" core.c cli.c plat_posix.c $SECS -lm ) 2>"$TMP/build.log"
[ -x "$TMP/harness" ] || { cat "$TMP/build.log"; bad "test program does not build"; exit 1; }
OH=$TMP/old-home
mkdir -p "$OH/.cache/srs"
printf 'time\ttest\tsettings\tresult\tbuild\n2026-01-02 03:04:05\tcrypto\tthreads=2 seconds=1.0\taes-hw 1/2 aes-c 3/4 sha-hw 5/6 sha-c 7/8 MB/s\tgcc 15.2, x86-64-v3 (AVX2), optimised\n' >"$OH/.cache/srs/bench-history.tsv"
cp "$OH/.cache/srs/bench-history.tsv" "$TMP/old.tsv"
EH=$TMP/empty-home
mkdir -p "$EH"
out=$(SRS_TESTING=1 SRS_TEST_BENCH_STOP_ROWS=2 OLD_HOME=$OH EMPTY_HOME=$EH "$TMP/harness")
g() { grep "^$1|" <<<"$out" | cut -d'|' -f2-; }
[ "$(g T1)" = "600 DMIPS, 60 MWIPS; lowest CPU-0 100 DMIPS / 10 MWIPS, highest CPU-1 300 DMIPS / 30 MWIPS" ] && ok "full run" || bad "T1: $(g T1)"
[ "$(g T2)" = "(partial) 600 DMIPS, 60 MWIPS; lowest CPU-0 100 DMIPS / 10 MWIPS, highest CPU-1 300 DMIPS / 30 MWIPS" ] && ok "Stopped run is prefixed (partial)" || bad "T2: $(g T2)"
[ "$(g T3)" = "(partial) 600 DMIPS; lowest CPU-0 100 DMIPS, highest CPU-1 300 DMIPS" ] && ok "Dhrystone only: no MWIPS, no zeros" || bad "T3: $(g T3)"
[ "$(g T4)" = "(partial) nothing measured" ] && ok "nothing measured: no division, no zeros" || bad "T4: $(g T4)"
[ "$(g T5)" = "100 DMIPS; lowest CPU-0 100 DMIPS, highest CPU-0 100 DMIPS" ] && ok "one CPU: lowest = highest" || bad "T5: $(g T5)"
[ "$(g T6)" = "sibling n/a; cross-core min/avg/max 10/48/80 ns" ] && ok "no SMT: sibling n/a" || bad "T6: $(g T6)"
[ "$(g T7)" = "sibling min/avg/max 10/15/20 ns; cross-core min/avg/max 50/65/80 ns" ] && ok "SMT split by sibling pairs" || bad "T7: $(g T7)"
[ "$(g T8)" = "sibling min/avg/max 40/40/40 ns; cross-core n/a" ] && ok "only siblings measured: cross-core n/a" || bad "T8: $(g T8)"
[ "$(g RC)" = 1 ] && ok "the stopped real run reports stopped" || bad "RC: $(g RC)"
hl=$(grep -a "^[^	]*	benchmark-as	" "$H" | tail -1 | cut -f3,4)
grep -qE '^mode=benchmark-as seconds=0.1 cpus=2	\(partial\) [0-9]+ DMIPS, [0-9]+ MWIPS; lowest CPU-[0-9]+ .*highest CPU-[0-9]+ ' <<<"$hl" \
    && ok "stopped real run: (partial), exactly 2 CPUs measured: $hl" || bad "stopped real run line: $hl"
[ "$(g RC0)" = 1 ] && [ "$(grep -c 'benchmark-pp' "$H")" = 0 ] && [ "$(wc -l <"$H")" = 4 ] \
    && ok "stopped before any CPU was measured: no history line" || bad "empty stopped run: RC0=$(g RC0), lines $(wc -l <"$H")"
echo "== 4.3: an old 5-column history file stays readable"
OT=$OH/.cache/srs/bench-history.tsv
[ "$(head -2 "$OT")" = "$(cat "$TMP/old.tsv")" ] && ok "header and old row kept as they were (the file is not rewritten)" || bad "old file changed: $(head -2 "$OT")"
[ "$(wc -l <"$OT")" = 3 ] && [ "$(tail -1 "$OT" | awk -F'\t' '{print NF}')" = 10 ] && [ "$(tail -1 "$OT" | cut -f2)" = prime ] \
    && ok "one new row, 10 columns" || bad "new rows: $(tail -n +3 "$OT")"
[ "$(tail -1 "$OT" | cut -f6-10)" = "$(printf -- '-\t-\t-\t-\t-')" ] && ok "no busy run known: the five new columns are '-'" || bad "new columns: $(tail -1 "$OT" | cut -f6-10)"
view=$(HOME=$OH "$BIN" '-save=[bench-history]' 2>&1)
grep -q 'Other programs' <<<"$view" && ok "the view has an Other programs column" || bad "no Other programs column"
grep 'crypto' <<<"$view" | grep -q 'aes-hw 1/2' && grep 'crypto' <<<"$view" | grep -qE ' -$' && ok "the old row is shown, Other programs '-'" \
    || bad "old row: $(grep crypto <<<"$view")"
grep 'limit=100' <<<"$view" | grep -qE ' -$' && ok "the new row without busy figures: '-'" || bad "new row: $(grep limit=100 <<<"$view")"
EL=$(tail -1 "$EH/.cache/srs/bench-history.tsv" 2>/dev/null)
[ "$(awk -F'\t' '{print NF}' <<<"$EL")" = 10 ] && [ "$(cut -f3,4 <<<"$EL")" = "$(printf 'a?b\t-')" ] \
    && ok "an empty result is written '-' and a tab inside a field '?': still 10 columns" || bad "empty-result line: $EL"
[ "$(g W)" = "9 10 9 58 49 0 6" ] && ok "history whole numbers rounded down, never up to the warning rule: $(g W)" || bad "rounding: $(g W)"
echo "== 4.3: the real runs above sampled the made-up quiet /proc, not the real one"
for t in benchmark-ac ipi-delay; do
    l=$(grep -a "	$t	" "$H" | tail -1)
    [ "$(cut -f6-8 <<<"$l")" = "$(printf '0\t-\t-')" ] && ok "$t: other_cpu_pct 0, busiest -" || bad "$t: $(cut -f6-8 <<<"$l")"
done
srs_rt_check || fail=1
[ $fail = 0 ] && echo "bench-history-cpu-test: all passed" || echo "bench-history-cpu-test: SOME FAILED"
exit $fail
