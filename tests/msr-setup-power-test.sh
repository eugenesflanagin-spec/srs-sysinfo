#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/msr-setup-power-test.sh - 4.2.1: MSR Setup's CPU power comes from the zenergy hwmon driver alone. Made-up
# /sys/class/hwmon trees (SRS_TESTING=1 + SRS_TEST_SYSFS_ROOT), rendered by the CLI:
#   - no zenergy chip: one line says CPU power is not shown and points to Sensors > Power status; no watts, nothing from an
#     old srs-root rapl.txt
#   - zenergy with fixed counters: package first, then the cores in number order (energy10 after energy9), 0 W, the interval
#   - two sockets: one package line per socket
#   - counters that a background writer raises at a known rate: the watts match (50 W package, 2.5 W core)
#   - a counter that goes down (wrapped or driver reloaded) and one far too high: "n/a", never a negative or huge number
#   - a counter that drops once and then rises again: a fresh interval gives the right watts
#   - 4.2.1 follow-up: a driver that holds its value 1.5 s (zenergy as its code means to work, the old amd_energy): the
#     command line waits for two new values and shows real watts; with the GUI's rule (SRS_TEST_ENERGY_NOWAIT=1: never
#     more than 200 ms) the first view says "waiting" (never 0 W) and a view 6 s later (SRS_TEST_ENERGY_GAP) has the watts
#     over the longer time; Sensors > Power status says "waiting" too; a counter that never moves is 0 W after 2.5 s
#   - AMD Telemetry (amd-tel-0) reads through the same code: no negative watts, "waiting", amd_energy chips
#
#   tests/msr-setup-power-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; no MSR, no powercap and no real hwmon file is read (the hwmon tree is made up). The writer is one shell
# loop that sleeps between writes, for about a second per check. SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
[ -n "${EPOCHREALTIME:-}" ] || { echo "needs bash 5 (EPOCHREALTIME)"; exit 2; }
TMP=$(mktemp -d); chmod 700 "$TMP"
WPID=
trap '[ -n "$WPID" ] && kill "$WPID" 2>/dev/null; rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$TMP/root ASAN_OPTIONS=${ASAN_OPTIONS:-verify_asan_link_order=0:abort_on_error=0:detect_leaks=0}
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
HW=$TMP/root/sys/class/hwmon
page() {
    timeout 60 "$BIN" "-save=${1:-[msr-setup]}=STDOUT" --no-redact >"$TMP/out" 2>"$TMP/err"; rc=$?
    OUT=$(cat "$TMP/out")
    if grep -qE 'Sanitizer|runtime error' "$TMP/err" || [ $rc -ge 128 ]; then bad "crashed / sanitizer report (exit $rc): $(grep -m1 -i 'error' "$TMP/err")"; fi
}
has() { grep -qE "$1" <<<"$OUT"; }
val() { sed -nE "s/^$1 +([0-9.]+) W.*/\1/p" <<<"$OUT" | head -1; }
between() { awk -v v="$1" -v a="$2" -v b="$3" 'BEGIN { exit !(v != "" && v + 0 >= a && v + 0 <= b) }'; }
# chip DIR NAME LABEL... : hwmon folder DIR named NAME with energyN_label / energyN_input (N from 1) for each LABEL, value 1000000
chip() {
    local d=$HW/$1 n=0 l
    mkdir -p "$d"; echo "$2" >"$d/name"; shift 2
    for l in "$@"; do n=$((n + 1)); echo "$l" >"$d/energy${n}_label"; echo 1000000 >"$d/energy${n}_input"; done
}
# writer FILE:MILLIWATTS[:DROP_AFTER_MS[:HOLD_MS]] ... : rewrites each counter about every 5 ms as if MILLIWATTS were used
# since the writer started (a negative rate counts down); DROP_AFTER_MS: the counter falls back by 10^12 uJ once, after that
# many ms; HOLD_MS: the value changes only every HOLD_MS (a driver that holds its value)
writer() {
    local t0=${EPOCHREALTIME/./} now el s f mw drop hold v q
    while :; do
        now=${EPOCHREALTIME/./}; el=$((now - t0))
        for s in "$@"; do
            IFS=: read -r f mw drop hold <<<"$s"
            q=$el; [ -n "$hold" ] && q=$((el - el % (hold * 1000)))
            v=$((2000000000000 + q * mw / 1000))
            [ -n "$drop" ] && [ $el -ge $((drop * 1000)) ] && v=$((v - 1000000000000))
            [ "$(cat "$f" 2>/dev/null)" = "$v" ] || { printf '%d\n' "$v" >"$f.tmp" && mv -f "$f.tmp" "$f"; }
        done
        sleep 0.005
    done
}
start() { writer "$@" & WPID=$!; sleep 0.1; }
stop() { kill "$WPID" 2>/dev/null; wait "$WPID" 2>/dev/null; WPID=; }
mkdir -p "$HOME/.cache/srs/root"
printf 'seconds 1.000000\npackage 0 6553600\ncpu0 0 655360\n' >"$HOME/.cache/srs/root/rapl.txt"   # an old srs-root's RAPL reading

echo "== no zenergy chip (k10temp only)"
rm -rf "$TMP/root"; mkdir -p "$HW/hwmon0"; echo k10temp >"$HW/hwmon0/name"
page
has '^CPU power +not shown here: the zenergy driver is not loaded\. Sensors > Power status shows what this PC can measure\.$' \
    && ok "one line: not shown, zenergy not loaded, see Sensors > Power status" || bad "no 'not loaded' line: $(grep -i 'power' <<<"$OUT")"
[ "$(grep -ciE 'CPU power' <<<"$OUT")" = 1 ] && ok "exactly one CPU power line" || bad "CPU power lines: $(grep -ci 'CPU power' <<<"$OUT")"
! has 'Package power|^Core [0-9]|All cores|Averaged over|6553600|655360|6\.55' && ok "no watts and nothing from the old rapl.txt" || bad "watts shown without zenergy: $(grep -E 'Package|Core|Averaged|655' <<<"$OUT")"
has 'RAPL energy counters +not read' || has 'No MSR cache yet' && ok "the MSR part of the page is still there" || bad "MSR part missing"

echo "== zenergy with fixed counters (Esocket0 + 10 cores; energy10 sorts after energy9)"
rm -rf "$TMP/root"; chip hwmon3 zenergy Ecore000 Ecore001 Ecore002 Ecore003 Ecore004 Ecore005 Ecore006 Ecore007 Ecore008 Ecore009 Esocket0
mkdir -p "$HW/hwmon1"; echo k10temp >"$HW/hwmon1/name"
page
has '^CPU power \(zenergy driver\)$' && ok "heading 'CPU power (zenergy driver)'" || bad "no heading"
has '^Package power +0\.0 W$' && ok "Package power 0.0 W" || bad "package: $(grep 'Package' <<<"$OUT")"
has '^All cores +0\.00 W \(10 cores\)$' && ok "All cores 0.00 W (10 cores)" || bad "all cores: $(grep 'All cores' <<<"$OUT")"
[ "$(grep -E '^(Package power|All cores|Core [0-9]+) ' <<<"$OUT" | awk '{print $1 $2}' | tr '\n' ' ')" = "Packagepower Allcores Core0 Core1 Core2 Core3 Core4 Core5 Core6 Core7 Core8 Core9 " ] \
    && ok "order: package, all cores, core 0 .. 9" || bad "order: $(grep -E '^(Package|All|Core)' <<<"$OUT" | awk '{print $1 $2}' | tr '\n' ' ')"
s=$(sed -nE 's/^Averaged over +([0-9.]+) s \(between two readings of each energy counter\)$/\1/p' <<<"$OUT")
between "$s" 2.45 3.5 && ok "counters that never move: 0 W only after 2.5 s unchanged (averaged over $s s)" || bad "interval: $(grep 'Averaged' <<<"$OUT")"
has '^Source +zenergy driver \(hwmon3\): ' && has 'SRS does not read the RAPL MSRs\.$' && ok "source names the driver and its hwmon folder" || bad "source: $(grep '^Source' <<<"$OUT")"
! has '655' && ok "nothing from the old rapl.txt" || bad "rapl.txt shown"

echo "== two sockets"
rm -rf "$TMP/root"; chip hwmon0 zenergy Ecore000 Ecore001 Esocket0 Esocket1
page
has '^Package power \(socket 0\) +0\.0 W$' && has '^Package power \(socket 1\) +0\.0 W$' && ok "one package line per socket" || bad "sockets: $(grep 'Package' <<<"$OUT")"
has '^All cores +0\.00 W \(2 cores\)$' && ok "All cores (2 cores)" || bad "all cores: $(grep 'All cores' <<<"$OUT")"

echo "== counters rising at a known rate (50 W package, 2.5 W core 0, 1 W core 1)"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Ecore001 Esocket0
start "$HW/hwmon2/energy3_input:50000" "$HW/hwmon2/energy1_input:2500" "$HW/hwmon2/energy2_input:1000"
page; stop
p=$(val 'Package power'); c0=$(val 'Core 0'); c1=$(val 'Core 1')
between "$p" 40 60 && ok "package $p W (50 W written)" || bad "package: $(grep 'Package' <<<"$OUT")"
between "$c0" 1.8 3.2 && ok "core 0 $c0 W (2.5 W written)" || bad "core 0: $(grep '^Core 0' <<<"$OUT")"
between "$c1" 0.6 1.4 && ok "core 1 $c1 W (1 W written)" || bad "core 1: $(grep '^Core 1' <<<"$OUT")"

echo "== a counter going down (wrapped or the driver reloaded) and one far too high"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Ecore001 Esocket0
start "$HW/hwmon2/energy1_input:-3000" "$HW/hwmon2/energy3_input:5000000" "$HW/hwmon2/energy2_input:1000"
page; stop
has '^Core 0 +n/a - no usable reading this time' && ok "core 0 counting down: n/a" || bad "core 0: $(grep '^Core 0' <<<"$OUT")"
has '^Package power +n/a - no usable reading this time' && ok "package at 5000 W: n/a" || bad "package: $(grep 'Package' <<<"$OUT")"
between "$(val 'Core 1')" 0.6 1.4 && ok "core 1 still read ($(val 'Core 1') W)" || bad "core 1: $(grep '^Core 1' <<<"$OUT")"
has '^All cores +[0-9.]+ W \(1 of 2 cores read\)$' && ok "All cores: 1 of 2 cores read" || bad "all cores: $(grep 'All cores' <<<"$OUT")"
! has '(^| )-[0-9]+\.[0-9]+ W' && ok "no negative watts" || bad "negative watts: $(grep -E ' -[0-9.]+ W' <<<"$OUT")"

echo "== a counter that drops once (wrap) and then rises again at 50 W"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Esocket0
start "$HW/hwmon2/energy2_input:50000:150" "$HW/hwmon2/energy1_input:2500"
page; stop
p=$(val 'Package power')
between "$p" 40 60 && ok "package $p W after the drop (a fresh interval, never a negative or huge value)" || bad "package after a drop: $(grep 'Package' <<<"$OUT")"
echo "== a driver that holds its value 1.5 s, command line (waits for two new values)"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Esocket0
start "$HW/hwmon2/energy2_input:50000::1500" "$HW/hwmon2/energy1_input:2500::1500"
page; stop
p=$(val 'Package power'); c0=$(val 'Core 0')
between "$p" 42 58 && ok "package $p W (50 W written, new value every 1.5 s)" || bad "held package: $(grep 'Package' <<<"$OUT")"
between "$c0" 2.1 2.9 && ok "core 0 $c0 W (2.5 W written)" || bad "held core 0: $(grep '^Core 0' <<<"$OUT")"
s=$(sed -nE 's/^Averaged over +([0-9.]+)( - [0-9.]+)? s .*/\1/p' <<<"$OUT")
between "$s" 1.4 5 && ok "averaged over $s s (from one new value to the next)" || bad "held interval: $(grep 'Averaged' <<<"$OUT")"
! has 'waiting' && ok "no 'waiting' on the command line" || bad "waiting on the command line: $(grep -i 'waiting' <<<"$OUT")"

echo "== the same driver with the GUI's rule (never more than 200 ms): 'waiting', then watts 6 s later"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Esocket0
start "$HW/hwmon2/energy2_input:50000::1500" "$HW/hwmon2/energy1_input:2500::1500"
SECONDS=0
SRS_TEST_ENERGY_NOWAIT=1 SRS_TEST_ENERGY_GAP=6 page '[msr-setup][msr-setup]'; stop
el=$SECONDS
V1=$(awk '/^\[msr-setup\]/{n++} n==1' <<<"$OUT"); V2=$(awk '/^\[msr-setup\]/{n++} n==2' <<<"$OUT")
[ $el -le 9 ] && ok "no long wait: two views in $el s (6 s of it the test's pause)" || bad "took $el s"
grep -qE '^Package power +waiting for the next reading$' <<<"$V1" && grep -qE '^Core 0 +waiting for the next reading$' <<<"$V1" \
    && ok "first view: 'waiting for the next reading'" || bad "first view: $(grep -E '^(Package|Core 0)' <<<"$V1")"
! grep -qE '^(Package power|Core 0|All cores) +0\.0+ W' <<<"$V1" && ok "first view: never 0 W" || bad "0 W while waiting"
grep -q 'Waiting: the driver keeps each value for 1 - 2 s' <<<"$V1" && ok "first view: a note says why" || bad "no waiting note"
p=$(sed -nE 's/^Package power +([0-9.]+) W.*/\1/p' <<<"$V2")
between "$p" 35 65 && ok "second view: package $p W over the longer time" || bad "second view: $(grep -E '^Package|^Averaged' <<<"$V2")"
s=$(sed -nE 's/^Averaged over +([0-9.]+)( - [0-9.]+)? s .*/\1/p' <<<"$V2")
between "$s" 5.5 7.5 && ok "second view: averaged over $s s" || bad "second view interval: $(grep 'Averaged' <<<"$V2")"

echo "== Sensors > Power status with the GUI's rule: 'waiting', not 0 W"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Esocket0
start "$HW/hwmon2/energy2_input:50000::1500" "$HW/hwmon2/energy1_input:2500::1500"
SRS_TEST_ENERGY_NOWAIT=1 page '[power]'; stop
has '^zenergy Esocket0 +waiting ' && has '^zenergy Ecore000 +waiting ' && ok "zenergy rows: waiting" || bad "power status: $(grep zenergy <<<"$OUT")"
start "$HW/hwmon2/energy2_input:50000::1500" "$HW/hwmon2/energy1_input:2500::1500"
page '[power]'; stop
v=$(sed -nE 's/^zenergy Esocket0 +([0-9.]+) W.*/\1/p' <<<"$OUT")
between "$v" 42 58 && ok "command line: Esocket0 $v W" || bad "power status CLI: $(grep zenergy <<<"$OUT")"

echo "== AMD Telemetry (amd-tel-0) through the same code"
rm -rf "$TMP/root"; chip hwmon2 zenergy Ecore000 Ecore001 Esocket0
start "$HW/hwmon2/energy1_input:-3000" "$HW/hwmon2/energy3_input:50000" "$HW/hwmon2/energy2_input:1000"
page '[amd-tel-0]'; stop
has '^Ecore000 +n/a ' && ok "a counter going down: n/a" || bad "amd-tel falling: $(grep Ecore000 <<<"$OUT")"
! has ' -[0-9.]+ W' && ok "no negative watts" || bad "negative: $(grep -E ' -[0-9.]+ W' <<<"$OUT")"
v=$(sed -nE 's/^Esocket0 +([0-9.]+) W.*/\1/p' <<<"$OUT")
between "$v" 40 60 && ok "Esocket0 $v W (50 W written)" || bad "amd-tel socket: $(grep Esocket0 <<<"$OUT")"
[ "$(grep -E '^E(socket|core)' <<<"$OUT" | awk '{print $1}' | tr '\n' ' ')" = "Esocket0 Ecore000 Ecore001 " ] && ok "order: socket, then cores" || bad "order: $(grep -E '^E' <<<"$OUT" | awk '{print $1}' | tr '\n' ' ')"
start "$HW/hwmon2/energy3_input:50000::1500" "$HW/hwmon2/energy1_input:2500::1500" "$HW/hwmon2/energy2_input:1000::1500"
SRS_TEST_ENERGY_NOWAIT=1 page '[amd-tel-0]'; stop
has '^Esocket0 +waiting ' && ok "held driver, GUI rule: waiting" || bad "amd-tel waiting: $(grep Esocket0 <<<"$OUT")"
rm -rf "$TMP/root"; chip hwmon5 amd_energy Ecore000 Esocket0
page '[amd-tel-0]'
has '^Esocket0 +0\.00 W +0\.00 kJ$' && ok "an amd_energy chip is read too" || bad "amd_energy: $(grep -E '^E|No ' <<<"$OUT")"
rm -rf "$TMP/root"; mkdir -p "$HW/hwmon0"; echo k10temp >"$HW/hwmon0/name"
page '[amd-tel-0]'
has 'No zenergy / amd_energy hwmon driver loaded' && ok "no driver: says so" || bad "amd-tel no driver: $(tail -3 <<<"$OUT")"
exit $fail
