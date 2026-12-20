#!/usr/bin/env bash
# tests/bench-history-cpu-test.sh - 4.2.2: CPU Benchmark and CPU IPI Delay write one Benchmark History line per run.
# Real runs through the CLI (1 s, 2 CPUs), then a small test program that includes bench.c to check the line text
# for a Stopped run, a CPU without SMT, one-kind-only runs and a run that measured nothing. 4.3: a history file written
# before 4.3 (5 columns) is appended to as it is, and the Benchmark History view still reads it. 4.3 Task 36: the 11th
# column (conditions, "-" when not known), and the run conditions in the test program on the made-up trees of
# tests/runcond_fixtures (SRS_TEST_SYSFS_ROOT): nothing is captured under SRS_TESTING=1 without one; the stderr warning of a
# command-line run (gui 0) for boost-off / max-capped / pinned-low, none for normal / min-locked, none for the window (gui 1)
# or no output; a storage capture with the made-up drive nvme0n1 records io=adios; "changed during the run" when the tree
# changes between the start and the render.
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
static void cond_fn(srs_out *o, void *c) { (void)c; so_t(o, C_BLACK, "TITLE"); so_par(o); bench_busy_note(o); so_t(o, C_BLACK, "BODY"); so_par(o); }
int main(void)
{
    char b[400];
    {   /* 4.3: an old 5-column history file (OLD_HOME, written before 4.3) is appended to as it is; first, so no busy run is known */
        const char *old = getenv("OLD_HOME");
        char home[1024];
        snprintf(home, sizeof home, "%s", getenv("HOME"));
        if (old) { setenv("HOME", old, 1); bench_history_add("prime", "limit=100 threads=1", "0.001 s count=25 unchecked"); setenv("HOME", home, 1); }
        /* 4.3 Task 36 fix round 1: a 10-column file (written by 4.3 before Task 36) is appended to as it is, too */
        if ((old = getenv("MID_HOME"))) { setenv("HOME", old, 1); bench_history_add("prime", "limit=200 threads=1", "0.001 s count=46 unchecked"); setenv("HOME", home, 1); }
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
    /* 4.3 Task 36: the run conditions. First: under SRS_TESTING=1 without a made-up tree nothing is captured or read */
    {
        rc_info c;
        srs_out cli, win;
        char home[1024], *buf = NULL;
        size_t len = 0;
        FILE *mf;
        static const char *const fx[] = { "boost-off", "max-capped", "pinned-low", "normal", "min-locked" };
        const char *rcd = getenv("RC_FIXTURES"), *ch = getenv("COND_HOME");
        unsigned i;
        unsetenv("SRS_TEST_SYSFS_ROOT");
        busy_begin(BUSY_CPU_RUN);
        busy_end(NULL);
        printf("G|%d %d\n", rc_last(&c), busy_cond_now(&c));
        memset(&cli, 0, sizeof cli);
        memset(&win, 0, sizeof win);
        win.gui = 1;
        /* the stderr warning as a run starts: a command-line output (gui 0) only */
        for (i = 0; i < sizeof fx / sizeof fx[0]; i++) {
            char root[1200];
            snprintf(root, sizeof root, "%s/%s", rcd, fx[i]);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            fprintf(stderr, "FX|%s|cli\n", fx[i]); fflush(stderr);
            busy_begin(BUSY_CPU_RUN); busy_cond_begin(&cli, NULL); busy_end(NULL);
            fprintf(stderr, "FX|%s|gui\n", fx[i]); fflush(stderr);
            busy_begin(BUSY_CPU_RUN); busy_cond_begin(&win, NULL); busy_cond_begin(NULL, NULL); busy_end(NULL);
        }
        fprintf(stderr, "FX|end\n"); fflush(stderr);
        /* a storage run's capture with the tested drive: its I/O scheduler in the history's conditions */
        snprintf(home, sizeof home, "%s", getenv("HOME"));
        {
            char root[1200];
            snprintf(root, sizeof root, "%s/storage", rcd);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
        }
        setenv("HOME", ch, 1);
        busy_begin(BUSY_IO_RUN);
        busy_cond_begin(NULL, "nvme0n1");
        bench_history_add("storage", "made-up", "1 MB/s");
        /* "changed during the run": normal at the start, no-tuned (tuned off) when the result renders */
        {
            char root[1200];
            snprintf(root, sizeof root, "%s/normal", rcd);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            busy_begin(BUSY_CPU_RUN);
            busy_cond_begin(NULL, NULL);
            snprintf(root, sizeof root, "%s/no-tuned", rcd);
            setenv("SRS_TEST_SYSFS_ROOT", root, 1);
            if ((mf = open_memstream(&buf, &len))) {
                srs_out t;
                so_text_init(&t, mf);
                bench_save_render("cond-test", cond_fn, NULL, &t);
                fclose(mf);
                printf("CH|%s", buf ? buf : "");
                printf("CHEND|\n");
                free(buf);
            }
        }
        setenv("HOME", home, 1);
    }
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
MH=$TMP/mid-home   # 4.3 Task 36 fix round 1: a file from 4.3 before Task 36 (10 names, 10 columns, busy figures)
mkdir -p "$MH/.cache/srs"
printf 'time\ttest\tsettings\tresult\tbuild\tother_cpu_pct\tbusiest\tbusiest_core_pct\tmem_mts\tmb_bytes\n2026-11-02 03:04:05\tcrypto\tthreads=2 seconds=1.0\taes-hw 9/9 MB/s\tgcc 15.2, x86-64-v3 (AVX2), optimised\t12\tamiberry\t58\t-\t-\n' >"$MH/.cache/srs/bench-history.tsv"
cp "$MH/.cache/srs/bench-history.tsv" "$TMP/mid.tsv"
EH=$TMP/empty-home
mkdir -p "$EH"
CH=$TMP/cond-home
mkdir -p "$CH"
out=$(SRS_TESTING=1 SRS_TEST_BENCH_STOP_ROWS=2 OLD_HOME=$OH MID_HOME=$MH EMPTY_HOME=$EH COND_HOME=$CH RC_FIXTURES=$SRC/tests/runcond_fixtures "$TMP/harness" 2>"$TMP/harness.err")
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
[ "$(wc -l <"$OT")" = 3 ] && [ "$(tail -1 "$OT" | awk -F'\t' '{print NF}')" = 11 ] && [ "$(tail -1 "$OT" | cut -f2)" = prime ] \
    && ok "one new row, 11 columns" || bad "new rows: $(tail -n +3 "$OT")"
[ "$(tail -1 "$OT" | cut -f6-11)" = "$(printf -- '-\t-\t-\t-\t-\t-')" ] && ok "no busy run and no conditions known: the six new columns are '-'" || bad "new columns: $(tail -1 "$OT" | cut -f6-11)"
view=$(HOME=$OH "$BIN" '-save=[bench-history]' 2>&1)
grep -q 'Other programs' <<<"$view" && ok "the view has an Other programs column" || bad "no Other programs column"
grep 'crypto' <<<"$view" | grep -q 'aes-hw 1/2' && grep 'crypto' <<<"$view" | grep -qE ' -$' && ok "the old row is shown, Other programs '-'" \
    || bad "old row: $(grep crypto <<<"$view")"
grep 'limit=100' <<<"$view" | grep -qE ' -$' && ok "the new row without busy figures: '-'" || bad "new row: $(grep limit=100 <<<"$view")"
echo "== 4.3 Task 36: a 10-column history file (4.3 before Task 36) stays readable"
MT=$MH/.cache/srs/bench-history.tsv
[ "$(head -2 "$MT")" = "$(cat "$TMP/mid.tsv")" ] && ok "its 10-name header and row kept as they were" || bad "10-column file changed: $(head -2 "$MT")"
[ "$(wc -l <"$MT")" = 3 ] && [ "$(tail -1 "$MT" | awk -F'\t' '{print NF}')" = 11 ] && [ "$(tail -1 "$MT" | cut -f11)" = - ] \
    && ok "one new row, 11 columns, conditions '-'" || bad "new rows: $(tail -n +3 "$MT")"
view=$(HOME=$MH "$BIN" '-save=[bench-history]' 2>&1)
grep 'crypto' <<<"$view" | grep -q 'aes-hw 9/9 MB/s' && grep 'crypto' <<<"$view" | grep -q 'BUSY: 12 % of the CPU, amiberry 58 % of one core' \
    && ok "the view reads the 10-column row (its busy figures)" || bad "10-column row: $(grep crypto <<<"$view")"
grep -q 'limit=200' <<<"$view" && ! grep -q '^    Run conditions' <<<"$view" && ok "the new row is shown; no conditions line (none known)" || bad "view: $view"
EL=$(tail -1 "$EH/.cache/srs/bench-history.tsv" 2>/dev/null)
[ "$(awk -F'\t' '{print NF}' <<<"$EL")" = 11 ] && [ "$(cut -f3,4 <<<"$EL")" = "$(printf 'a?b\t-')" ] \
    && ok "an empty result is written '-' and a tab inside a field '?': still 11 columns" || bad "empty-result line: $EL"
[ "$(g W)" = "9 10 9 58 49 0 6" ] && ok "history whole numbers rounded down, never up to the warning rule: $(g W)" || bad "rounding: $(g W)"
echo "== 4.3 Task 36: the run conditions"
[ "$(g G)" = "0 0" ] && ok "SRS_TESTING=1 without SRS_TEST_SYSFS_ROOT: nothing captured or read (rc_last 0, busy_cond_now 0)" || bad "G: $(g G)"
for t in benchmark-as ipi-delay benchmark-ac; do
    l=$(grep -a "	$t	" "$H" | tail -1)
    [ -z "$l" ] || { [ "$(cut -f11 <<<"$l")" = - ] && ok "$t (no made-up tree): conditions '-'" || bad "$t: conditions '$(cut -f11 <<<"$l")'"; }
done
fxw() { awk -v f="FX|$1|$2" '$0 == f { on = 1; next } /^FX\|/ { on = 0 } on' "$TMP/harness.err"; }
for f in boost-off max-capped pinned-low normal min-locked; do
    w=$(fxw "$f" cli)
    case $f in
        boost-off) want='Warning: Boost was off during this run - results are lower than this CPU can do.';;
        max-capped|pinned-low) want='Warning: The highest CPU clock was capped at 3000 of 5053 MHz during this run - results are lower than this CPU can do.';;
        *) want='';;
    esac
    [ "$w" = "$want" ] && ok "$f, command line: ${want:-no warning}" || bad "$f, command line: '$w' (want '$want')"
    [ -z "$(fxw "$f" gui)" ] && ok "$f, window or no output: nothing on stderr" || bad "$f, window: '$(fxw "$f" gui)'"
done
CL=$(tail -1 "$CH/.cache/srs/bench-history.tsv" 2>/dev/null)
[ "$(awk -F'\t' '{print NF}' <<<"$CL")" = 11 ] && [[ ";$(cut -f11 <<<"$CL");" == *";io=adios;"* && ";$(cut -f11 <<<"$CL");" == *";boost=1;"* ]] \
    && ok "a storage capture with the drive nvme0n1: $(cut -f11 <<<"$CL")" || bad "storage conditions line: $CL"
chg=$(sed -n '/^CH|/,/^CHEND|/p' <<<"$out")
cw='Run conditions changed during the run: tuned profile cachyos-gaming → none'
grep -q '^Run conditions: amd-pstate active, .*tuned cachyos-gaming' <<<"$chg" && grep -qxF "$cw" <<<"$chg" \
    && ok "the tree changed before the render: the start's line, then: $cw" || { bad "changed during the run:"; sed 's/^/        /' <<<"$chg"; }
[ "$(grep -c 'results are lower' <<<"$chg")" = 0 ] && ok "... and no warning (normal)" || bad "a warning on normal: $chg"
echo "== 4.3: the real runs above sampled the made-up quiet /proc, not the real one"
for t in benchmark-ac ipi-delay; do
    l=$(grep -a "	$t	" "$H" | tail -1)
    [ "$(cut -f6-8 <<<"$l")" = "$(printf '0\t-\t-')" ] && ok "$t: other_cpu_pct 0, busiest -" || bad "$t: $(cut -f6-8 <<<"$l")"
done
srs_rt_check || fail=1
[ $fail = 0 ] && echo "bench-history-cpu-test: all passed" || echo "bench-history-cpu-test: SOME FAILED"
exit $fail
