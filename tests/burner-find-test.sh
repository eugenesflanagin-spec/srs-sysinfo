#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2034,SC2086
# tests/burner-find-test.sh - SRS Burner's "Find a safe overclock" and "Find best efficiency" (SRS 3.0): whole searches
# by the axis runner (sysreport-search burner search overclock | efficiency) against srs-burnerd's TEST build on a
# made-up card, with a scripted step test (tests/fake-step.sh) that reports the speeds and the power draw the test asks
# for. The overclock: only the clock offset is ever written (never the power limit, never the voltage); a "faster
# clock, lower speed" step ends the search; the pause before the first value above the suggested cap (+500 MHz) is
# answered only by the number typed THEN (on the search's terminal, or by "burner search continue"); Stop, a reset
# and a killed runner during the pause; a step that never finished is kept per search. Efficiency: only power limits
# at or below the card's present AND its factory limit are written, the best work per watt that keeps the asked share
# of the speed is suggested, a failing row suggests nothing. Results become profiles that carry only the searched
# value; a clock offset above the cap still needs its typed number to be applied.
#
#   tests/burner-find-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-search-test.sh. The service is its TEST build on a made-up /sys, /proc and /run in a scratch
# folder, with FAKE-SYSFS.SO preloaded (a made-up amdgpu that records every write; a write-open of a REAL /sys,
# /proc/sys or /dev path is refused and logged as BLOCKED, and the test fails on it). The runner reads the card from
# the made-up /sys, talks only to the test socket and reads the kernel log only from a made-up file. The scripted step
# test loads NOTHING: no GPU and no CPU load of any kind. Throw-away HOME and XDG folders, and a private runtime folder (tests/private-runtime.sh). Runs as the normal user;
# helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsf.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsf.XXXXXX) || exit 2; }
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
fixture() {   # fixture [SCLK] [POWER]   the card at 0 mV, SCLK MHz (default 0), 1375 MHz, POWER W (default 290) of 212 .. 374 (factory 304)
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n%sMhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' "${1:-0}" >"$D0/pp_od_clk_voltage"
    printf '%s000000\n' "${2:-290}" >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '33000000\n' >"$H0/power1_average"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
    : >|"$KMSG"
    rm -f "$LIM"
}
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
# never the power limit, never another voltage or memory clock (4.2.1: every commit stages the card's other lines again
# at the values they show - here the made-up card's 0 mV and 1375 MHz - so the card keeps them on older kernels)
oc_only() {
    if ! grep -q 'power1_cap' "$LOG" && ! writes | tr '|' '\n' | grep -qvE '^(s -?[0-9]+|c|vo 0|m 1 1375)$'; then ok "  ... only the clock offset was changed: no power limit, the voltage (0 mV) and memory clock (1375 MHz) only staged again as they are ($(writes | tr '|' '\n' | grep -c '^s ') values)"
    else bad "  ... something else was written: $(writes)"; fi
    [ "$(vo)" = "0mV" ] && [ "$(cap)" = 290 ] && ok "  ... the voltage offset (0 mV) and the power limit (290 W) are as before" || bad "  ... vo $(vo), power $(cap)"
}
# efficiency's hard rule: only the power limit, and never above TOP, until the session's return (the last write)
eff_only() {
    local top=$1 startw=$2 all body over=0 w
    all=$(pwrites); body=${all% *}
    # (4.2.1: a power limit alone on a card with a memory clock line is a re-commit - the card's own lines staged again as
    # they are (0 mV, its clock offset, 1375 MHz), the power limit, "c" - so no OverDrive VALUE may change, and no "r")
    if writes | tr '|' '\n' | grep -E '^(vo|s|m|c|r)( |$)' | grep -qvE '^(vo 0|s -?[0-9]+|m 1 1375|c)$' || [ "$(writes | tr '|' '\n' | grep '^s ' | sort -u | wc -l)" -gt 1 ]; then bad "  ... an OverDrive value was changed: $(writes)"; else ok "  ... only the power limit was changed (the card's own OverDrive lines only staged again as they are, and committed)"; fi
    for w in $body; do [ "$w" -gt "$top" ] && over=1; done
    [ $over = 0 ] && [ -n "$all" ] && ok "  ... every power limit the search sent is at or below $top W ($body)" || bad "  ... a power limit above $top W: $all"
    # (above the factory limit the made-up driver, like SMU 14, keeps whole percent steps: it may read up to 4 W less)
    [ "${all##* }" = "$startw" ] && [ "$(cap)" -le "$startw" ] && [ "$(cap)" -ge $((startw - 4)) ] && ok "  ... the last write is the session's return to $startw W, and the card reads it ($(cap) W)" || bad "  ... the card reads $(cap) W; writes: $all"
}

fixture
start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && [ "$SRS_TEST_STEP_CMD" = "$HERE/fake-step.sh" ] && ok "made-up card, test socket, scripted step test, throw-away HOME" || { bad "seams"; exit 1; }

echo "== Find a safe overclock: the plan"
nice -n 19 "$SRS" burner search overclock --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (41): 0, +25, +50" "$TMP/p.out" && grep -q "+975, +1000 MHz" "$TMP/p.out" && grep -q "PAUSE at the suggested cap (+500 MHz)" "$TMP/p.out" \
    && grep -q "only when you then type 1000" "$TMP/p.out" && grep -q "never the power limit, never the voltage" "$TMP/p.out" && grep -q "Nothing was changed" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--plan: 0 to +1000 MHz in 25 MHz steps, the pause at +500 named with the number to type, nothing written" || { bad "overclock --plan: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search overclock --plan --to 400 >"$TMP/p.out" 2>&1
grep -q "values (17)" "$TMP/p.out" && ! grep -q "PAUSE" "$TMP/p.out" && ok "--to +400: no pause is planned (the search never reaches the cap)" || { bad "plan to 400"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search overclock --plan --to 1100 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "clock ceiling" "$TMP/p.out" && ok "--to above the clock ceiling: refused" || { bad "plan above the ceiling"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search overclock --to 600 --confirm to=600 --yes >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "pauses at the suggested cap" "$TMP/p.out" && [ -z "$(writes)" ] && ok "--confirm before the search is NOT taken: the pause asks while it runs (exit 2, nothing written)" || { bad "--confirm taken: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search overclock --keep 80 --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--keep is not an overclock option" || bad "--keep taken"
nice -n 19 "$SRS" burner search continue --confirm to=600 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "no search is waiting" "$TMP/p.out" && ok "burner search continue with no search waiting: exit 1, nothing sent" || { bad "continue without a pause: exit $rc"; cat "$TMP/p.out"; }

echo "== every step passes and gets faster: the suggestion is the highest value minus the 50 MHz margin, checked"
search overclock "0 speed 100\n25 speed 101\n50 speed 102\n75 speed 103\n100 speed 104\n125 speed 105\n150 speed 106\n" --to 150
expect "0 to +150 MHz all pass: suggested +100 MHz, checked" 0 completed "" 100 True
[ "$(swrites)" = "0 25 50 75 100 125 150 100 0" ] && ok "  ... every value went through SRS's GPU service in order, then the suggestion, then the session's return (0)" || bad "  ... clock writes: $(swrites)"
oc_only
js "$RES" 'd["kind"] == "overclock" and d["values"] == {"sclk_offset_mhz": 100} and d["checked"] is True and d["past_cap_confirmed"] is False and d["suggested_cap_mhz"] == 500 and "sclk_offset_mhz" not in d["other_values_during_search"] and d["other_values_during_search"]["power_limit_w"] == 290 and d["other_values_during_search"]["voltage_offset_mv"] == 0 and d["checked_by"]["unit"] == "MHz"' \
    && ok "  ... the result record: only the clock offset, checked, not past the cap" || { bad "  ... result record"; cat "$RES"; }
js "$REC" 'd["kind"] == "overclock" and d["plan"]["values"] == [0,25,50,75,100,125,150] and d["last_good"] == 150 and d["card_returned"] is True and d["past_cap_confirmed"] is False and d["plan"]["drop_percent"] == 2 and d["steps"][2]["gflops"] == 102.0' \
    && ok "  ... the run record: the plan, the speeds, the card back on +0 MHz" || { bad "  ... run record"; cat "$REC"; }
grep -q "speed 104.0 GFLOPS" "$TMP/out.$N" && ok "  ... the text shows each step's speed" || { bad "  ... no speed line"; show; }
[ ! -e "$ST/burner-step-0000-03-00.0.json" ] && ok "  ... no marker is left" || bad "  ... marker left"

echo "== FASTER CLOCK, LOWER SPEED: a step that passes but is slower ends the search (past the useful point)"
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 102\n75 speed 103\n100 speed 99\n" --to 200
expect "+100 MHz is 3.9 % slower than +75 MHz: speed-drop, suggested +25 MHz (last good +75 minus the margin)" 0 failure speed-drop 25 True
js "$REC" 'd["last_good"] == 75 and d["first_fail"] == 100 and d["steps"][4]["verdict"] == "fail" and "103.0" in d["steps"][4]["detail"] and "useful point" in d["steps"][4]["detail"] and d["steps"][4]["errors"] == 0' \
    && ok "  ... the step is recorded as failed for its speed (no wrong results), with both numbers" || { bad "  ... the speed-drop step"; cat "$REC"; }
[ "$(swrites)" = "0 25 50 75 100 75 25 0" ] && ok "  ... no higher value was tried; stepped back to +75, final check at +25, back to 0" || bad "  ... clock writes: $(swrites)"
oc_only
fixture; start
search overclock "0 speed 100\n25 speed 102\n50 speed 100.5\n75 speed 99\n100 speed 97.5\n" --to 200
expect "a slow slide (each step under 2 % slower, but 4.4 % below the fastest): speed-drop" 0 failure speed-drop 25 True
js "$REC" 'd["first_fail"] == 100 and "fastest step so far" in d["steps"][4]["detail"]' && ok "  ... judged against the fastest step so far" || { bad "  ... slide detail"; cat "$REC"; }
fixture; start
search overclock "0 speed 100\n25 speed 98.5\n50 speed 99\n" --to 50
expect "1.5 % slower is inside the noise: the search goes on (suggested nothing: +50 minus the margin is 0)" 1 completed "" none False
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 90\n" --to 100 --drop 10
expect "--drop 10: a step 10.9 % slower still ends it (nothing to suggest: +25 minus the margin)" 1 failure speed-drop none False
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 92\n75 speed 93\n100 speed 94\n" --to 100 --drop 10
expect "--drop 10: a step 8.9 % slower passes" 0 completed "" 50 True

echo "== the other ways an overclock step ends"
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 102\n75 speed 103\n100 exit 11\n" --to 200
expect "wrong results at +100 MHz: the search stops there, suggested +25 MHz" 0 failure compute-errors 25 True
oc_only
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 svcreset\n" --to 200
expect "a GPU reset at +50 MHz: failure, nothing to suggest (+25 minus the margin)" 1 failure service-reset none False
[ "$(sclk)" = "0Mhz" ] && ok "  ... the card is back on +0 MHz" || bad "  ... the card reads $(sclk)"
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 nospeed\n" --to 200
expect "a step that passes without a speed: no verdict (the speed rule cannot be applied), nothing suggested" 1 no-verdict no-speed none False
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 102\n75 speed 103\n100 exit 15\n" --to 200
expect "the temperature limit at +100 MHz: no verdict" 1 no-verdict temperature-limit none False
js "$REC" 'd["partial_suggestion"] == 25' && ok "  ... a partial suggestion (+25 MHz), labelled, not checked" || { bad "  ... partial"; cat "$REC"; }
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 speed 60\n" --to 200
expect "a real speed drop at +50 MHz with the session open: speed-drop" 1 failure speed-drop none False
fixture; start
search overclock "0 speed 100\n25 speed 101\n50 sclkdrift 60\n" --to 200
expect "a slower step whose clock offset was put back behind the search's back: NO verdict (session-unconfirmed), not a speed drop" 1 no-verdict session-unconfirmed none False
js "$REC" '"read +0 MHz after the step" in d["steps"][2]["detail"]' && ok "  ... the step says the card read +0 MHz, not the tested +50" || { bad "  ... sclkdrift detail"; cat "$REC"; }
fixture 300; start
search overclock "" --to 350
[ "$(swrites | cut -d' ' -f1-3)" = "300 325 350" ] && js "$REC" 'd["plan"]["start"] == 300 and d["card_at_end"]["sclk_offset_mhz"] == 300' && ok "a card already at +300 MHz: the search starts there, and ends there" || { bad "start at the present offset: $(swrites)"; show; }
fixture; start
printf 'sclk_ceiling_mhz = 100\n' >| "$LIM"; start
nice -n 19 "$SRS" burner search overclock --plan >"$TMP/p.out" 2>&1
grep -q "values (5): 0, +25, +50, +75, +100 MHz" "$TMP/p.out" && ! grep -q PAUSE "$TMP/p.out" && ok "the administrator's ceiling at +100 MHz: the search plans no further" || { bad "ceiling 100"; cat "$TMP/p.out"; }
rm -f "$LIM"

# 3.1.0 (gate run 4): a search never puts back a start value as high as one that crashed the card in a run of the last
# 24 hours - and the cases above crashed the made-up card at +50 MHz (a GPU reset) and +100 MHz (wrong results). The
# cases below each begin on a card with no such history (as the cases were written): those run records are set aside
# here and before the terminal's cases, and put back before the history check
aside_crashes() {
    mkdir -p "$TMP/crash-records-aside"
    python3 -I - "$RUNS" "$TMP/crash-records-aside" <<'PYEOF'
import json, os, sys
unstable = {"compute-errors", "kernel-reset", "service-reset", "no-answer", "device-lost", "runtime-error", "timeout", "crash",
            "card-gone", "stuck", "vram-errors", "memory-errors"}
src, dst = sys.argv[1], sys.argv[2]
for f in sorted(os.listdir(src)):
    if not f.endswith(".json"):
        continue
    try:
        d = json.load(open(os.path.join(src, f)))
    except Exception:
        continue
    if d.get("failure") in unstable:
        os.rename(os.path.join(src, f), os.path.join(dst, f))
PYEOF
}
aside_crashes
echo "== THE PAUSE at the suggested cap (+500 MHz): no value above it without the number typed THEN"
fixture 450; start
# an answer written BEFORE the search (or before its pause) never counts
mkdir -p "$RUNS"; printf '{"format":"srs-burner-answer","run":"f%s","typed":"600"}\n' "$((N + 1))" >"$RUNS/f$((N + 1)).answer"
t0=$(date +%s)
search overclock "" --to 600
t1=$(date +%s)
expect "no answer in time (--yes does not answer, an answer file from before does not count): the search ENDS AT THE CAP, suggested +450 MHz" 0 cap "" 450 True
[ "$(swrites)" = "450 475 500 450" ] && ! swrites | tr ' ' '\n' | grep -qE '^(5[0-9][1-9]|5[1-9][0-9]|[6-9][0-9][0-9])$' && ok "  ... +525 MHz was never sent: 450 475 500, then the suggestion +450 (which is also the start value the card ends on)" || bad "  ... clock writes: $(swrites)"
oc_only_450() { ! grep -q 'power1_cap' "$LOG" && ! writes | tr '|' '\n' | grep -qvE '^(s -?[0-9]+|c|vo 0|m 1 1375)$' && ok "  ... only the clock offset was changed (0 mV and 1375 MHz only staged again)" || bad "  ... other writes: $(writes)"; }
oc_only_450
grep -q '"event":"pause"' "$RUNS/f$N.jsonl" && grep -q '"event":"pause_end".*"confirmed":false' "$RUNS/f$N.jsonl" && ok "  ... the event log has the pause and its end (not confirmed)" || { bad "  ... pause events"; grep pause "$RUNS/f$N.jsonl"; }
grep -q "PAUSED at the suggested cap" "$TMP/out.$N" && grep -q "burner search continue --confirm to=600" "$TMP/out.$N" && grep -q "No answer in time" "$TMP/out.$N" && ok "  ... the text says how to answer, and that no answer came" || { bad "  ... pause text"; show; }
[ ! -e "$RUNS/f$N.pause" ] && [ ! -e "$RUNS/f$N.answer" ] && [ $((t1 - t0)) -ge 3 ] && ok "  ... it waited (3 s here), and left no pause or answer file" || bad "  ... pause files left, or no wait ($((t1 - t0)) s)"
js "$REC" 'd["past_cap_confirmed"] is False and "suggested cap" in d["summary"]' && ok "  ... the record: not past the cap" || { bad "  ... record"; cat "$REC"; }

fixture; start
search overclock "" --start 525 --to 550
expect "a search that would START above the cap (--start +525): it pauses before anything is set, and without the number ends there" 1 cap "" none False
[ -z "$(swrites)" ] && [ "$(sclk)" = "0Mhz" ] && grep -q '"event":"pause"' "$RUNS/f$N.jsonl" && ok "  ... no clock offset was ever written" || bad "  ... clock writes: $(swrites)"

echo "== the pause answered from another terminal: burner search continue"
fixture 450; start
export SRS_TEST_SEARCH_PAUSE_S=30
bgsearch overclock "" --to 600
waitpause && ok "the search waits at the cap (its pause file is there)" || { bad "no pause"; show; }
[ "$(sclk)" = "500Mhz" ] && [ -f "$ST/burner-step-0000-03-00.0.json" ] && js "$ST/burner-step-0000-03-00.0.json" 'd["axis"] == "overclock" and d["value"] == 500' \
    && ok "  ... the card waits on +500 MHz (the last value that passed), with its marker on disk" || bad "  ... card $(sclk), marker: $(cat "$ST/burner-step-0000-03-00.0.json" 2>&1)"
nice -n 19 "$SRS" burner search continue --confirm to=599 >"$TMP/c1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "not the number the search asks for (600" "$TMP/c1" && [ ! -e "$RUNS/f$N.answer" ] && ok "  ... the wrong number (599): refused, nothing confirmed" || { bad "  ... wrong number: exit $rc"; cat "$TMP/c1"; }
# a hand-made answer with the wrong number, and one for another run: the search itself checks, and still waits
printf '{"format":"srs-burner-answer","run":"f%s","typed":"525"}\n' "$N" >"$RUNS/f$N.answer"; sleep 1
printf '{"format":"srs-burner-answer","run":"other","typed":"600"}\n' >"$RUNS/f$N.answer"; sleep 1
kill -0 "$RPID" 2>/dev/null && [ -f "$RUNS/f$N.pause" ] && [ "$(swrites)" = "450 475 500" ] && ok "  ... hand-made answers (the wrong number; another run's) are ignored by the search: it still waits, nothing above the cap sent" || bad "  ... a bad answer was taken: $(swrites)"
nice -n 19 "$SRS" burner search continue --confirm to=+600 >"$TMP/c2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Sent to the search f$N: 600 typed, to go on past the suggested cap (+500 MHz), from +525 MHz up to +600 MHz" "$TMP/c2" && grep -q "The search took the typed number" "$TMP/c2" \
    && ok "  ... the right number typed (+600): sent, and the search's own outcome reported (it took it)" || { bad "  ... continue: exit $rc"; cat "$TMP/c2"; }
join
expect "confirmed at the pause: the search went on to +600 MHz, suggested +550 MHz, checked" 0 completed "" 550 True
[ "$(swrites)" = "450 475 500 525 550 575 600 550 450" ] && ok "  ... +525 .. +600 MHz were sent only after the number was typed" || bad "  ... clock writes: $(swrites)"
oc_only_450
js "$RES" 'd["values"] == {"sclk_offset_mhz": 550} and d["past_cap_confirmed"] is True' && js "$REC" 'd["past_cap_confirmed"] is True and "ABOVE the suggested cap" in d["summary"] and "typed number again" in d["summary"]' \
    && ok "  ... the records say the cap was passed with the typed number, and what that means for applying it" || { bad "  ... records"; cat "$RES"; }
grep -q '"event":"pause_end".*"confirmed":true' "$RUNS/f$N.jsonl" && grep -q '"past_cap":true' "$RUNS/f$N.jsonl" && ok "  ... the event log says confirmed" || bad "  ... events"
cp "$RES" "$TMP/res550.json"

echo "== the pause declined; Stop, a GPU reset and a killed search during the pause"
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
nice -n 19 "$SRS" burner search continue --no >"$TMP/c3" 2>&1; rc=$?
join
[ $rc = 0 ] && grep -q "end at the suggested cap" "$TMP/c3" && grep -q "The search ends at the suggested cap (+500 MHz)" "$TMP/c3" && ok "burner search continue --no: sent, and the search's outcome (it ends at the cap)" || { bad "continue --no: exit $rc"; cat "$TMP/c3"; }
expect "  ... the search ended at the cap at once: suggested +450 MHz, checked" 0 cap "" 450 True
grep -q "Not confirmed" "$TMP/out.$N" && [ "$(swrites)" = "450 475 500 450" ] && ok "  ... nothing above +500 MHz was sent" || bad "  ... clock writes: $(swrites)"
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
expect "Stop during the pause: no verdict, no full suggestion" 1 no-verdict stopped none False
js "$REC" 'd["partial_suggestion"] == 450 and d["card_returned"] is True' && [ "$(sclk)" = "450Mhz" ] && [ ! -e "$ST/burner-step-0000-03-00.0.json" ] \
    && ok "  ... a partial suggestion (+450 MHz), the card back on +450 MHz, no marker left" || { bad "  ... after Stop: card $(sclk)"; cat "$REC"; }
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
printf 'change@/devices/pci0000:00/0000:00:01.1/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/0000:03:00.0/drm/card0|SUBSYSTEM=drm|WEDGED=none|PID=4242|TASK=kwin_wayland|SEQNUM=77\n' >>"$UEV"
join
expect "a GPU reset while the card waits on +500 MHz: a failure; +500 is not good any more, suggested +425 MHz (last good +475)" 0 failure service-reset 425 True
js "$REC" 'd["first_fail"] == 500 and d["last_good"] == 475 and "waited at the suggested cap" in d["steps"][3]["detail"]' && ok "  ... recorded as a failure at +500 MHz, found while waiting at the cap" || { bad "  ... reset record"; cat "$REC"; }
# RTM review L86: the card's folder cannot be read ONCE during the pause (the test switch SRS_TEST_PAUSE_UNREADABLE_ONCE;
# the reads before and after it work): no verdict
# (card-unreadable) - not "No answer in time" seconds after the question
fixture 450; start
SRS_TEST_PAUSE_UNREADABLE_ONCE=1 bgsearch overclock "" --to 600
waitpause || bad "no pause"
# RTM review L31: "stop --help" prints the help and stops nothing; "stop junk" is a wrong option
nice -n 19 "$SRS" burner search stop --help >"$TMP/sh" 2>&1; rc=$?
nice -n 19 "$SRS" burner search stop junk >"$TMP/sj" 2>&1; rc2=$?
sleep 0.5
[ $rc = 0 ] && grep -q "^usage:" "$TMP/sh" && [ $rc2 = 2 ] && grep -q "unknown option 'junk'" "$TMP/sj" && kill -0 "$RPID" 2>/dev/null && [ -f "$RUNS/f$N.pause" ] \
    && ok "burner search stop --help (exit 0, the usage) and stop junk (exit 2) during the pause: the search still waits" || { bad "stop --help stopped the search: $rc / $rc2"; cat "$TMP/sh" "$TMP/sj" | tail -3; }
join
expect "one unreadable read of the card's folder during the pause: no verdict (card-unreadable)" 1 no-verdict card-unreadable none False
! grep -q "No answer in time" "$TMP/out.$N" && js "$REC" '"waited at the suggested cap" in d["steps"][-1]["detail"] and "could not read the card" in d["steps"][-1]["detail"] and d["card_returned"] is True' \
    && ok "  ... said as a finding while it waited at the cap, not as no answer; the card back on +450 MHz" || { bad "  ... unreadable pause"; show; python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["steps"][-1])' "$REC"; }
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
kill -9 "$RPID" 2>/dev/null; wait "$RPID" 2>/dev/null; RPID=
[ -f "$ST/burner-step-0000-03-00.0.json" ] && ok "the search killed during the pause: the marker for +500 MHz stays on disk" || bad "no marker after the kill"
waitfree && [ "$(sclk)" = "450Mhz" ] && ok "  ... SRS's GPU service put the card back on +450 MHz by itself" || bad "  ... the card reads $(sclk)"
nice -n 19 "$SRS" burner search overclock --plan --to 600 >"$TMP/p.out" 2>&1
grep -q "a step at +500 MHz never finished" "$TMP/p.out" && grep -q "stops below it" "$TMP/p.out" && grep -q "values (2): +450, +475 MHz" "$TMP/p.out" && ok "  ... the next overclock search stops BELOW +500 MHz" || { bad "  ... plan after the kill"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner status >"$TMP/st.out" 2>&1
grep -q "Last Overclock Search" "$TMP/st.out" && grep -q "it waited at the suggested cap with the card on +500 MHz" "$TMP/st.out" && grep -q "that value had passed its step" "$TMP/st.out" && grep -q "stops below it" "$TMP/st.out" \
    && ok "  ... burner status names the overclock search's unfinished step, and that it was killed WHILE IT WAITED at the cap" || { bad "  ... status"; grep -i "search" "$TMP/st.out"; }
js "$ST/burner-step-0000-03-00.0.json" 'd["ended"] == "paused" and d["value"] == 500' && ok "  ... its marker says \"paused\" (not a step that was running)" || bad "  ... marker: $(cat "$ST/burner-step-0000-03-00.0.json")"
ls "$RUNS"/f*.pause >/dev/null 2>&1 && ok "  ... (its pause file is still there: the next search removes it)" || bad "  ... no stale pause file to sweep"

echo "== a step that never finished is kept per search: an undervolt search does not drop the overclock's"
# (the marker of the killed overclock search is still the card's one marker file)
[ -f "$ST/burner-step-0000-03-00.0.json" ] || bad "the marker is gone before the undervolt search"
N=$((N + 1)); : >| "$TMP/plan"
nice -n 19 "$SRS" burner search undervolt --yes --run-id "f$N" --start -10 --to -30 --seconds 1 --final-check 0 </dev/null >"$TMP/out.$N" 2>"$TMP/err.$N"; rc=$?
[ $rc = 0 ] && js "$RUNS/f$N.json" 'd["ending"] == "completed" and d["plan"]["crash"] is None and d["plan"]["values"] == [-10,-20,-30]' && ok "the undervolt search runs to its end (the overclock's unfinished step does not limit it)" || { bad "undervolt after an overclock marker: exit $rc"; show; }
! ls "$RUNS"/*.pause "$RUNS"/*.answer "$RUNS"/*.decline >/dev/null 2>&1 && ok "  ... the stale pause file of the killed search was removed when this search began" || bad "  ... stale pause files: $(ls "$RUNS" | grep -E 'pause|answer|decline')"
[ -f "$ST/burner-crash-overclock-0000-03-00.0.json" ] && js "$ST/burner-crash-overclock-0000-03-00.0.json" 'd["axis"] == "overclock" and d["value"] == 500' && [ ! -e "$ST/burner-crash-undervolt-0000-03-00.0.json" ] \
    && ok "  ... the marker became the OVERCLOCK search's note (+500 MHz), not the undervolt's, and was not lost" || { bad "  ... notes: $(ls "$ST")"; }
nice -n 19 "$SRS" burner search overclock --plan --to 600 >"$TMP/p.out" 2>&1
grep -q "values (2): +450, +475 MHz" "$TMP/p.out" && ok "  ... the overclock search still stops below +500 MHz" || { bad "  ... the note was lost"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search forget-crash undervolt --yes >"$TMP/fc.out" 2>&1
grep -q "No unfinished step" "$TMP/fc.out" && [ -f "$ST/burner-crash-overclock-0000-03-00.0.json" ] && ok "  ... forget-crash undervolt forgets nothing of the overclock's" || { bad "  ... forget undervolt"; cat "$TMP/fc.out"; }
nice -n 19 "$SRS" burner search forget-crash --yes >"$TMP/fc.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Find a safe overclock:" "$TMP/fc.out" && grep -q "A step at +500 MHz never finished" "$TMP/fc.out" && [ ! -e "$ST/burner-crash-overclock-0000-03-00.0.json" ] && ok "  ... forget-crash names the search and its value, and forgets it" || { bad "  ... forget: exit $rc"; cat "$TMP/fc.out"; }
# a marker SRS cannot read counts for every search
printf 'garbage' >"$ST/burner-step-0000-03-00.0.json"
nice -n 19 "$SRS" burner search overclock --plan >"$TMP/p1.out" 2>&1; r1=$?
nice -n 19 "$SRS" burner search efficiency --plan >"$TMP/p2.out" 2>&1; r2=$?
[ $r1 = 2 ] && [ $r2 = 2 ] && grep -q "cannot read at which value" "$TMP/p1.out" && grep -q "cannot read at which value" "$TMP/p2.out" && ok "a marker SRS cannot read: no search of any kind until it is forgotten" || { bad "damaged marker: $r1 $r2"; cat "$TMP/p1.out"; }
nice -n 19 "$SRS" burner search forget-crash overclock --yes >/dev/null 2>&1
[ ! -e "$ST/burner-step-0000-03-00.0.json" ] && ok "  ... forgetting it for the overclock removes the damaged marker" || bad "  ... the damaged marker stays"
nice -n 19 "$SRS" burner search efficiency --plan >"$TMP/p2.out" 2>&1; r2=$?
nice -n 19 "$SRS" burner search overclock --plan >"$TMP/p1.out" 2>&1; r1=$?
[ $r2 = 2 ] && grep -q "cannot read at which value" "$TMP/p2.out" && [ $r1 = 0 ] && js "$ST/burner-crash-efficiency-0000-03-00.0.json" 'd["unknown"] is True' && js "$ST/burner-crash-undervolt-0000-03-00.0.json" 'd["unknown"] is True' && js "$ST/burner-crash-vram-0000-03-00.0.json" 'd["unknown"] is True' \
    && ok "  ... but ONLY for the overclock: the efficiency and the undervolt search each keep their own \"unknown value\" note (one forget no longer clears all three)" || { bad "  ... per-search forget: $r1 $r2"; ls "$ST"; cat "$TMP/p2.out"; }
nice -n 19 "$SRS" burner search forget-crash </dev/null >"$TMP/fc2.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Find best efficiency:" "$TMP/fc2.out" && grep -q "Find best VRAM speed:" "$TMP/fc2.out" && grep -c "at a value SRS cannot read" "$TMP/fc2.out" | grep -qx 3 && grep -q "kept - run it in a terminal" "$TMP/fc2.out" \
    && ok "  ... forget-crash asks about each one by itself - the undervolt, efficiency and VRAM search's (and keeps them without an answer: exit 2)" || { bad "  ... forget asks: exit $rc"; cat "$TMP/fc2.out"; }
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
nice -n 19 "$SRS" burner search efficiency --plan >/dev/null 2>&1 && ok "  ... forgotten for both, the efficiency search plans again" || bad "  ... still blocked"
echo "== triple check: the note and a marker together - the SHALLOWER value is shown (the more careful one)"
printf '{"format":"srs-burner-crash","axis":"undervolt","card":"0000:03:00.0","value":-50,"started":"2026-11-26T10:00:00+0000"}\n' >"$ST/burner-crash-undervolt-0000-03-00.0.json"
printf '{"format":"srs-burner-step","axis":"undervolt","card":"0000:03:00.0","value":-80,"started":"2026-11-26T11:00:00+0000","pid":1}\n' >"$ST/burner-step-0000-03-00.0.json"
nice -n 19 "$SRS" burner search undervolt --plan >"$TMP/p.out" 2>&1
grep -q "a step at -50 mV never finished" "$TMP/p.out" && grep -q "values (5): 0, -10, -20, -30, -40 mV" "$TMP/p.out" && ok "note -50 mV beside a marker -80 mV: --plan stops above -50 mV (before, it took the deeper -80)" || { bad "merged note/marker"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner status >"$TMP/st.out" 2>&1
grep -q "Last Search.*-50 mV" "$TMP/st.out" && ok "  ... and burner status names -50 mV" || { bad "  ... status"; grep "Last Search" "$TMP/st.out"; }
echo "== triple check: a marker that cannot be turned into its note: no search starts (it would overwrite it unread)"
rm -f "$ST/burner-crash-undervolt-0000-03-00.0.json"
printf '{"format":"srs-burner-step","axis":"overclock","card":"0000:03:00.0","value":300,"started":"2026-11-26T11:00:00+0000","pid":1}\n' >"$ST/burner-step-0000-03-00.0.json"
: >"$LOG"
chmod 500 "$ST"
N=$((N + 1))
nice -n 19 "$SRS" burner search undervolt --yes --run-id "f$N" --start -10 --to -30 --seconds 1 --final-check 0 </dev/null >"$TMP/out.$N" 2>&1; rc=$?
chmod 700 "$ST"
[ $rc = 2 ] && grep -q "could not be turned into its note" "$TMP/out.$N" && js "$ST/burner-step-0000-03-00.0.json" 'd["axis"] == "overclock" and d["value"] == 300' && [ -z "$(writes)" ] \
    && ok "the state folder takes no note: the search does not start (exit 2), the overclock's marker is kept as it was, nothing written" || { bad "foreign marker kept: exit $rc"; cat "$TMP/out.$N"; }
nice -n 19 "$SRS" burner search undervolt --plan >/dev/null 2>&1   # (the plan converts nothing)
nice -n 19 "$SRS" burner search overclock --plan --start 0 --to 600 >"$TMP/p.out" 2>&1
grep -q "a step at +300 MHz never finished" "$TMP/p.out" && ok "  ... the overclock search still sees its step at +300 MHz" || { bad "  ... lost"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1; rm -f "$ST/burner-step-0000-03-00.0.json"

aside_crashes
echo "== the pause answered on the search's own terminal (the typed number; the heartbeat goes on while it waits)"
fixture 450; start
N=$((N + 1)); : >| "$TMP/plan"; : >| "$TMP/step.log"
python3 -I - "$SRS" "f$N" "$TMP/tty.$N" <<'PYEOF'
import os, pty, sys, time, select
srs, run, out = sys.argv[1], sys.argv[2], sys.argv[3]
pid, fd = pty.fork()
if pid == 0:
    os.execv(srs, [srs, "burner", "search", "overclock", "--yes", "--run-id", run, "--seconds", "1", "--final-check", "2", "--final-load", "1",
                   "--final-pause", "1", "--to", "600"])
buf = b""; sent = 0; t0 = time.time()
ahead = 0
while time.time() - t0 < 120:
    r, _, _ = select.select([fd], [], [], 0.5)
    if r:
        try: d = os.read(fd, 4096)
        except OSError: break
        if not d: break
        buf += d
    if not ahead and b"Step 1 of" in buf:
        os.write(fd, b"600\n"); ahead = 1   # typed AHEAD, before the search asks: it must not count
    if sent == 0 and b"Type 600 to go on past the suggested cap" in buf:
        time.sleep(10)                      # longer than the session's heartbeat timeout (8 s): the wait must keep it alive
        r2, _, _ = select.select([fd], [], [], 0.2)
        if r2: buf += os.read(fd, 4096)
        open(out + ".waited", "wb").write(buf)   # what the terminal showed after 10 s of waiting
        os.write(fd, b"599\n"); sent = 1    # the wrong number first
    elif sent == 1 and b"That is not 600" in buf:
        os.write(fd, b"600\n"); sent = 2
_, st = os.waitpid(pid, 0)
open(out, "wb").write(buf)
sys.exit(os.WEXITSTATUS(st) if os.WIFEXITED(st) else 99)
PYEOF
RC=$?; REC=$RUNS/f$N.json; RES=$RESULTS/f$N.json; cp "$TMP/tty.$N" "$TMP/out.$N"; : >"$TMP/err.$N"
expect "typed on the terminal (599 first: not taken; then 600): the search went on, suggested +550 MHz, checked" 0 completed "" 550 True
! grep -q "Confirmed (600 typed)" "$TMP/tty.$N.waited" && grep -q "Type 600 to go on" "$TMP/tty.$N.waited" && ok "  ... 600 typed AHEAD (during the first step) did not answer the pause: after 10 s the search still waited" || { bad "  ... type-ahead answered the pause"; tail -5 "$TMP/tty.$N.waited"; }
[ "$(swrites)" = "450 475 500 525 550 575 600 550 450" ] && ok "  ... after 10 s of waiting the session was still open (no value was lost), and +525 .. +600 MHz followed the typed number" || bad "  ... clock writes: $(swrites)"

echo "== triple check: the terminal - one whole line is one answer; Ctrl-D; output in a file"
# ptyrun MODE RUN OUT: the search on a made-up terminal (python's pty); MODE longline | ctrld | redirect
ptyrun() {
python3 -I - "$SRS" "$2" "$3" "$1" "$RUNS/$2.pause" <<'PYEOF'
import os, pty, sys, time, select
srs, run, out, mode, pausef = sys.argv[1:6]
pid, fd = pty.fork()
if pid == 0:
    if mode == "redirect":
        f = os.open(out + ".stdout", os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600); os.dup2(f, 1)
    os.execv(srs, [srs, "burner", "search", "overclock", "--yes", "--run-id", run, "--seconds", "1", "--final-check", "2", "--final-load", "1",
                   "--final-pause", "1", "--to", "600"])
buf = b""; sent = 0; t0 = time.time()
while time.time() - t0 < 120:
    r, _, _ = select.select([fd], [], [], 0.3)
    if r:
        try: d = os.read(fd, 4096)
        except OSError: break
        if not d: break
        buf += d
    if sent == 0 and mode != "redirect" and b"Type 600 to go on past the suggested cap" in buf:
        time.sleep(0.5)
        if mode == "longline": os.write(fd, b"x" * 79 + b"600\n" + b"y" * 300 + b"600\n")   # two lines that END in 600: neither is the number
        else: os.write(fd, b"\x04")                                                         # Ctrl-D at the empty prompt
        sent = 1
    if sent == 0 and mode == "redirect" and os.path.exists(pausef):
        time.sleep(0.5); os.write(fd, b"600\n"); sent = 1                                   # typed on the terminal the question never reached
_, st = os.waitpid(pid, 0)
open(out, "wb").write(buf)
sys.exit(os.WEXITSTATUS(st) if os.WIFEXITED(st) else 99)
PYEOF
}
export SRS_TEST_SEARCH_PAUSE_S=4
fixture 450; start
N=$((N + 1)); : >| "$TMP/plan"; : >| "$TMP/step.log"
ptyrun longline "f$N" "$TMP/tty.$N"; RC=$?; REC=$RUNS/f$N.json; RES=$RESULTS/f$N.json; cp "$TMP/tty.$N" "$TMP/out.$N"; : >"$TMP/err.$N"
expect "a terminal line longer than 79 characters that ends in 600 (and one of 300): NOT the number - the search ends at the cap" 0 cap "" 450 True
[ "$(swrites)" = "450 475 500 450" ] && [ "$(grep -o "That is not 600" "$TMP/tty.$N" | wc -l)" -ge 2 ] && ok "  ... +525 MHz was never sent, and both lines were answered \"That is not 600\"" || { bad "  ... long line: $(swrites)"; tail -5 "$TMP/tty.$N"; }
fixture 450; start
N=$((N + 1)); : >| "$TMP/plan"; : >| "$TMP/step.log"
ptyrun ctrld "f$N" "$TMP/tty.$N"; RC=$?; REC=$RUNS/f$N.json; RES=$RESULTS/f$N.json; cp "$TMP/tty.$N" "$TMP/out.$N"; : >"$TMP/err.$N"
expect "Ctrl-D at the prompt: the search ends at the cap when its wait is over" 0 cap "" 450 True
grep -q "The terminal gave no more input (Ctrl-D)" "$TMP/tty.$N" && grep -q "burner search continue --confirm to=600" "$TMP/tty.$N" && ok "  ... and it SAYS so, with how to answer from another terminal" || { bad "  ... Ctrl-D is silent"; tail -5 "$TMP/tty.$N"; }
fixture 450; start
N=$((N + 1)); : >| "$TMP/plan"; : >| "$TMP/step.log"
ptyrun redirect "f$N" "$TMP/tty.$N"; RC=$?; REC=$RUNS/f$N.json; RES=$RESULTS/f$N.json; cp "$TMP/tty.$N.stdout" "$TMP/out.$N"; : >"$TMP/err.$N"
expect "output in a file, input on the terminal: the terminal is not asked, and 600 typed there does not count - ends at the cap" 0 cap "" 450 True
grep -q "No terminal to ask on" "$TMP/tty.$N.stdout" && ! grep -q "Type 600 to go on" "$TMP/tty.$N.stdout" && ok "  ... the file has the hint to answer from another terminal, not a question" || { bad "  ... redirect text"; tail -5 "$TMP/tty.$N.stdout"; }

echo "== triple check: the answer - the first confirmation stands, a decline always wins, continue reports the search's own outcome"
export SRS_TEST_SEARCH_PAUSE_S=30 SRS_TEST_CONTINUE_WAIT_S=1
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
kill -STOP "$RPID"
nice -n 19 "$SRS" burner search continue --no >"$TMP/c5" 2>&1; r5=$?
nice -n 19 "$SRS" burner search continue --confirm to=600 >"$TMP/c6" 2>&1; r6=$?
kill -CONT "$RPID"
join
expect "a decline, then a confirmation, both before the search read them: the DECLINE wins - the search ends at the cap" 0 cap "" 450 True
[ "$(swrites)" = "450 475 500 450" ] && ok "  ... nothing above +500 MHz was sent" || bad "  ... clock writes: $(swrites)"
[ $r5 = 1 ] && grep -q "Sent to the search" "$TMP/c5" && grep -q "has not answered yet" "$TMP/c5" && [ $r6 = 1 ] && grep -q "Sent to the search" "$TMP/c6" && ! grep -qi "^Confirmed" "$TMP/c6" \
    && ok "  ... continue says \"Sent\" and that the (frozen) search has not answered yet - it never claims an outcome (exit 1)" || { bad "  ... continue output: $r5 $r6"; cat "$TMP/c5" "$TMP/c6"; }
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
kill -STOP "$RPID"
nice -n 19 "$SRS" burner search continue --confirm "to=                                                  600" >"$TMP/c7" 2>&1; r7=$?
nice -n 19 "$SRS" burner search continue --confirm to=600 >"$TMP/c8" 2>&1; r8=$?
grep -q '"typed":"600"' "$RUNS/f$N.answer" && ok "the number padded with 50 spaces: the answer file carries the number itself" || bad "answer file: $(cat "$RUNS/f$N.answer" 2>&1)"
kill -CONT "$RPID"
join
expect "  ... two confirmations: the first stands, the search goes on past the cap (suggested +550 MHz)" 0 completed "" 550 True
[ $r8 = 1 ] && grep -q "already sent (the first one stands)" "$TMP/c8" && ok "  ... the second one is not sent, and says so" || { bad "  ... second confirmation: exit $r8"; cat "$TMP/c8"; }
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
kill -STOP "$RPID"
nice -n 19 "$SRS" burner search continue --confirm to=600 >/dev/null 2>&1
nice -n 19 "$SRS" burner search continue --no >/dev/null 2>&1
kill -CONT "$RPID"
join
expect "a confirmation, then a decline before the search read either: the decline wins (ends at the cap)" 0 cap "" 450 True
export SRS_TEST_CONTINUE_WAIT_S=5
fixture 450; start
bgsearch overclock "" --to 600
waitpause || bad "no pause"
nice -n 19 "$SRS" burner search continue --confirm to=600 >"$TMP/c9" 2>&1; r9=$?
join
[ $r9 = 0 ] && grep -q "The search took the typed number: it goes on past the suggested cap (+500 MHz), up to +600 MHz at most" "$TMP/c9" && ok "a search that is not frozen: continue reports what the search itself did (exit 0)" || { bad "outcome: exit $r9"; cat "$TMP/c9"; }

echo "== triple check: findings while the card waits at the cap"
# pausecase WHAT ACTION...: a search to +600 that waits at the cap, then ACTION
pausecase() { fixture 450; start; waitfree || bad "the card's session is not free ($1)"; nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1; bgsearch overclock "" --to 600; waitpause || bad "no pause ($1)"; }
pausecase kmsg
printf '3,9101,9000000000,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n' >>"$KMSG"
join
expect "a ring timeout in the kernel log while the card waits on +500 MHz: a failure there; suggested +425 MHz" 0 failure kernel-reset 425 True
! swrites | tr ' ' '\n' | grep -qE '^(525|550|575|600)$' && ok "  ... nothing above +500 MHz was sent" || bad "  ... clock writes: $(swrites)"
pausecase gone
mv "$R/sys/class/drm/card0" "$R/sys/class/drm/gone-card0"
join
expect "the card gone while it waits: a failure (card-gone) at +500 MHz; only an UNCHECKED suggestion (+425 MHz: no final check without the card)" 1 failure card-gone 425 False
[ -f "$ST/burner-step-0000-03-00.0.json" ] && ! swrites | tr ' ' '\n' | grep -qE '^(525|550|575|600)$' && ok "  ... the marker stays; nothing above +500 MHz was sent" || bad "  ... marker / writes: $(swrites)"
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
pausecase restart
start
join
expect "SRS's GPU service restarted while it waits: no verdict (service-restarted)" 1 no-verdict service-restarted none False
pausecase svcgone
kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
join
expect "SRS's GPU service gone while it waits: no verdict (service-gone)" 1 no-verdict service-gone none False
grep -q "NOTHING can put the card back" "$TMP/out.$N" && ok "  ... it says nothing can put the card back until the service runs again" || { bad "  ... service gone text"; show; }
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
pausecase sessionlost
kill -STOP "$RPID"
printf '{"format":"srs-burner-answer","run":"f%s","typed":"600"}\n' "$N" >"$RUNS/f$N.answer"
sleep 11   # longer than the test service's heartbeat timeout (8 s): it gives the session up and puts the card back
kill -CONT "$RPID"
join
expect "the session lost while a valid answer waited: no verdict (session-ended), the answer is not used" 1 no-verdict session-ended none False
! swrites | tr ' ' '\n' | grep -qE '^(525|550|575|600)$' && ok "  ... nothing above +500 MHz was sent" || bad "  ... clock writes: $(swrites)"
nice -n 19 "$SRS" burner search forget-crash --yes >/dev/null 2>&1
unset SRS_TEST_CONTINUE_WAIT_S

echo "== a result above the cap as a profile: only its value, and its typed number again"
export SRS_TEST_SEARCH_PAUSE_S=3
P() { nice -n 19 "$SRS" burner "$@"; }
cp "$TMP/res550.json" "$RESULTS/oc550.json"
P profile import-result oc550 --name "oc 550" --yes >"$TMP/i1" 2>&1; rc=$?
[ $rc = 0 ] && js "$XDG_CONFIG_HOME/srs/gpu-profiles/oc-550.json" 'd["values"] == {"sclk_offset_mhz": 550} and d["checked"] is True and "MHz margin" in d["checked_by"]' && ok "import-result: the profile sets ONLY the clock offset +550 MHz (checked)" || { bad "import of +550: exit $rc"; cat "$TMP/i1"; }
fixture; start
P profile apply "oc 550" --yes </dev/null >"$TMP/a1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q -- "--confirm clock=550" "$TMP/a1" && [ -z "$(writes)" ] && ok "  ... applying it WITHOUT the typed number: refused, nothing written" || { bad "  ... apply without the number: exit $rc"; tail -5 "$TMP/a1"; }
P profile apply "oc 550" --yes --confirm clock=550 >"$TMP/a2" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(sclk)" = "550Mhz" ] && ok "  ... with the number typed again it is applied (+550 MHz)" || { bad "  ... apply with the number: exit $rc"; tail -5 "$TMP/a2"; }
P restore stock --yes >/dev/null 2>&1
P startup on "oc 550" --yes >"$TMP/s1" 2>&1; rc=$?
[ $rc != 0 ] && grep -q "suggested limit\|suggested cap\|rated limit" "$TMP/s1" && P startup status 2>&1 | grep -q "Start-up profile: none" && ok "  ... it cannot become the start-up profile, and the refusal names the suggested limit" || { bad "  ... start-up profile taken: exit $rc"; cat "$TMP/s1"; }
P profile save-for-lact "oc 550" --lact-name oc550 --yes >"$TMP/l1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "SRS does not write these values into a LACT entry (needs-confirmation)" "$TMP/l1" && grep -q "suggested limit" "$TMP/l1" && [ ! -e "$XDG_DATA_HOME/srs/lact-export/oc550.yaml" ] && ok "  ... Save for LACT refuses it (a file cannot carry a typed confirmation)" || { bad "  ... saved for LACT: exit $rc"; cat "$TMP/l1"; }
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); d["past_cap_confirmed"]=False; json.dump(d, open(sys.argv[2],"w"))' "$TMP/res550.json" "$RESULTS/oc-noconf.json"
P profile import-result oc-noconf --yes >"$TMP/i2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "above the suggested cap" "$TMP/i2" && ok "a result above the cap that does not say the number was typed: not imported" || { bad "unconfirmed +550 imported: exit $rc"; cat "$TMP/i2"; }
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); d["values"]={"power_limit_w":350}; json.dump(d, open(sys.argv[2],"w"))' "$TMP/res550.json" "$RESULTS/oc-power.json"
P profile import-result oc-power --yes >"$TMP/i3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "does not find" "$TMP/i3" && ok "an overclock result that names a power limit: not imported (never more power through a result)" || { bad "power in an overclock result: exit $rc"; cat "$TMP/i3"; }

echo "== Find best efficiency: the plan"
fixture; start
nice -n 19 "$SRS" burner search efficiency --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (6): 290, 275, 260, 245, 230, 215 W" "$TMP/p.out" && grep -q "only DOWN: no value above 290 W" "$TMP/p.out" && grep -q "never the first row itself" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--plan: 290 W down to 215 W in six rows, never above the limit the card has, nothing written" || { bad "efficiency --plan: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search efficiency --plan --start 300 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "never raises the power limit" "$TMP/p.out" && ok "--start 300 W with the card at 290 W: REFUSED (the search never raises the power limit)" || { bad "start above the limit: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search efficiency --plan --to 200 >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--to below the card's lowest power limit: refused" || bad "to 200"
nice -n 19 "$SRS" burner search efficiency --plan --confirm to=212 >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--confirm is not an efficiency option (nothing to type: it only lowers)" || bad "--confirm taken"
nice -n 19 "$SRS" burner search efficiency --plan --margin 20 >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--margin is refused (a table has none)" || bad "--margin taken"

EFF="290 speed 100 290\n275 speed 99 272\n260 speed 97 250\n245 speed 93 230\n230 speed 88 214\n215 speed 80 200\n"
echo "== the table: every row runs; the best work per watt that keeps 90 % of the speed is suggested"
search efficiency "$EFF"
expect "six rows: suggested 245 W (0.404 GFLOPS per watt, 93 % of the speed), checked" 0 completed "" 245 True
eff_only 290 290
[ "$(pwrites)" = "275 260 245 230 215 245 290" ] && ok "  ... 290 W was already set; then every lower row, the suggestion for the final check, and the return" || bad "  ... power writes: $(pwrites)"
js "$RES" 'd["kind"] == "efficiency" and d["values"] == {"power_limit_w": 245} and d["factory_power_w"] == 304 and d["start_power_w"] == 290 and d["keeps_percent"] == 90 and d["checked"] is True and "power_limit_w" not in d["other_values_during_search"] and "0.404" in d["measured"]' \
    && ok "  ... the result record: only the power limit, the factory and the start limit, what was measured" || { bad "  ... result record"; cat "$RES"; }
js "$REC" 'd["plan"]["origin"] == 290 and len([s for s in d["steps"] if not s["final"]]) == 6 and d["steps"][3]["watts"] == 230.0 and d["card_returned"] is True and "every row ran" in d["summary"]' \
    && ok "  ... the run record: six rows with the watts drawn, the card back on 290 W" || { bad "  ... run record"; cat "$REC"; }
grep -q "Power limit    Speed (GFLOPS)" "$TMP/out.$N" && grep -q "245 W .* <- suggested" "$TMP/out.$N" && ok "  ... the text shows the table, the suggested row marked" || { bad "  ... table text"; show; }
[ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] && ok "  ... the voltage offset and the clock offset were never touched" || bad "  ... vo $(vo) sclk $(sclk)"
fixture; start
search efficiency "$EFF" --keep 85
expect "--keep 85: 230 W" 0 completed "" 230 True
fixture; start
search efficiency "$EFF" --keep 100
expect "--keep 100: no lower limit is as fast - no suggestion (and nothing is called a suggestion)" 1 completed "" none False
eff_only 290 290
fixture; start
# (every row draws its own limit and is that much slower: the work per watt never gets better)
search efficiency "290 speed 100 290\n275 speed 94.8 275\n260 speed 89.6 260\n245 speed 84.4 245\n230 speed 79.3 230\n215 speed 74.1 215\n"
expect "no row does more work per watt: no suggestion" 1 completed "" none False

echo "== triple check: power readings that cannot be measurements, speeds that are not numbers"
fixture; start
search efficiency "290 speed 100 290\n275 speed 99 1\n"
expect "a row that says 1 W drawn at a 275 W limit: no verdict (power-implausible), nothing suggested" 1 no-verdict power-implausible none False
js "$REC" '"1 W drawn on average at a power limit of 275 W" in d["steps"][1]["detail"]' && ok "  ... the row says why, with the numbers" || { bad "  ... implausible detail"; cat "$REC"; }
fixture; start
search efficiency "290 speed 100 290\n275 speed 99 400\n"
expect "a row that says 400 W drawn at a 275 W limit: no verdict (power-implausible)" 1 no-verdict power-implausible none False
fixture; start
search efficiency "290 speed 100 290\n275 speed 1e309 272\n"
expect "a row whose speed is 1e309 (past a double): no speed, no verdict" 1 no-verdict no-speed none False
! grep -qiE '(inf|nan)[,}]' "$RUNS/f$N.jsonl" && js "$REC" 'True' && ok "  ... the event log and the run record have no inf or nan (valid JSON)" || { bad "  ... inf in the records"; grep -iE 'inf|nan' "$RUNS/f$N.jsonl" | head -2; }
fixture; start
search overclock "0 speed 100\n25 speed 1e309\n" --to 100
expect "an overclock step whose speed is 1e309: no verdict (no-speed) - never the fastest step that ends the next one" 1 no-verdict no-speed none False
fixture; start
search overclock "0 speed 100\n25 speed 99999999999\n" --to 100
expect "an overclock step whose speed is 99999999999 GFLOPS (above 10^8): no speed, no verdict" 1 no-verdict no-speed none False
fixture; start
search efficiency "290 speed 100 290\n275 speed 99 272\n260 capmin 255\n"
expect "SRS's GPU service refuses a row (a limit): the table is not whole - NO suggestion (before: one from the rows so far)" 1 limit refused none False
grep -q "SRS's GPU service refused a row (a limit), so not every row ran" "$TMP/out.$N" && ok "  ... it says why" || { bad "  ... limit text"; show; }

echo "== never more power: a card whose limit is ABOVE factory (374 W of factory 304 W)"
fixture 0 374; start
nice -n 19 "$SRS" burner search efficiency --plan >"$TMP/p.out" 2>&1
grep -q "values (6): 304, 286, 268, 250, 232, 214 W" "$TMP/p.out" && grep -q "no value above 304 W (the lower of the limit now, 374 W, and the factory" "$TMP/p.out" && ok "the plan starts at the FACTORY limit 304 W, not at the card's 374 W" || { bad "plan above factory"; cat "$TMP/p.out"; }
grep -q "NOTE: The card's limit now (374 W) is above its factory limit (304 W): the table starts at 304 W and the share of full speed is measured against 304 W, not 374 W. At the end SRS's GPU service puts 374 W back - your start value, above factory, not a suggestion" "$TMP/p.out" \
    && ok "  ... and it says plainly what that means: the speed share is against 304 W, and the 374 W is put back at the end (not a suggestion)" || { bad "  ... the 374 W line in the plan"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search efficiency --plan --start 330 >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--start 330 W (above factory, below the card's limit): REFUSED" || { bad "start above factory"; cat "$TMP/p.out"; }
search efficiency "304 speed 100 300\n286 speed 99 280\n268 speed 97 255\n250 speed 93 236\n232 speed 88 220\n214 speed 80 205\n"
expect "the table from 304 W down: suggested 250 W, checked" 0 completed "" 250 True
eff_only 304 374
js "$REC" 'd["card_at_start"]["power_limit_w"] == 374 and d["card_returned"] is True' && ok "  ... the card is back on the 374 W it had (the service's own return), and the record says returned" || { bad "  ... return to 374 W"; cat "$REC"; }
grep -q "Note: The card's limit now (374 W) is above its factory limit" "$TMP/out.$N" && js "$REC" '"measured against 304 W, not 374 W" in d["summary"] and "puts 374 W back" in d["summary"]' && grep -q "puts 374 W back" "$RUNS/f$N.jsonl" \
    && ok "  ... the start message and the result summary (record and search_end event) say it too" || { bad "  ... 374 W at run time"; cat "$REC"; }
grep -q "0.394 GFLOPS per watt at 250 W (93.0 GFLOPS, 236 W drawn) against 0.333 at 304 W (100.0 GFLOPS, 300 W drawn): 93 % of the speed" "$TMP/out.$N" && js "$REC" '"300 W drawn): 93 % of the speed" in d["summary"]' \
    && ok "  ... the efficiency numbers are whole in the text and the record (were cut at 100 characters)" || { bad "  ... efficiency numbers cut"; grep "Result:" "$TMP/out.$N"; }
echo "== triple check: an overclock search on a card whose power limit is above factory is confirmed back too"
fixture 0 374; start
search overclock "" --to 50
expect "an overclock search on a card at 374 W (factory 304 W): the card CONFIRMED back on its start values" 1 completed "" none False
js "$REC" 'd["card_returned"] is True and d["card_at_end"]["power_limit_w"] in (371, 372, 373, 374)' && ok "  ... returned (the record says so), the card on its 374 W (or one percent step lower)" || { bad "  ... overclock at 374 W: not returned"; cat "$REC"; }
echo "== triple check: a card without a voltage-offset line can be confirmed back"
fixture; sed -i '/VDDGFX/d;/^0mV$/d' "$D0/pp_od_clk_voltage"; start
search efficiency "$EFF"
if js "$REC" 'd["card_at_start"]["voltage_offset_mv"] is None' 2>/dev/null; then
    expect "an efficiency search on a card with no voltage offset: suggested 245 W and the card CONFIRMED back (before: never)" 0 completed "" 245 True
    js "$REC" 'd["card_returned"] is True' && [ ! -e "$ST/burner-step-0000-03-00.0.json" ] && [ ! -e "$ST/burner-crash-efficiency-0000-03-00.0.json" ] && ok "  ... returned, no marker and no note left" || { bad "  ... not returned"; cat "$REC"; }
else
    grep -q "not started" "$TMP/err.$N" && ok "(a card without a voltage-offset line does not pass the service's gates here: nothing to confirm - $(head -1 "$TMP/err.$N" | cut -c1-120))" || { bad "no-vo card"; show; }
fi

echo "== the ways an efficiency search ends without a suggestion"
fixture; start
search efficiency "290 speed 100 290\n275 speed 99 272\n260 exit 11\n"
expect "a row fails (wrong results at 260 W): the search ends, and suggests NOTHING" 1 failure compute-errors none False
grep -q "not stable as it is set now" "$TMP/out.$N" && [ "$(cap)" = 290 ] && ok "  ... it says the power limit is not the cause; the card is back on 290 W" || { bad "  ... failing row text"; show; }
eff_only 290 290
fixture; start
search efficiency "290 speed 100 290\n275 nowatts\n"
expect "a row without a power draw: no verdict (work per watt cannot be worked out)" 1 no-verdict no-power none False
fixture; start
search efficiency "290 speed 100 290\n275 nospeed\n"
expect "a row without a speed: no verdict" 1 no-verdict no-speed none False
fixture; start
bgsearch efficiency "290 speed 100 290\n275 speed 99 272\n260 hang\n"
for i in $(seq 1 100); do grep -q '^260 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
expect "Stop in the middle of the table: no suggestion" 1 no-verdict stopped none False
js "$REC" 'd["partial_suggestion"] is None and d["card_returned"] is True' && [ "$(cap)" = 290 ] && ok "  ... no partial suggestion either (a table that is not whole says nothing); the card back on 290 W" || { bad "  ... after Stop"; cat "$REC"; }
fixture; start
rm -f "$H0/power1_average"
nice -n 19 "$SRS" burner search efficiency --yes $Q </dev/null >"$TMP/np.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "reports no power draw" "$TMP/np.out" && [ -z "$(writes)" ] && ok "a card that reports no power draw: the search does not start (exit 2, nothing written)" || { bad "no power draw: exit $rc"; cat "$TMP/np.out"; }
fixture 0 214; start
nice -n 19 "$SRS" burner search efficiency --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "no lower power limit to compare" "$TMP/p.out" && ok "a card already near its lowest power limit: nothing to search" || { bad "lowest"; cat "$TMP/p.out"; }

echo "== an efficiency result as a profile: only the power limit, never above factory"
fixture; start
search efficiency "$EFF"
cp "$RES" "$TMP/reseff.json"; cp "$RES" "$RESULTS/eff245.json"
P profile import-result eff245 --name "eff 245" --yes >"$TMP/e1" 2>&1; rc=$?
[ $rc = 0 ] && js "$XDG_CONFIG_HOME/srs/gpu-profiles/eff-245.json" 'd["values"] == {"power_limit_w": 245} and d["checked"] is True and "work per watt" in d["checked_by"]' && ok "import-result: the profile sets ONLY the power limit 245 W (checked)" || { bad "import of 245 W: exit $rc"; cat "$TMP/e1"; }
P profile apply "eff 245" --yes </dev/null >"$TMP/e2" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(cap)" = 245 ] && ok "  ... applying it needs no typed number (it lowers the power limit): 245 W" || { bad "  ... apply: exit $rc"; tail -5 "$TMP/e2"; }
P restore stock --yes >/dev/null 2>&1
edit() { python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); exec(sys.argv[3]); json.dump(d, open(sys.argv[2],"w"))' "$TMP/reseff.json" "$RESULTS/$1.json" "$2"; }
edit eff-high 'd["values"]={"power_limit_w":330}'
P profile import-result eff-high --yes >"$TMP/e3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "never suggests more power\|SRS never" "$TMP/e3" && ok "a result edited to 330 W (above factory): NOT imported" || { bad "330 W imported: exit $rc"; cat "$TMP/e3"; }
edit eff-nolower 'd["values"]={"power_limit_w":290}'
P profile import-result eff-nolower --yes >"$TMP/e4" 2>&1; [ $? = 2 ] && ok "a result that does not lower the limit the card had: not imported" || { bad "290 W imported"; cat "$TMP/e4"; }
edit eff-lie 'd["values"]={"power_limit_w":330}; d["factory_power_w"]=360; d["start_power_w"]=374'
P profile import-result eff-lie --yes >"$TMP/e5" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "above the card's factory limit (304 W)" "$TMP/e5" && ok "a result that lies about the factory limit: the CARD's own factory limit (304 W) decides - not imported" || { bad "a lying record imported: exit $rc"; cat "$TMP/e5"; }
edit eff-nofac 'del d["factory_power_w"]'
P profile import-result eff-nofac --yes >"$TMP/e6" 2>&1; [ $? = 2 ] && ok "a result without the factory limit: not imported" || { bad "no factory imported"; cat "$TMP/e6"; }
edit eff-other 'd["card"]["pci"]="0000:0c:00.0"'
P profile import-result eff-other --yes >"$TMP/e7" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "cannot read the factory power limit" "$TMP/e7" && ok "a power-limit result for a card that is not in this PC: not imported (SRS cannot check it against the card)" || { bad "other card imported: exit $rc"; cat "$TMP/e7"; }
edit eff-kind 'd["kind"]="undervolt"'
P profile import-result eff-kind --yes >"$TMP/e8" 2>&1; [ $? = 2 ] && ok "an undervolt result that names a power limit: not imported" || { bad "kind mismatch imported"; cat "$TMP/e8"; }

echo "== one search at a time, also across the searches"
fixture; start
bgsearch efficiency "290 speed 100 290\n275 hang\n"
for i in $(seq 1 100); do grep -q '^275 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
nice -n 19 "$SRS" burner search overclock --yes $Q --to 50 </dev/null >"$TMP/two.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -qi "another search\|search is running" "$TMP/two.out" && ok "an overclock search while an efficiency search runs: refused (exit 2)" || { bad "two searches: exit $rc"; cat "$TMP/two.out"; }
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
[ "$(cap)" = 290 ] && ok "  ... after Stop the card is back on 290 W" || bad "  ... the card reads $(cap) W"

echo "== triple check: burner history - the range in each search's unit, to its last planned row, in a column as wide as its longest"
mv "$TMP/crash-records-aside"/*.json "$RUNS"/ 2>/dev/null   # (the set-aside records back: the history lists every search)
nice -n 19 "$SRS" burner history >"$TMP/h.out" 2>&1
grep -qE '\+450 \.\. \+600 MHz' "$TMP/h.out" && grep -qE '290 \.\. 215 W' "$TMP/h.out" && ! grep -qE '290 \.\. 212 W' "$TMP/h.out" && grep -qE '\-10 \.\. -30 mV' "$TMP/h.out" \
    && ok "the ranges: +450 .. +600 MHz, 290 .. 215 W (the last row, not the plan's stop 212), -10 .. -30 mV" || { bad "history ranges"; head -12 "$TMP/h.out"; }
python3 -I - "$TMP/h.out" <<'PYEOF' && ok "  ... every row's Result starts in the Result column" || bad "  ... the columns are not aligned: $(head -4 "$TMP/h.out")"
import sys
lines = [l.rstrip("\n") for l in open(sys.argv[1]) if l.strip()]
col = lines[0].index("Result")
rows = [l for l in lines[1:] if not l.startswith("Run records")]
sys.exit(0 if rows and all(len(l) > col and l[col - 2:col] == "  " and l[col] != " " for l in rows) else 1)
PYEOF

echo "== nothing real was touched"
cat "$LOG" >>"$TMP/all-writes.log"
! grep -q BLOCKED "$TMP/all-writes.log" && ok "no write to a real /sys, /proc/sys or /dev path was attempted" || { bad "BLOCKED writes"; grep BLOCKED "$TMP/all-writes.log" | head -3; }
[ ! -e /run/srs-burnerd.sock ] || ok "(a real service socket exists on this PC; it was not used: SRS_BURNERD_SOCKET points at the test's)"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "burner-find-test: all ok" || echo "burner-find-test: FAILED"
exit $fail
