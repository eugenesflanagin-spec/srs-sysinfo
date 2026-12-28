#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2034,SC2086
# tests/burner-safe-return-test.sh - SRS 3.1.0: a search never puts back start values that crashed the card. The owner's
# hands-on test (2026-12-01, RX 9070 XT, the real journal): a stress test at -150 mV ended in a GPU reset, and the search
# put its start values (-150 mV, +400 MHz) back; the next undervolt search began from -150 mV, went -150, -160, -170 (a
# GPU reset), suggested -140 mV and checked it - and at its end put -150 mV back again: the card crashed a third time.
# Here the same sequence on a made-up card, against srs-burnerd's TEST build:
#   A. an earlier undervolt search finds and checks -100 mV (the last value SRS checked on this card);
#   B. the card set to -150 mV by hand (Try a setting's command line: always allowed), then the plan's stress test at
#      -150 mV ends in a GPU reset: -150 mV is NOT put back, -100 mV is (the last checked value), and it is said why;
#   C. the card set to -150 mV by hand again; a search from -150 mV warns before its first step that -150 mV crashed the
#      card, goes -150, -160, -170 (a GPU reset), suggests -140 mV and checks it: at its end -140 mV is put back (the value
#      it just checked), not -150 mV; the core clock offset (+400 MHz) stays as it was;
#   D. with no checked value known, a stress test at -150 mV that crashes ends in factory settings, not -150 mV;
#   E. a start value that never crashed the card is put back as before.
# 3.1.1 (review F2 of 3.1.0): the safe return changes the memory clock only when the search changed it (B, C, G).
#   I. (3.1.1, review F3) a crash at an offset of 0 (factory) blames no offset.
#
#   tests/burner-safe-return-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-find-test.sh: a made-up /sys, /proc and /run in a scratch folder, FAKE-SYSFS.SO preloaded (a
# write-open of a real /sys, /proc/sys or /dev path is refused and logged as BLOCKED, and the test fails on it); the
# "GPU reset" is the scripted step test's exit code 14 (it loads NOTHING); never the real GPU or the real srs-burnerd.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsr.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsr.XXXXXX) || exit 2; }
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
# (since 4.2.1 every commit stages the card's other OverDrive values again as they are, burner_plan.h: such a line may be there,
# but never with another value) true = no memory clock but the card's own 1375 MHz was written
mclk_same() { ! writes | tr '|' '\n' | grep '^m ' | grep -qvx 'm 1 1375'; }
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
# the made-up card: VO mV, SCLK MHz, 1375 MHz, 304 W (212 .. 374); SRS's floor moved to -500 mV (the owner's limits file)
fixture() {   # fixture VO SCLK
    rm -rf "${R:?}"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n%sMhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n%smV\n' "$2" "$1" >"$D0/pp_od_clk_voltage"
    printf '304000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '33000000\n' >"$H0/power1_average"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
    : >|"$KMSG"
    printf 'voltage_floor_mv = -500\n' >| "$LIM"
}
noblock() { ! grep -q BLOCKED "$LOG" && ok "  ... no real file touched" || bad "  ... BLOCKED write: $(grep BLOCKED "$LOG" | head -2)"; }
SRSB() { nice -n 19 "$SRS" burner "$@" </dev/null; }
byhand() {   # byhand MV: the card set by hand, as Try a setting does (always allowed within SRS's limits)
    SRSB apply --voltage-offset "$1" --yes --confirm "voltage=$1" >"$TMP/h.out" 2>&1 && [ "$(vo)" = "$1mV" ] && ok "  (by hand: the card set to $1 mV - Try a setting stays free to set it)" || { bad "by hand $1: $(vo)"; cat "$TMP/h.out"; }
}
PLANRUN=undervolt-plan-20261201-121612-w1

fixture 0 400
start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && [ "$SRS_TEST_STEP_CMD" = "$HERE/fake-step.sh" ] && ok "made-up card (0 mV, +400 MHz, floor -500 mV), test socket, scripted step test, throw-away HOME" || { bad "seams"; exit 1; }

echo "== A. an earlier search checks -100 mV (the last value SRS checked on this card)"
search undervolt "-130 exit 11\n" --to -130 --confirm to=-130
expect "0 to -130 mV, wrong results at -130: suggested -100 mV, checked" 0 failure compute-errors -100 True
[ "$(vo)" = "0mV" ] && ok "  ... and the card back on its start values (0 mV): nothing crashed it" || bad "  ... the card is on $(vo)"

echo "== B. the plan's stress test at -150 mV ends in a GPU reset: -150 mV is NOT put back"
byhand -150
: >"$LOG"
search undervolt "-150 exit 14\n" --run-id "$PLANRUN" --start -150 --to -150 --confirm to=-150
REC=$RUNS/$PLANRUN.json
js "$REC" 'd["failure"] == "kernel-reset" and d["first_fail"] == -150' && ok "the stress test at -150 mV failed with a GPU reset (as the owner's at 12:17)" || { bad "B: not a reset"; [ -f "$REC" ] && cat "$REC"; show; }
[ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "400Mhz" ] && ok "  ... the card ends on -100 mV (the last value SRS checked), +400 MHz as it was - NOT on -150 mV" || bad "  ... the card is on $(vo) / $(sclk) (3.1.0-0.1 put -150 mV back)"
grep -q "The start values were NOT put back: -150 mV crashed the card in this run (GPU reset in the kernel log). So SRS put back -100 mV, the last value SRS checked on this card (run f1" "$TMP/out.$N" \
    && ok "  ... and it says so plainly: what crashed, what was put back and where that value comes from" || { bad "  ... the words"; show; }
js "$REC" 'd["card_returned"] is True and "NOT put back: -150 mV crashed the card" in d["summary"]' && ok "  ... the run record: returned (to the safe values), the reason in its summary" || { bad "  ... run record"; cat "$REC"; }
# 3.1.1 (review F2 of 3.1.0): the safe return wrote the start memory clock again ("m 1 1375") though the search never changed it
mclk_same && ok "  ... the memory clock was not changed: only the card's own 1375 MHz staged again with the commit" || bad "  ... another memory clock written: $(writes)"
noblock

echo "== C. a search that begins on -150 mV: warned first; at its end -140 mV (its own checked value), not -150 mV"
byhand -150
SRSB search undervolt --plan --start -150 --to -170 --confirm to=-170 >"$TMP/p.out" 2>&1
grep -q "CAUTION: the card is on a value that crashed it: -150 mV crashed the card at [0-9][0-9]:[0-9][0-9] (GPU reset in the kernel log; run $PLANRUN). Set a safe value first" "$TMP/p.out" \
    && ok "the plan warns before the first step: the card is on -150 mV, which crashed it (with the time and the run)" || { bad "C: no warning in the plan"; cat "$TMP/p.out"; }
: >"$LOG"
search undervolt "-170 exit 14\n" --start -150 --to -170 --confirm to=-170
expect "-150, -160 pass, -170 a GPU reset: suggested -140 mV, checked" 0 failure kernel-reset -140 True
grep -q "CAUTION: the card is on a value that crashed it" "$TMP/out.$N" && ok "  ... the search says it at its start too" || { bad "  ... no warning at the start"; show; }
[ "$(vo)" = "-140mV" ] && [ "$(sclk)" = "400Mhz" ] && ok "  ... the card ends on -140 mV (the value the search just checked), +400 MHz as it was - NOT on -150 mV" || bad "  ... the card is on $(vo) / $(sclk) (3.1.0-0.1 put -150 mV back)"
grep -q "The start values were NOT put back: -150 mV crashed the card at [0-9:]* (GPU reset in the kernel log; run $PLANRUN). So SRS put back -140 mV, the value this search just checked" "$TMP/out.$N" \
    && ok "  ... said plainly: -150 mV crashed the card at that time, so -140 mV, the value the search just checked" || { bad "  ... the words"; show; }
[ "$(grep -v $'\tforeign' "$LOG" | cut -f2 | grep '^vo ' | tail -1)" = "vo -140" ] && ok "  ... the last voltage written is -140 mV (never -150 mV after the crash)" || bad "  ... vo writes: $(grep -v $'\tforeign' "$LOG" | cut -f2 | grep '^vo ' | paste -sd' ')"
mclk_same && ok "  ... the memory clock was not changed: only the card's own 1375 MHz staged again with the commit" || bad "  ... another memory clock written: $(writes)"
noblock

grep -q '"event":"search_end".*"safe_return":true,"safe_text":"The start values were NOT put back' "$RUNS/f$N.jsonl" \
    && ok "  ... the search_end event carries it in its own fields (safe_return, safe_text): the window shows it, never \"back as it was\"" || bad "  ... search_end event: $(grep search_end "$RUNS/f$N.jsonl" | cut -c1-300)"

echo "== C2. SRS's GPU service does not take the value chosen instead (the administrator moved the floor to -90 mV meanwhile): factory settings"
byhand -150
# (the step writes voltage_floor_mv = -90 into the service's limits file and fails with wrong results: -150 mV crashed
# it in this run; the last checked value, -100 mV, is now below the floor, so the service refuses it)
search undervolt "-150 floorfail -90\n" --run-id undervolt-plan-20261201-122000-w1 --start -150 --to -150 --confirm to=-150
[ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] && ok "the chosen -100 mV was refused (below the moved floor): the card ends on factory settings, not on -150 mV" || { bad "C2: the card is on $(vo) / $(sclk)"; show; }
grep -q "SRS's GPU service did not take the values chosen instead (below-floor" "$TMP/out.$N" && grep -q "so SRS put the card to its factory settings" "$TMP/out.$N" \
    && ok "  ... and it says so: the chosen values refused (below-floor), so factory settings" || { bad "  ... the words"; show; }
printf 'voltage_floor_mv = -500\n' >| "$LIM"
noblock

echo "== C3. a checked value counts only with the other values it was checked with (here +400 MHz; the card now has +0 MHz)"
byhand -150
search undervolt "-150 exit 14\n" --run-id undervolt-plan-20261201-122200-w1 --start -150 --to -150 --confirm to=-150
[ "$(vo)" = "0mV" ] && grep -q "SRS knows no checked value to use instead" "$TMP/out.$N" \
    && ok "the checked -100 mV and -140 mV were checked with +400 MHz, not +0 MHz: not used - factory settings instead" || { bad "C3: the card is on $(vo)"; show; }
noblock

echo "== D. no checked value known: the stress test that crashes ends in factory settings"
find "$RESULTS" -maxdepth 1 -name '*.json' -delete
byhand -150
search undervolt "-150 exit 14\n" --run-id undervolt-plan-20261201-122500-w1 --start -150 --to -150 --confirm to=-150
[ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] && ok "the card ends on factory settings (0 mV, 0 MHz) - NOT on -150 mV" || bad "the card is on $(vo) / $(sclk)"
grep -q "SRS knows no checked value to use instead, so it put the card to its factory settings" "$TMP/out.$N" && ok "  ... and it says why" || { bad "  ... the words"; show; }
noblock

echo "== E. a start value that never crashed the card is put back as before"
fixture -60 0; start
search undervolt "-80 exit 14\n" --start -60 --to -90 --confirm to=-90
[ "$(vo)" = "-60mV" ] && ! grep -q "NOT put back" "$TMP/out.$N" && ok "a search from -60 mV that crashes at -80 mV: the card back on -60 mV (its start), nothing else said" || { bad "E: $(vo)"; show; }

echo "== F. an offset of 0 (factory) that crashed the card: nothing safer - put back as it is, never \"+0 mV crashed ... factory settings\""
# (gate run 4 of 3.1.0: a crash AT 0 mV was said as "+0 mV crashed the card ... so it put the card to its factory settings" -
# the same value - and its record blocked a later VRAM search's own return)
fixture 0 0; start
search undervolt "0 exit 14\n" --start 0 --to -30
[ "$(vo)" = "0mV" ] && ! grep -q "NOT put back" "$TMP/out.$N" && ! grep -q "+0 mV" "$TMP/out.$N" && ! grep -q "CAUTION" "$TMP/out.$N" \
    && ok "a GPU reset at 0 mV, the start: the card back on 0 mV, nothing \"NOT put back\", no \"+0 mV\"" || { bad "F: $(vo)"; show; }
SRSB search undervolt --plan --start 0 --to -30 >"$TMP/p.out" 2>&1
! grep -q "CAUTION" "$TMP/p.out" && ok "  ... and the next plan from 0 mV does not ask to set a safer value first (there is none)" || { bad "  ... CAUTION for 0 mV"; cat "$TMP/p.out"; }
noblock

echo "== G. a VRAM search that begins on a voltage offset that crashed the card: that offset goes to 0, the memory clock back as it was"
# (its session only raises the memory clock, so SRS's GPU service refuses "back to factory settings" there - before, the
# return then fell back loudly to the crashed start values)
fixture 0 0; start
byhand -150
search undervolt "-150 exit 14\n" --run-id undervolt-plan-20261201-123000-w1 --start -150 --to -150 --confirm to=-150
byhand -150
: >"$LOG"
# (no checked value known: the earlier sections' results are put aside. 3.1.1: before, a crash at 0 mV in F made every
# checked undervolt "as deep as" it, which hid them; a crash at an offset of 0 now blames nothing - review F3)
mv "$RESULTS" "$RESULTS.aside"
search vram "1375 bw 600\n1400 bw 612\n1425 bw 625\n1450 bw 610\n"
rm -rf "$RESULTS"; mv "$RESULTS.aside" "$RESULTS"
grep -q "CAUTION: the card is on a value that crashed it: -150 mV" "$TMP/out.$N" && ok "the VRAM search warns first: the card is on -150 mV, which crashed it" || { bad "G: no warning"; show; }
[ "$(vo)" = "0mV" ] && grep -q "The start values were NOT put back: -150 mV crashed the card" "$TMP/out.$N" && ! grep -q "START VALUES back after all" "$TMP/out.$N" \
    && ok "  ... at its end -150 mV is NOT put back: 0 mV (factory) instead, said plainly - not the loud fall-back to the start values" || { bad "  ... the card is on $(vo)"; show; }
mc=$(sed -n '/^OD_MCLK:/{n;n;p}' "$(od)" | sed 's/^1: //')
[ "$mc" = "1375MHz" ] && ! grep -v $'\tforeign' "$LOG" | cut -f2 | grep -qx 'r' && ok "  ... the memory clock back on 1375 MHz as it was, no \"back to factory settings\" sent" || bad "  ... memory clock $mc, writes $(writes)"
writes | tr '|' '\n' | grep -qx 'm 1 1375' && ok "  ... the memory clock the search raised is written back (m 1 1375): the safe return still returns it (3.1.1)" || bad "  ... no memory clock written back: $(writes)"
noblock

echo "== H. the value chosen instead IS the start value: nothing replaced, nothing said, no extra writes"
# (gate run 4: an overclock search from +450 MHz that ends at the cap suggests +450 MHz and checks it; an older run had
# crashed the card at +50 MHz. The "safer" value was the start itself - the first version wrote every start value again)
fixture 0 450; start
printf '{"format":"srs-burner-run","format_version":1,"run":"overclock-20261201-120000-w1","kind":"overclock","started":"2026-12-01T12:00:00-0500","card":{"pci":"0000:03:00.0"},"plan":{"start":0,"stop":50,"values":[0,25,50]},"first_fail":50,"failure":"kernel-reset","ending":"failure","summary":"made up for the test"}\n' >| "$RUNS/overclock-20261201-120000-w1.json"
: >"$LOG"
search overclock "450 speed 100\n475 speed 101\n500 speed 102\n" --to 500
[ "$(sclk)" = "450Mhz" ] && [ "$(vo)" = "0mV" ] && ! grep -q "NOT put back" "$TMP/out.$N" && [ "$(swrites)" = "450 475 500 450" ] && ! writes | tr '|' '\n' | grep '^vo ' | grep -qvx 'vo 0' \
    && ok "a search from +450 MHz (an older crash at +50 MHz) that checks +450 MHz: the card stays on +450 MHz, nothing \"NOT put back\", no voltage but its own 0 mV, clock writes 450 475 500 450" \
    || { bad "H: $(sclk) / $(vo), writes $(writes)"; show; }
rm -f "$RUNS/overclock-20261201-120000-w1.json"
noblock

echo "== I. a crash at an offset of 0 (factory) blames no offset (3.1.1, review F3 of 3.1.0)"
# (an overclock search's first step is +0 MHz; when that step crashed the card, every positive core clock offset counted as
# "as high as +0 MHz" for 24 h: a card on +400 MHz got the CAUTION, and a safe return would not put +400 MHz back)
fixture 0 400; start
printf '{"format":"srs-burner-run","format_version":1,"run":"overclock-20261201-130000-w1","kind":"overclock","started":"2026-12-01T13:00:00-0500","card":{"pci":"0000:03:00.0"},"plan":{"start":0,"stop":50,"values":[0,25,50]},"first_fail":0,"failure":"kernel-reset","ending":"failure","summary":"made up for the test"}\n' >| "$RUNS/overclock-20261201-130000-w1.json"
SRSB search undervolt --plan --start -10 --to -20 >"$TMP/p0.out" 2>&1
! grep -q "CAUTION" "$TMP/p0.out" && ok "a card on +400 MHz after a crash at +0 MHz: no CAUTION - the factory offset blames nothing" || { bad "I: $(grep CAUTION "$TMP/p0.out")"; }
rm -f "$RUNS/overclock-20261201-130000-w1.json"
noblock

echo
[ $fail = 0 ] && echo "burner-safe-return-test: ALL OK" || echo "burner-safe-return-test: FAILED"
exit $fail
