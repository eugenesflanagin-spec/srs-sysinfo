#!/usr/bin/env bash
# shellcheck disable=SC2015,SC2034,SC2086
# tests/burner-vram-test.sh - SRS Burner's "Find best VRAM speed" (SRS 3.0): whole searches by the axis runner
# (sysreport-search burner search vram) against srs-burnerd's TEST build on a made-up card, with a scripted step test
# (tests/fake-step.sh) that reports the bandwidths the test asks for. Only the highest memory clock is ever written (never
# the power limit, the voltage or the core clock); a step with NO wrong values but a FALLING bandwidth is a FAILURE, and
# so is a plateau; wrong values read back from video memory, a rise of the memory error counters, GPU resets, Stop and a
# killed runner; the suggestion is one step below the best and never the start; results become profiles that carry only
# the memory clock.
#
#   tests/burner-vram-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-search-test.sh. The service is its TEST build on a made-up /sys, /proc and /run in a scratch
# folder, with FAKE-SYSFS.SO preloaded (a made-up amdgpu that records every write; a write-open of a REAL /sys,
# /proc/sys or /dev path is refused and logged as BLOCKED, and the test fails on it). The runner reads the card from
# the made-up /sys, talks only to the test socket and reads the kernel log only from a made-up file. The scripted step
# test loads NOTHING: no GPU and no CPU load of any kind. Throw-away HOME and XDG folders. Runs as the normal user;
# helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsv.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsv.XXXXXX) || exit 2; }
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
. "$HERE/private-runtime.sh" "$TMP"   # (3.0 phase 9 triple check: and a check that the real /run/user/UID/srs is not touched)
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
fixture() {   # fixture [MCLK] [RAS] [MEMT]   the card at 0 mV, 0 MHz, MCLK MHz (default 1375; range 97 .. MCLK_HI, default 1500), 290 W of 212 .. 374 (factory 304);
              # RAS = "ce N": the card has memory error counters (ras/umc_err_count) with N corrected errors; MEMT = "mem C": the
              # card reports its memory temperature (temp3, label mem) - also under /sys/bus/pci/devices, where GPU Burnin looks
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: %sMHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       %sMhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' "${1:-1375}" "${MCLK_HI:-1500}" >"$D0/pp_od_clk_voltage"
    printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '33000000\n' >"$H0/power1_average"
    if [ -n "${2:-}" ]; then mkdir -p "$D0/ras"; printf 'ue: 0\nce: %s\nde: 0\n' "${2#ce }" >"$D0/ras/umc_err_count"; fi
    if [ -n "${3:-}" ]; then
        printf '%s000\n' "${3#mem }" >"$H0/temp3_input"; printf 'mem\n' >"$H0/temp3_label"
        mkdir -p "$R/sys/bus/pci/devices"; ln -s ../../../class/drm/card0/device "$R/sys/bus/pci/devices/0000:03:00.0"
    fi
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
    : >|"$KMSG"
    rm -f "$LIM"
}
od() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; echo "$f"; }
mclk() { sed -n '/^OD_MCLK:/{n;n;p}' "$(od)" | sed 's/^1: //'; }
sclk() { sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$(od)"; }
vo() { sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$(od)"; }
cap() { echo $(( $(cat "$H0/power1_cap") / 1000000 )); }
writes() { grep -v $'\tforeign' "$LOG" | cut -f2 | paste -sd'|'; }
# the highest memory clocks written, in order: "1400 1425 ..."
mwrites() { grep -v $'\tforeign' "$LOG" | cut -f2 | grep '^m 1 ' | cut -d' ' -f3 | paste -sd' '; }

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
# the VRAM search's hard rule, from the made-up driver's own record of every write: only the highest memory clock and
# commits - never the power limit, never another voltage or core clock (4.2.1: every commit stages the card's other lines
# again at the values they show - here the made-up card's 0 mV and 0 MHz - so the card keeps them on older kernels)
vram_only() {
    if ! grep -q 'power1_cap' "$LOG" && ! writes | tr '|' '\n' | grep -qvE '^(m 1 [0-9]+|c|vo 0|s 0)$'; then ok "  ... only the memory clock was changed: no power limit, the voltage (0 mV) and core clock (0 MHz) only staged again ($(writes | tr '|' '\n' | grep -c '^m 1 ') values)"
    else bad "  ... something else was written: $(writes)"; fi
    [ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] && [ "$(cap)" = 290 ] && ok "  ... the voltage offset (0 mV), the core clock offset (0 MHz) and the power limit (290 W) are as before" || bad "  ... vo $(vo), sclk $(sclk), power $(cap)"
}

fixture
start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && [ "$SRS_TEST_STEP_CMD" = "$HERE/fake-step.sh" ] && ok "made-up card, test socket, scripted step test, throw-away HOME" || { bad "seams"; exit 1; }

echo "== Find best VRAM speed: the plan and its refusals"
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (6): 1375, 1400, 1425, 1450, 1475, 1500 MHz" "$TMP/p.out" && grep -q "VRAM pattern load" "$TMP/p.out" && grep -q "stops rising" "$TMP/p.out" \
    && grep -q "never the power limit, the" "$TMP/p.out" && grep -q "starts at the value the card has now (1375 MHz)" "$TMP/p.out" && grep -q "memory error counters: this card's driver offers none" "$TMP/p.out" \
    && grep -q "one step (25 MHz) below the step with the best bandwidth" "$TMP/p.out" && grep -q "Nothing was changed" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--plan: from the present 1375 MHz up to the driver's highest 1500 MHz in 25 MHz steps; what it changes and how it judges; nothing written" || { bad "vram --plan: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --to 1600 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "driver's highest memory clock" "$TMP/p.out" && ok "--to above the driver's highest (1600 MHz): refused" || { bad "plan above the driver"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --start 1475 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "above the memory clock the card has now (1375 MHz)" "$TMP/p.out" && ok "--start 1475 (above the card's present 1375 MHz): refused - the first step is never a jump" || { bad "start 1475"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --start 1400 --yes $Q >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "above the memory clock" "$TMP/p.out" && [ -z "$(writes)" ] && ok "  ... a search started with --start 1400: refused, nothing written" || { bad "start 1400 search"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --step 5 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "at least 14 MHz" "$TMP/p.out" && ok "--step 5 (0.36 % of 1375 MHz, inside the probe's noise): refused, naming the smallest step that can show a rise" || { bad "step 5"; cat "$TMP/p.out"; }
grep -q "memory temperature: the card reports none" "$TMP/p0.out" 2>/dev/null || nice -n 19 "$SRS" burner search vram --plan >"$TMP/p0.out" 2>&1
grep -q "memory temperature: the card reports none" "$TMP/p0.out" && grep -q "faster means: more than 0.5 %" "$TMP/p0.out" && ok "--plan says the card reports no memory temperature, and what faster means (more than 0.5 %)" || { bad "plan: memory temperature / faster"; cat "$TMP/p0.out"; }
fixture 1475; start
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "fewer than 3 values" "$TMP/p.out" && ok "a card already at 1475 MHz: 1475 .. 1500 are fewer than three values, refused (no suggestion could come of it)" || { bad "card at 1475"; cat "$TMP/p.out"; }
fixture 1375 "" "mem 70"; start
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1; grep -q "memory temperature: the card reports one; GPU Burnin stops a step at the temperature limit on it too" "$TMP/p.out" && ok "a card that reports its memory temperature: the plan says the limit watches it too" || { bad "plan with memory temperature"; cat "$TMP/p.out"; }
fixture; start
nice -n 19 "$SRS" burner search vram --plan --start 90 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "lowest memory clock" "$TMP/p.out" && ok "--start 90: below the card's lowest memory clock, refused" || { bad "start 90"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --margin 25 --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "no --margin" "$TMP/p.out" && ok "--margin: refused (the suggestion is one step below the best)" || { bad "--margin taken"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --backend hip --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "Vulkan back end only" "$TMP/p.out" && ok "--backend hip: refused (the VRAM pattern load is Vulkan only)" || { bad "--backend hip taken"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --confirm to=1500 --yes >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "no typed number" "$TMP/p.out" && [ -z "$(writes)" ] && ok "--confirm: not taken (no typed number in this search), nothing written" || { bad "--confirm taken"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --drop 5 --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "--drop is not a VRAM option" || bad "--drop taken"
nice -n 19 "$SRS" burner search memory --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "vram, continue" "$TMP/p.out" && ! grep -q "comes later" "$TMP/p.out" && ok "an unknown search word lists vram among the searches" || { bad "unknown search"; cat "$TMP/p.out"; }

echo "== a card above 2500 MHz (the made-up card at 2518 MHz, as an RX 9070 XT reports): the default step is the smallest that can show a rise"
MCLK_HI=2800 fixture 2518; start
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (10): 2518, 2548, 2578, 2608, 2638, 2668, 2698, 2728, 2758, 2788 MHz" "$TMP/p.out" && grep -q "one step (30 MHz) below the step with the best bandwidth" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--plan at 2518 MHz: 30 MHz steps (25 MHz would be 0.99 % of the start, too small to show a rise), nothing written" || { bad "plan at 2518: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --step 25 >"$TMP/p.out" 2>&1; [ $? = 2 ] && grep -q "at least 26 MHz" "$TMP/p.out" && ok "  ... --step 25 typed: refused, naming the smallest step (26 MHz)" || { bad "step 25 at 2518"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --step 26 --to 2622 >"$TMP/p.out" 2>&1; [ $? = 0 ] && grep -q "values (5): 2518, 2544, 2570, 2596, 2622 MHz" "$TMP/p.out" && ok "  ... --step 26 typed: taken (--step keeps working)" || { bad "step 26 at 2518"; cat "$TMP/p.out"; }
search vram "" --to 2638
expect "a whole search from 2518 MHz with the default step: 2518 .. 2638 MHz, every step faster, suggested 2608 MHz, checked" 0 completed "" 2608 True
[ "$(mwrites)" = "2548 2578 2608 2638 2608 2518" ] && ok "  ... (2518 measured as the card was, nothing written) 2548, 2578, 2608, 2638, the suggestion, then the session's return (2518)" || bad "  ... memory clock writes: $(mwrites)"
if ! grep -q 'power1_cap' "$LOG" && ! writes | tr '|' '\n' | grep -qvE '^(m 1 [0-9]+|c|vo 0|s 0)$'; then ok "  ... only the memory clock was written"; else bad "  ... something else was written: $(writes)"; fi
js "$REC" 'd["plan"]["step"] == 30 and d["plan"]["values"] == [2518,2548,2578,2608,2638]' && js "$RES" 'd["values"] == {"mclk_max_mhz": 2608} and d["checked_by"]["step"] == 30 and d["start_mclk_mhz"] == 2518 and d["best_mhz"] == 2638' \
    && ok "  ... the records: step 30 MHz; the result 2608 MHz, one step below the best (2638)" || { bad "  ... records at 2518"; cat "$REC" | head -c 600; }
nice -n 19 "$SRS" burner profile import-result "f$N" --name "vram 2608" --yes >"$TMP/i2518" 2>&1; rc=$?
[ $rc = 0 ] && js "$XDG_CONFIG_HOME/srs/gpu-profiles/vram-2608.json" 'd["values"] == {"mclk_max_mhz": 2608} and d["checked"] is True and "one step (30 MHz) below the best bandwidth" in d["checked_by"]' \
    && ok "  ... the result imports as a profile of only 2608 MHz, checked (the one-step-below-the-best rule with a 30 MHz step)" || { bad "  ... import at 2518: exit $rc"; cat "$TMP/i2518"; }

echo "== 3.1.0 (the owner's hands-on test, 2026-12-01): this card's own tables - the search only goes UP from the memory clock the card has now"
# The owner's RX 9070 XT read after the hang: OD_MCLK "0: 500Mhz" / "1: 1375MHz", OD_RANGE MCLK 97 .. 1500 MHz, and
# pp_dpm_mclk's top state 1258 MHz. 3.0.99 took a start of 1259 MHz from the window, so its FIRST write LOWERED the memory
# clock (m 1 1259) and the PC froze. Never a start or a write below 1375 MHz; with a 50 MHz step the first write is 1425.
owner_card() {
    fixture 1375
    sed -i 's/^0: 97Mhz$/0: 500Mhz/' "$D0/pp_od_clk_voltage"
    printf '0: 96Mhz \n1: 456Mhz *\n2: 772Mhz \n3: 875Mhz \n4: 1124Mhz \n5: 1258Mhz \n' >"$D0/pp_dpm_mclk"
}
below() { mwrites | tr ' ' '\n' | awk 'NF && $1 < 1375' | paste -sd' '; }   # memory clocks written below the card's 1375 MHz
owner_card; start
nice -n 19 "$SRS" burner search vram --plan --step 50 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "values (3): 1375, 1425, 1475 MHz" "$TMP/p.out" && grep -q "starts at the value the card has now (1375 MHz)" "$TMP/p.out" && [ -z "$(writes)" ] \
    && grep -q "from 1375 MHz up to 1475 MHz: only up, never below 1375 MHz" "$TMP/p.out" && grep -q "the first change is one step up, to 1425 MHz" "$TMP/p.out" \
    && grep -q "CAUTION: changing the VRAM speed can freeze the whole PC on some cards" "$TMP/p.out" && grep -q "save your work first" "$TMP/p.out" \
    && ok "--plan --step 50 on this card: 1375 (the card as it is), 1425, 1475 MHz - from the card's 1375 MHz up (1500 is less than a whole step above 1475)" || { bad "owner card --plan --step 50: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --start 1259 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "below the memory clock the card has now (1375 MHz)" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--start 1259 (the start of the run that froze the PC): refused - the search never starts below the card's 1375 MHz" || { bad "owner card --start 1259: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --start 1259 --yes $Q >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && [ -z "$(writes)" ] && ok "  ... a search started with --start 1259: refused, nothing written (3.0.99 wrote m 1 1259 here)" || { bad "owner card search --start 1259: exit $rc, writes: $(writes)"; cat "$TMP/p.out"; }
search vram "1375 bw 600\n1425 bw 650\n1475 bw 700\n" --step 50
expect "a whole search with a 50 MHz step: every step faster, suggested 1425 MHz (one step below 1475), checked" 0 completed "" 1425 True
[ "$(mwrites | cut -d' ' -f1)" = 1425 ] && ok "  ... the FIRST memory clock written is 1425 MHz, above the card's 1375 MHz (the step at 1375 measures the card as it is, nothing written)" || bad "  ... first memory clock written: '$(mwrites | cut -d' ' -f1)' (all: $(mwrites))"
[ -z "$(below)" ] && ok "  ... no memory clock below 1375 MHz was ever written" || bad "  ... written below 1375 MHz: $(below) (all: $(mwrites))"
[ "$(mwrites)" = "1425 1475 1425 1375" ] && ok "  ... 1425, 1475, the suggestion, then the session's return to 1375" || bad "  ... memory clock writes: $(mwrites)"
vram_only
[ "$(mclk)" = "1375MHz" ] && ok "  ... the card reads 1375 MHz again" || bad "  ... the card reads $(mclk)"
# the second line: srs-burnerd itself refuses a memory clock below the start in a session begun "memory clock up only"
# (the search's own sessions are), and writes nothing; a higher one passes; the return puts the start back
owner_card; start
IDS='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
rm -f "$TMP/hold.out"
python3 -I "$HERE/burnerd-client.py" hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDS,\"memory_clock_up_only\":true}" \
    "{\"method\":\"gpu_apply_settings\",$IDS,\"mclk_max_mhz\":1259,\"session\":\"@TOKEN@\"}" \
    "{\"method\":\"gpu_apply_memory_clock\",$IDS,\"mclk_max_mhz\":1350,\"session\":\"@TOKEN@\"}" \
    "{\"method\":\"gpu_reset_defaults\",$IDS,\"session\":\"@TOKEN@\"}" \
    "{\"method\":\"gpu_apply_settings\",$IDS,\"mclk_max_mhz\":1425,\"session\":\"@TOKEN@\"}" \
    "{\"method\":\"tuning_session_end\",\"session\":\"@TOKEN@\",\"restore\":\"start\"}" &
HPID=$!
for i in $(seq 1 100); do [ "$(cat "$TMP/hold.out" 2>/dev/null | wc -l)" -ge 6 ] && break; sleep 0.1; done
kill -9 "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
sed -n 1p "$TMP/hold.out" >"$TMP/h1.json"; sed -n 2p "$TMP/hold.out" >"$TMP/h2.json"; sed -n 3p "$TMP/hold.out" >"$TMP/h3.json"
sed -n 4p "$TMP/hold.out" >"$TMP/h4.json"; sed -n 5p "$TMP/hold.out" >"$TMP/h5.json"; sed -n 6p "$TMP/hold.out" >"$TMP/h6.json"
js "$TMP/h1.json" 'd["ok"] is True and d["result"]["memory_clock_up_only"] is True' && ok "srs-burnerd: a session begun \"memory clock up only\" (as a VRAM search begins its own)" || { bad "session begin up-only"; cat "$TMP/hold.out"; }
js "$TMP/h2.json" 'd["ok"] is False and d["code"] == "below-start" and "1375 MHz" in d["error"]' && js "$TMP/h3.json" 'd["ok"] is False and d["code"] == "below-start"' \
    && ok "  ... 1259 MHz (gpu_apply_settings) and 1350 MHz (gpu_apply_memory_clock), below the session's start 1375 MHz: refused (below-start)" || { bad "  ... below-start refusals"; cat "$TMP/hold.out"; }
js "$TMP/h4.json" 'd["ok"] is False and d["code"] == "below-start"' && ok "  ... going back to factory settings (which can lower the memory clock): refused in that session too" || { bad "  ... reset in an up-only session"; cat "$TMP/h4.json"; }
js "$TMP/h5.json" 'd["ok"] is True' && js "$TMP/h6.json" 'd["ok"] is True' && ok "  ... 1425 MHz passes; the session's end puts the start back" || { bad "  ... 1425 / end"; cat "$TMP/hold.out"; }
waitfree || bad "  ... the session did not end"   # (the end may put the start back after the service's quiet wait)
[ -z "$(below)" ] && [ "$(mwrites)" = "1425 1375" ] && ok "  ... the made-up driver's record: 1425, then 1375 - nothing below the start ever reached the card" || bad "  ... memory clock writes: $(mwrites) | all: $(writes)"
fixture; start

echo "== every step faster than the one before: the suggestion is one step below the best (the last), checked"
search vram ""
expect "1375 .. 1500 MHz, the bandwidth rising at every step: suggested 1475 MHz, checked" 0 completed "" 1475 True
[ "$(mwrites)" = "1400 1425 1450 1475 1500 1475 1375" ] && ok "  ... the first step (1375) measured the card as it was, nothing written; every other value went through SRS's GPU service in order, then the suggestion, then the session's return (1375)" || bad "  ... memory clock writes: $(mwrites)"
vram_only
grep -q -- "--load vram" "$TMP/step.log" && [ "$(grep -c -- '--load vram' "$TMP/step.log")" = "$(wc -l < "$TMP/step.log")" ] && ok "  ... every step and every final-check load ran GPU Burnin's VRAM pattern load (--load vram)" || { bad "  ... step arguments"; cat "$TMP/step.log"; }
head -1 "$TMP/step.log" | grep -qv -- "--probe-reps" && [ "$(grep -c -- '--probe-reps 64' "$TMP/step.log")" = "$(( $(wc -l < "$TMP/step.log") - 1 ))" ] \
    && ok "  ... the first step works its probe out; every later one gets --probe-reps 64 (the same probe in every step)" || { bad "  ... --probe-reps"; cat "$TMP/step.log"; }
js "$RES" 'd["kind"] == "vram" and d["values"] == {"mclk_max_mhz": 1475} and d["checked"] is True and d["start_mclk_mhz"] == 1375 and d["best_mhz"] == 1500 and "mclk_max_mhz" not in d["other_values_during_search"] and d["other_values_during_search"]["power_limit_w"] == 290 and d["other_values_during_search"]["voltage_offset_mv"] == 0 and d["other_values_during_search"]["sclk_offset_mhz"] == 0 and d["checked_by"]["unit"] == "MHz" and d["checked_by"]["margin"] == 25 and len(d["bandwidth"]) == 6 and d["bandwidth"][0] == {"mhz": 1375, "gbs": 687.5, "verdict": "pass"}' \
    && ok "  ... the result record: only the memory clock, checked, its start, the best step and the bandwidth curve" || { bad "  ... result record"; cat "$RES"; }
js "$REC" 'd["kind"] == "vram" and d["plan"]["values"] == [1375,1400,1425,1450,1475,1500] and d["last_good"] == 1500 and d["card_returned"] is True and d["plan"]["load"] == "vram" and d["steps"][1]["bandwidth_gbs"] == 700.5 and d["steps"][1]["probe_mb"] == 256 and d["steps"][1]["probe_reps"] == 64 and d["plan"]["min_gain_percent"] == 0.5 and d["plan"]["memory_temperature"] is False and d["card_at_end"]["mclk_max_mhz"] == 1375' \
    && ok "  ... the run record: the plan, the bandwidths, the card back on 1375 MHz" || { bad "  ... run record"; cat "$REC"; }
grep -q "bandwidth 750.5 GB/s" "$TMP/out.$N" && grep -q "Memory clock   Bandwidth (GB/s)" "$TMP/out.$N" && grep -qE "1475 MHz .* <- suggested" "$TMP/out.$N" && grep -qE "1500 MHz .* <- best bandwidth" "$TMP/out.$N" \
    && ok "  ... the text shows each step's bandwidth, and the curve with the best step and the suggestion" || { bad "  ... the text"; show; }
grep -q '"event":"step_result".*"bandwidth_gbs":712.5' "$RUNS/f$N.jsonl" && grep -q '"event":"sample".*"bandwidth_gbs"' "$RUNS/f$N.jsonl" && ok "  ... the event log carries the bandwidth of each step and sample (for the window's curve)" || bad "  ... events without bandwidth"
[ ! -e "$ST/burner-step-0000-03-00.0.json" ] && ok "  ... no marker is left" || bad "  ... marker left"
[ "$(mclk)" = "1375MHz" ] && ok "  ... the card reads 1375 MHz again" || bad "  ... the card reads $(mclk)"

echo "== NO ERRORS BUT FALLING BANDWIDTH: judged a FAILURE (the memory re-sends what arrived wrong)"
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 bw 625\n1450 bw 610\n"
expect "1450 MHz: 0 wrong values, but 610 GB/s after 625: a FAILURE (bandwidth-fell); suggested 1400 MHz (one step below the best, 1425), checked" 0 failure bandwidth-fell 1400 True
js "$REC" 'd["last_good"] == 1425 and d["first_fail"] == 1450 and d["steps"][3]["verdict"] == "fail" and d["steps"][3]["errors"] == 0 and "625.0" in d["steps"][3]["detail"] and "610.0" in d["steps"][3]["detail"] and "no wrong values" in d["steps"][3]["detail"]' \
    && ok "  ... the step is recorded as FAILED for its bandwidth with no wrong values, with both numbers" || { bad "  ... the falling step"; cat "$REC"; }
[ "$(mwrites)" = "1400 1425 1450 1425 1400 1375" ] && ok "  ... no higher value was tried; stepped back to 1425, final check at 1400, back to 1375" || bad "  ... memory clock writes: $(mwrites)"
vram_only
grep -q "the bandwidth fell" "$TMP/out.$N" && ok "  ... the text says the bandwidth fell" || { bad "  ... text"; show; }
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 bw 625\n1450 bw 625\n"
expect "a plateau (625 GB/s again at 1450): a failure too (bandwidth-flat: it stopped rising); suggested 1400 MHz" 0 failure bandwidth-flat 1400 True
fixture; start
search vram "1375 bw 600\n1400 bw 650\n1425 bw 640\n1450 bw 700\n"
expect "it falls at 1425 and would rise again at 1450: the search ends at the first fall (1450 is never tried); suggested 1375? no - one step below 1400 is the start: nothing" 1 failure bandwidth-fell none False
! mwrites | tr ' ' '\n' | grep -qx 1450 && ok "  ... 1450 MHz was never sent" || bad "  ... memory clock writes: $(mwrites)"
js "$REC" '"not above the start" in d["summary"]' && ok "  ... the summary says why: one step below the best is not above the start" || { bad "  ... summary"; cat "$REC"; }

echo "== 3.0 phase 9 triple check: a rise inside the noise is not faster (recipe 1)"
fixture; start
search vram "1375 bw 600\n1400 bw 600.3\n1425 bw 600.5\n"
expect "600.3 GB/s after 600 at 1400 MHz (+0.05 %): bandwidth-flat, nothing suggested (one step below 1375 is not above the start)" 1 failure bandwidth-flat none False
[ "$(mwrites)" = "1400 1375" ] && ok "  ... 1425 MHz was never sent; back to 1375" || bad "  ... memory clock writes: $(mwrites)"
js "$REC" '"+0.05 %" in d["steps"][1]["detail"] and "+0.50 %" in d["steps"][1]["detail"]' && ok "  ... the step says the rise (+0.05 %) and the rise needed (+0.50 %)" || { bad "  ... detail"; cat "$REC"; }
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 bw 614\n"
expect "+2.0 % then +0.33 % (614 after 612): flat at 1425, suggested 1375? no - one step below 1400 is the start: nothing" 1 failure bandwidth-flat none False
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 bw 625\n1450 bw 626\n"
expect "+0.16 % at 1450 MHz: flat, suggested 1400 MHz (one step below the best, 1425), checked" 0 failure bandwidth-flat 1400 True

echo "== 3.0 phase 9 triple check: the probe is the same in every step"
fixture; start
search vram "1400 reps 32\n"
expect "a probe of 32 copies per run at 1400 MHz after 64 at 1375: no verdict (probe-changed)" 1 no-verdict probe-changed none False
js "$REC" '"runs of 32" in d["steps"][1]["detail"]' && ok "  ... the step says the probe was not the same" || { bad "  ... detail"; cat "$REC"; }

echo "== 3.0 phase 9 triple check: every part read back, or no verdict (recipe 3)"
fixture; start
search vram "1425 incomplete\n"
expect "the load ended too short to read every part back at 1425 MHz (exit 13, end incomplete): no verdict (vram-incomplete), not a failure" 1 no-verdict vram-incomplete none False
fixture; start
search vram "1425 nopasses\n"
expect "a 'pass' with 9 of 22 parts checked and no closing check: no verdict (vram-incomplete)" 1 no-verdict vram-incomplete none False
js "$REC" '"9 parts checked of 22" in d["steps"][2]["detail"]' && ok "  ... the step says how much was read back" || { bad "  ... detail"; cat "$REC"; }

echo "== 3.0 phase 9 triple check: the memory error counters across the whole search (recipe 2)"
fixture 1375 "ce 0"; start
search vram "1425 rasgone\n"
expect "the counters' file removed during the step at 1425 MHz: no verdict (memory-counters-unclear)" 1 no-verdict memory-counters-unclear none False
fixture 1375 "ce 0"; start
search vram "1425 rasjunk\n"
expect "the counters turned to garbage: no verdict (memory-counters-unclear)" 1 no-verdict memory-counters-unclear none False
fixture 1375 "ce 5"; start
search vram "1425 rasdown 2\n"
expect "the counters went down (5 -> 2): no verdict (memory-counters-unclear)" 1 no-verdict memory-counters-unclear none False
js "$REC" '"went down" in d["steps"][2]["detail"]' && ok "  ... said: they went down" || { bad "  ... detail"; cat "$REC"; }
fixture; start
search vram "1425 rasset 43\n"
expect "counters that appear in the middle of the search (43 corrected errors at 1425 MHz): no verdict (what came before is not known)" 1 no-verdict memory-counters-unclear none False
fixture; start
mkdir -p "$D0/ras"; printf 'Query currently inaccessible\n' >"$D0/ras/umc_err_count"
search vram "1400 rasset 43\n"
expect "'Query currently inaccessible' at the start, then 43 errors readable: no verdict (memory-counters-unclear)" 1 no-verdict memory-counters-unclear none False
fixture 1375 "ce 0"; start
search vram "1400 rasinacc\n"
expect "readable at the start, then 'Query currently inaccessible': no verdict" 1 no-verdict memory-counters-unclear none False

echo "== the memory error counters are the VRAM search's alone (an overclock search on a card that has them)"
fixture 1375 "ce 0"; start
search overclock "" --to 100 --margin 25
expect "an overclock search on a card with readable memory error counters: completes (the counters are not its signal), suggested +75 MHz" 0 completed "" 75 True
: >"$LOG"   # (its writes are the core clock's: not this test's VRAM rule)

echo "== 3.0 phase 9 triple check: a value another program staged is not committed as 'checked with' (L1)"
fixture; start
search vram "1400 stagevo -50\n"
expect "a voltage offset of -50 mV staged by another program during the step at 1400 MHz: no verdict (session-unconfirmed)" 1 no-verdict session-unconfirmed none False
js "$REC" '"voltage offset read -50 mV" in d["steps"][1]["detail"] and "another program" in d["steps"][1]["detail"]' && ok "  ... the step says the voltage offset read -50 mV, not the 0 mV of the start" || { bad "  ... detail"; cat "$REC"; }
[ ! -e "$RES" ] && [ "$(vo)" = "0mV" ] && [ "$(mclk)" = "1375MHz" ] && ok "  ... no result record (nothing checked with -50 mV); the card back on 0 mV and 1375 MHz" || bad "  ... result $( [ -e "$RES" ] && echo kept), vo $(vo), mclk $(mclk)"
! mwrites | tr ' ' '\n' | grep -qx 1425 && ok "  ... 1425 MHz was never sent (no commit carried the staged value)" || bad "  ... memory clock writes: $(mwrites)"
[ "$(grep -v $'\tforeign' "$LOG" | cut -f2 | grep '^vo ' | sort -u)" = "vo 0" ] && ok "  ... every voltage line written was the start value (vo 0: staged again with each commit, 4.2.1, and the session's return); never the other program's -50 mV" || bad "  ... voltage lines: $(writes)"
: >"$LOG"   # (that return is the one voltage line of this test: the check at the end looks at the VRAM searches' own writes)

echo "== the other ways a VRAM step ends"
fixture; start
search vram "1450 exit 11\n"
expect "wrong values read back at 1450 MHz (exit 11): a failure (vram-errors), suggested 1400 MHz" 0 failure vram-errors 1400 True
js "$REC" '"wrong values read back from video memory" in d["steps"][3]["detail"]' && ok "  ... said as wrong values read back from video memory" || { bad "  ... detail"; cat "$REC"; }
vram_only
fixture; start
search vram "1450 errors0\n"
expect "3 wrong values with exit 0: still a failure (vram-errors)" 0 failure vram-errors 1400 True
fixture 1375 "ce 0"; start
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1
grep -q "memory error counters: read before and after every step" "$TMP/p.out" && ok "a card with memory error counters: the plan says they are read before and after every step" || { bad "ras plan"; cat "$TMP/p.out"; }
search vram "1450 ras 2\n"
expect "the memory error counters rose by 2 at 1450 MHz (faster, no wrong values): a failure (memory-errors), suggested 1400 MHz" 0 failure memory-errors 1400 True
fixture 1375 "ce 5"; start
search vram "" --to 1450
expect "counters that do not rise (5 corrected errors from before the search): no failure" 0 completed "" 1425 True
fixture; start
mkdir -p "$D0/ras"; printf 'Query currently inaccessible\n' >"$D0/ras/umc_err_count"
search vram "" --to 1450
expect "counters the driver cannot give now (Query currently inaccessible): not judged by them" 0 completed "" 1425 True
fixture; start
search vram "1400 nobw\n"
expect "a step that passes without a bandwidth: no verdict (no-bandwidth), nothing suggested" 1 no-verdict no-bandwidth none False
fixture; start
search vram "1375 bw 600 256\n1400 bw 650 128\n"
expect "a probe of another size at 1400 MHz: no verdict (probe-changed)" 1 no-verdict probe-changed none False
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 mclkdrift 500\n"
expect "a slower step whose memory clock was put back behind the search's back: NO verdict (session-unconfirmed), not a bandwidth failure" 1 no-verdict session-unconfirmed none False
js "$REC" '"read 1375 MHz after the step" in d["steps"][2]["detail"]' && ok "  ... the step says the card read 1375 MHz, not the tested 1425" || { bad "  ... mclkdrift detail"; cat "$REC"; }
fixture; start
search vram "1375 bw 600\n1400 bw 612\n1425 bw 625\n1450 bw 640\n1475 exit 15\n"
expect "the temperature limit at 1475 MHz: no verdict, no full suggestion" 1 no-verdict temperature-limit none False
js "$REC" 'd["partial_suggestion"] == 1425' && ok "  ... a partial suggestion (1425 MHz: one step below the best so far), labelled, not checked" || { bad "  ... partial"; cat "$REC"; }
fixture; start
search vram "1450 svcreset\n"
expect "a GPU reset at 1450 MHz seen by SRS's GPU service: a failure, suggested 1400 MHz" 0 failure service-reset 1400 True
vram_only
fixture; start
search vram "1450 kmsg\n"
expect "a ring timeout in the kernel log at 1450 MHz: a failure (kernel-reset)" 0 failure kernel-reset 1400 True
fixture; start
search vram "1425 svcother\n" --to 1450
expect "a GPU reset of ANOTHER card: no verdict for this one (other-card-reset)" 1 no-verdict other-card-reset none False
fixture 1450; start
search vram ""
expect "a card already at 1450 MHz: the search starts there (1450, 1475, 1500), suggested 1475" 0 completed "" 1475 True
[ "$(mwrites)" = "1475 1500 1475 1450" ] && [ "$(mclk)" = "1450MHz" ] && ok "  ... (1450 measured as the card was, nothing written) and ends there (1450 MHz)" || bad "  ... memory clock writes: $(mwrites), card $(mclk)"
# 3.1.0 (the safe return): 1450 MHz crashed the card in an earlier case of this test (a GPU reset, a ring timeout), yet
# the memory clock is put back as it was - the search never lowers it (a factory reset would) and writes nothing else;
# the warning before the first step names it and says so (the first safe-return code, 035fe5d .. 87e777d, put the
# suggestion 1475 MHz back - higher than the crashed start - and wrote vo 0 / s 0)
grep -q "CAUTION: the card is on a value that crashed it: 1450 MHz" "$TMP/out.$N" && grep -q "At the end SRS puts this memory clock back as it was" "$TMP/out.$N" && ! grep -q "NOT put back" "$TMP/out.$N" \
    && ok "  ... 1450 MHz crashed the card earlier: warned first, and put back as it was (the memory clock is never lowered by the return)" || { bad "  ... the safe-return words for a memory clock"; grep -E "CAUTION|put back" "$TMP/out.$N" | sed 's/^/        /'; }
! grep -v $'\tforeign' "$LOG" | cut -f2 | grep -E '^(vo|s) ' | grep -qvxE 'vo 0|s 0' && ok "  ... and no other voltage or core clock was written at its end (only 0 mV / 0 MHz staged again, 4.2.1)" || bad "  ... a voltage or core clock line: $(grep -v $'\tforeign' "$LOG" | cut -f2 | grep -E '^(vo|s) ' | head -3)"
fixture; start
# 3.1.0 (the owner's hands-on test): 3.0 took a start below the card's memory clock and sent it as its first step - the
# change that froze the owner's PC. Now refused before anything is written
nice -n 19 "$SRS" burner search vram --start 1300 --to 1400 --step 50 --yes $Q >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "below the memory clock the card has now (1375 MHz)" "$TMP/p.out" && [ -z "$(writes)" ] \
    && ok "--start 1300 (below the card's present 1375 MHz): refused, nothing written - the search never lowers the memory clock" || { bad "--start 1300: exit $rc, writes $(writes)"; cat "$TMP/p.out"; }

echo "== 3.0 phase 9 triple check: the card gone before a step - the withdrawn step is not the best any more (safety L7)"
fixture; start
SRS_TEST_GONE_BEFORE=1475 search vram ""
js "$REC" 'd["ending"] == "failure" and d["failure"] == "card-gone" and d["last_good"] == 1425 and d["first_fail"] == 1450 and d["suggestion"] == 1400' \
    && ok "1375 .. 1450 passed, the card gone before 1475: 1450 is withdrawn, the last good value is 1425, suggested 1400 MHz" || { bad "card gone: exit $RC"; cat "$REC"; show; }
js "$REC" '"1425 MHz" in d["summary"] and "1450 MHz" not in d["summary"]' && ok "  ... the summary names the best bandwidth at 1425 MHz, not the withdrawn 1450" || { bad "  ... summary"; python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["summary"])' "$REC"; }
if [ -f "$RES" ]; then
    js "$RES" 'd["best_mhz"] == 1425 and d["values"] == {"mclk_max_mhz": 1400}' && ok "  ... the result record: best_mhz 1425, the value 1400 (one step below it)" || { bad "  ... result record"; cat "$RES"; }
    nice -n 19 "$SRS" burner profile import-result "f$N" --name "vram gone" --yes >"$TMP/ig" 2>&1; rc=$?
    [ $rc = 0 ] && ok "  ... and it can be imported (the importer's one-step-below-the-best rule holds)" || { bad "  ... import after card gone: exit $rc"; cat "$TMP/ig"; }
else bad "  ... no result record for the 1400 MHz suggestion"; fi
! grep -q BLOCKED "$LOG" && ok "  ... no real file touched" || bad "  ... BLOCKED write: $(grep BLOCKED "$LOG" | head -2)"

echo "== 3.0 phase 9 triple check: the hand-run cases as tests (recipe 9)"
fixture; start
sed -i '/^MCLK:/d' "$D0/pp_od_clk_voltage"
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1; [ $? = 2 ] && [ -z "$(writes)" ] && ok "a driver without the memory clock's range (no MCLK in OD_RANGE): refused, nothing written" || { bad "no MCLK range: $(cat "$TMP/p.out")"; }
fixture; start
sed -i '/^OD_MCLK:/,/^1:/d' "$D0/pp_od_clk_voltage"
nice -n 19 "$SRS" burner search vram --yes $Q >"$TMP/p.out" 2>&1; [ $? = 2 ] && [ -z "$(writes)" ] && ok "a driver without OD_MCLK: the search is refused, nothing written" || { bad "no OD_MCLK: $(cat "$TMP/p.out")"; }
fixture; start
printf 'suspended\n' >"$D0/power/runtime_status"
nice -n 19 "$SRS" burner search vram --yes $Q >"$TMP/p.out" 2>&1; [ $? = 2 ] && [ -z "$(writes)" ] && ok "a card asleep before the search: refused, nothing written" || { bad "asleep: $(cat "$TMP/p.out")"; }
fixture; start
bgsearch vram "1450 hang\n" --seconds 1
for i in $(seq 1 200); do grep -q '^1450 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
expect "Stop at 1450 MHz after 1375 .. 1425 passed: no verdict, no full suggestion" 1 no-verdict stopped none False
js "$REC" 'd["partial_suggestion"] == 1400 and d["card_returned"] is True' && [ "$(mclk)" = "1375MHz" ] && ok "  ... a partial suggestion of 1400 MHz (one step below the best so far), labelled, not checked; the card back on 1375 MHz" || { bad "  ... partial after Stop: card $(mclk)"; cat "$REC"; }

echo "== Stop, and a killed search"
fixture; start
bgsearch vram "1425 hang\n" --seconds 1
for i in $(seq 1 150); do grep -q '^1425 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
expect "Stop during the step at 1425 MHz: no verdict" 1 no-verdict stopped none False
js "$REC" 'd["partial_suggestion"] is None and d["card_returned"] is True' && [ "$(mclk)" = "1375MHz" ] && [ ! -e "$ST/burner-step-0000-03-00.0.json" ] \
    && ok "  ... no partial suggestion (one step below 1400 is the start), the card back on 1375 MHz, no marker left" || { bad "  ... after Stop: card $(mclk)"; cat "$REC"; }
fixture; start
bgsearch vram "1425 hang\n" --seconds 1
for i in $(seq 1 150); do grep -q '^1425 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
sleep 0.3
kill -9 "$RPID" 2>/dev/null; wait "$RPID" 2>/dev/null; RPID=
[ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"
js "$ST/burner-step-0000-03-00.0.json" 'd["axis"] == "vram" and d["value"] == 1425' && ok "the search killed during the step at 1425 MHz: its marker (vram, 1425 MHz) stays on disk" || bad "marker after the kill: $(cat "$ST/burner-step-0000-03-00.0.json" 2>&1)"
waitfree && [ "$(mclk)" = "1375MHz" ] && ok "  ... SRS's GPU service put the card back on 1375 MHz by itself" || bad "  ... the card reads $(mclk)"
nice -n 19 "$SRS" burner search vram --plan >"$TMP/p.out" 2>&1
grep -q "step at 1425 MHz never finished" "$TMP/p.out" && grep -q "stops one step below it" "$TMP/p.out" && grep -q "Forget that step first" "$TMP/p.out" && ok "  ... the next VRAM search would stop BELOW 1425 MHz - only two values: refused until the step is forgotten" || { bad "  ... plan after the kill"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search vram --plan --start 1325 >"$TMP/p.out" 2>&1; rc=$?
# 3.1.0: a lower start no longer works around the note (3.0 planned 1325 .. 1400 MHz here): the search only goes up from the card's 1375 MHz
[ $rc = 2 ] && grep -q "below the memory clock the card has now (1375 MHz)" "$TMP/p.out" && ok "  ... a lower start (1325 MHz) does not get around it: refused (3.1.0: the search never starts below the card's memory clock)" || { bad "  ... plan from 1325: exit $rc"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search undervolt --plan >"$TMP/p2.out" 2>&1
! grep -q "never finished" "$TMP/p2.out" && ok "  ... an undervolt search is not stopped by the VRAM search's step (it is that search's note)" || { bad "  ... undervolt plan"; cat "$TMP/p2.out"; }
nice -n 19 "$SRS" burner status >"$TMP/st.out" 2>&1
grep -q "Last VRAM Search" "$TMP/st.out" && grep -q "1425 MHz" "$TMP/st.out" && ok "  ... burner status names the VRAM search's unfinished step" || { bad "  ... status"; grep -i "search" "$TMP/st.out"; }
nice -n 19 "$SRS" burner search forget-crash vram --yes >"$TMP/fc.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Forgotten" "$TMP/fc.out" && [ ! -e "$ST/burner-crash-vram-0000-03-00.0.json" ] && ok "  ... forget-crash vram forgets it" || { bad "  ... forget-crash: exit $rc"; cat "$TMP/fc.out"; }

echo "== results as profiles: only the memory clock, checked with the other values"
fixture; start
search vram "" --to 1450
expect "a short search for the profile: suggested 1425 MHz" 0 completed "" 1425 True
cp "$RES" "$TMP/resv.json"
P() { nice -n 19 "$SRS" burner "$@"; }
P profile import-result "f$N" --name "vram 1425" --yes >"$TMP/i1" 2>&1; rc=$?
PF=$XDG_CONFIG_HOME/srs/gpu-profiles/vram-1425.json
[ $rc = 0 ] && js "$PF" 'd["values"] == {"mclk_max_mhz": 1425} and d["checked"] is True and "one step (25 MHz) below the best bandwidth" in d["checked_by"] and d["checked_with"]["voltage_offset_mv"] == 0 and d["checked_with"]["power_limit_w"] == 290 and d["checked_with"]["sclk_offset_mhz"] == 0 and "mclk_max_mhz" not in d["checked_with"]' \
    && ok "import-result: the profile sets ONLY the memory clock 1425 MHz (checked), checked with 0 mV, 0 MHz and 290 W" || { bad "import of 1425 MHz: exit $rc"; cat "$TMP/i1"; cat "$PF"; }
fixture; start
P profile apply "vram 1425" --yes </dev/null >"$TMP/a1" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(mclk)" = "1425MHz" ] && [ "$(mwrites)" = "1425" ] && ! grep -q 'power1_cap' "$LOG" && ok "  ... applied: only m 1 1425 was written (a memory clock within the driver's range needs no typed number)" || { bad "  ... apply: exit $rc, writes $(writes)"; tail -5 "$TMP/a1"; }
grep -q "Changing the VRAM speed can freeze the whole PC on some cards - save your work first" "$TMP/a1" \
    && ok "  ... 3.1.0: the apply's warning says first that changing the VRAM speed can freeze the whole PC (save your work first)" || { bad "  ... apply warning"; head -30 "$TMP/a1"; }
P restore stock --yes >/dev/null 2>&1
edit() { python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); exec(sys.argv[3]); json.dump(d, open(sys.argv[2],"w"))' "$TMP/resv.json" "$RESULTS/$1.json" "$2"; }
edit v-start 'd["values"]={"mclk_max_mhz":1375}'
P profile import-result v-start --yes >"$TMP/i2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "not above the memory clock its search started from" "$TMP/i2" && ok "a result edited to the start value (1375 MHz): not imported" || { bad "start value imported: exit $rc"; cat "$TMP/i2"; }
edit v-nostart 'del d["start_mclk_mhz"]'
P profile import-result v-nostart --yes >"$TMP/i3" 2>&1; [ $? = 2 ] && grep -q "not the memory clock its search started from" "$TMP/i3" && ok "a result without its start memory clock: not imported" || { bad "no start imported"; cat "$TMP/i3"; }
edit v-notbest 'd["values"]={"mclk_max_mhz":1400}'
P profile import-result v-notbest --yes >"$TMP/i6" 2>&1; [ $? = 2 ] && grep -q "not one step below the step with the best bandwidth" "$TMP/i6" && ok "a result edited to 1400 MHz (best 1450, step 25: it must be 1425): not imported" || { bad "not-best imported"; cat "$TMP/i6"; }
edit v-nobest 'del d["best_mhz"]'
P profile import-result v-nobest --yes >"$TMP/i7" 2>&1; [ $? = 2 ] && grep -q "best bandwidth" "$TMP/i7" && ok "a result without its best step: not imported" || { bad "no best_mhz imported"; cat "$TMP/i7"; }
edit v-power 'd["values"]={"power_limit_w":330}'
P profile import-result v-power --yes >"$TMP/i4" 2>&1; [ $? = 2 ] && grep -q "does not find" "$TMP/i4" && ok "a VRAM result that names a power limit: not imported (never more power through a result)" || { bad "power in a VRAM result"; cat "$TMP/i4"; }
edit v-kind 'd["kind"]="undervolt"'
P profile import-result v-kind --yes >"$TMP/i5" 2>&1; [ $? = 2 ] && ok "an undervolt result that names a memory clock: not imported" || { bad "kind mismatch imported"; cat "$TMP/i5"; }

echo "== one search at a time, also across the searches"
fixture; start
bgsearch vram "1400 hang\n"
for i in $(seq 1 100); do grep -q '^1400 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
nice -n 19 "$SRS" burner search overclock --yes $Q --to 50 </dev/null >"$TMP/two.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -qi "another search\|search is running" "$TMP/two.out" && ok "an overclock search while a VRAM search runs: refused (exit 2)" || { bad "two searches: exit $rc"; cat "$TMP/two.out"; }
nice -n 19 "$SRS" burner search stop >/dev/null 2>&1
join
[ "$(mclk)" = "1375MHz" ] && ok "  ... after Stop the card is back on 1375 MHz" || bad "  ... the card reads $(mclk)"

echo "== 3.0 phase 9 triple check: four searches killed, four notes at once, each forgotten on its own (recipe 7)"
fixture; start
killrun() {   # killrun KIND VALUE ARGS...: a search killed during its step at VALUE (its runner and step test by their PIDs)
    local kind=$1 v=$2; shift 2
    bgsearch "$kind" "$v hang\n" --seconds 1 "$@"
    for i in $(seq 1 200); do grep -q "^$v " "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
    sleep 0.3
    kill -9 "$RPID" 2>/dev/null; wait "$RPID" 2>/dev/null; RPID=
    [ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"
    waitfree || bad "  ... the service did not put the card back after the killed $kind search"
}
killrun undervolt -10
killrun overclock 25 --to 50
killrun efficiency 290
killrun vram 1400
nice -n 19 "$SRS" burner status >"$TMP/st4.out" 2>&1
grep -q "Last Search" "$TMP/st4.out" && grep -q "Last Overclock Search" "$TMP/st4.out" && grep -q "Last Efficiency Search" "$TMP/st4.out" && grep -q "Last VRAM Search" "$TMP/st4.out" \
    && ok "burner status shows the four searches' unfinished steps at once" || { bad "status with four notes"; grep -i "search" "$TMP/st4.out"; }
nice -n 19 "$SRS" burner search forget-crash vram --yes >/dev/null 2>&1
nice -n 19 "$SRS" burner status >"$TMP/st5.out" 2>&1
! grep -q "Last VRAM Search" "$TMP/st5.out" && grep -q "Last Search" "$TMP/st5.out" && grep -q "Last Overclock Search" "$TMP/st5.out" && grep -q "Last Efficiency Search" "$TMP/st5.out" \
    && ok "  ... forget-crash vram forgets only the VRAM search's note (the other three stay)" || { bad "  ... after forget-crash vram"; grep -i "search" "$TMP/st5.out"; }
for k in undervolt overclock efficiency; do nice -n 19 "$SRS" burner search forget-crash "$k" --yes >/dev/null 2>&1; done
nice -n 19 "$SRS" burner status >"$TMP/st6.out" 2>&1
! grep -q "Last Search\|Last VRAM Search\|Last Overclock Search\|Last Efficiency Search" "$TMP/st6.out" && ok "  ... and each of the others by its own word" || { bad "  ... notes left"; grep -i "search" "$TMP/st6.out"; }
! grep -q BLOCKED "$LOG" && ok "  ... the four killed searches touched no real file" || bad "  ... BLOCKED write: $(grep BLOCKED "$LOG" | head -2)"
: >"$LOG"   # (the other searches' own writes - voltage, clock, power - are not this test's VRAM rule)

echo "== burner history: the range in MHz"
nice -n 19 "$SRS" burner history >"$TMP/h.out" 2>&1
grep -qE '1375 \.\. 1500 MHz' "$TMP/h.out" && grep -qE ' vram ' "$TMP/h.out" && ok "the VRAM searches are listed with their range (1375 .. 1500 MHz)" || { bad "history"; head -8 "$TMP/h.out"; }

echo "== nothing real was touched"
cat "$LOG" >>"$TMP/all-writes.log"
! grep -q BLOCKED "$TMP/all-writes.log" && ok "no write to a real /sys, /proc/sys or /dev path was attempted" || { bad "BLOCKED writes"; grep BLOCKED "$TMP/all-writes.log" | head -3; }
! grep -v $'\tforeign' "$TMP/all-writes.log" | cut -f2 | grep -E '^(vo|s) ' | grep -qvxE 'vo 0|s 0' && ok "no voltage or core clock was changed by any VRAM search or apply in this test (4.2.1: only the start 0 mV / 0 MHz staged again with each commit)" || bad "a voltage or core clock line: $(grep -v $'\tforeign' "$TMP/all-writes.log" | cut -f2 | grep -E '^(vo|s) ' | head -3)"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "burner-vram-test: all ok" || echo "burner-vram-test: FAILED"
exit $fail
