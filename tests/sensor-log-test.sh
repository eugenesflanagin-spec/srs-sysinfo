#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/sensor-log-test.sh - 4.2.1: the timed CSV sensor log, `sysreport-search sensors`, on a made-up /sys
# (SRS_TESTING=1 + SRS_TEST_SYSFS_ROOT): k10temp, a Super I/O chip with a fan and a voltage, a zenergy counter that a
# background writer raises at 50 W, and an amdgpu card (busy %, VRAM, a gpu_metrics file).
#   - --columns lists every column with its unit; no host name
#   - --log: the header (time, elapsed [s], run, one column per sensor with its unit), rows every 0.5 s, ISO-8601 times
#     with milliseconds, numbers with a dot even under a German locale, zenergy watts (empty while "waiting", never 0)
#   - a sensor file that goes away mid-log: empty cells, the columns stay as they were
#   - a zenergy counter that drops (wrapped / driver reloaded): never a negative or huge number
#   - a gpu_metrics energy counter that reads all ones (old firmware): no column for it
#   - an SRS test that runs while it logs (its bench.lock): the "run" column names it, the summary lists it
#   - --sensors patterns, --duration, Ctrl+C (SIGINT) ends it with the summary written, FILE "-" (stdout)
#   - bad interval / duration / no FILE: exit 2 with a message; an unwritable file: exit 2
#   - the summary sidecar FILE.summary.txt: min / average / max, no folder path, no host name
#
#   tests/sensor-log-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; no real sensor, MSR or GPU file is read (the tree is made up). The writer is one shell loop that sleeps
# between writes. SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
BIN=$(readlink -f "$BIN")   # (the runs below change folder)
[ -n "${EPOCHREALTIME:-}" ] || { echo "needs bash 5 (EPOCHREALTIME)"; exit 2; }
TMP=$(mktemp -d); chmod 700 "$TMP"
WPID=
trap '[ -n "$WPID" ] && kill "$WPID" 2>/dev/null; rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$TMP/root ASAN_OPTIONS=${ASAN_OPTIONS:-verify_asan_link_order=0:abort_on_error=0:detect_leaks=0}
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
HN=$(cat /etc/hostname 2>/dev/null || uname -n)
R=$TMP/root/sys
HW=$R/class/hwmon
mkdir -p "$HW/hwmon0" "$HW/hwmon1" "$HW/hwmon2" "$R/class/drm" "$R/devices/pci0000:00/0000:03:00.0/power" "$R/bus/pci/drivers/amdgpu"
echo k10temp >"$HW/hwmon0/name"; echo Tctl >"$HW/hwmon0/temp1_label"; echo 45250 >"$HW/hwmon0/temp1_input"
echo nct6799 >"$HW/hwmon1/name"; echo 900 >"$HW/hwmon1/fan1_input"; echo 1100 >"$HW/hwmon1/in0_input"; echo Vcore >"$HW/hwmon1/in0_label"
echo zenergy >"$HW/hwmon2/name"; echo Esocket0 >"$HW/hwmon2/energy1_label"; echo 2000000000000 >"$HW/hwmon2/energy1_input"
G=$R/devices/pci0000:00/0000:03:00.0
ln -s ../../../bus/pci/drivers/amdgpu "$G/driver"
echo 37 >"$G/gpu_busy_percent"; echo 4 >"$G/mem_busy_percent"; echo $((2048 * 1048576)) >"$G/mem_info_vram_used"; echo active >"$G/power/runtime_status"
# gpu_metrics v1.3 (120 bytes): energy_accumulator (u64 at 24) all ones = "not reported" (PMFW before 104.80)
printf '\x78\x00\x01\x03' >"$G/gpu_metrics"; head -c 116 /dev/zero | tr '\0' '\377' >>"$G/gpu_metrics"
mkdir -p "$R/class/drm/card0"; ln -s ../../../devices/pci0000:00/0000:03:00.0 "$R/class/drm/card0/device"

# writer FILE MILLIWATTS [DROP_AFTER_MS [HOLD_MS]]: raises the counter as if MILLIWATTS were used; once after DROP_AFTER_MS
# it falls by 10^12 uJ; HOLD_MS: a new value only every HOLD_MS (a driver that holds its value, as zenergy can)
writer() {
    local f=$1 mw=$2 drop=${3:-} hold=${4:-} t0=${EPOCHREALTIME/./} el q v
    while :; do
        el=$((${EPOCHREALTIME/./} - t0)); q=$el
        [ -n "$hold" ] && q=$((el - el % (hold * 1000)))
        v=$((2000000000000 + q * mw / 1000))
        [ -n "$drop" ] && [ $el -ge $((drop * 1000)) ] && v=$((v - 1000000000000))
        printf '%d\n' "$v" >"$f.tmp" && mv -f "$f.tmp" "$f"
        sleep 0.005
    done
}
# gm_writer FILE WATTS START_COUNTS: a gpu_metrics v1.3 file whose energy_accumulator (u64 at byte 24, 2^-16 J units, a
# 32-bit firmware counter) rises at WATTS from START_COUNTS, wrapping at 2^32 as the firmware's does
gm_writer() {
    local f=$1 w=$2 c0=$3 t0=${EPOCHREALTIME/./} el v h e i
    while :; do
        el=$((${EPOCHREALTIME/./} - t0))
        v=$(((c0 + el * w * 65536 / 1000000) % 4294967296))
        h=$(printf '%016x' "$v"); e=
        for i in 14 12 10 8 6 4 2 0; do e+="\\x${h:i:2}"; done
        { printf '\x78\x00\x01\x03'; head -c 20 /dev/zero | tr '\0' '\377'; printf "$e"; head -c 88 /dev/zero | tr '\0' '\377'; } >"$f.tmp" && mv -f "$f.tmp" "$f"
        sleep 0.02
    done
}
start() { writer "$@" & WPID=$!; sleep 0.1; }
stop() { kill "$WPID" 2>/dev/null; wait "$WPID" 2>/dev/null; WPID=; }
crashed() { grep -qE 'Sanitizer|runtime error' "$TMP/err" || [ "$1" -ge 128 ]; }
# col FILE NAME: the 1-based column of the header cell NAME
col() { head -1 "$1" | tr -d '\r' | tr ',' '\n' | grep -nxF "$2" | cut -d: -f1; }
# cells FILE N: column N of every data row (one per line; no quoted commas in these test rows; in "$(...)" trailing empty
# cells are lost, so a check of the LAST rows reads the file itself)
cells() { tail -n +2 "$1" | tr -d '\r' | cut -d, -f"$2"; }

echo "== --columns"
timeout 30 "$BIN" sensors --columns >"$TMP/out" 2>"$TMP/err"; rc=$?
crashed $rc && bad "crashed (exit $rc)"
for c in 'k10temp Tctl \[C\]' 'nct6799 fan1 \[RPM\]' 'nct6799 Vcore \[V\]' 'zenergy Esocket0 power \[W\]' 'card0 GPU busy \[%\]' 'card0 memory busy \[%\]' 'card0 VRAM used \[MiB\]'; do
    grep -qE "^$c	" "$TMP/out" && ok "column: ${c//\\/}" || bad "no column ${c//\\/}: $(cat "$TMP/out")"
done
grep -q 'card0 VRAM used \[MiB\]	2048	' "$TMP/out" && ok "VRAM in MiB (2048)" || bad "VRAM: $(grep VRAM "$TMP/out")"
! grep -q 'energy counter power' "$TMP/out" && ok "gpu_metrics all ones: no GPU energy counter column" || bad "a GPU energy column from an all-ones counter"
! grep -qiF "$HN" "$TMP/out" && ok "no host name" || bad "host name in --columns"

echo "== a 3 s log every 0.5 s, German locale, zenergy at 50 W"
start "$HW/hwmon2/energy1_input" 50000
( cd "$TMP" && LC_ALL=de_DE.UTF-8 timeout 30 "$BIN" sensors --log log1.csv --interval 0.5 --duration 3 >"$TMP/out" 2>"$TMP/err" ); rc=$?
stop
crashed $rc && bad "crashed (exit $rc)"
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc: $(cat "$TMP/err")"
L=$TMP/log1.csv
H=$(head -1 "$L" | tr -d '\r')
[[ $H == "time,elapsed [s],run,"* ]] && ok "header starts time, elapsed [s], run" || bad "header: $H"
grep -q $'\r$' "$L" && ok "CRLF line ends" || bad "no CRLF"
n=$(($(wc -l <"$L") - 1))
[ $n -ge 6 ] && [ $n -le 8 ] && ok "$n rows in 3 s at 0.5 s" || bad "$n rows"
grep -qE '^20[0-9]{2}-[01][0-9]-[0-3][0-9]T[0-9]{2}:[0-9]{2}:[0-9]{2}\.[0-9]{3}\+00:00,' <(sed -n 2p "$L") && ok "ISO-8601 time with ms and offset" || bad "time: $(sed -n 2p "$L")"
c=$(col "$L" 'k10temp Tctl [C]')
[ -n "$c" ] && [ "$(cells "$L" "$c" | sort -u)" = "45.2" ] || [ "$(cells "$L" "$c" | sort -u)" = "45.3" ] && ok "Tctl 45.2 with a dot (de_DE)" || bad "Tctl: $(cells "$L" "${c:-1}" | sort -u | tr '\n' ' ')"
c=$(col "$L" 'nct6799 Vcore [V]')
[ "$(cells "$L" "$c" | sort -u)" = "1.100" ] && ok "Vcore 1.100" || bad "Vcore: $(cells "$L" "$c" | sort -u | tr '\n' ' ')"
c=$(col "$L" 'zenergy Esocket0 power [W]')
W=$(cells "$L" "$c")
f=$(head -1 <<<"$W"); [ -z "$f" ] || awk -v v="$f" 'BEGIN { exit !(v >= 40 && v <= 60) }' && ok "zenergy first row: watts or empty (waiting), never 0 (${f:-empty})" || bad "zenergy first row: $f"
[ -n "$(tr -d '\n' <<<"$W")" ] && ! grep -qxE '0|0\.00|-.*' <<<"$W" && ok "no 0 W and no negative watts" || bad "zenergy cells: $(tr '\n' ' ' <<<"$W")"
last=$(grep -v '^$' <<<"$W" | tail -1)
awk -v v="$last" 'BEGIN { exit !(v >= 45 && v <= 55) }' && ok "zenergy about 50 W ($last)" || bad "zenergy last: $last ($(tr '\n' ' ' <<<"$W"))"
grep -q ',,' <(cut -d, -f3 "$L" | tail -n +2 | sed 's/^/,/;s/$/,/') && ok "run column empty (no test ran)" || bad "run column: $(cut -d, -f3 "$L" | sort -u)"
S=$L.summary.txt
[ -s "$S" ] && ok "summary beside it" || bad "no $S"
grep -q 'Ended by: *the duration was reached' "$S" && ok "summary: ended by the duration" || bad "summary ended-by: $(grep 'Ended by' "$S")"
grep -qE '^  k10temp Tctl +C +[0-9]+ +45\.[23] +45\.2[0-9] +45\.[23]$' "$S" && ok "summary: Tctl min/avg/max" || bad "summary Tctl: $(grep Tctl "$S")"
[ -s "$S" ] && ! grep -qF "$TMP" "$S" && ! grep -qiF "$HN" "$S" && ! grep -qiF "$HN" "$L" && ok "no folder path or host name in the log or summary" || bad "a path or the host name in the files"
grep -q 'Log file: *log1.csv$' "$S" && ok "summary names the file" || bad "summary file line: $(grep 'Log file' "$S")"

echo "== a sensor goes away, a zenergy counter drops, an SRS test runs"
start "$HW/hwmon2/energy1_input" 50000 1500
( cd "$TMP" && timeout 30 "$BIN" sensors --log log2.csv --interval 0.5 --duration 4 >"$TMP/out" 2>"$TMP/err" ) & LP=$!
sleep 1.1
echo "$LP CPU Benchmark" >"$SRS_TEST_BENCH_LOCK"    # the log's own process: a holder that is alive
sleep 1.1
rm -f "$HW/hwmon1/in0_input" "$SRS_TEST_BENCH_LOCK"
wait $LP; rc=$?
stop
crashed $rc && bad "crashed (exit $rc)"
L=$TMP/log2.csv
c=$(col "$L" 'nct6799 Vcore [V]')
[ -n "$c" ] && cells "$L" "$c" | head -2 | grep -qx '1.100' && [ -z "$(cells "$L" "$c" | tail -1)" ] && ok "Vcore gone: empty cells after, the column stays" || bad "Vcore cells: $(cells "$L" "${c:-1}" | tr '\n' ' ')"
[ -s "$L" ] && [ "$(head -1 "$L" | tr ',' '\n' | wc -l)" = "$(head -1 "$TMP/log1.csv" | tr ',' '\n' | wc -l)" ] && ok "same columns as before" || bad "columns changed"
c=$(col "$L" 'zenergy Esocket0 power [W]')
W=$(cells "$L" "$c" | grep -v '^$')
[ -n "$W" ] && ! grep -qE '^-' <<<"$W" && awk '{ if ($1 > 1000) bad = 1 } END { exit bad }' <<<"$W" && ok "zenergy drop: no negative or huge watts ($(tr '\n' ' ' <<<"$W"))" || bad "zenergy after a drop: $(tr '\n' ' ' <<<"$W")"
cut -d, -f3 "$L" | grep -qx 'CPU Benchmark' && ok "run column names the test" || bad "run column: $(cut -d, -f3 "$L" | sort -u | tr '\n' ' ')"
cut -d, -f3 "$L" | tail -1 | grep -qx '' && ok "run column empty again after the test" || bad "last run cell: $(cut -d, -f3 "$L" | tail -1)"
S=$L.summary.txt
grep -qE '^Test runs: +1 ' "$S" && grep -q '1. CPU Benchmark: from ' "$S" && grep -q '^Run 1, CPU Benchmark:' "$S" && ok "summary lists the run with its own table" || bad "summary runs: $(grep -A2 'Test runs' "$S")"

echo "== a zenergy driver that holds each value 1.5 s (50 W)"
start "$HW/hwmon2/energy1_input" 50000 "" 1500
( cd "$TMP" && timeout 30 "$BIN" sensors --log hold.csv --interval 0.5 --duration 8 --sensors 'zenergy*' >"$TMP/out" 2>"$TMP/err" ); rc=$?
stop
L=$TMP/hold.csv
W=$(cells "$L" 4)
first=$(grep -n -m1 . <<<"$W" | cut -d: -f1)
[ -n "$first" ] && [ "$first" -le 8 ] && ok "held counter: watts from row $first (two new values of a 1.5 s driver; rows before are empty: waiting)" || bad "held counter: no watts in the first 8 rows (3.5 s): $(tr '\n' ' ' <<<"$W")"
after=$(tail -n +"${first:-1}" <<<"$W")
! grep -qx '' <<<"$after" && ok "no empty cell after the first value ($(wc -l <<<"$after") rows)" || bad "empty cells after the first value: $(tr '\n' ' ' <<<"$W")"
awk '{ if ($1 < 40 || $1 > 60) bad = 1 } END { exit bad }' <<<"$after" && ok "every value 40 - 60 W, no 0 W and no double spike ($(sort -u <<<"$after" | tr '\n' ' '))" || bad "held values: $(tr '\n' ' ' <<<"$after")"

echo "== an amdgpu card whose firmware reports its energy counter: written only while the 20 s check agrees (4.2.1 ruling, Fable review finding 3)"
mkdir -p "$G/hwmon/hwmon7"; echo 100000000 >"$G/hwmon/hwmon7/power1_average"   # the card's reported power: 100 W
# (a) the counter agrees (100 W, crossing the 32-bit wrap after 2 s): empty cells during the check, then about 100 W
#     (the interval with the wrap is never in the check: finding 9)
gm_writer "$G/gpu_metrics" 100 $((4294967296 - 100 * 65536 * 2)) & WPID=$!
sleep 0.1
( cd "$TMP" && timeout 60 "$BIN" sensors --log gm.csv --interval 1 --duration 27 --sensors 'card0*' >"$TMP/out" 2>"$TMP/err" ); rc=$?
stop
L=$TMP/gm.csv
c=$(col "$L" 'card0 GPU energy counter power [W]')
[ -n "$c" ] && ok "a 'card0 GPU energy counter power [W]' column while the firmware reports it" || bad "no energy counter column: $(head -1 "$L")"
A=$(cells "$L" "${c:-1}")
[ -z "$(head -15 <<<"$A" | tr -d '\n')" ] && ok "the first 15 s (the check runs): every cell empty, never a number from an unverified counter" || bad "cells during the check: $(tr '\n' ' ' <<<"$A")"
W=$(grep -v '^$' <<<"$A")
# (the writer is a shell loop that takes some 20 - 50 ms per value, so one row can be off by a few %)
[ "$(wc -l <<<"$W")" -ge 2 ] && [ -n "$W" ] && awk '{ if ($1 < 85 || $1 > 115) bad = 1 } END { exit bad }' <<<"$W" \
    && ok "after the check passed: about 100 W on every row with a value, across the wrap ($(tr '\n' ' ' <<<"$W"))" || bad "energy counter watts: $(tr '\n' ' ' <<<"$A")"
grep -q 'card0 GPU energy counter power: checked - it agreed with the card.s reported power' "$L.summary.txt" \
    && ok "the summary says the counter was checked" || bad "summary: $(tail -4 "$L.summary.txt")"
# (b) the counter reads 1000 times lower than the card's reported power (1 W against 1000 W, as a wrong unit would):
#     every cell empty, and the summary says "unverified"
echo 1000000000 >"$G/hwmon/hwmon7/power1_average"
gm_writer "$G/gpu_metrics" 1 1000 & WPID=$!
sleep 0.1
( cd "$TMP" && timeout 60 "$BIN" sensors --log gmbad.csv --interval 1 --duration 23 --sensors 'card0*' >"$TMP/out" 2>"$TMP/err" ); rc=$?
stop
L=$TMP/gmbad.csv
c=$(col "$L" 'card0 GPU energy counter power [W]')
[ $rc = 0 ] && [ -n "$c" ] && [ "$(tail -n +2 "$L" | wc -l)" -ge 20 ] && [ -z "$(cells "$L" "$c" | tr -d '\n')" ] \
    && ok "a counter 1000x lower than the reported power: the column stays, every cell empty ($(tail -n +2 "$L" | wc -l) rows)" || bad "disagreeing counter (exit $rc): $(cells "$L" "${c:-1}" | tr '\n' ' ')"
grep -q 'card0 GPU energy counter power: unverified - it read 0\.00[01][0-9]* times the card.s reported power over the last 2. s checked, so no value was written' "$L.summary.txt" \
    && ok "the summary says \"unverified\" and why" || bad "summary: $(tail -4 "$L.summary.txt")"
# (c) Fable review finding 3: the counter agrees at 100 W, then the card reports 1000 W while the counter stays at 100 W:
#     the check goes on, so the cells go empty within a few seconds (never 100 W for a 1000 W card), and the summary says so
echo 100000000 >"$G/hwmon/hwmon7/power1_average"
gm_writer "$G/gpu_metrics" 100 1000 & WPID=$!
sleep 0.1
( cd "$TMP" && LC_ALL=de_DE.UTF-8 timeout 60 "$BIN" sensors --log gmleave.csv --interval 1 --duration 33 --sensors 'card0*' >"$TMP/out" 2>"$TMP/err" ) & LP=$!
# (switch after the 24th row is written, not after a fixed time, so a slow start under load cannot move it)
for i in $(seq 400); do [ "$(tail -n +2 "$TMP/gmleave.csv" 2>/dev/null | wc -l)" -ge 24 ] && break; sleep 0.1; done
sleep 0.3
echo 1000000000 >"$G/hwmon/hwmon7/power1_average"
wait $LP; rc=$?
stop
L=$TMP/gmleave.csv
c=$(col "$L" 'card0 GPU energy counter power [W]')
A=$(cells "$L" "${c:-1}")
[ $rc = 0 ] && [ -n "$(sed -n '21,25p' <<<"$A" | tr -d '\n')" ] && [ -z "$(tail -n 3 "$L" | tr -d '\r' | cut -d, -f"${c:-1}" | tr -d '\n')" ] \
    && ok "agreed, then left the band: values while it agreed, empty cells after (never 100 W for a 1000 W card): $(tr '\n' ' ' <<<"$A")" \
    || bad "left the band (exit $rc): $(tr '\n' ' ' <<<"$A")"
grep -q 'card0 GPU energy counter power: it agreed with the card.s reported power at first, then it read 0\.[0-9]* times that power over the last 2. s checked. The cells are empty for as long as it does not agree' "$L.summary.txt" \
    && ok "the summary says it agreed at first and then not" || bad "summary: $(tail -4 "$L.summary.txt")"
# (d) finding 9: the counter restarts (a GPU reset) about 200 J below the top of 32 bits once the check has passed: read as
#     a wrap that would be some 200 W for a 30 W card - not written (an empty cell), and the values go on from the new start
echo 30000000 >"$G/hwmon/hwmon7/power1_average"
gm_writer "$G/gpu_metrics" 30 $((4294967296 - 30 * 65536 * 24 - 200 * 65536)) & WPID=$!
sleep 0.1
( cd "$TMP" && timeout 60 "$BIN" sensors --log gmreset.csv --interval 1 --duration 30 --sensors 'card0*' >"$TMP/out" 2>"$TMP/err" ) & LP=$!
for i in $(seq 400); do [ "$(tail -n +2 "$TMP/gmreset.csv" 2>/dev/null | wc -l)" -ge 24 ] && break; sleep 0.1; done
sleep 0.3
stop; gm_writer "$G/gpu_metrics" 30 $((3 * 65536)) & WPID=$!
wait $LP; rc=$?
stop
L=$TMP/gmreset.csv
c=$(col "$L" 'card0 GPU energy counter power [W]')
A=$(cells "$L" "${c:-1}")
W=$(tail -n +21 <<<"$A" | grep -v '^$')
[ $rc = 0 ] && [ "$(wc -l <<<"$W")" -ge 4 ] && awk '{ if ($1 < 25 || $1 > 36) bad = 1 } END { exit bad }' <<<"$W" && [ -n "$(tail -n 2 "$L" | tr -d '\r' | cut -d, -f"${c:-1}" | tr -d '\n')" ] \
    && ok "a restart just below 2^32: no phantom watts written ($(tr '\n' ' ' <<<"$W")), values again after it" || bad "restart near the wrap (exit $rc): $(tr '\n' ' ' <<<"$A")"
rm -rf "$G/hwmon"
printf '\x78\x00\x01\x03' >"$G/gpu_metrics"; head -c 116 /dev/zero | tr '\0' '\377' >>"$G/gpu_metrics"   # all ones again

echo "== --sensors, Ctrl+C, stdout"
"$BIN" sensors --log "$TMP/log3.csv" --interval 0.5 --sensors 'k10temp*,*VRAM*' >"$TMP/out" 2>"$TMP/err" & LP=$!   # (no timeout wrapper: the signal goes to the log itself)
( sleep 30; kill -KILL $LP 2>/dev/null ) & DOG=$!
sleep 1.2
kill -INT $LP; wait $LP; rc=$?
kill $DOG 2>/dev/null
[ $rc = 0 ] && ok "Ctrl+C: exit 0" || bad "Ctrl+C exit $rc"
[ "$(head -1 "$TMP/log3.csv" | tr -d '\r')" = "time,elapsed [s],run,k10temp Tctl [C],card0 VRAM used [MiB]" ] && ok "--sensors: two columns" || bad "header: $(head -1 "$TMP/log3.csv")"
grep -q '^Logging 2 sensors every 0.5 s to .*log3.csv until stopped' "$TMP/err" && ok "the start line: 2 sensors, 0.5 s, until stopped" || bad "start line: $(head -1 "$TMP/err")"
grep -q 'Ended by: *stopped' "$TMP/log3.csv.summary.txt" && ok "summary after Ctrl+C: stopped" || bad "no summary after Ctrl+C: $(cat "$TMP/log3.csv.summary.txt" 2>&1 | head -3)"
timeout 30 "$BIN" sensors --log - --interval 0.5 --duration 1 --sensors 'k10temp*' >"$TMP/out" 2>"$TMP/err"; rc=$?
[ $rc = 0 ] && head -1 "$TMP/out" | grep -q '^time,elapsed \[s\],run,k10temp Tctl \[C\]' && ok "FILE - writes the CSV to stdout" || bad "stdout log (exit $rc): $(head -2 "$TMP/out")"
grep -q 'Minimum' "$TMP/err" && ok "FILE -: the summary goes to stderr" || bad "stdout log summary: $(cat "$TMP/err")"

echo "== refusals"
for a in "--interval 0.2" "--interval 61" "--duration ten" "--duration 1e999" "--sensors nothing*" ""; do
    # shellcheck disable=SC2086
    ( cd "$TMP" && timeout 30 "$BIN" sensors $( [ -n "$a" ] && echo --log x.csv ) $a >"$TMP/out" 2>"$TMP/err" ); rc=$?
    [ $rc = 2 ] && [ -s "$TMP/err" ] && ! grep -q '^Logging' "$TMP/err" && ok "'${a:-no --log}': exit 2, said why ($(head -1 "$TMP/err"))" || bad "'${a:-no --log}': exit $rc, $(head -1 "$TMP/err")"
done
timeout 30 "$BIN" sensors --log /nonexistent-srs-test/x.csv --duration 1 >"$TMP/out" 2>"$TMP/err"; rc=$?
[ $rc = 2 ] && grep -qi 'cannot write' "$TMP/err" && ok "unwritable file: exit 2" || bad "unwritable: exit $rc, $(cat "$TMP/err")"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "sensor-log-test: all ok" || echo "sensor-log-test: FAILED"
exit $fail
