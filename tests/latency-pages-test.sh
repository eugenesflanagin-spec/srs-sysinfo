#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/latency-pages-test.sh - Memory Latency on 4 KiB pages and on 2 MiB pages (SRS 4.2 A): the two columns, the
# "TLB-bound (page walks)" label and the notes under the table.
# Tiny runs only: real walks up to 4 MB; the 256 MB table is made-up numbers (SRS_TEST_LAT_FAKE: no memory is walked).
# Safe on a desktop.
#
#   tests/latency-pages-test.sh [BINARY]     default: dist/native/sysreport-search (make native)
#
# The Level rule is checked through a small test program built here (the Makefile's sources, with -DSRS_NO_MAIN) that
# calls bench_lat_level; the table and the notes through the command line. Made-up /sys files (SRS_TEST_THP_DIR) set
# the transparent huge page modes, so the result does not depend on this PC's settings. Results go to a throw-away HOME.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
export SHELL=/bin/sh   # "script" starts the login shell, and some (fish) write files into the made-up home
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
BIN=$(readlink -f "$BIN")
[ -x "$BIN" ] || { echo "no binary: $BIN (run make native)"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"   # a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
mkdir -p "$HOME"
export SRS_TESTING=1   # the hooks below work only with it (make test-bench does not export it for this script)
unset SRS_TEST_LAT_FAKE SRS_TEST_LAT_CSZ SRS_TEST_LAT_HUGE_PCT SRS_TEST_THP_DIR
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# the table's data rows: the lines after the header, up to the blank line after the table
rows() { sed -n '/^Block  *4 KiB pages/,/^$/p' | sed '1d;/^$/d'; }
# cell K of each row: cells are split by two or more spaces ("not run" and the Level cell hold single spaces)
cell() { awk -F'  +' -v k="$1" '{ print $k }'; }
# the cell K of the row whose block is B
rowcell() { awk -F'  +' -v b="$1" -v k="$2" '$1 == b { print $k }'; }

# made-up /sys and /proc files for the huge-page reader (thp_info.c)
ON=$TMP/thp-on; mkdir -p "$ON"
printf '[always] madvise never\n' > "$ON/enabled"
printf 'always [defer] defer+madvise madvise never\n' > "$ON/defrag"
OFF=$TMP/thp-off; mkdir -p "$OFF"
printf 'always madvise [never]\n' > "$OFF/enabled"
FEW=$TMP/thp-few; mkdir -p "$FEW"
printf 'always [madvise] never\n' > "$FEW/enabled"
printf 'always [defer] defer+madvise madvise never\n' > "$FEW/defrag"
printf 'Node 0, zone   Normal 9 8 7 6 5 4 3 2 1 0 0\n' > "$FEW/buddyinfo"   # orders 9 and 10 empty: 0 free 2 MiB blocks

echo "== CLI: latency --max 4 (a real 4 MB walk on 4 KiB pages, then on 2 MiB pages)"
out=$(SRS_TEST_THP_DIR=$ON "$BIN" latency --max 4 --yes 2>&1); rc=$?
if ! grep -qE '^Block +4 KiB pages +2 MiB pages +Level' <<<"$out"; then
    bad "no 'Block  4 KiB pages  2 MiB pages  Level' header (exit $rc)"
    echo "  stop  the larger runs below need the new engine (an older one would walk 256 MB for real)"
    exit 1
fi
ok "header: Block, 4 KiB pages, 2 MiB pages, Level"
sed -n '/^Block  *4 KiB pages/,/^Level = /p' <<<"$out" | sed 's/^/        | /'   # the table and its notes, for the log
r=$(rows <<<"$out")
n=$(grep -c . <<<"$r")
[ "$rc" = 0 ] && [ "$n" = 11 ] && [ "$(head -1 <<<"$r" | cell 1)" = 4KB ] && [ "$(tail -1 <<<"$r" | cell 1)" = 4MB ] \
    && ok "exit 0, 11 data rows (4KB to 4MB)" || bad "exit $rc, $n rows: $r"
awk -F'  +' '$2 !~ / ns$/ { e = 1 } END { exit e }' <<<"$r" && ok "every 4 KiB pages cell ends in ' ns'" || bad "a 4 KiB pages cell is not a time: $r"
awk -F'  +' '$3 !~ / ns$/ { e = 1 } END { exit e }' <<<"$r" && ok "every 2 MiB pages cell ends in ' ns' (the pass ran)" || bad "a 2 MiB pages cell is not a time: $r"
grep -qE '^2 MiB pages: [0-9]+ of 2 ' <<<"$out" && ok "note: $(grep -E '^2 MiB pages: ' <<<"$out")" || bad "no '2 MiB pages: N of 2' note (4 MB buffer = two 2 MiB blocks)"
grep -q 'Level = smallest cache' <<<"$out" && ok "the Level note is still there" || bad "the Level note is gone"
[ -s "$HOME/.cache/srs/bench-latency.txt" ] && grep -q '2 MiB pages' "$HOME/.cache/srs/bench-latency.txt" && ok "result file has both columns" || bad "bench-latency.txt has no 2 MiB pages column"
all=$out

echo "== build the test program (bench_lat_level)"
cat > "$TMP/harness.c" <<'C'
#include "bench.h"
#include <stdio.h>
#include <string.h>
int main(int argc, char **argv)
{
    static const long csz[4] = { 0, 32768, 1048576, 100663296 }, none[4] = { 0, 0, 0, 0 }, nol2[4] = { 0, 32768, 0, 100663296 };
    static const struct { long sz; double ns4k, ns2m; int huge_ok; } t[] = {
        { 2097152, 14.0, 9.0, 1 },    /* 0: ratio 1.56, 5 ns: TLB-bound */
        { 2097152, 10.0, 9.0, 1 },    /* 1: ratio 1.11: no */
        { 2097152, 1.9, 1.0, 1 },     /* 2: ratio 1.9 but only 0.9 ns: no */
        { 2097152, 14.0, 9.0, 0 },    /* 3: no huge pages: no claim */
        { 268435456, 90, 60, 1 },     /* 4: does not fit a cache: DRAM */
        { 2097152, 14.0, -1, 1 },     /* 5: 2 MiB pass not measured (stopped): no claim */
        { 32768, 4.0, 1.0, 1 },       /* 6: L1, ratio 4, 3 ns: fits L2 -> no label (owner's rule R7) */
        { 1048576, 14.0, 9.0, 1 },    /* 7: exactly the L2 size, ratio 1.56, 5 ns: fits L2 -> no label */
        { 1052672, 14.0, 9.0, 1 },    /* 8: one 4 KiB page above L2: L3, TLB-bound */
        { 524288, 30.0, 3.0, 1 },     /* 9: L2, ratio 10: fits L2 -> no label */
    };
    static volatile int stop = 1;
    char b[64];
    size_t i;
    if (argc > 1 && !strcmp(argv[1], "stopped")) {   /* Stop pressed before the run: nothing walked, no 2 MiB buffer */
        srs_out o;
        int rc;
        so_text_init(&o, stdout);
        bench_set_cancel(&stop);
        rc = bench_latency(4L * 1024 * 1024, &o);
        printf("RC|%d\n", rc);
        return 0;
    }
    for (i = 0; i < sizeof t / sizeof t[0]; i++)
        printf("LVL|%zu|%s\n", i, bench_lat_level(t[i].sz, csz, t[i].ns4k, t[i].ns2m, t[i].huge_ok, b, sizeof b));
    printf("LVL|nocache|%s\n", bench_lat_level(2097152, none, 14.0, 9.0, 1, b, sizeof b));
    printf("LVL|nol2|%s\n", bench_lat_level(2097152, nol2, 14.0, 9.0, 1, b, sizeof b));
    return 0;
}
C
SECS=$(make -s -C "$SRC" --no-print-directory --eval 'srs-print-secs:; @echo $(SECS)' srs-print-secs)
( cd "$SRC" && /usr/bin/gcc -std=c11 -Wall -Wextra -Wno-format-truncation -O2 -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread \
    -DSRS_NO_MAIN -I"$SRC" -o "$TMP/harness" "$TMP/harness.c" core.c cli.c plat_posix.c $SECS -lm ) 2>"$TMP/build.log"
if [ -x "$TMP/harness" ]; then ok "built"; else cat "$TMP/build.log"; bad "test program does not build"; exit 1; fi

echo "== the Level rule (L1d 32KB, L2 1MB, L3 96MB)"
u=$("$TMP/harness")
want() { local got; got=$(grep "^LVL|$1|" <<<"$u" | cut -d'|' -f3); [ "$got" = "$2" ] && ok "$3 -> '$got'" || bad "$3: got '$got', want '$2'"; }
want 0 "L3, TLB-bound (page walks)" "2 MiB block, 14.0 vs 9.0 ns, huge pages"
want 1 "L3" "2 MiB block, 10.0 vs 9.0 ns (ratio 1.11)"
want 2 "L3" "2 MiB block, 1.9 vs 1.0 ns (0.9 ns < 1.0)"
want 3 "L3" "2 MiB block, 14.0 vs 9.0 ns, no huge pages"
want 4 "DRAM" "256 MiB block, 90 vs 60 ns"
want 5 "L3" "2 MiB block, 2 MiB pass not measured (-1)"
want 6 "L1" "32 KiB block, 4.0 vs 1.0 ns (fits L1: no label)"
want 7 "L2" "1 MiB block = the L2 size, 14.0 vs 9.0 ns (fits L2: no label)"
want 8 "L3, TLB-bound (page walks)" "1 MiB + 4 KiB block (just above L2), 14.0 vs 9.0 ns"
want 9 "L2" "512 KiB block, 30.0 vs 3.0 ns (fits L2: no label)"
want nol2 "L3" "2 MiB block, 14.0 vs 9.0 ns, L2 size unknown (no label)"
want nocache "?" "no cache sizes known"
grep -q 'slow L3' <<<"$u" && bad "a Level cell says 'slow L3'" || ok "no result says 'slow L3'"

echo "== Stop before the run"
s=$("$TMP/harness" stopped)
grep -q '^RC|1$' <<<"$s" && grep -q 'Stopped before the end' <<<"$s" && ok "return 1, the table says it was stopped" || bad "stopped run: $s"
grep -qE '^2 MiB pages: not run' <<<"$s" && ok "note: $(grep -E '^2 MiB pages: ' <<<"$s")" || bad "stopped run: no '2 MiB pages: not run' note"
grep -q 'TLB-bound' <<<"$s" && bad "stopped run names a block TLB-bound" || ok "stopped run: no TLB-bound claim"

echo "== CLI: transparent huge pages switched off (enabled=never), --max 2"
out=$(SRS_TEST_THP_DIR=$OFF "$BIN" latency --max 2 --yes 2>&1); rc=$?
r=$(rows <<<"$out")
[ "$rc" = 0 ] && [ -n "$r" ] && awk -F'  +' '$3 != "not run" { e = 1 } END { exit e }' <<<"$r" && ok "every 2 MiB pages cell is 'not run'" || bad "THP off: exit $rc, rows: $r"
grep -F 'Transparent huge pages are switched off (enabled=never)' <<<"$out" | grep -qF 'SRS changes no setting' \
    && ok "note: switched off, SRS changes no setting" || bad "THP off: no switched-off note"
grep -q 'TLB-bound' <<<"$out" && bad "THP off: a block is called TLB-bound" || ok "THP off: no TLB-bound"
all=$all$out

echo "== CLI: the huge-page setting cannot be read (empty folder), --max 1"
EMPTY=$TMP/thp-empty; mkdir -p "$EMPTY"
out=$(SRS_TEST_THP_DIR=$EMPTY "$BIN" latency --max 1 --yes 2>&1); rc=$?
r=$(rows <<<"$out")
[ "$rc" = 0 ] && [ -n "$r" ] && awk -F'  +' '$3 != "not run" { e = 1 } END { exit e }' <<<"$r" && ok "exit 0, every 2 MiB pages cell is 'not run'" || bad "unreadable: exit $rc, rows: $r"
grep -qE '^2 MiB pages: not run\. SRS could not read whether transparent huge pages are switched on' <<<"$out" && ok "note: not run, the setting could not be read" || bad "unreadable: no 'could not read' note"
grep -qE 'enabled=never|TLB-bound' <<<"$out" && bad "unreadable: says enabled=never or TLB-bound" || ok "unreadable: no 'enabled=never', no TLB-bound"
all=$all$out

echo "== CLI: no huge page got (SRS_TEST_LAT_HUGE_PCT=0), no free 2 MiB block, defrag=defer, --max 2"
out=$(SRS_TEST_THP_DIR=$FEW SRS_TEST_LAT_HUGE_PCT=0 "$BIN" latency --max 2 --yes 2>&1); rc=$?
[ "$rc" = 0 ] && grep -qF '2 MiB pages: 0 of 1' <<<"$out" && ok "note: 2 MiB pages: 0 of 1" || bad "exit $rc, no '2 MiB pages: 0 of 1' note"
grep -qF 'Few 2 MiB blocks were truly free (0 MB; the rest is file cache). With defrag=defer, programs get small pages at once instead of waiting.' <<<"$out" \
    && ok "note: few free 2 MiB blocks, defrag=defer" || bad "no 'Few 2 MiB blocks were truly free' sentence"
grep -q 'TLB-bound' <<<"$out" && bad "no huge pages: a block is called TLB-bound" || ok "no huge pages: no TLB-bound"
all=$all$out

echo "== CLI: made-up numbers (SRS_TEST_LAT_FAKE), --max 256 renders without walking"
printf '1048576 14.0 9.0\n2097152 14.0 9.0\n268435456 90 60\n' > "$TMP/fake.txt"
t0=$(date +%s.%N)
out=$(SRS_TEST_THP_DIR=$ON SRS_TEST_LAT_FAKE=$TMP/fake.txt SRS_TEST_LAT_CSZ=32768,1048576,100663296 SRS_TEST_LAT_HUGE_PCT=100 \
      "$BIN" latency --max 256 --yes 2>&1); rc=$?
t1=$(date +%s.%N)
sed -n '/^Block  *4 KiB pages/,/^Level = /p' <<<"$out" | sed 's/^/        | /'
r=$(rows <<<"$out")
[ "$rc" = 0 ] && [ "$(grep -c . <<<"$r")" = 3 ] && ok "exit 0, the 3 made-up rows in $(printf '%.2f' "$(echo "$t1 - $t0" | bc)") s" || bad "fake run: exit $rc, rows: $r"
[ "$(rowcell 2MB 4 <<<"$r")" = "L3, TLB-bound (page walks)" ] && ok "2MB row: L3, TLB-bound (page walks)" || bad "2MB row Level: '$(rowcell 2MB 4 <<<"$r")'"
[ "$(rowcell 2MB 2 <<<"$r")|$(rowcell 2MB 3 <<<"$r")" = "14.00 ns|9.00 ns" ] && ok "2MB row: 14.00 ns, 9.00 ns" || bad "2MB row times: $(grep '^2MB' <<<"$r")"
[ "$(rowcell 1MB 4 <<<"$r")" = "L2" ] && ok "1MB row: L2 (14.0 vs 9.0 ns, but it fits L2: no label)" || bad "1MB row Level: '$(rowcell 1MB 4 <<<"$r")'"
grep -q 'Blocks that fit in L2 get no label' <<<"$out" && ok "the TLB note says L2-sized blocks get no label" || bad "the TLB note does not say L2-sized blocks get no label"
[ "$(rowcell 256MB 4 <<<"$r")" = "DRAM" ] && ok "256MB row: DRAM" || bad "256MB row Level: '$(rowcell 256MB 4 <<<"$r")'"
grep -qF '2 MiB pages: 128 of 128 2 MiB blocks of the 256MB buffer were huge pages' <<<"$out" && ok "note: 128 of 128 blocks" || bad "no '128 of 128' note"
grep -q 'not a slow cache' <<<"$out" && ok "the TLB note: $(grep -o '^TLB-bound (page walks): [^,]*' <<<"$out")..." || bad "no TLB note ('not a slow cache')"
all=$all$out
out=$(SRS_TEST_THP_DIR=$ON SRS_TEST_LAT_FAKE=$TMP/fake.txt SRS_TEST_LAT_CSZ=32768,1048576,100663296 SRS_TEST_LAT_HUGE_PCT=50 \
      "$BIN" latency --max 256 --yes 2>&1); rc=$?
[ "$rc" = 0 ] && ! grep -q 'TLB-bound' <<<"$out" && ok "the same at 50 % huge pages: no TLB-bound anywhere" || bad "50 %: exit $rc or TLB-bound named"
grep -qF '2 MiB pages: 64 of 128' <<<"$out" && grep -q 'under 90 %' <<<"$out" && ok "note: 64 of 128, under 90 %" || bad "50 %: no '64 of 128 ... under 90 %' note"
all=$all$out
printf 'not numbers\n' > "$TMP/bad.txt"
out=$(SRS_TEST_THP_DIR=$ON SRS_TEST_LAT_FAKE=$TMP/bad.txt "$BIN" latency --max 256 --yes 2>&1); rc=$?
[ "$rc" != 0 ] && [ -z "$(rows <<<"$out")" ] && ok "a made-up file with no rows: exit $rc, nothing walked or shown" || bad "bad fake file: exit $rc: $out"

echo "== the hooks need SRS_TESTING=1 (--max 1: a real 1 MB walk)"
out=$(env -u SRS_TESTING SRS_TEST_LAT_FAKE=$TMP/fake.txt SRS_TEST_LAT_CSZ=1,2,3 SRS_TEST_LAT_HUGE_PCT=100 "$BIN" latency --max 1 --yes 2>&1); rc=$?
r=$(rows <<<"$out")
[ "$rc" = 0 ] && [ "$(grep -c . <<<"$r")" = 9 ] && ! grep -q '^256MB' <<<"$r" && ok "without SRS_TESTING=1: a real walk (9 rows), the made-up file ignored" || bad "hook not gated: exit $rc, rows: $r"
grep -q 'L1d 1B' <<<"$out" && bad "SRS_TEST_LAT_CSZ used without SRS_TESTING=1" || ok "SRS_TEST_LAT_CSZ ignored without SRS_TESTING=1"

echo "== CLI: --max 1 (smaller than one 2 MiB page)"
out=$(SRS_TEST_THP_DIR=$ON "$BIN" latency --max 1 --yes 2>&1); rc=$?
[ "$rc" = 0 ] && grep -qE '^Block +4 KiB pages +2 MiB pages +Level' <<<"$out" && ok "exit 0, with a 2 MiB pages column" || bad "--max 1: exit $rc"
grep -qE '^2 MiB pages: [0-9]+ of 1 2 MiB blocks of the 2MB buffer' <<<"$out" && ok "the buffer is rounded up to one 2 MiB block" || bad "--max 1: no 'of 1 2 MiB blocks of the 2MB buffer' note"
all=$all$out
grep -q 'slow L3' <<<"$all" && bad "a run says 'slow L3'" || ok "no run says 'slow L3'"

echo "== the question"
ASK=$TMP/ask-home; mkdir -p "$ASK"
HOME=$ASK XDG_CACHE_HOME=$ASK/.cache "$BIN" latency --max 64 </dev/null >/dev/null 2>&1; rc=$?
[ "$rc" = 2 ] && [ -z "$(ls -A "$ASK")" ] && ok "no terminal, no --yes: exit 2, not started" || bad "latency --max 64 </dev/null: exit $rc"
if command -v script >/dev/null 2>&1; then
    q=$(printf 'n\n' | HOME=$ASK XDG_CACHE_HOME=$ASK/.cache script -qec "'$BIN' latency --max 64" /dev/null 2>&1 | tr '\r\n' '  ' | tr -s ' ')
    grep -q 'latency: not started' <<<"$q" && grep -qF '4 KiB' <<<"$q" && grep -qF '2 MiB' <<<"$q" && grep -q 'twice' <<<"$q" && [ -z "$(ls -A "$ASK")" ] \
        && ok "on a terminal, answer n: it names 4 KiB and 2 MiB pages and says it reads twice; not started" || bad "question: $q"
else
    echo "  skip  terminal answer (no 'script' command)"
fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "latency-pages-test: all passed" || echo "latency-pages-test: SOME FAILED"
exit $fail
