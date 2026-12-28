#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2034,SC2086
# tests/burner-power-above-test.sh - SRS 3.1.0: a power limit ABOVE the factory limit, on the owner's own card numbers
# (RX 9070 XT: power1_cap_min 212 W, power1_cap_default 304 W = factory, power1_cap_max 374 W = the firmware's maximum,
# the card at 374 W because LACT set it). The owner's hands-on test of 3.1.0 (2026-12-01): "it flat out won't let me test
# anything over 304 even manually". What is checked here, against srs-burnerd's TEST build on a made-up card:
#   - the manual change (burner apply / burner plan, the command line of Try a setting): 340 W without the typed number is
#     refused and nothing is written; with it (--confirm power=340) the request carries "above_factory_power" and the
#     service writes it; 375 W (one above the firmware's maximum) is refused even confirmed;
#   - Find best efficiency: by default it still starts at the factory 304 W; a start above factory needs --start W AND the
#     same number typed (--confirm start=W), never above the card's present limit (374 W here) nor above its maximum; it
#     then goes only DOWN from 374 W, every row above 304 W is sent with "above_factory_power" (the service refuses it
#     otherwise), nothing above 374 W is ever written, the first row (374 W) is the speed reference, and only a row BELOW
#     factory is suggested (a more efficient row above factory is not);
#   - a Quick tune Test of ONE power limit (a table of one row: before 3.1.0 it could never run) - also above factory;
#   - the overclock search on the same card still never writes the power limit.
#
#   tests/burner-power-above-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-find-test.sh. The service is its TEST build on a made-up /sys, /proc and /run in a scratch
# folder, with FAKE-SYSFS.SO preloaded (a made-up amdgpu that records every write; a write-open of a REAL /sys, /proc/sys
# or /dev path is refused and logged as BLOCKED, and the test fails on it). The scripted step test loads NOTHING: no GPU
# and no CPU load of any kind. Throw-away HOME and XDG folders, a private runtime folder. Never the real GPU, never the
# real srs-burnerd socket.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsp.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsp.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= RPID=
killstep() { grep -qa fake-step "/proc/$1/cmdline" 2>/dev/null && kill -9 "$1" 2>/dev/null; }
cleanup() {
    [ -n "$RPID" ] && kill -9 "$RPID" 2>/dev/null && wait "$RPID" 2>/dev/null
    [ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null && wait "$DPID" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the JSON in FILE); the expressions are this test's own text, never input
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict"))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-11-25\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
RUNS=$XDG_STATE_HOME/srs/burner-runs
RESULTS=$XDG_DATA_HOME/srs/burner-results
ST=$XDG_STATE_HOME/srs

R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon4
LOG=$TMP/writes.log
UEV=$TMP/uevents
KMSG=$TMP/kmsg
LIM=$TMP/etc/srs-burner/limits.conf
od() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; echo "$f"; }
sclk() { sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$(od)"; }
vo() { sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$(od)"; }
cap() { echo $(( $(cat "$H0/power1_cap") / 1000000 )); }
writes() { grep -v $'\tforeign' "$LOG" | cut -f2 | paste -sd'|'; }
# the clock offsets written, in order: "0 25 50 ..."
swrites() { grep -v $'\tforeign' "$LOG" | cut -f2 | grep '^s ' | cut -d' ' -f2 | paste -sd' '; }
# the power limits written (W), in order
pwrites() { grep 'power1_cap' "$LOG" | grep -v $'\tforeign' | cut -f2 | awk '{ printf "%s%d", (NR > 1 ? " " : ""), $1 / 1000000 } END { print "" }'; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
STATE=$TMP/state
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_STEP_CMD=$HERE/fake-step.sh FAKE_STEP_PLAN=$TMP/plan FAKE_STEP_LOG=$TMP/step.log FAKE_STEP_PIDS=$TMP/step.pids
export FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV FAKE_LIMITS=$LIM SRS_TEST_KMSG=$KMSG SRS_TEST_SEARCH_QUIET_MS=1200 SRS_TEST_SEARCH_GRACE_S=3
export SRS_TEST_SEARCH_PAUSE_S=3
start() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    : >| "$UEV"
    env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS="${SVCQ:-1200}" LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
waitfree() {
    for i in $(seq 1 150); do python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"status"}' >"$TMP/s.json" 2>/dev/null
        js "$TMP/s.json" 'd["result"]["session"] is None' && return 0; sleep 0.2; done
    return 1
}
N=0
Q="--seconds 1 --final-check 2 --final-load 1 --final-pause 1"
# search KIND PLAN-LINES ARGS...   one search (--yes, quick numbers); sets RC, REC, RES
search() {
    local kind=$1 plan=$2; shift 2
    N=$((N + 1))
    printf '%b' "$plan" >| "$TMP/plan"
    : >| "$TMP/step.log"
    nice -n 19 "$SRS" burner search "$kind" --yes --run-id "f$N" $Q "$@" </dev/null >"$TMP/out.$N" 2>"$TMP/err.$N"
    RC=$?
    REC=$RUNS/f$N.json RES=$RESULTS/f$N.json
}
# bgsearch KIND PLAN-LINES ARGS...   the same in the background (RPID); waitpause waits for its pause file
bgsearch() {
    local kind=$1 plan=$2; shift 2
    N=$((N + 1))
    printf '%b' "$plan" >| "$TMP/plan"
    : >| "$TMP/step.log"
    nice -n 19 "$SRS" burner search "$kind" --yes --run-id "f$N" $Q "$@" </dev/null >"$TMP/out.$N" 2>"$TMP/err.$N" &
    RPID=$!
    REC=$RUNS/f$N.json RES=$RESULTS/f$N.json
}
waitpause() { for i in $(seq 1 200); do [ -f "$RUNS/f$N.pause" ] && return 0; kill -0 "$RPID" 2>/dev/null || return 1; sleep 0.1; done; return 1; }
join() { wait "$RPID"; RC=$?; RPID=; }
show() { sed 's/^/        /' "$TMP/out.$N" | tail -14; sed 's/^/        /' "$TMP/err.$N" | tail -5; }
# expect WHAT RC ENDING FAILURE SUGGESTION(none|N) CHECKED(True|False)
expect() {
    local m=$1 want_rc=$2 end=$3 f=$4 sug=$5 chk=$6
    local sx='d["suggestion"] is None' ; [ "$sug" != none ] && sx="d[\"suggestion\"] == $sug"
    if [ "$RC" = "$want_rc" ] && [ -f "$REC" ] && js "$REC" "d[\"ending\"] == \"$end\" and d[\"failure\"] == \"$f\" and $sx and d[\"checked\"] is $chk"; then ok "$m"
    else bad "$m (exit $RC)"; [ -f "$REC" ] && python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print("        ending", d["ending"], d["failure"], "suggestion", d["suggestion"], "checked", d["checked"], "|", d["summary"])' "$REC"; show; fi
    ! grep -q BLOCKED "$LOG" && ok "  ... no real file touched" || bad "  ... BLOCKED write: $(grep BLOCKED "$LOG" | head -2)"
}
# the overclock's hard rule, from the made-up driver's own record of every write: only clock offsets and commits -
# never the power limit, never a voltage line, never the memory clock
# the owner's card: the made-up fixture of tests/burner-find-test.sh with its default 212 / 304 / 374 W, at POWER W
fixture() {   # fixture [POWER]   the card at 0 mV, 0 MHz, 1375 MHz, POWER W (default 374) of 212 .. 374 (factory 304)
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage"
    printf '%s000000\n' "${1:-374}" >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '33000000\n' >"$H0/power1_average"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
    : >|"$KMSG"
    rm -f "$LIM"
}
nowrite() { ! grep -q 'power1_cap' "$LOG" && [ -z "$(writes)" ]; }
noblock() { ! grep -q BLOCKED "$LOG" && ok "  ... no real file touched" || bad "  ... BLOCKED write: $(grep BLOCKED "$LOG" | head -2)"; }
SRSB() { nice -n 19 "$SRS" burner "$@" </dev/null; }

fixture
start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && [ "$SRS_TEST_STEP_CMD" = "$HERE/fake-step.sh" ] && ok "made-up card (212 / 304 / 374 W, at 374 W), test socket, scripted step test, throw-away HOME" || { bad "seams"; exit 1; }

echo "== the manual change (burner apply, as Try a setting): above factory only with the typed number, never above the card's maximum"
SRSB plan --power-limit 340 >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "needs-confirmation\|above_factory_power" "$TMP/m.out" && nowrite && ok "burner plan 340 W without the confirmation: the service would refuse it (needs the typed number), nothing written" || { bad "plan 340: exit $rc"; cat "$TMP/m.out"; }
SRSB plan --power-limit 340 --above-factory-power >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "340000000" "$TMP/m.out" && nowrite && ok "burner plan 340 W with above_factory_power: the service would write 340000000 (plan only: nothing written)" || { bad "plan 340 confirmed: exit $rc"; cat "$TMP/m.out"; }
SRSB apply --power-limit 340 --yes >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 2 ] && nowrite && [ "$(cap)" = 374 ] && ok "burner apply 340 W without --confirm power=340: not sent (exit 2), nothing written, the card stays at 374 W" || { bad "apply 340 unconfirmed: exit $rc, cap $(cap)"; cat "$TMP/m.out"; }
SRSB apply --power-limit 340 --yes --confirm power=339 >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 2 ] && nowrite && ok "  ... a different number typed (339): not sent either" || { bad "apply 340 / 339: exit $rc"; cat "$TMP/m.out"; }
SRSB apply --power-limit 340 --yes --confirm power=340 >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(grep power1_cap "$LOG" | grep -v $'\tforeign' | cut -f2)" = 340000000 ] && [ "$(cap)" -le 340 ] && [ "$(cap)" -ge 336 ] \
    && ok "burner apply 340 W typed (--confirm power=340): sent with above_factory_power and written by the service (the card reads $(cap) W: whole percent steps)" || { bad "apply 340 confirmed: exit $rc, cap $(cap)"; cat "$TMP/m.out"; cat "$LOG"; }
noblock
fixture; start
SRSB apply --power-limit 375 --yes --confirm power=375 >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 2 ] && nowrite && [ "$(cap)" = 374 ] && ok "burner apply 375 W, typed: refused (one above the card's maximum, 374 W), nothing written" || { bad "apply 375: exit $rc, cap $(cap)"; cat "$TMP/m.out"; }
SRSB plan --power-limit 375 --above-factory-power >"$TMP/m.out" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "out-of-range\|outside" "$TMP/m.out" && ok "  ... the service's own check says out of range (burner plan, exit 1)" || { bad "plan 375: exit $rc"; cat "$TMP/m.out"; }

echo "== Find best efficiency: by default it still starts at the factory limit"
fixture; start
SRSB search efficiency --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (6): 304, 286, 268, 250, 232, 214 W" "$TMP/p.out" && grep -q "no value above 304 W (the lower of the limit now, 374 W, and the factory" "$TMP/p.out" && nowrite \
    && ok "default plan on the card at 374 W: 304 W down to 214 W (the factory limit first), nothing written" || { bad "default plan: exit $rc"; cat "$TMP/p.out"; }

echo "== a start above factory: only with the typed number, never above the card's present limit"
SRSB search efficiency --plan --start 374 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "above the card's factory power limit (304 W)" "$TMP/p.out" && grep -q -- "--confirm start=374" "$TMP/p.out" && nowrite \
    && ok "--start 374 without the typed number: refused (exit 2), and it says how to confirm it (--confirm start=374)" || { bad "start 374 unconfirmed: exit $rc"; cat "$TMP/p.out"; }
SRSB search efficiency --plan --start 374 --confirm start=370 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "does not match --start 374" "$TMP/p.out" && ok "--confirm start=370 for --start 374: refused (the same number must be typed)" || { bad "mismatch: exit $rc"; cat "$TMP/p.out"; }
SRSB search efficiency --plan --confirm start=374 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "give the start explicitly" "$TMP/p.out" && ok "--confirm start=374 without --start: refused (the start must be given)" || { bad "confirm without start: exit $rc"; cat "$TMP/p.out"; }
SRSB search efficiency --plan --start 375 --confirm start=375 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "the start must be 374 W or lower" "$TMP/p.out" && grep -q "never raises the power limit" "$TMP/p.out" && ok "--start 375 typed: refused - never above the limit the card has now (374 W, its maximum)" || { bad "start 375: exit $rc"; cat "$TMP/p.out"; }
SRSB search efficiency --plan --start 374 --confirm to=374 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && ok "--confirm to=374 is not the efficiency search's confirmation (only start=W)" || { bad "confirm to=: exit $rc"; cat "$TMP/p.out"; }
SRSB search efficiency --plan --start 374 --confirm start=374 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (6): 374, 342, 310, 278, 246, 214 W" "$TMP/p.out" && grep -q "no value above 374 W, the start you typed" "$TMP/p.out" && grep -q "You typed 374 W to start ABOVE" "$TMP/p.out" && nowrite \
    && ok "--start 374 --confirm start=374: 374 W down to 214 W, the plan says plainly what it means; nothing written" || { bad "plan 374 typed: exit $rc"; cat "$TMP/p.out"; }
fixture 304; start
SRSB search efficiency --plan --start 340 --confirm start=340 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "never raises the power limit" "$TMP/p.out" && ok "a card AT factory (304 W): --start 340 typed is still refused (a search never raises the power limit)" || { bad "card at 304, start 340: exit $rc"; cat "$TMP/p.out"; }
fixture 290; start
SRSB search efficiency --plan --start 300 --confirm start=300 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "the start must be 290 W or lower" "$TMP/p.out" && ok "a card below factory (290 W): --start 300 typed is refused" || { bad "card at 290, start 300: exit $rc"; cat "$TMP/p.out"; }

echo "== the search from 374 W down: the flag on every row above factory, nothing above 374 W, a suggestion only below factory"
fixture; start
# (342 W does the most work per watt of all rows - but it is above factory: the suggestion is the best row BELOW 304 W)
TAB="374 speed 100 370\n342 speed 99 280\n310 speed 97 300\n278 speed 93 275\n246 speed 88 260\n214 speed 80 214\n"
search efficiency "$TAB" --start 374 --confirm start=374
expect "374 W down to 214 W: suggested 278 W (checked) - not 342 W, the most efficient row, which is above factory" 0 completed "" 278 True
[ "$(pwrites)" = "342 310 278 246 214 278 374" ] && ok "  ... written: 342 310 (above factory: the service writes them only with above_factory_power) 278 246 214, the suggestion, the return to 374" || bad "  ... power writes: $(pwrites)"
over=0; for w in $(pwrites); do [ "$w" -gt 374 ] && over=1; done
[ $over = 0 ] && ok "  ... no power limit above 374 W was ever written" || bad "  ... above 374 W: $(pwrites)"
# (since 4.2.1, drm/amd 5935, a power limit is a re-commit on a card with OverDrive lines: its own values staged again as they
# are, the power limit, "c" - so those lines may be there, but no VALUE may differ from the card's, and never an "r")
writes | tr '|' '\n' | grep -E '^(vo|s|m|c|r)( |$)' | grep -qvE '^(vo 0|s 0|m 1 1375|c)$' && bad "  ... an OverDrive value was changed: $(writes)" || ok "  ... only the power limit was changed (the card's own OverDrive lines only staged again as they are, and committed)"
js "$REC" 'd["plan"]["start"] == 374 and d["plan"]["values"] == [374, 342, 310, 278, 246, 214] and d["plan"]["start_above_factory_confirmed"] is True and d["plan"]["origin"] == 304 and d["card_returned"] is True' \
    && ok "  ... the run record: the typed start above factory, the six rows, the card back on its 374 W" || { bad "  ... run record"; cat "$REC"; }
js "$REC" '[s["value"] for s in d["steps"] if not s["final"] and s["verdict"] == "pass"] == [374, 342, 310, 278, 246, 214]' && ok "  ... every row ran and passed (342 W read back as 340 W: whole percent steps above factory are taken)" || { bad "  ... rows"; cat "$REC"; }
js "$RES" 'd["values"] == {"power_limit_w": 278} and d["factory_power_w"] == 304 and d["start_power_w"] == 374' && ok "  ... the result record: 278 W, below factory (the importer's rule holds)" || { bad "  ... result record"; cat "$RES"; }
grep -q "You typed 374 W to start ABOVE the card's factory power limit (304 W)" "$TMP/out.$N" && grep -q "against 0.270 at 374 W" "$TMP/out.$N" && grep -q "342 W .* 99 %" "$TMP/out.$N" \
    && ok "  ... the text: the typed start said plainly, the speed measured against 374 W, the rows above factory in the table" || { bad "  ... text"; show; }
noblock
fixture; start
search efficiency "374 speed 100 370\n362 speed 99 280\n350 speed 98 290\n338 speed 98 290\n326 speed 97 290\n314 speed 97 290\n" --start 374 --to 310 --confirm start=374
expect "374 W down to 310 W only (every row above factory): no suggestion - nothing below factory to suggest" 1 completed "" none False
grep -q "only rows below the factory limit, 304 W, can be suggested" "$TMP/out.$N" && ok "  ... it says why" || { bad "  ... why"; show; }
[ "$(pwrites)" = "362 350 338 326 314 374" ] && ok "  ... written: 362 350 338 326 314 (12 W steps) and the return to 374" || bad "  ... power writes: $(pwrites)"

echo "== a Quick tune Test of one power limit (a table of one row; before 3.1.0 it could never run)"
fixture; start
search efficiency "340 speed 100 330\n" --run-id efficiency-test-20261201-120000-w1 --start 340 --to 340 --confirm start=340
REC=$RUNS/efficiency-test-20261201-120000-w1.json
js "$REC" 'd["ending"] == "completed" and d["suggestion"] is None and d["plan"]["values"] == [340] and d["plan"]["one_row"] is True and d["card_returned"] is True and d["steps"][0]["verdict"] == "pass"' \
    && ok "Test of 340 W (above factory, typed): one row, passed, nothing suggested, the card back on 374 W" || { bad "one-row test 340: exit $RC"; [ -f "$REC" ] && cat "$REC"; show; }
[ "$(pwrites)" = "340 374" ] && ok "  ... written: 340 (with above_factory_power) and the return to 374" || bad "  ... power writes: $(pwrites)"
grep -q "a Test of one power limit: it was measured" "$TMP/out.$N" && ok "  ... it says it is a measurement, not a suggestion" || { bad "  ... one-row words"; show; }
fixture; start
search efficiency "290 speed 100 285\n" --run-id efficiency-test-20261201-120001-w1 --start 290 --to 290
REC=$RUNS/efficiency-test-20261201-120001-w1.json
js "$REC" 'd["ending"] == "completed" and d["plan"]["values"] == [290] and d["card_returned"] is True' && [ "$(pwrites)" = "290 374" ] \
    && ok "Test of 290 W (below factory, nothing to type): one row, the card back on 374 W" || { bad "one-row test 290: exit $RC $(pwrites)"; [ -f "$REC" ] && cat "$REC"; show; }
SRSB search efficiency --plan --start 290 --to 290 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "no lower power limit to compare" "$TMP/p.out" && ok "  ... a one-row table is only a Quick tune Test: as a search (another run name) it is still refused" || { bad "one row as a search: exit $rc"; cat "$TMP/p.out"; }

echo "== the other searches still never raise the power limit (the card at 374 W, above factory)"
fixture; start
search overclock "" --to 50
! grep -q 'power1_cap' "$LOG" && ok "an overclock search on the card at 374 W: the power limit is never written" || bad "overclock wrote the power limit: $(pwrites)"
noblock

echo
[ $fail = 0 ] && echo "burner-power-above-test: ALL OK" || echo "burner-power-above-test: FAILED"
exit $fail
