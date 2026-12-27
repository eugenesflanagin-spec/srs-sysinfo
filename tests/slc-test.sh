#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/slc-test.sh - the SLC cache size test (SRS 4.2 A).
#  1. builds and runs tests/slc_unit.c: the pure logic in slc.c (the safety plan, the knee / drop detector, the HMPRE
#     and HMB-log parsers, the DRAM line and the btrfs member scan), all on made-up numbers;
#  2. the command line "storage --slc" on a made-up speed trace (SRS_TEST_SLC_TRACE: nothing is written to any drive):
#     the report, the result file, the history line, every way a run ends, the question, the refusals, and that the
#     test fails closed under SRS_TESTING=1 / SRS_TEST_BENCH_AUTO when no test hook is active;
#  3. Stop in the middle, through a small test program linked with the real engine (-DSRS_NO_MAIN), on a trace too.
#
#   tests/slc-test.sh [SYSREPORT-SEARCH]     default: dist/native/sysreport-search (make native)
#   SANITIZE=1 tests/slc-test.sh             (adds AddressSanitizer + UBSan to the programs built here)
#
# SAFETY: a throw-away HOME and runtime folder. The trace runs write nothing: the test folder (dist/test/slc.XXXXXX) must
# still be empty at the end. The only run that reaches the real write path is "hooks_ignored", and only on /dev/shm
# (RAM), which the drive check refuses. A real write (64 MB at most) happens only when you set SRS_TEST_STORAGE_DIR to a
# folder on a drive yourself; without it that part prints "skip".
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
export SHELL=/bin/sh   # "script" starts the login shell, and some (fish) write files into the made-up home
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
BIN=$(readlink -f "$BIN")
TMP=$(mktemp -d)
chmod 700 "$TMP"
mkdir -p "$SRC/dist/test"
D=$(mktemp -d "$SRC/dist/test/slc.XXXXXX")
trap 'rm -rf "$TMP" "$D"' EXIT
export SRS_TESTING=1
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export LC_ALL=C.UTF-8 TZ=UTC
unset SRS_TEST_SLC_TRACE SRS_TEST_SLC_MAX_MB SRS_TEST_SLC_FS_GB SRS_TEST_SLC_FREE_GB SRS_TEST_SLC_USED_GB SRS_TEST_SLC_DISK SRS_TEST_SLC_TRACE_MS SRS_TEST_BENCH_AUTO
. "$SRC/tests/private-runtime.sh" "$TMP"   # SRS's bench.lock never in the real /run/user/UID/srs
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
cd "$SRC" || exit 2
SAN=
if [ "${SANITIZE:-0}" = 1 ] || [ -n "${ASAN_OPTIONS:-}" ] || [[ "${1:-}" == */asan/* ]]; then SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"; fi
echo "== build"
# shellcheck disable=SC2086
if gcc -std=c11 -Wall -Wextra -Werror -O1 -D_DEFAULT_SOURCE -I. $SAN -o "$TMP/slc_unit" tests/slc_unit.c slc.c -lm 2>"$TMP/cc.err"; then
    ok "slc.c and the unit test build without warnings"
else
    bad "build failed: $(head -5 "$TMP/cc.err")"
    echo "slc-test: FAILED"
    exit 1
fi
echo "== unit test"
if ASAN_OPTIONS=detect_leaks=0 "$TMP/slc_unit" >"$TMP/out" 2>&1; then ok "$(tail -1 "$TMP/out")"; else bad "unit test: $(head -3 "$TMP/out")"; fi

[ -x "$BIN" ] || { bad "no binary: $BIN (run make native)"; echo "slc-test: FAILED"; exit 1; }
C=$HOME/.cache/srs
RES=$C/bench-storage-slc.txt
reset_cache() { rm -rf "$C"; }
hist() { awk -F'\t' '$2 == "storage-slc" { r = $4 } END { print r }' "$C/bench-history.tsv" 2>/dev/null; }
# the drive-memory part of a history line; a file system on two or more drives names each one ("nvme0n1: DRAM unknown; nvme1n1: ...")
DR='([A-Za-z0-9_-]+: )?DRAM '
hist_n() { awk -F'\t' '$2 == "storage-slc"' "$C/bench-history.tsv" 2>/dev/null | wc -l; }
d_empty() { [ -z "$(find "$D" -mindepth 1 2>/dev/null)" ]; }
DREAL=$(readlink -f "$D")
# made-up speed traces (MB/s per virtual second, optional free GB); kept in $TMP, never in the test folder
KNEE=$TMP/knee.trace;   printf '6000\n%.0s' $(seq 20) >"$KNEE"; printf '1500\n%.0s' $(seq 40) >>"$KNEE"
NONE=$TMP/none.trace;   printf '2000\n%.0s' $(seq 100) >"$NONE"
LOW=$TMP/low.trace;     printf '6000 1000\n%.0s' $(seq 10) >"$LOW"; printf '6000 49\n' >>"$LOW"
ERRT=$TMP/err.trace;    printf '6000\n%.0s' $(seq 5) >"$ERRT"; printf 'ERR\n' >>"$ERRT"
TAIL=$TMP/tail.trace;   printf '1000\n%.0s' $(seq 5) >"$TAIL"; printf '9000\n' >>"$TAIL"   # the write limit cuts the last line to 0.56 s
# shaped like the owner's ADATA run: 12.9 GB at 5 s, 22.3 at 10, 25.6, 28.9, the write limit (31.4 GB) at 24 s
ADATA=$TMP/adata.trace; { printf '2580\n%.0s' $(seq 5); printf '2340\n%.0s' $(seq 3); printf '1300\n1050\n'; printf '660\n%.0s' $(seq 10); printf '630\n%.0s' $(seq 10); } >"$ADATA"
SHORT=$TMP/short.trace; printf '2000\n%.0s' $(seq 20) >"$SHORT"; printf '1000\n%.0s' $(seq 6) >>"$SHORT"   # only 4 judged seconds below at the end
LONG=$TMP/long.trace;   printf '6000\n%.0s' $(seq 200) >"$LONG"
ENDW=$TMP/endw.trace;   printf '2500\n%.0s' $(seq 20) >"$ENDW"; printf '1375\n%.0s' $(seq 7) >>"$ENDW"   # a drop at the end, whole seconds only
ENDT=$TMP/endt.trace;   cat "$ENDW" >"$ENDT"; printf '1375\n' >>"$ENDT"   # the same; the write limit cuts the 28th line to 0.5 s
ERRSLOW=$TMP/errslow.trace; printf '2500\n%.0s' $(seq 20) >"$ERRSLOW"; printf '700\n%.0s' $(seq 8) >>"$ERRSLOW"; printf 'ERR\n' >>"$ERRSLOW"
LOWF=$TMP/lowf.trace;   printf '6000 100\n%.0s' $(seq 3) >"$LOWF"; printf '6000 25.3\n' >>"$LOWF"
BIG=(SRS_TEST_SLC_FS_GB=2000 SRS_TEST_SLC_FREE_GB=1000 SRS_TEST_SLC_USED_GB=1000)

echo "== trace_knee: 20 s at 6000 MB/s, then 1500 MB/s"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
# the CLI's progress line (about every 10 s of real time) goes to stderr only; a trace run is fast, so usually none
! grep -q 'SLC cache test:' <<<"$out" && ok "no progress line in the report (stdout)" || bad "a progress line reached stdout"
! grep 'SLC cache test:' "$TMP/err" | grep -vqE '^SLC cache test: [0-9]+\.[0-9] GB written, [0-9]+ MB/s now$' && ok "progress lines on stderr (if any) are well-formed" || bad "progress line: $(grep 'SLC cache test:' "$TMP/err" | head -2)"
grep -qE "^Today's cache size +about 120\.0 GB written before the speed dropped \(at 50 % full\)" <<<"$out" && ok "cache size 120.0 GB at 50 % full" || bad "no cache size line: $(grep "^Today" <<<"$out")"
grep -qE '^Speed in the cache +6,000 MB/s' <<<"$out" && ok "speed in the cache" || bad "speed in the cache: $(grep '^Speed in' <<<"$out")"
grep -qE '^Speed after it +1,500 MB/s' <<<"$out" && ok "speed after it" || bad "speed after it: $(grep '^Speed after' <<<"$out")"
grep -qE '^File system full at start +50 %' <<<"$out" && ok "file system full at start" || bad "full at start: $(grep '^File system' <<<"$out")"
grep -qE '^Stopped because +the speed stayed below 60 % of the cache speed for 15 s' <<<"$out" && ok "stopped because: the drop" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE '^Written +144\.0 GB in 36 s' <<<"$out" && ok "written 144.0 GB in 36 s" || bad "written: $(grep '^Written' <<<"$out")"
grep -qE '^Test file +test mode: made-up speeds, nothing was written' <<<"$out" && ok "test file line says test mode" || bad "test file: $(grep '^Test file' <<<"$out")"
grep -q "today's size" <<<"$out" && grep -q "not a fixed figure" <<<"$out" && ok "the note says today's size, not a fixed figure" || bad "note lacks today's size / not a fixed figure"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF "Until the next TRIM the drive also counts the deleted test file as used" && tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qE "run sudo fstrim -v /[^ ]* yourself \(SRS never runs it\)" && ok "the note says a TRIM (fstrim) gives the cache back, with the mount point" || bad "note lacks the TRIM / fstrim sentence"
h=$(hist)
grep -qF 'cache 120.0 GB, 6000 -> 1500 MB/s' <<<"$h" && ok "history: $h" || bad "history result: '$h'"
grep -q $'\tstorage-slc\t' "$C/bench-history.tsv" 2>/dev/null && grep $'\tstorage-slc\t' "$C/bench-history.tsv" | grep -q 'test-trace' && ok "history test storage-slc, settings say test-trace" || bad "no storage-slc history line with test-trace"
[ -s "$RES" ] && ok "bench-storage-slc.txt written" || bad "no bench-storage-slc.txt"
[ ! -e "$C/bench-storage.txt" ] && ok "bench-storage.txt (the speed result) not touched" || bad "bench-storage.txt was written by an SLC run"
d_empty && ok "test folder still empty" || bad "test folder not empty: $(ls -A "$D")"

echo "== ask_text: the question (on a terminal, answer n)"
if command -v script >/dev/null 2>&1; then
    reset_cache
    out=$(printf 'n\n' | env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" script -qec "'$BIN' storage --dir '$D' --slc" /dev/null 2>&1); rc=$?
    [ "$rc" = 2 ] && ok "answer n: exit 2" || bad "answer n: exit $rc"
    grep -qF "$DREAL" <<<"$out" && ok "names the folder" || bad "the question does not name $DREAL: $out"
    grep -qF 'at most 512 GB' <<<"$out" && grep -qF 'at least 50 GB always stay free' <<<"$out" && grep -qF 'a little SSD wear' <<<"$out" && ok "at most 512 GB, keeps 50 GB, a little SSD wear" || bad "question text: $out"
    tr -d '\r' <<<"$out" | tr '\n' ' ' | tr -s ' ' | grep -qF 'Until the next TRIM (fstrim, often once a week, unless the file system trims as it goes)' && ok "the question says the cache can be smaller until the next TRIM" || bad "question lacks the TRIM sentence: $out"
    grep -q 'Start now? \[y/N\]' <<<"$out" && grep -q 'storage: not started' <<<"$out" && ok "Start now? [y/N]; not started" || bad "no prompt / not started: $out"
    [ ! -e "$RES" ] && [ "$(hist_n)" = 0 ] && ok "no result, no history" || bad "answer n left a result or history"
else
    echo "  skip  the question on a terminal (no 'script' command)"
fi

echo "== trace_none: no drop within the most SRS may write (10 GB)"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=100 SRS_TEST_SLC_FREE_GB=30 SRS_TEST_SLC_USED_GB=70 SRS_TEST_SLC_TRACE="$NONE" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
grep -qE 'no drop found in 10\.0 GB written' <<<"$out" && ok "no drop found in 10.0 GB written" || bad "no 'no drop found': $(grep '^Today' <<<"$out")"
grep -qE '^Stopped because +the most SRS may write here \(10\.0 GB\)' <<<"$out" && ok "stopped because: the most SRS may write" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE "^Today's cache size +about" <<<"$out" && bad "a cache size was printed without a drop" || ok "no cache size printed"
grep -qE '^Written +10\.0 GB in 5 s' <<<"$out" && ok "written 10.0 GB in 5 s" || bad "written: $(grep '^Written' <<<"$out")"
grep -qF 'No drop was found' <<<"$out" && ok "the note explains no drop" || bad "the note does not explain no drop"
# the write limit is whole MiB (9.99999 GB), so the 5th second is a 0.99998 s part: never judged, so no best 5 seconds
# exist and the run's average is shown, named as such (re-check M-2: it was labelled "the best 5 seconds")
grep -qE "^no drop in 10\.0 GB, 2000 MB/s, $DR" <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"
grep -qE '^Speed in the cache +2,000 MB/s \(the average of the whole run, which had fewer than 5 whole seconds; no drop was found\)' <<<"$out" \
    && ok "speed in the cache: the average of the run (4 whole seconds + a part)" || bad "speed in the cache: $(grep '^Speed in' <<<"$out")"
! grep -q '^Speed at the end' <<<"$out" && ok "a 5-s run has no separate speed at the end" || bad "speed at the end shown for a 5-s run"

echo "== trace_tail: the last, partial second is folded into the table's row before it (F4)"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=100 SRS_TEST_SLC_FREE_GB=30 SRS_TEST_SLC_USED_GB=70 SRS_TEST_SLC_TRACE="$TAIL" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
rows=$(grep -E '^[0-9]+\.[0-9] GB +[0-9,]+ MB/s' <<<"$out")
[ "$(wc -l <<<"$rows")" = 1 ] && grep -qE '^10\.0 GB +1,800 MB/s' <<<"$rows" && ok "one row: 10.0 GB at 1,800 MB/s (5 s at 1,000 + 0.56 s at 9,000)" || bad "table rows: $rows"
! grep -qF '9,000 MB/s' <<<"$out" && ok "the 0.56 s tail is no row of its own" || bad "a 9,000 MB/s row was shown"
grep -qE '^Written +10\.0 GB in 6 s' <<<"$out" && ok "written 10.0 GB in 6 s (5.56 s)" || bad "written: $(grep '^Written' <<<"$out")"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF 'Each row of the table is the average speed since the row before it' && ok "the note says what a row is" || bad "note lacks the row sentence"
grep -qE '^Speed in the cache +1,000 MB/s \(the best 5 seconds; no drop was found\)' <<<"$out" && ok "the 0.56 s tail at 9,000 MB/s is not in the best 5 seconds" || bad "speed in the cache: $(grep '^Speed in' <<<"$out")"
grep -qF 'no drop in 10.0 GB, best 1000 MB/s, end 1800 MB/s' <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"

echo "== trace_enddrop: the drop started but the write limit came first (F2, the owner's ADATA run)"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=1000 SRS_TEST_SLC_FREE_GB=81.4 SRS_TEST_SLC_TRACE="$ADATA" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
grep -qE "^Today's cache size +about 19\.9 GB written before the speed dropped \(at 92 % full\)" <<<"$out" && ok "cache size 19.9 GB" || bad "cache size: $(grep "^Today" <<<"$out")"
grep -qE '^Speed in the cache +2,490 MB/s$' <<<"$out" && grep -qE '^Speed after it +717 MB/s' <<<"$out" && ok "2,490 MB/s in the cache, 717 MB/s after" || bad "speeds: $(grep '^Speed' <<<"$out")"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF 'Less certain the slowdown was seen for only 14 s because the test reached the most SRS may write here, so this size is less certain (a drop counts as sure after 15 s below 60 % of the cache speed)' && ok "less certain: seen for only 14 s (judged seconds, under the 15 s)" || bad "no less-certain line: $(grep -A1 '^Less certain' <<<"$out")"
grep -qE '^Stopped because +the most SRS may write here \(31\.4 GB\)' <<<"$out" && ok "stopped because: the most SRS may write (not the 15-s text)" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE "^cache 19\.9 GB, 2490 -> 717 MB/s, slowdown seen only 14 s, $DR" <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"
grep -qE '^21\.2 GB +1,300 MB/s +the speed dropped here' <<<"$out" && ok "table: the speed dropped here at 21.2 GB" || bad "table: $(grep 'dropped here' <<<"$out")"

echo "== trace_endshort: fewer than 5 s below at the end is no drop (F2)"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$SHORT" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
grep -qE "^Today's cache size +no drop found in 46\.0 GB written" <<<"$out" && ! grep -q '^Less certain' <<<"$out" && ok "no drop found, no less-certain line" || bad "endshort: $(grep -E '^(Today|Less)' <<<"$out")"
grep -qE '^Stopped because +end of the test trace' <<<"$out" && ok "stopped because: end of the test trace" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE '^Speed in the cache +2,000 MB/s \(the best 5 seconds; no drop was found\)' <<<"$out" && ok "speed in the cache 2,000 MB/s (the best 5 seconds)" || bad "speed in the cache: $(grep '^Speed in' <<<"$out")"
grep -qE '^Speed at the end +1,000 MB/s \(the last 5 s\): slower than in the cache, but not for long enough to count as the drop' <<<"$out" && ok "speed at the end 1,000 MB/s, slower (F3)" || bad "speed at the end: $(grep '^Speed at' <<<"$out")"
grep -qF 'no drop in 46.0 GB, best 2000 MB/s, end 1000 MB/s' <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF 'the speed fell at the end, but not for long enough to count' && ! grep -qF 'writes at one speed' <<<"$out" && ok "the note does not say 'one speed' after a slow end" || bad "note after a slow end: $(grep -o 'No drop was found[^.]*' <<<"$out")"

echo "== trace_endtail: a kept partial last second does not move a drop found at the end (re-check I-1)"
for t in ENDW ENDT; do
    reset_cache
    out=$(env SRS_TEST_SLC_FS_GB=1000 SRS_TEST_SLC_FREE_GB=110.3125 SRS_TEST_SLC_TRACE="${!t}" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
    [ "$rc" = 0 ] && ok "$t: exit 0" || bad "$t: exit $rc: $(head -3 "$TMP/err")"
    grep -qE "^Today's cache size +about 50\.0 GB written before the speed dropped" <<<"$out" && grep -qE '^Speed in the cache +2,500 MB/s$' <<<"$out" \
        && ok "$t: about 50.0 GB at 2,500 MB/s" || bad "$t: $(grep -E "^(Today|Speed in)" <<<"$out")"
    grep -q '^Less certain' <<<"$out" && ok "$t: less certain" || bad "$t: no less-certain line"
done
grep -qE '^Stopped because +the most SRS may write here \(60\.3 GB\)' <<<"$out" && ok "ENDT: stopped at the write limit (60.3 GB)" || bad "ENDT stopped because: $(grep '^Stopped' <<<"$out")"

echo "== trace_errslow: an I/O error after a slow end gives no 'not for long enough' reason (re-check M-3)"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$ERRSLOW" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 1 ] && ok "exit 1" || bad "exit $rc"
grep -qE '^Speed at the end +700 MB/s \(the last 5 s\)$' <<<"$out" && ok "speed at the end 700 MB/s, no reason after it" || bad "speed at the end: $(grep '^Speed at' <<<"$out")"
! grep -q '^Less certain' <<<"$out" && ok "no less-certain line after an I/O error" || bad "a less-certain line after an I/O error"
t=$(tr '\n' ' ' <<<"$out" | tr -s ' ')
grep -qF 'No drop was found before the test ended, so today' <<<"$t" && ! grep -qF 'not for long enough' <<<"$t" && ! grep -qF 'a longer run would likely' <<<"$t" \
    && ok "the note gives the plain sentence" || bad "note after an I/O error: $(grep -o 'No drop was found[^.]*' <<<"$t")"

echo "== trace_margin_frac: a 512 GB file system keeps 25.6 GB: 'at least 25 GB', never 26 (re-check M-4)"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=512 SRS_TEST_SLC_FREE_GB=100 SRS_TEST_SLC_USED_GB=412 SRS_TEST_SLC_TRACE="$NONE" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
grep -qE '^Written +74\.4 GB in [0-9]+ s; SRS kept at least 25 GB free' <<<"$out" && ok "written: SRS kept at least 25 GB free" || bad "written: $(grep '^Written' <<<"$out")"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=512 SRS_TEST_SLC_FREE_GB=100 SRS_TEST_SLC_USED_GB=412 SRS_TEST_SLC_TRACE="$LOWF" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
grep -qE '^Stopped because +free space fell to 25\.3 GB, below the 25\.6 GB this test keeps free' <<<"$out" && ok "low space: 25.3 GB, below the 25.6 GB" || bad "low space: $(grep '^Stopped' <<<"$out")"
if command -v script >/dev/null 2>&1; then
    out=$(printf 'n\n' | env SRS_TEST_SLC_FS_GB=512 SRS_TEST_SLC_FREE_GB=100 SRS_TEST_SLC_USED_GB=412 SRS_TEST_SLC_TRACE="$NONE" script -qec "'$BIN' storage --dir '$D' --slc" /dev/null 2>&1)
    grep -qF 'at least 25 GB always stay free' <<<"$out" && ok "the question: at least 25 GB always stay free" || bad "question: $(tr -d '\r' <<<"$out" | grep -o 'at least [^.]*')"
fi

echo "== trace_refused: too little free space"
reset_cache
out=$(env SRS_TEST_SLC_FS_GB=100 SRS_TEST_SLC_FREE_GB=22 SRS_TEST_SLC_USED_GB=78 SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 2 ] && ok "exit 2" || bad "exit $rc"
grep -qF 'not enough free space' "$TMP/err" && grep -qF '24 GB' "$TMP/err" && ok "says not enough free space, needs 24 GB" || bad "stderr: $(cat "$TMP/err")"
[ ! -e "$RES" ] && [ "$(hist_n)" = 0 ] && ok "no result, no history" || bad "a refused run left a result or history"

echo "== trace_no_fs: a trace without the made-up file system is refused"
reset_cache
out=$(env SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 2 ] && grep -qF 'SRS_TEST_SLC_FS_GB' "$TMP/err" && [ ! -e "$RES" ] && ok "refused (exit 2): $(cat "$TMP/err")" || bad "trace without FS/FREE: exit $rc: $(cat "$TMP/err")"

echo "== trace_lowspace: free space falls below the margin"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$LOW" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
grep -qE '^Stopped because +free space fell to 49 GB, below the 50 GB this test keeps free' <<<"$out" && ok "stopped because: free space" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE " LOW SPACE, $DR" <<<"$(hist)" && ok "history has LOW SPACE, then the DRAM part" || bad "history: '$(hist)'"

echo "== trace_err: an I/O error in the middle"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$ERRT" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 1 ] && ok "exit 1" || bad "exit $rc"
grep -qE '^Error +' <<<"$out" && ok "report has Error: $(grep '^Error' <<<"$out" | sed 's/  */ /g')" || bad "no Error line"
grep -qE '^Stopped because +an I/O error \(' <<<"$out" && ok "stopped because: an I/O error" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
grep -qE '^Written +30\.0 GB in 5 s' <<<"$out" && ok "what was measured so far is shown" || bad "written: $(grep '^Written' <<<"$out")"
grep -qE " ERROR, $DR" <<<"$(hist)" && ok "history has ERROR, then the DRAM part" || bad "history: '$(hist)'"

echo "== trace_stop: Stop in the middle (test program with the real engine)"
cat > "$TMP/harness.c" <<'CEOF'
#define _GNU_SOURCE
#include "bench.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
static volatile int cancel;
static void *stopper(void *p) { struct timespec d = { 0, 200000000L }; (void)p; nanosleep(&d, NULL); cancel = 1; return NULL; }
int main(int argc, char **argv)
{
    slc_cfg c;
    srs_out o;
    char why[300] = "";
    pthread_t t;
    int rc;
    if (argc < 2) return 2;
    memset(&c, 0, sizeof c);
    c.dir = argv[1];
    so_text_init(&o, stdout);
    pthread_create(&t, NULL, stopper, NULL);
    rc = bench_storage_slc(&c, &o, &cancel, why, sizeof why);
    pthread_join(t, NULL);
    printf("RC|%d|%s\n", rc, why);
    return 0;
}
CEOF
SECS=$(make -s -C "$SRC" --no-print-directory --eval 'srs-print-secs:; @echo $(SECS)' srs-print-secs)
# shellcheck disable=SC2086
( cd "$SRC" && gcc -std=c11 -Wall -Wextra -Wno-format-truncation -O1 $SAN -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread \
    -DSRS_NO_MAIN -I"$SRC" -o "$TMP/harness" "$TMP/harness.c" core.c cli.c plat_posix.c $SECS -lm -ldl ) 2>"$TMP/build.log"
if [ -x "$TMP/harness" ]; then
    reset_cache
    out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$LONG" SRS_TEST_SLC_TRACE_MS=20 ASAN_OPTIONS=detect_leaks=0 "$TMP/harness" "$D" 2>"$TMP/err")
    IFS='|' read -r _ rc why <<<"$(grep '^RC|' <<<"$out")"
    [ "$rc" = 1 ] && ok "rc 1 (stopped)" || bad "rc '$rc' why '$why'"
    grep -qE '^Stopped because +you pressed Stop' <<<"$out" && ok "stopped because: you pressed Stop" || bad "stopped because: $(grep '^Stopped' <<<"$out")"
    s=$(sed -nE 's/^Written +[0-9.]+ GB in ([0-9]+) s.*/\1/p' <<<"$out")
    [ -n "$s" ] && [ "$s" -ge 1 ] && [ "$s" -lt 200 ] && ok "written in $s s (fewer than 200)" || bad "written line: $(grep '^Written' <<<"$out")"
    grep -qE " STOPPED, $DR" <<<"$(hist)" && ok "history has STOPPED, then the DRAM part" || bad "history: '$(hist)'"
    d_empty && ok "test folder still empty" || bad "test folder not empty: $(ls -A "$D")"
else
    head -20 "$TMP/build.log"; bad "the test program does not build"
fi

echo "== fail_closed: SRS_TESTING=1 without a test hook never runs"
reset_cache
out=$("$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"); rc=$?
[ "$rc" = 2 ] && grep -qF 'test mode: a full SLC run is not allowed here' "$TMP/err" && ok "refused (exit 2): $(cat "$TMP/err")" || bad "exit $rc: $(cat "$TMP/err")"
d_empty && ok "nothing created in the test folder" || bad "the test folder is not empty: $(ls -A "$D")"
[ ! -e "$RES" ] && [ "$(hist_n)" = 0 ] && ok "no result, no history" || bad "fail_closed left a result or history"

echo "== hooks without SRS_TESTING=1 are ignored (RAM folder only)"
if [ -d /dev/shm ] && [ "$(stat -f -c %T /dev/shm)" = tmpfs ]; then
    reset_cache
    out=$(env -u SRS_TESTING SRS_TEST_SLC_TRACE="$KNEE" SRS_TEST_SLC_FREE_GB=99999 "$BIN" storage --dir /dev/shm --slc --yes 2>&1); rc=$?
    [ "$rc" = 2 ] && grep -qF 'in RAM' <<<"$out" && ok "hooks_ignored: the drive check refuses /dev/shm (exit 2)" || bad "hooks_ignored: exit $rc: $out"
    grep -qF 99999 <<<"$out" && bad "hooks_ignored: the made-up free space was used" || ok "hooks_ignored: the made-up free space was not used"
    [ ! -e "$RES" ] && ok "hooks_ignored: no result file" || bad "hooks_ignored: a result file was written"
    out=$(env -u SRS_TESTING SRS_TEST_BENCH_AUTO=x SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir /dev/shm --slc --yes 2>&1); rc=$?
    [ "$rc" = 2 ] && grep -qF 'test mode: a full SLC run is not allowed here' <<<"$out" && ok "hooks_ignored_auto: BENCH_AUTO alone fails closed (exit 2)" || bad "hooks_ignored_auto: exit $rc: $out"
else
    echo "  skip  /dev/shm is not tmpfs"
fi

echo "== args"
"$BIN" storage --dir "$D" --slc --size 64 --yes >/dev/null 2>"$TMP/err"; rc=$?
[ "$rc" = 2 ] && grep -qF -- '--slc does not take --size, --seconds or --profile' "$TMP/err" && ok "--slc with --size refused" || bad "--slc --size: exit $rc: $(cat "$TMP/err")"
# each refusal is checked by its own message: exit 2 alone could also be the fail-closed refusal
"$BIN" storage --dir "$D" --slc --seconds 2 --yes >/dev/null 2>"$TMP/err"; rc=$?
[ "$rc" = 2 ] && grep -qF -- '--slc does not take --size, --seconds or --profile' "$TMP/err" && ok "--slc with --seconds refused" || bad "--slc --seconds: exit $rc: $(tail -1 "$TMP/err")"
"$BIN" storage --dir "$D" --slc --profile light --yes >/dev/null 2>"$TMP/err"; rc=$?
[ "$rc" = 2 ] && grep -qF -- '--slc does not take --size, --seconds or --profile' "$TMP/err" && ok "--slc with --profile refused" || bad "--slc --profile: exit $rc: $(tail -1 "$TMP/err")"
for v in 3 513 nan abc; do
    env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc --slc-max-gb "$v" --yes >/dev/null 2>"$TMP/err"; rc=$?
    [ "$rc" = 2 ] && grep -qF -- '--slc-max-gb must be 4..512' "$TMP/err" && ok "--slc-max-gb $v refused (range 4..512)" || bad "--slc-max-gb $v: exit $rc: $(tail -1 "$TMP/err")"
done
"$BIN" storage --dir "$D" --slc-max-gb 10 --yes >/dev/null 2>"$TMP/err"; rc=$?
[ "$rc" = 2 ] && grep -qF -- '--slc-max-gb needs --slc' "$TMP/err" && ok "--slc-max-gb without --slc refused" || bad "--slc-max-gb without --slc: exit $rc: $(tail -1 "$TMP/err")"
"$BIN" storage --help 2>&1 | grep -qF -- '--slc' && ok "storage --help mentions --slc" || bad "storage --help lacks --slc"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc </dev/null 2>&1); rc=$?
[ "$rc" = 2 ] && grep -qF 'pass --yes' <<<"$out" && ok "no --yes, no terminal: not started (pass --yes)" || bad "no --yes: exit $rc: $out"
reset_cache
out=$(env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" "$BIN" storage --dir "$D" --slc --slc-max-gb 50 --yes 2>&1); rc=$?
grep -qE '^Today.s cache size +no drop found in 50\.0 GB written' <<<"$out" && grep -qE '^Stopped because +the most SRS may write here \(50\.0 GB\)' <<<"$out" \
    && ok "--slc-max-gb 50 caps the write at 50 GB" || bad "--slc-max-gb 50: exit $rc: $(grep -E '^(Today|Stopped)' <<<"$out")"
d_empty && ok "test folder still empty after every trace run" || bad "test folder not empty: $(ls -A "$D")"

echo "== the storage-bench item shows the last SLC result"
out=$("$BIN" "-save=[storage-bench]=STDOUT" 2>/dev/null)
grep -qF 'SLC cache size (how much the drive writes' <<<"$out" && ok "storage-bench item shows the SLC result" || bad "storage-bench item lacks the SLC result: $(head -6 <<<"$out")"
reset_cache
out=$("$BIN" "-save=[storage-bench]=STDOUT" 2>/dev/null)
grep -qF -- '--slc' <<<"$out" && ok "nothing run yet: the hint names storage --slc" || bad "not-run hint lacks --slc: $(tail -4 <<<"$out")"

echo "== dram: Drive memory (DRAM) from a made-up srs-root cache (trace mode, SRS_TEST_SLC_DISK)"
RC=$C/root
dram_run() { env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" SRS_TEST_SLC_DISK="$1" "$BIN" storage --dir "$D" --slc --yes 2>"$TMP/err"; }
reset_cache; mkdir -p "$RC"
printf 'sn        : S1234567890\nhmpre     : 16384\n' >"$RC/nvme-idctrl-nvme9n1.txt"
out=$(dram_run nvme9n1); rc=$?
[ "$rc" = 0 ] && ok "hmpre 16384: exit 0" || bad "hmpre 16384: exit $rc: $(head -3 "$TMP/err")"
grep -qE "^Drive memory \(DRAM\) +DRAM-less: borrows 64 MiB of the PC's RAM" <<<"$out" && ok "DRAM-less, 64 MiB" || bad "no DRAM-less line: $(grep -i 'drive memory' <<<"$out")"
! grep -qF S1234567890 <<<"$out" && ! grep -qF S1234567890 "$RES" && ! grep -qF S1234567890 "$C/bench-history.tsv" && ok "the serial number is in no output, result file or history" || bad "the serial number leaked"
grep -qF 'DRAM no (HMB 64 MiB)' <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"
reset_cache; mkdir -p "$RC"
printf 'sn        : S1234567890\nhmpre     : 0\n' >"$RC/nvme-idctrl-nvme9n1.txt"
out=$(dram_run nvme9n1)
grep -qF "doesn't use system memory as a cache (HMB); likely has its own DRAM (HMPRE = 0)" <<<"$out" && ok "hmpre 0: no HMB, likely its own DRAM" || bad "hmpre 0: $(grep -i 'drive memory' <<<"$out")"
grep -qF 'DRAM likely' <<<"$(hist)" && ! grep -qF 'DRAM no' <<<"$(hist)" && ok "history: DRAM likely" || bad "history: '$(hist)'"
reset_cache; mkdir -p "$RC"
printf 'sn        : S1234567890\nhmpre     : 32768\n' >"$RC/nvme-idctrl-nvme9.txt"   # the controller's name works too
out=$(dram_run nvme9n1)
grep -qE 'borrows 128 MiB' <<<"$out" && ok "file named after the controller (nvme9) is found" || bad "nvme-idctrl-nvme9.txt: $(grep -i 'drive memory' <<<"$out")"
reset_cache; mkdir -p "$RC"
printf '[    1.0] nvme nvme9: allocated 40 MiB host memory buffer (10 segments).\n' >"$RC/dmesg.txt"
out=$(dram_run nvme9n1)
grep -qF 'kernel gave it 40 MiB' <<<"$out" && ok "no idctrl file: the kernel log's 40 MiB" || bad "kernel log: $(grep -i 'drive memory' <<<"$out")"
grep -qF 'DRAM no (HMB 40 MiB)' <<<"$(hist)" && ok "history: $(hist)" || bad "history: '$(hist)'"
reset_cache
out=$(dram_run nvme9n1)
grep -qF 'unknown (needs root' <<<"$out" && ok "no cache at all: unknown (needs root ...)" || bad "no cache: $(grep -i 'drive memory' <<<"$out")"
grep -qF 'DRAM unknown' <<<"$(hist)" && ok "history: DRAM unknown" || bad "history: '$(hist)'"
reset_cache; mkdir -p "$RC"
printf 'sn        : S1234567890\nhmpre     : 16384\n' >"$RC/nvme-idctrl-nvme9n1.txt"
out=$(dram_run sda)
grep -qF 'not checked (only NVMe drives report it)' <<<"$out" && ok "sda: not checked (only NVMe drives report it)" || bad "sda: $(grep -i 'drive memory' <<<"$out")"
d_empty && ok "test folder still empty" || bad "test folder not empty: $(ls -A "$D")"
# the question names it too (needs a terminal: ask_text, answer n)
if command -v script >/dev/null 2>&1; then
    printf 'sn        : S1234567890\nhmpre     : 16384\n' >"$RC/nvme-idctrl-nvme9n1.txt"
    out=$(printf 'n\n' | env "${BIG[@]}" SRS_TEST_SLC_TRACE="$KNEE" SRS_TEST_SLC_DISK=nvme9n1 script -qec "'$BIN' storage --dir '$D' --slc" /dev/null 2>&1)
    tr -d '\r' <<<"$out" | grep -qE "Drive memory: DRAM-less: borrows 64 MiB" && ok "the question says: Drive memory: DRAM-less ..." || bad "question lacks the DRAM line: $out"
    grep -qF S1234567890 <<<"$out" && bad "the question shows the serial number"
fi
# srs-root.sh: the only nvme sub-commands are the two read-only ones
subs=$(grep -v '^[[:space:]]*#' "$SRC/srs-root.sh" | grep -oE 'nvme [a-z-]+' | sort -u | tr '\n' ',')
[ "$subs" = 'nvme id-ctrl,nvme smart-log,' ] && ok "srs-root.sh runs only nvme id-ctrl and nvme smart-log" || bad "srs-root.sh nvme commands: $subs"
! grep -v '^[[:space:]]*#' "$SRC/srs-root.sh" | grep -qE 'admin-passthru|set-feature|nvme (format|write|sanitize)' && ok "srs-root.sh has no admin-passthru / set-feature / format / write / sanitize" || bad "srs-root.sh has a writing nvme command"

echo "== opt-in: a real write of 64 MB (only with SRS_TEST_STORAGE_DIR)"
if [ -n "${SRS_TEST_STORAGE_DIR:-}" ]; then
    reset_cache
    before=$(ls -A "$SRS_TEST_STORAGE_DIR")
    out=$(env -u SRS_TEST_SLC_TRACE SRS_TEST_SLC_MAX_MB=64 "$BIN" storage --dir "$SRS_TEST_STORAGE_DIR" --slc --yes 2>"$TMP/err"); rc=$?
    after=$(ls -A "$SRS_TEST_STORAGE_DIR")
    [ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(cat "$TMP/err")"
    grep -qF 'SRS-TEST: slc direct=1' "$TMP/err" && ok "direct I/O: $(grep 'SRS-TEST: slc' "$TMP/err")" || bad "no 'SRS-TEST: slc direct=1': $(cat "$TMP/err")"
    if grep -qF 'fs=btrfs' "$TMP/err"; then grep -qF 'nocow=1' "$TMP/err" && ok "btrfs: NOCOW set" || bad "btrfs without nocow=1"; fi
    grep -qE 'no drop found in 0\.1 GB written' <<<"$out" && ok "no drop found in 0.1 GB written" || bad "result: $(grep -E '^(Today|Written|Stopped)' <<<"$out")"
    [ "$before" = "$after" ] && ok "no file left in $SRS_TEST_STORAGE_DIR" || bad "the folder changed: before '$before' after '$after'"
else
    echo "  skip  real SLC write (set SRS_TEST_STORAGE_DIR=folder-on-a-drive to include it; 64 MB)"
fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "slc-test: all ok" || echo "slc-test: FAILED"
exit $fail
