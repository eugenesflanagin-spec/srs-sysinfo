#!/usr/bin/env bash
# tests/bench-os-test.sh - correctness test for the OS Latency Benchmark (bench_os.c).
# Tiny runs only (about 1-2 s in all), so it is safe on a desktop.
#
#   tests/bench-os-test.sh [BINARY]     default: dist/native/sysreport-search (make native)
#
# When BINARY knows "os-latency" a short CLI run is checked too. The engine itself is always
# checked through a small test program built here (bench_os.c + the Makefile's sources, with
# -DSRS_NO_MAIN): sane statistics in every row (best <= median <= 95% <= 99% <= worst), the
# result file and history line, no child process left, no temporary folder left - also after
# a run that is stopped in the middle of the context-switch test and in the middle of the file test.
# Results go to a throw-away HOME, so ~/.cache/srs and the run history are not touched.
#
#   SANITIZE=1 tests/bench-os-test.sh   builds the test program with -fsanitize=address,undefined
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-$SRC/dist/native/sysreport-search}
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
leftovers() { find "$HOME/.cache/srs" -maxdepth 1 -name 'srs-os-*' 2>/dev/null | wc -l; }

echo "== build the test program"
cat > "$TMP/harness.c" <<'C'
#define _GNU_SOURCE
#include "bench_os.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>
static volatile int cancel;
static void *stopper(void *p) { struct timespec d = { 0, (long)(size_t)p }; nanosleep(&d, NULL); cancel = 1; return NULL; }
static int live;
static void cb(const os_row *r, int i, void *ud) { (void)r; (void)i; (void)ud; live++; }
int main(int argc, char **argv)
{
    os_cfg c;
    static os_result r;
    srs_out o;
    pthread_t t;
    int rc, i;
    os_cfg_default(&c);
    c.samples = 200;
    c.jitter_secs = 0.2;
    c.cb = cb;
    if (argc > 1 && !strcmp(argv[1], "stop")) {   /* switch + files, Stop after 40 ms (in the switch test) */
        c.run_mask = 1u << OS_G_SWITCH | 1u << OS_G_FILES;
        c.samples = 1000000;
        pthread_create(&t, NULL, stopper, (void *)(size_t)40000000);
    } else if (argc > 1 && !strcmp(argv[1], "stopfiles")) {   /* files only, 100000 files, Stop after 40 ms */
        c.run_mask = 1u << OS_G_FILES;
        c.samples = 1000000;
        pthread_create(&t, NULL, stopper, (void *)(size_t)40000000);
    }
    if (argc > 1 && !strcmp(argv[1], "mem")) {   /* 4.2: the memory group only, for the 2 MiB row's context */
        c.run_mask = 1u << OS_G_MEMORY;
        c.samples = 200;
    }
    so_text_init(&o, stdout);
    rc = bench_os(&c, &r, &o, &cancel);
    if (argc > 1 && strncmp(argv[1], "stop", 4) == 0) pthread_join(t, NULL);
    for (i = 0; i < r.nrows; i++)
        printf("ROW|%s|%d|%ld|%.1f|%.1f|%.1f|%.1f|%.1f\n", r.row[i].name, r.row[i].skipped, r.row[i].n, r.row[i].best,
               r.row[i].med, r.row[i].p95, r.row[i].p99, r.row[i].worst);
    printf("RC|%d|%d|%d\n", rc, r.cancelled, live);
    printf("CHILD|%d\n", waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD ? 0 : 1);
    printf("SCHED|%s|%s\n", r.sched, r.sched_detail);
    return 0;
}
C
SECS=$(make -s -C "$SRC" --no-print-directory --eval 'srs-print-secs:; @echo $(SECS)' srs-print-secs)
case " $SECS " in *" bench_os.c "*) ;; *) SECS="$SECS bench_os.c" ;; esac
SAN=; [ "${SANITIZE:-0}" = 1 ] && SAN="-fsanitize=address,undefined -fno-omit-frame-pointer -g"
( cd "$SRC" && /usr/bin/gcc -std=c11 -Wall -Wextra -Wno-format-truncation -O2 $SAN -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread \
    -DSRS_NO_MAIN -I"$SRC" -o "$TMP/harness" "$TMP/harness.c" core.c cli.c plat_posix.c $SECS -lm ) 2>"$TMP/build.log"
# bench_os.c alone with the strict flags (format truncation warnings on)
/usr/bin/gcc -std=c11 -Wall -Wextra -O2 -D_DEFAULT_SOURCE -DSRS_HAVE_SECTIONS -pthread -I"$SRC" -c -o /dev/null "$SRC/bench_os.c" 2>>"$TMP/build.log"
if [ -x "$TMP/harness" ]; then
    grep -n "bench_os.*warning" "$TMP/build.log" && bad "compiler warnings in bench_os.c" || ok "built${SAN:+ (address + undefined sanitizers)}"
else
    cat "$TMP/build.log"; bad "test program does not build"; exit 1
fi

echo "== short full run (200 samples, 0.2 s tick)"
t0=$(date +%s.%N)
out=$("$TMP/harness")
t1=$(date +%s.%N)
rows=$(grep -c '^ROW|' <<<"$out")
[ "$rows" -ge 20 ] && ok "$rows result rows in $(printf '%.1f' "$(echo "$t1 - $t0" | bc)") s" || bad "only $rows rows"
awk -F'|' '/^ROW\|/ && $3 == 0 { if (!($4 > 0 && $5 <= $6 && $6 <= $7 && $7 <= $8 && $8 <= $9 && $5 >= 0)) { print "  FAIL  bad statistics: " $0; e = 1 } }
           /^ROW\|/ && $3 == 1 { print "  note  skipped: " $2 }
           END { exit e }' <<<"$out" && ok "statistics ordered in every measured row" || fail=1
IFS='|' read -r _ rc cancelled live <<<"$(grep '^RC|' <<<"$out")"
[ "$rc" = 0 ] && [ "$cancelled" = 0 ] && [ "$live" = "$rows" ] && ok "return 0, live callback for every row" || bad "rc=$rc cancelled=$cancelled live=$live rows=$rows"
grep -q '^CHILD|0' <<<"$out" && ok "no child process left" || bad "a child process was left behind"
ok "scheduler: $(grep '^SCHED|' <<<"$out" | cut -d'|' -f2)"
[ -s "$HOME/.cache/srs/bench-os-latency.txt" ] && grep -q "Median" "$HOME/.cache/srs/bench-os-latency.txt" && ok "result file written" || bad "no bench-os-latency.txt"
grep -q $'\tos-latency\t' "$HOME/.cache/srs/bench-history.tsv" 2>/dev/null && ok "history line added" || bad "no history line"
[ "$(leftovers)" = 0 ] && ok "no temporary folder left" || bad "temporary folder left in ~/.cache/srs"

echo "== Stop in the middle"
out=$("$TMP/harness" stop)
IFS='|' read -r _ rc cancelled live <<<"$(grep '^RC|' <<<"$out")"
[ "$rc" = 1 ] && [ "$cancelled" = 1 ] && ok "return 1 (stopped) after $live finished rows" || bad "stop: rc=$rc cancelled=$cancelled"
grep -q "Stopped before the end" <<<"$out" && ok "result says it was stopped" || bad "no Stopped line"
grep -q '^CHILD|0' <<<"$out" && ok "no child process left" || bad "a child process was left behind"
[ "$(leftovers)" = 0 ] && ok "no temporary folder left" || bad "temporary folder left after Stop"

echo "== Stop in the middle of the file test"
out=$("$TMP/harness" stopfiles)
IFS='|' read -r _ rc cancelled live <<<"$(grep '^RC|' <<<"$out")"
[ "$rc" = 1 ] && [ "$cancelled" = 1 ] && ok "return 1 (stopped)" || bad "stop in files: rc=$rc cancelled=$cancelled"
[ "$(leftovers)" = 0 ] && ok "no temporary folder or file left" || bad "temporary folder left after Stop in the file test"

echo "== folder left by a killed run is removed next time"
mkdir -p "$HOME/.cache/srs/srs-os-999999-AbC123" && : > "$HOME/.cache/srs/srs-os-999999-AbC123/f000001"
mkdir -p "$HOME/.cache/srs/srs-os-999999-KEEPME" && : > "$HOME/.cache/srs/srs-os-999999-KEEPME/other.txt"
"$TMP/harness" stop >/dev/null
[ ! -e "$HOME/.cache/srs/srs-os-999999-AbC123" ] && ok "stale test folder removed" || bad "stale test folder still there"
[ -e "$HOME/.cache/srs/srs-os-999999-KEEPME/other.txt" ] && ok "a folder holding other files is left alone" || bad "removed a file that was not ours"

echo "== the 2 MiB row's context (made-up /proc and /sys files)"
HP=$TMP/thp; mkdir -p "$HP"
printf 'always [madvise] never\n' > "$HP/enabled"
printf 'always defer [defer+madvise] madvise never\n' > "$HP/defrag"
printf 'MemTotal:       32000000 kB\nMemFree:         1200000 kB\nMemAvailable:   20000000 kB\n' > "$HP/meminfo"
printf 'Node 0, zone   Normal 900 800 700 600 500 400 300 200 100 1 1\n' > "$HP/buddyinfo"
printf 'thp_fault_alloc 5\nthp_fault_fallback 35\n' > "$HP/vmstat"
printf 'thp_fault_alloc 6\nthp_fault_fallback 74\n' > "$HP/vmstat.after"
SRS_TESTING=1 SRS_TEST_THP_DIR=$HP SRS_TEST_THP_GOT=0 "$TMP/harness" mem > "$TMP/hp.out" 2>&1
thpl=$(grep -A1 '^Transparent huge pages' "$TMP/hp.out")
[ "$(head -1 <<<"$thpl" | sed -E 's/^Transparent huge pages +//')" = "always [madvise] never" ] && [ -n "$(sed -n 2p <<<"$thpl" | tr -d '[:space:]')" ] && ok "THP line: no trailing newline, next line not blank" || bad "THP line has a stray newline: $thpl"
grep -E '^Huge pages \(2 MiB row\) +enabled=madvise, defrag=defer\+madvise' "$TMP/hp.out" >/dev/null && ok "THP modes line" || bad "no 'Huge pages (2 MiB row)' modes line"
grep -F 'MemFree 1,172 MB, MemAvailable 19,531 MB' "$TMP/hp.out" | grep -F '(MemAvailable also counts file cache Linux can drop)' >/dev/null && ok "MemFree / MemAvailable line" || bad "MemFree / MemAvailable line wrong"
grep -E '^Free 2 MiB blocks then +3 \(6 MB\)' "$TMP/hp.out" >/dev/null && ok "free 2 MiB blocks line" || bad "free 2 MiB blocks line wrong"
grep -F 'thp_fault_alloc +1, thp_fault_fallback +39' "$TMP/hp.out" | grep -F '(/proc/vmstat, the whole PC)' >/dev/null && ok "vmstat deltas" || bad "vmstat deltas wrong"
grep -F 'Few 2 MiB blocks were truly free (6 MB; the rest is file cache). With defrag=defer+madvise, a program that asks for huge pages waits' "$TMP/hp.out" >/dev/null && ok "the explaining sentence" || bad "no 'few free blocks' sentence"
n=$(sed -n '/^Huge pages (2 MiB row)/,/^CPUs used/p' "$TMP/hp.out" | grep -iw fault | grep -v thp_fault | wc -l)
[ "$n" = 0 ] && ok "the context lines never call a low count a fault" || bad "a context line says 'fault'"
grep -E '^Page fault, 2 MiB huge page.*0 of [0-9]+ got a huge page' "$TMP/hp.out" >/dev/null && ok "row detail: 0 of N got a huge page" || bad "row detail changed"
grep -E 'os-latency' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -E '4K fault [^,]+, 2M fault [^,]+ \(0/[0-9]+ huge\)' >/dev/null && ok "history line: 2M fault ... (0/N huge)" || bad "history line has no '2M fault ... (0/' part"
printf 'always madvise [never]\n' > "$HP/enabled"
SRS_TESTING=1 SRS_TEST_THP_DIR=$HP SRS_TEST_THP_GOT=0 "$TMP/harness" mem > "$TMP/hp2.out" 2>&1
grep -E '^Page fault, 2 MiB huge page +-' "$TMP/hp2.out" | grep -F 'transparent huge pages are switched off' >/dev/null && ok "THP off: row skipped with its reason" || bad "THP off: row not skipped"
grep -q '^Huge pages (2 MiB row)' "$TMP/hp2.out" && bad "THP off: context lines shown" || ok "THP off: no context lines"
EMPTY=$TMP/thp-empty; mkdir -p "$EMPTY"
SRS_TESTING=1 SRS_TEST_THP_DIR=$EMPTY "$TMP/harness" mem > "$TMP/hp3.out" 2>&1; rc=$?
[ "$rc" = 0 ] && grep -E '^Page fault, 2 MiB huge page +-' "$TMP/hp3.out" >/dev/null && ! grep -q '^Huge pages (2 MiB row)' "$TMP/hp3.out" && ok "nothing readable: row skipped, no crash" || bad "nothing readable: rc=$rc"

if [ -x "$BIN" ] && "$BIN" os-latency --help >/dev/null 2>&1; then
    echo "== CLI: $BIN os-latency"
    out=$("$BIN" os-latency --samples 200 --tick-seconds 0.2 --yes 2>&1); rc=$?
    [ "$rc" = 0 ] && grep -q "Median" <<<"$out" && ok "CLI run" || bad "CLI run (exit $rc)"
    "$BIN" os-latency --samples 200 --tick-seconds 0.2 </dev/null >/dev/null 2>&1; rc=$?
    [ "$rc" = 2 ] && ok "asks first (no --yes, no terminal: not started)" || bad "os-latency started without --yes (exit $rc)"
    "$BIN" os-latency --no-such-option --yes >/dev/null 2>&1; rc=$?
    [ "$rc" = 2 ] && ok "unknown option: exit 2, nothing run" || bad "unknown option gave exit $rc"
else
    echo "== CLI: skipped ($BIN has no os-latency command yet)"
fi
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
exit $fail
