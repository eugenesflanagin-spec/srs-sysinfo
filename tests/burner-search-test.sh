#!/usr/bin/env bash
# tests/burner-search-test.sh - SRS Burner's "Find a safe undervolt" (SRS 3.0 phase 6): whole searches by the axis
# runner (sysreport-search burner search undervolt) against srs-burnerd's TEST build on a made-up card, with a scripted
# step test (tests/fake-step.sh) that ends each step the way the test asks: every failure type gives the expected
# suggestion, the card is stepped back to the last good value and ends on its start values, every step goes through
# the service, the power limit is never written; refusals, the marker of a step that never finished, one search at a
# time, Stop, the records, the event stream. Then ONE whole chain with the REAL step test (gpu-burn) on lavapipe.
#
#   tests/burner-search-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burnerd-session-test.sh. The service is its TEST build on a made-up /sys, /proc and /run in a
# scratch folder, with FAKE-SYSFS.SO preloaded (a made-up amdgpu that records every write; a write-open of a REAL
# /sys, /proc/sys or /dev path is refused and logged as BLOCKED, and the test fails on it); its kernel device events
# come from a text file of this test. The runner reads the card from the made-up /sys (SRS_TEST_SYSFS_ROOT), talks
# only to the test socket, and reads the kernel log only from a made-up file (SRS_TEST_KMSG). The scripted step test
# loads nothing. The lavapipe chain: Vulkan sees ONLY lavapipe (Mesa's CPU renderer: VK_ICD_FILENAMES), at most 2
# threads (LP_NUM_THREADS=2), nice 19, 3 steps of 2 s, 64 x 64 matrices, and SRS_GPU_SOFTWARE_ONLY=1 refuses
# anything else; every other GPU runtime points at a file that does not exist. Throw-away HOME and XDG folders, and a private runtime folder (tests/private-runtime.sh). Runs
# as the normal user; helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; BIN=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsq.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsq.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= RPID=
# a scripted step test's process (or its helper), by its own PID - only while that PID still is one (3.0 triple check:
# a PID noted minutes ago may be another program's by now)
killstep() { grep -qa fake-step "/proc/$1/cmdline" 2>/dev/null && kill -9 "$1" 2>/dev/null; }
cleanup() {
    [ -n "$RPID" ] && kill -9 "$RPID" 2>/dev/null && wait "$RPID" 2>/dev/null
    [ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null && wait "$DPID" 2>/dev/null   # (waited for: nothing of the test outlives it)
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the JSON in FILE); the expressions are this test's own text
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict"))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME"
printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-11-25\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
RUNS=$XDG_STATE_HOME/srs/burner-runs
RESULTS=$XDG_DATA_HOME/srs/burner-results

R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon4
LOG=$TMP/writes.log
UEV=$TMP/uevents
KMSG=$TMP/kmsg
LIM=$TMP/etc/srs-burner/limits.conf
fixture() {   # fixture [VO]   the card at VO mV (default 0), +0 MHz, 1375 MHz, 290 W of 212 .. 374 (factory 304)
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n%smV\n' "${1:-0}" >"$D0/pp_od_clk_voltage"
    printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
    : >|"$KMSG"
    rm -f "$LIM"
}
card1() {   # a second graphics card (no tuning controls) at 0000:0c:00.0: the PC then has two
    local d=$R/sys/class/drm/card1/device
    mkdir -p "$d"
    printf '0x1002\n' >"$d/vendor"; printf '0x164e\n' >"$d/device"; printf '0x1002\n' >"$d/subsystem_vendor"; printf '0x0001\n' >"$d/subsystem_device"
    printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:0c:00.0\n' >"$d/uevent"
}
vo() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$f"; }
writes() { grep -v $'\tforeign' "$LOG" | cut -f2 | paste -sd'|'; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
STATE=$TMP/state
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
# the runner: the scripted step test, short waits, the made-up kernel log
export SRS_TEST_STEP_CMD=$HERE/fake-step.sh FAKE_STEP_PLAN=$TMP/plan FAKE_STEP_LOG=$TMP/step.log FAKE_STEP_PIDS=$TMP/step.pids
export FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$UEV FAKE_LIMITS=$LIM SRS_TEST_KMSG=$KMSG SRS_TEST_SEARCH_QUIET_MS=1200 SRS_TEST_SEARCH_GRACE_S=3
start() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    : >| "$UEV"
    env SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS="${SVCQ:-1200}" LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
waitfree() {   # the service has no session open any more (after a killed runner: the automatic return)
    for i in $(seq 1 150); do python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"status"}' >"$TMP/s.json" 2>/dev/null
        js "$TMP/s.json" 'd["result"]["session"] is None' && return 0; sleep 0.2; done
    return 1
}
N=0
# search PLAN-LINES ARGS...   one search (--yes, quick numbers); sets RC, REC (its run record), RES (its result record)
search() {
    local plan=$1; shift
    N=$((N + 1))
    printf '%b' "$plan" >| "$TMP/plan"
    : >| "$TMP/step.log"
    nice -n 19 "$SRS" burner search undervolt --yes --run-id "t$N" --start -30 --to -80 --seconds 1 --final-check 2 --final-load 1 --final-pause 1 "$@" \
        >"$TMP/out.$N" 2>"$TMP/err.$N"
    RC=$?
    REC=$RUNS/t$N.json RES=$RESULTS/t$N.json
}
show() { sed 's/^/        /' "$TMP/out.$N" | tail -12; sed 's/^/        /' "$TMP/err.$N" | tail -5; }
# expect WHAT RC ENDING FAILURE SUGGESTION(none|N) CHECKED(true|false) [BACK-TO]
expect() {
    local m=$1 want_rc=$2 end=$3 f=$4 sug=$5 chk=$6 back=${7:-} nocard=${8:-}
    local sx='d["suggestion"] is None' ; [ "$sug" != none ] && sx="d[\"suggestion\"] == $sug"
    if [ "$RC" = "$want_rc" ] && [ -f "$REC" ] && js "$REC" "d[\"ending\"] == \"$end\" and d[\"failure\"] == \"$f\" and $sx and d[\"checked\"] is $chk"; then ok "$m"
    else bad "$m (exit $RC)"; [ -f "$REC" ] && python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print("        ending", d["ending"], d["failure"], "suggestion", d["suggestion"], "checked", d["checked"], "|", d["summary"])' "$REC"; show; fi
    # every search: the card ends on its start values (0 mV), the power limit is never written, nothing BLOCKED
    if [ -n "$back" ]; then
        # (once on the way down, once more as the step back; 4.2.1: each with the card's other lines staged again, then "c")
        [ "$(writes | tr '|' '\n' | grep -cx "vo $back")" -ge 2 ] && writes | grep -qE "(^|\|)vo $back(\|s -?[0-9]+)?(\|m 1 [0-9]+)?\|c" && ok "  ... stepped back to the last good value ($back mV) through the service" || bad "  ... no step back to $back mV: $(writes)"
    fi
    if [ -z "$nocard" ]; then
        [ "$(vo)" = "0mV" ] && js "$REC" 'd["card_returned"] is True' && ok "  ... the card ends on its start value (0 mV), and the record says so" || bad "  ... the card reads $(vo) at the end"
    fi
    ! grep -q 'power1_cap' "$LOG" && ! grep -q BLOCKED "$LOG" && ok "  ... the power limit was never written; no real file touched" || bad "  ... power or BLOCKED write: $(grep -E 'power1_cap|BLOCKED' "$LOG" | head -2)"
}

fixture
start
echo "== guard: the test seams are set before anything runs"
[ -n "${SRS_TEST_SYSFS_ROOT:-}" ] && [ "${HOME#"$TMP"}" != "$HOME" ] && [ -S "$SOCK" ] && [ "$SRS_TEST_STEP_CMD" = "$HERE/fake-step.sh" ] && ok "made-up card, test socket, scripted step test, throw-away HOME" || { bad "seams"; exit 1; }

echo "== the plan: values, limits, nothing changed"
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -80 >"$TMP/p.out" 2>&1
grep -q "values (6): -30, -40, -50, -60, -70, -80 mV" "$TMP/p.out" && grep -q "Nothing was changed" "$TMP/p.out" && [ -z "$(writes)" ] && ok "--plan: six values from -30 to -80 mV, nothing written" || { bad "--plan"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search undervolt --plan >"$TMP/p.out" 2>&1
grep -q "values (12): 0, -10, -20, -30, -40, -50, -60, -70, -80, -90, -100, -110 mV" "$TMP/p.out" && grep -q "deepest value SRS's GPU service writes: -110 mV; suggestions never past -110 mV" "$TMP/p.out" && ok "defaults: 0 to -110 mV in 10 mV steps (the service's floor, never past the suggested floor)" || { bad "default plan"; cat "$TMP/p.out"; }

echo "== 3.1: the temperature limit up to the card's own critical temperature minus 5 C (made-up hwmon crit files)"
temps() {   # temps [CRIT [JUNCTION MEM]]   made-up edge / junction / mem sensors; with CRIT=1 critical 100 / 112 / 106 C (or as given)
    printf 'edge\n' >"$H0/temp1_label"; printf '50000\n' >"$H0/temp1_input"
    printf 'junction\n' >"$H0/temp2_label"; printf '60000\n' >"$H0/temp2_input"
    printf 'mem\n' >"$H0/temp3_label"; printf '55000\n' >"$H0/temp3_input"
    if [ "${1:-}" = 1 ]; then printf '100000\n' >"$H0/temp1_crit"; printf '%s000\n' "${2:-112}" >"$H0/temp2_crit"; printf '%s000\n' "${3:-106}" >"$H0/temp3_crit"; fi
}
tplan() { nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -80 "$@" >"$TMP/tl.out" 2>&1; TRC=$?; }
vplan() { nice -n 19 "$SRS" burner search vram --plan "$@" >"$TMP/tl.out" 2>&1; TRC=$?; }
fixture; temps 1
tplan
[ $TRC = 0 ] && grep -q "temperature limit: hotspot (junction) 95 C" "$TMP/tl.out" \
    && grep -q "the card's own critical temperature: hotspot (junction) 112 C, so the limit can be set up to 107 C (above 100 C with --accept-high-limit)" "$TMP/tl.out" \
    && ! grep -q "memory temperature limit" "$TMP/tl.out" && ok "--plan: the default 95 C, the card's critical 112 C, up to 107 C; no memory line at 95 C" || { bad "default plan with crit"; cat "$TMP/tl.out"; }
tplan --limit 105
[ $TRC = 2 ] && grep -q "needs --accept-high-limit" "$TMP/tl.out" && ok "--limit 105 without --accept-high-limit: refused (exit 2)" || { bad "105 without accept: rc $TRC"; cat "$TMP/tl.out"; }
tplan --limit 105 --accept-high-limit
[ $TRC = 0 ] && grep -q "temperature limit: hotspot (junction) 105 C" "$TMP/tl.out" && ! grep -q "memory temperature limit" "$TMP/tl.out" \
    && ok "--limit 105 --accept-high-limit: taken; no memory line (GPU Burnin watches the memory only in the VRAM search)" || { bad "105 accepted"; cat "$TMP/tl.out"; }
vplan --limit 105 --accept-high-limit
[ $TRC = 0 ] && grep -q "memory temperature limit: 101 C - the memory's own critical temperature is 106 C, so its limit is 5 C below that, lower than the 105 C set for the hotspot (junction)" "$TMP/tl.out" \
    && ok "the VRAM search at 105 C: the memory capped at 101 C and the plan says so" || { bad "vram 105"; cat "$TMP/tl.out"; }
tplan --limit 108 --accept-high-limit
[ $TRC = 2 ] && grep -q "too high for this card: its own critical temperature is 112 C, so SRS allows at most 107 C" "$TMP/tl.out" && ok "--limit 108: refused, past the critical point minus 5 C" || { bad "108: rc $TRC"; cat "$TMP/tl.out"; }
tplan --limit 111 --accept-high-limit
[ $TRC = 2 ] && ok "--limit 111: refused (GPU Burnin's own highest is 110)" || bad "111: rc $TRC"
fixture; temps 1 103 103
tplan
grep -q "the card's own critical temperature: hotspot (junction) 103 C, less than 5 C above 100 C, so the limit stays at most 100 C" "$TMP/tl.out" \
    && ok "a critical 103 C: at most 100 C, said so" || { bad "crit 103"; cat "$TMP/tl.out"; }
tplan --limit 101 --accept-high-limit
[ $TRC = 2 ] && grep -q "SRS allows at most 100 C" "$TMP/tl.out" && ok "  ... and 101 C is refused" || { bad "crit 103, 101: rc $TRC"; cat "$TMP/tl.out"; }
fixture; temps 1 112 103
vplan --limit 105 --accept-high-limit
[ $TRC = 0 ] && grep -q "memory temperature limit: 100 C - the memory's own critical temperature is 103 C, less than 5 C above 100 C, so its limit stays at 100 C" "$TMP/tl.out" \
    && ok "a memory critical at 103 C: its limit stays at 100 C, said so" || { bad "mem crit 103"; cat "$TMP/tl.out"; }
fixture; temps
tplan --limit 101 --accept-high-limit
[ $TRC = 2 ] && grep -q "reports no critical temperature, so SRS allows at most 100 C" "$TMP/tl.out" && ok "no crit files: at most 100 C" || { bad "no crit: rc $TRC"; cat "$TMP/tl.out"; }
tplan --limit 100
[ $TRC = 0 ] && ! grep -q "critical temperature" "$TMP/tl.out" && ok "no crit files: 100 C is taken, no critical-temperature line" || { bad "no crit 100"; cat "$TMP/tl.out"; }
printf '300000\n' >"$H0/temp2_crit"
tplan --limit 101 --accept-high-limit
[ $TRC = 2 ] && grep -q "no critical temperature" "$TMP/tl.out" && ok "an unbelievable crit (300 C) counts as none" || { bad "300 C crit: rc $TRC"; cat "$TMP/tl.out"; }
echo "== 3.1: a search at 105 C gives the step test --limit 105 --accept-high-limit"
fixture; temps 1; start
search "" --limit 105 --accept-high-limit
grep -q -- "--limit 105 --accept-high-limit --pci 0000:03:00.0" "$TMP/step.log" && ok "  ... the step test's arguments (no --mem-limit outside the VRAM search)" || bad "  ... step args: $(head -1 "$TMP/step.log")"
[ "$RC" = 0 ] && ok "  ... the search ran to its end" || { bad "  ... search rc $RC"; show; }
"$SRS" gpu-burn --limit 95 --mem-limit 99 --yes >"$TMP/gb.out" 2>&1; r=$?
[ $r = 2 ] && grep -q -- "--mem-limit must be 50 .. the --limit" "$TMP/gb.out" && ok "gpu-burn --mem-limit above --limit: usage error, nothing started" || { bad "gpu-burn mem-limit rc $r"; cat "$TMP/gb.out"; }
fixture; start

echo "== every step passes: the suggestion is the deepest value plus the 20 mV margin, checked by the final check"
search ""
expect "all six steps pass: suggested -60 mV, checked" 0 completed "" -60 True
[ "$(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')" = "-30 -40 -50 -60 -70 -80 -60 -60" ] && ok "  ... the step test ran at every value, then twice (two 1 s loads) at -60 mV for the final check" || bad "  ... step runs: $(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')"
grep -q -- "gpu-burn --json-live --yes --watch-kernel --seconds 1 --backend vulkan --limit 95 --pci 0000:03:00.0" "$TMP/step.log" && ok "  ... the step test: gpu-burn --json-live --yes --watch-kernel on the card's PCI address, 95 C limit" || bad "  ... step args: $(head -1 "$TMP/step.log")"
[ "$(writes | tr '|' '\n' | grep '^vo' | paste -sd' ')" = "vo -30 vo -40 vo -50 vo -60 vo -70 vo -80 vo -60 vo 0" ] && ok "  ... every value went through SRS's GPU service in order; then the suggestion; then the session's return (0 mV)" || bad "  ... writes: $(writes)"
js "$RES" 'd["format"] == "srs-burner-result" and d["format_version"] == 1 and d["values"] == {"voltage_offset_mv": -60} and d["checked"] is True and d["card"]["pci"] == "0000:03:00.0" and d["card"]["device_id"] == "0x7550" and d["checked_by"]["seconds_per_step"] == 1 and d["checked_by"]["final_check_s"] == 2 and d["tier"] is None' && ok "  ... the result record (for SRS's profiles): the card, -60 mV, checked, how" || { bad "  ... result record"; cat "$RES"; }
js "$REC" 'd["format"] == "srs-burner-run" and d["plan"]["values"] == [-30,-40,-50,-60,-70,-80] and len(d["steps"]) == 8 and d["steps_done"] == 6 and d["last_good"] == -80 and d["card_at_start"]["voltage_offset_mv"] == 0 and d["card_at_end"]["voltage_offset_mv"] == 0 and d["kernel_watch"] == "on (/dev/kmsg)" and d["service_watch"] is True' && ok "  ... the run record: plan, every step, the card at the start and the end, both reset watches on" || { bad "  ... run record"; head -c 1500 "$REC"; }
[ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "  ... no marker is left after a search that finished" || bad "  ... marker left behind"
[ -f "$XDG_STATE_HOME/srs/burner-search.lock" ] && [ ! -s "$XDG_STATE_HOME/srs/burner-search.lock" ] && ok "  ... the lock file's text (process id, run) is cleared at the end" || bad "  ... lock text: $(cat "$XDG_STATE_HOME/srs/burner-search.lock" 2>&1)"

echo "== each failure type at -60 mV: the search stops there, steps back to -50 mV, suggests -30 mV (the margin)"
for c in "exit 11|compute-errors|the step test's wrong results (exit 11)" "errors0|compute-errors|exit 0 but wrong results counted" \
         "exit 13 no-answer|no-answer|the GPU stopped answering (exit 13)" "exit 13 device-lost|device-lost|device lost (exit 13)" \
         "exit 13 runtime-error|runtime-error|a GPU runtime error (exit 13)" "exit 14|kernel-reset|a reset in the kernel log, seen by the step test (exit 14)" \
         "kmsg|kernel-reset|a ring timeout in the kernel log, seen by the runner itself (step test said pass)" \
         "svcreset|service-reset|a reset seen ONLY by SRS's GPU service (step test said pass)" "crash|crash|the step test crashed (SIGSEGV)" \
         "hang|timeout|the step test hung (deadline, SIGTERM ignored, SIGKILL)"; do
    IFS='|' read -r act want what <<<"$c"
    fixture; start
    search "-60 $act\n"
    expect "$what: $want" 0 failure "$want" -30 True -50
done

[ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "after a failure, a step back and the return: no marker is left" || bad "a marker was left after a confirmed return"

echo "== the kernel log: 40 ring timeouts of ANOTHER card, then one of this card (the runner's own reader is never blind)"
fixture; start
search "-40 kmsgother 40\n-60 kmsg\n"
expect "40 other-card lines at -40 mV pass; this card's ring timeout at -60 mV fails it" 0 failure kernel-reset -30 True -50

echo "== the kernel log: a program's lost GPU context (\"Failed to initialize parser\") is no reset of this step (RTM review M27)"
fixture; start
search "-50 kmsgparser 3\n"
expect "three parser lines (no card address) during -50 mV: the step passes, the search completes" 0 completed "" -60 True
fixture; start
search "-60 kmsg\n-30 later kmsgparser 5\n"
expect "a real reset at -60 mV fails it; parser lines during the final check at -30 mV do not fail the check" 0 failure kernel-reset -30 True -50

echo "== SRS's GPU service sees a reset of ANOTHER card: no verdict for that step (decision (c)), not a failure"
fixture; start
search "-50 svcother\n"
expect "another card's reset during -50 mV: no verdict, nothing suggested" 1 no-verdict other-card-reset none False
js "$REC" 'd["partial_suggestion"] is None' && ok "  ... and no partial suggestion (only after Stop or the temperature limit)" || bad "  ... partial after another card's reset"
fixture; card1; start
search "-50 svcother 70\n"
expect "two cards: 70 resets of another card fill the service's list of 64: SRS cannot tell, so no verdict (a reset it cannot pin on this card does not fail it)" 1 no-verdict unknown-card-reset none False
fixture; start
search "-50 svcother 70\n"
expect "ONE card only: the same 70 resets SRS cannot pin on a card count as this card's (a failure at -50 mV)" 0 failure service-reset -20 True -40
js "$REC" '"this PC has only this graphics card" in d["steps"][2]["detail"]' && ok "  ... and the step's result says why" || bad "  ... one-card wording: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["steps"][2]["detail"])' "$REC")"

echo "== the card disappears during a step"
fixture; start
search "-60 gone\n"
expect "the card is gone from /sys: card-gone; -30 mV suggested but not checked (no card to check)" 1 failure card-gone -30 False "" nocard
js "$REC" 'd["card_returned"] is False and "NOT confirmed back on its start values" in d["summary"]' && grep -q "NOT confirmed back" "$TMP/out.$N" && ok "  ... and it says plainly that the card is NOT confirmed back (exit 1)" || bad "  ... gone: returned/summary"
js "$REC" 'd["final_check"] == "none" and d["card_at_end"]["voltage_offset_mv"] is None' && ok "  ... no final check, and no card to read at the end" || bad "  ... gone: $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["final_check"], d["card_at_end"])' "$REC")"
[ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"; : >| "$TMP/step.pids"
grep -q '"value":-60' "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" 2>/dev/null && js "$REC" '[s["verdict"] for s in d["steps"]][-1] == "fail"' && ok "  ... the card was never confirmed off -60 mV: its marker stays (a lock-up there would be remembered)" || bad "  ... gone: no marker for -60 mV"
fixture; start   # (the card is back in the made-up /sys)
"$SRS" burner search forget-crash --yes >/dev/null 2>&1 && [ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "  ... forgotten (forget-crash) for the next tests" || bad "  ... forget-crash after gone"

echo "== endings without a verdict at -60 mV: no suggestion at all"
for c in "exit 15|temperature-limit|the temperature limit (exit 15)" "exit 10|stopped|the step test stopped (exit 10)" \
         "exit 12|not-started|the step test could not start (exit 12)" "nojson|setup-error|exit 0 without a JSON result" \
         "exit 2|setup-error|the step test refused its options (exit 2)" "exit 7|setup-error|an unknown exit code"; do
    IFS='|' read -r act want what <<<"$c"
    fixture; start
    search "-60 $act\n"
    expect "$what: no verdict, nothing suggested" 1 no-verdict "$want" none False
    case "$want" in
        temperature-limit|stopped) js "$REC" 'd["partial_suggestion"] == -30' && grep -q "Partial suggestion: -30 mV - PARTIAL, not checked by the final check" "$TMP/out.$N" &&
                                   grep -q "partial - not checked by the final check" "$TMP/out.$N" && ok "  ... a PARTIAL suggestion (-50 + 20 = -30 mV), labelled not checked; not the suggestion" || bad "  ... partial suggestion: $(grep -i partial "$TMP/out.$N")" ;;
        *) js "$REC" 'd["partial_suggestion"] is None' && ok "  ... no partial suggestion either" || bad "  ... a partial suggestion after $want" ;;
    esac
done
grep -q "hotspot (junction) temperature reached" "$RUNS/t$((N - 5)).json" 2>/dev/null && ok "the temperature limit says which temperature: the hotspot (junction)" || bad "temperature wording: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["steps"][-1]["detail"])' "$RUNS/t$((N - 5)).json")"
[ ! -f "$RESULTS/t$N.json" ] && ok "  ... no result record without a suggestion" || bad "  ... a result record was written"

echo "== a failure where the margin leaves no undervolt"
fixture; start
search "-40 exit 11\n"
expect "fails at -40: the last good value -30 + 20 mV = -10 mV" 0 failure compute-errors -10 True -30
fixture; start
search "-30 exit 11\n"
expect "fails at the first value (-30): nothing passed, nothing suggested" 1 failure compute-errors none False

echo "== a limit of SRS's GPU service is a limit, not a failure"
fixture; start
search "-50 floor -55\n"
expect "the administrator's floor moved to -55 mV during the search: -60 refused = the end of the search; -50 + 20 = -30 mV" 0 limit refused -30 True
js "$REC" 'd["steps"][3]["verdict"] == "limit" and "below-floor" in d["steps"][3]["detail"]' && ok "  ... the step at -60 is shown as a limit (below-floor), not as a failure" || bad "  ... the refused step: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["steps"][3])' "$REC")"
js "$REC" '"it reached SRS\x27s floor of -55 mV (the deepest undervolt SRS\x27s GPU service writes), so it went no deeper" in d["summary"] and "Limits and LACT..." in d["summary"] and "--set-limit voltage-floor=MV" in d["summary"]' &&
    ok "  ... (owner F2) the result says it reached SRS's floor of -55 mV, and how an administrator moves it" || bad "  ... F2 floor words: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["summary"])' "$REC")"
fixture; start
search "" --start -90 --to -110
js "$REC" 'd["ending"] == "completed" and any(t["value"] == -110 and t["verdict"] == "pass" for t in d["steps"]) and "it reached SRS\x27s floor of -110 mV" in d["summary"]' &&
    ok "(owner F2) from -90 to -110 mV, every value passed: the result says it reached SRS's floor of -110 mV (not a broken page)" || bad "F2 at -110: $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["ending"], d["summary"])' "$REC")"
fixture; start
search "" --start -30 --to -50
js "$REC" '"reached SRS" not in d["summary"]' && ok "  ... a search that ended before the floor says nothing about it" || bad "  ... F2 words before the floor: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["summary"])' "$REC")"

echo "== (3.0 follow the moved floor) the administrator's floor at -150 mV: a deeper search needs the typed value, the suggestion follows"
fixture; printf 'voltage_floor_mv = -150\n' >| "$LIM"; chmod 644 "$LIM"; start
search "" --start -130 --to -150 --step 10
[ "$RC" = 2 ] && grep -q -- "--confirm to=-150" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "--to -150 past -110 mV without --confirm to=-150: refused (exit 2), nothing written" || { bad "deep without confirm: exit $RC"; show; }
search "-150 exit 11\n" --start -130 --to -150 --step 10 --confirm to=-150
js "$REC" 'd["suggestion"] == -120 and d["plan"]["floor"] == -150 and d["plan"]["suggest_floor"] == -150 and d["last_good"] == -140' && [ "$RC" = 0 ] &&
    ok "--confirm to=-150: -150 fails, -140 passed, the suggestion is -120 mV (20 mV margin, deeper than -110: it follows the floor)" || { bad "deep search: exit $RC"; python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["suggestion"], d["plan"], d["summary"])' "$REC"; show; }
! grep -q "vo -1[6-9][0-9]\|vo -2" "$LOG" && ok "  ... nothing deeper than the floor (-150 mV) was ever written" || bad "  ... a value past the floor: $(writes)"
search "" --start -150 --to -150 --step 10 --confirm to=-150 --final-check 0
js "$REC" 'd["suggestion"] == -130' && ok "  ... -150 passes: the suggestion is -130 mV (the margin is kept, never the floor itself)" || { bad "suggestion at the floor"; python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["suggestion"], d["summary"])' "$REC"; }
rm -f "$LIM"
fixture; start
search "" --start -100 --to -110 --step 10 --final-check 0
js "$REC" 'd["suggestion"] == -90 and d["plan"]["suggest_floor"] == -110 and d["plan"]["stop"] == -110' && ok "the default floor again: the suggested floor is -110 mV, as before" || { bad "default floor"; show; }

echo "== a write that failed after the service began to write keeps the marker (review 3); a refusal before any write does not"
fixture; FAKE_SYSFS_FAULT=reject-commit start
search ""
expect "every commit fails (write-failed): the first value could not be set, no verdict" 1 no-verdict apply-failed none False
grep -q "write-failed" "$REC" && grep -q "The marker for -30 mV stays: SRS's GPU service had begun to write" "$TMP/out.$N" &&
    ok "  ... write-failed: the marker stayed until the card was confirmed back on its start values (then removed)" || { bad "  ... write-failed marker"; show; }
[ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] || bad "  ... a marker was left after the confirmed return"
fixture; start
search "-50 floor -45\n"
! grep -q "The marker for" "$TMP/out.$N" && [ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "a limit refusal (below-floor, before any write) removes the marker at once, without that note" || { bad "limit refusal marker"; show; }

echo "== the final check fails at the suggestion: the suggestion is withdrawn"
fixture; start
rm -f "$TMP"/once.*
search "-40 once\n-70 exit 11\n"
expect "fails at -70, suggests -40, but -40 fails its final check: nothing suggested" 1 failure compute-errors none False
js "$REC" '"FAILED" in d["final_check"]' && ok "  ... the run record says the final check FAILED" || bad "  ... final_check: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["final_check"])' "$REC")"

echo "== the final check ends without a verdict (owner's decision 7.r): a reset SRS cannot pin on this card WITHDRAWS the suggestion"
fixture; card1; start
rm -f "$TMP"/later.*
search "-30 later svcother 70\n-60 exit 11\n"
expect "fails at -60, suggests -30; 70 resets of another card in its final check (two cards: SRS cannot tell): withdrawn, nothing suggested" 1 failure compute-errors none False
js "$REC" '"withdrawn" in d["final_check"] and d["steps"][-1]["failure"] == "unknown-card-reset" and d["partial_suggestion"] is None' && [ ! -f "$RES" ] && grep -q "The suggestion is withdrawn" "$TMP/out.$N" &&
    ok "  ... the run record says withdrawn, no result record, and it says so plainly" || bad "  ... withdrawn: $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["final_check"], d["steps"][-1]["failure"])' "$REC")"
fixture; start
rm -f "$TMP"/later.*
search "-30 later svcother\n-60 exit 11\n"
expect "... but ONE reset of another card in the final check keeps the suggestion (not checked)" 0 failure compute-errors -30 False
js "$REC" '"not finished" in d["final_check"] and d["steps"][-1]["failure"] == "other-card-reset"' && [ -f "$RES" ] && ok "  ... the final check says not finished (another card's reset), the result record is written" || bad "  ... other card in the final check: $(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["final_check"])' "$REC")"

echo "== a step test's reason full of control characters: every event line stays valid JSON (shortened before escaping)"
fixture; start
search "-60 ctlreason\n"
expect "exit 13 with 250 control characters as its reason: runtime-error" 0 failure runtime-error -30 True -50
python3 -I -c 'import json,sys
for l in open(sys.argv[1], "rb"):
    json.loads(l.decode("utf-8", "strict"))
json.load(open(sys.argv[2]))' "$RUNS/t$N.jsonl" "$REC" && ok "  ... every line of the event log and the run record parses" || bad "  ... a broken JSON line: $(python3 -I -c 'import json,sys
for i, l in enumerate(open(sys.argv[1], "rb")):
    try: json.loads(l)
    except Exception as e: print(i, e, l[:120]); break' "$RUNS/t$N.jsonl")"

# runner RUN-ID ARGS...: a search in the background (sets RPID, REC); its output in $TMP/out.RUN-ID
runner() { local id=$1; shift; : >| "$TMP/step.log"; nice -n 19 "$SRS" burner search undervolt --yes --run-id "$id" --start -30 --to -80 "$@" >"$TMP/out.$id" 2>&1 & RPID=$!; REC=$RUNS/$id.json; }
waitfor() { for i in $(seq 1 "${3:-300}"); do grep -q -- "$2" "$1" 2>/dev/null && return 0; sleep 0.1; done; return 1; }
MK=$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json

echo "== Stop during the quiet wait after a failure: prompt; no step back, the session's return puts the card back"
fixture; start
printf -- '-50 exit 11\n' >| "$TMP/plan"
SRS_TEST_SEARCH_QUIET_MS=60000 runner stopq --seconds 1 --final-check 2 --final-load 1 --final-pause 1
waitfor "$RUNS/stopq.jsonl" '"event":"quiet_wait"' && t0=$(date +%s%N) && "$SRS" burner search stop >/dev/null 2>&1
wait "$RPID"; RC=$?; RPID=; t1=$(date +%s%N)
[ $(( (t1 - t0) / 1000000 )) -lt 8000 ] && ok "Stop during a 60 s quiet wait: the search ended in $(( (t1 - t0) / 1000000 )) ms" || bad "Stop in the quiet wait took $(( (t1 - t0) / 1000000 )) ms"
[ "$(writes | tr '|' '\n' | grep '^vo' | paste -sd' ')" = "vo -30 vo -40 vo -50 vo 0" ] && [ "$(vo)" = "0mV" ] && js "$REC" 'd["card_returned"] is True and d["ending"] == "failure" and d["checked"] is False' &&
    ok "  ... no step back and no final check after Stop; the session's return put 0 mV back" || bad "  ... after Stop in the quiet wait: $(writes), $(vo)"
[ "$RC" = 1 ] && js "$REC" 'd["suggestion"] is None and d["partial_suggestion"] == -20 and "not run" in d["final_check"]' && [ ! -f "$RESULTS/stopq.json" ] && grep -q "PARTIAL, not checked by the final check" "$TMP/out.stopq" &&
    ok "  ... only a PARTIAL suggestion (-40 + 20 = -20 mV), not checked: no result record, exit 1 (decision (d))" || bad "  ... Stop in the quiet wait: exit $RC, $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["suggestion"], d["partial_suggestion"], d["final_check"])' "$REC")"
[ ! -e "$MK" ] && ok "  ... confirmed back: no marker left" || bad "  ... a marker was left"

echo "== the step back is refused (the floor moved): once the suggestion is set, the marker names the suggestion (the card is off the failing value)"
fixture; start
printf -- '-60 floorfail -45\n' >| "$TMP/plan"
runner mk6 --seconds 1 --final-check 30 --final-load 30
waitfor "$RUNS/mk6.jsonl" '"event":"final_check"' 400
sleep 0.5
mkv=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["value"])' "$MK" 2>/dev/null)
kill -9 "$RPID"; wait "$RPID" 2>/dev/null; RPID=
grep -q '"event":"step_back".*"value":-50,"ok":false' "$RUNS/mk6.jsonl" && [ "$mkv" = -30 ] &&
    ok "the step back to -50 mV was refused; during the final check of -30 mV the marker names -30 mV (not -60)" || bad "marker after a failed step back: $mkv"
rm -f "$LIM"; waitfree; "$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== Stop, then signals over and over while the search talks to SRS's GPU service: no false 'no answer'"
fixture; start
printf '' >| "$TMP/plan"
runner sigs --seconds 4 --final-check 0
waitfor "$TMP/step.log" . && sleep 0.5
"$SRS" burner search stop >/dev/null 2>&1
for i in $(seq 1 150); do kill -TERM "$RPID" 2>/dev/null || break; sleep 0.02; done
wait "$RPID"; RC=$?; RPID=
js "$REC" 'd["failure"] == "stopped" and d["card_returned"] is True' && [ "$(vo)" = "0mV" ] && ok "150 more SIGTERMs during the return: the return is confirmed, the card at 0 mV" || { bad "signals during the return: $(vo)"; tail -5 "$TMP/out.sigs"; }

echo "== a lock-up in the quiet wait after a failure (the runner killed there): the marker and an unfinished run record stay"
fixture; start
printf -- '-50 exit 11\n' >| "$TMP/plan"
SRS_TEST_SEARCH_QUIET_MS=60000 runner lock1 --seconds 1 --final-check 0
waitfor "$RUNS/lock1.jsonl" '"event":"quiet_wait"'
kill -9 "$RPID"; wait "$RPID" 2>/dev/null; RPID=
grep -q '"value":-50' "$MK" 2>/dev/null && ok "killed in the quiet wait after -50 mV failed: the marker for -50 mV is still on disk" || bad "no marker after a kill in the quiet wait"
js "$REC" 'd["ending"] == "unfinished" and [s["verdict"] for s in d["steps"]] == ["pass","pass","fail"] and d["last_good"] == -40' && ok "  ... and the run record says unfinished, with the steps up to then" || { bad "  ... run record after the kill"; head -c 600 "$REC"; }
"$SRS" burner history | grep -q "not finished" && ok "  ... burner history shows it as not finished" || bad "  ... history"
waitfree && [ "$(vo)" = "0mV" ] && ok "  ... SRS's GPU service put the start value back by itself" || bad "  ... after the kill: $(vo)"
"$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== SRS's GPU service stops running during a step: the search ends, and says plainly that nothing can put the card back"
fixture; start
printf '' >| "$TMP/plan"
runner gone1 --seconds 60 --final-check 0
waitfor "$TMP/step.log" . && sleep 0.5
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
t0=$(date +%s)
wait "$RPID"; RC=$?; RPID=; t1=$(date +%s)
[ "$RC" = 1 ] && [ $((t1 - t0)) -lt 40 ] && js "$REC" 'd["ending"] == "no-verdict" and d["failure"] == "service-gone" and d["card_returned"] is False and d["partial_suggestion"] is None' &&
    ok "the service killed: the search ended after $((t1 - t0)) s, no verdict (service-gone), not confirmed back (exit 1)" || { bad "service gone: exit $RC after $((t1 - t0)) s"; tail -6 "$TMP/out.gone1"; }
grep -q "NOTHING can put the card back until it runs again" "$TMP/out.gone1" && grep -q "restart the PC: the card then starts on its factory values" "$TMP/out.gone1" &&
    ! grep -q "puts them back by itself" "$TMP/out.gone1" && ok "  ... it says nothing can put the card back until the service runs again, and that a restart gives factory values" || { bad "  ... wording"; tail -8 "$TMP/out.gone1"; }
grep -q '"value":-30' "$MK" 2>/dev/null && ok "  ... the card was never confirmed off -30 mV: the marker stays" || bad "  ... no marker after the service went away"
grep -q '"ended":"unconfirmed"' "$MK" 2>/dev/null && "$SRS" burner status 2>/dev/null | grep -q "Last Search.*ended while the card was on -30 mV" &&
    ok "  ... the marker says the search ENDED unconfirmed (not a lock-up), and burner status says so" || bad "  ... ended word: $(cat "$MK" 2>/dev/null) / $("$SRS" burner status 2>&1 | grep 'Last Search')"
fixture; start; waitfree   # (the service again: it gives the search's old session up and returns it)
"$SRS" burner search forget-crash --yes >/dev/null 2>&1 && [ ! -e "$MK" ] || bad "  ... forget-crash after the service came back"

echo "== (Fable release check L1) the return at the search's end FAILS: the search never says the service still puts the card back"
fixture; FAKE_SYSFS_FAULT=reject-write-5 start   # (writes 1-4: -30 mV, the clock and memory clock lines staged again (4.2.1), the commit; write 5: the return's "vo 0", refused)
search "-30 exit 11\n"
[ "$RC" = 1 ] && [ "$(vo)" = "-30mV" ] && js "$REC" 'd["card_returned"] is False' && ok "the return's write refused by the driver: the card stays on -30 mV, not confirmed back (exit 1)" || { bad "failed return: exit $RC, card $(vo)"; show; }
grep -q "SRS's GPU service could NOT put the start values back (return-failed): .*were NOT put back.*It does not try again, and nothing else will put them back by itself: check the card (burner status)" "$TMP/out.$N" &&
    ok "  ... it says the service could NOT put them back, does not try again, and to check burner status" || { bad "  ... wording of the failed return"; grep "GPU service" "$TMP/out.$N" | tail -3; }
! grep -q "puts them back by itself" "$TMP/out.$N" && ! grep -q "puts them back by itself" "$RUNS/t$N.jsonl" &&
    ok "  ... neither its text nor its saved event log says the service puts them back by itself" || { bad "  ... a \"puts them back by itself\" line after a failed return"; grep -h "puts them back by itself" "$TMP/out.$N" "$RUNS/t$N.jsonl" | head -2; }
"$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== Stop while SRS's GPU service is gone: the marker's note says the search was STOPPED, not that the PC locked up"
fixture; start
printf '' >| "$TMP/plan"
runner stopgone --seconds 60 --final-check 0
waitfor "$TMP/step.log" . && sleep 0.5
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
"$SRS" burner search stop >/dev/null 2>&1
wait "$RPID"; RC=$?; RPID=
grep -q '"ended":"stopped"' "$MK" 2>/dev/null && "$SRS" burner search forget-crash >"$TMP/f.out" 2>&1 </dev/null; grep -q "The search was stopped while the card was on that value" "$TMP/f.out" && ! grep -q "locked up" "$TMP/f.out" &&
    ok "stopped, the return not confirmed: forget-crash says the search was stopped (not 'the PC locked up or the search was killed')" || { bad "stopped wording: $(cat "$MK" 2>/dev/null)"; cat "$TMP/f.out"; }
fixture; start; waitfree
"$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== the card is gone just before a step (test switch): the value it was last set to is remembered"
fixture; start
printf '' >| "$TMP/plan"
SRS_TEST_GONE_BEFORE=-50 SRS_TEST_SEARCH_QUIET_MS=60000 runner gone2 --seconds 1 --final-check 0
waitfor "$RUNS/gone2.jsonl" '"event":"quiet_wait"' 300
mkv=$(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["value"])' "$MK" 2>/dev/null)
"$SRS" burner search stop >/dev/null 2>&1
wait "$RPID"; RC=$?; RPID=
js "$REC" 'd["failure"] == "card-gone" and d["first_fail"] == -40 and d["last_good"] == -30' && [ "$mkv" = -40 ] &&
    ok "gone before -50 mV: card-gone at -40 mV (the last value set), last good -30; meanwhile the marker names -40 mV" || { bad "gone before a step: marker $mkv"; tail -5 "$TMP/out.gone2"; }
waitfree; "$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== SRS's GPU service restarts during a step (its reset count goes down): no verdict"
fixture; start
printf 'change@/devices/pci0000:00/0000:00:01.2/0000:0c:00.0/drm/card1|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.2/0000:0c:00.0/drm/card1|SUBSYSTEM=drm|WEDGED=none|SEQNUM=1\n' >>"$UEV"
for i in $(seq 1 100); do python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"status"}' >"$TMP/s.json" 2>/dev/null; js "$TMP/s.json" 'd["result"]["reset_watch"]["resets"] >= 1' && break; sleep 0.1; done
sleep 1.5   # (the service's quiet wait after that reset)
printf '' >| "$TMP/plan"
runner rst1 --seconds 12 --final-check 0
waitfor "$TMP/step.log" . && sleep 2.5
start   # a new service: its count starts at 0 again
wait "$RPID"; RC=$?; RPID=
js "$REC" 'd["steps"][0]["failure"] == "service-restarted" and d["ending"] == "no-verdict"' && ok "the count went from 1 to 0: the service restarted, the step has no verdict" || { bad "service restart: $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["ending"], d["failure"], [s["failure"] for s in d["steps"]])' "$REC" 2>&1)"; tail -6 "$TMP/out.rst1"; }
waitfree; "$SRS" burner search forget-crash --yes >/dev/null 2>&1
fixture; start
printf '' >| "$TMP/plan"
runner rst0 --seconds 12 --final-check 0
waitfor "$TMP/step.log" . && sleep 2.5
start   # a new service, and no reset before or after: the count goes from 0 to 0
wait "$RPID"; RC=$?; RPID=
js "$REC" 'd["steps"][0]["failure"] == "service-restarted" and d["ending"] == "no-verdict"' && ok "a restart with the count 0 before and after: seen by the service's new start id, no verdict" || { bad "0 -> 0 restart: $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["ending"], d["failure"], [s["failure"] for s in d["steps"]])' "$REC" 2>&1)"; tail -6 "$TMP/out.rst0"; }
waitfree; "$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== a step test that does not end even after SIGKILL (stuck in the driver; test switch): no second GPU Burnin beside it"
fixture; start
SRS_TEST_STEP_STUCK_S=120 search "-60 hang\n" --final-check 2
js "$REC" 'd["failure"] == "stuck" and d["first_fail"] == -60 and "not finished" in d["final_check"] and d["steps"][-1]["failure"] == "not-started" and "does not end" in d["steps"][-1]["detail"]' &&
    [ "$(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')" = "-30 -40 -50 -60" ] && ok "the hung step at -60 mV is kept as stuck: the final check did not start a second GPU Burnin" || { bad "stuck step: $(cut -d' ' -f1 "$TMP/step.log" | paste -sd' ')"; show; }
grep -q "stuck in the graphics driver. Only a restart of the PC ends it" "$TMP/out.$N" && ok "  ... and it says so at the end" || bad "  ... no word about the stuck test"
js "$REC" 'd["card_returned"] is True' && [ ! -e "$MK" ] && ok "  ... the session stayed open meanwhile: the card is confirmed back, no marker left" || bad "  ... stuck: not returned, or a marker left"
[ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"; : >| "$TMP/step.pids"

echo "== Stop: the search ends its step at once, its session puts the card back, suggests nothing"
fixture; start
printf '' >| "$TMP/plan"; : >| "$TMP/step.log"
nice -n 19 "$SRS" burner search undervolt --yes --run-id stop1 --start -30 --to -80 --seconds 6 --final-check 0 >"$TMP/out.stop" 2>&1 &
RPID=$!
for i in $(seq 1 100); do grep -q . "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
sleep 1
"$SRS" burner search stop >"$TMP/stop.out" 2>&1 && grep -q "Asked the search stop1" "$TMP/stop.out" && ok "burner search stop: asked the running search" || { bad "search stop"; cat "$TMP/stop.out"; }
wait "$RPID"; RC=$?; RPID=
REC=$RUNS/stop1.json
js "$REC" 'd["ending"] == "no-verdict" and d["failure"] == "stopped" and d["suggestion"] is None and d["steps_done"] == 1' && [ "$RC" = 1 ] && [ "$(vo)" = "0mV" ] && ok "stopped during its first step: no verdict, no suggestion, the card back at 0 mV" || { bad "stop: exit $RC, $(vo)"; tail -5 "$TMP/out.stop"; }
"$SRS" burner search stop >/dev/null 2>&1; [ $? = 1 ] && ok "burner search stop with no search running: exit 1" || bad "stop without a search"

echo "== a killed runner: the service returns by itself; the step that never finished is remembered"
fixture; start
printf -- '-50 hang\n' >| "$TMP/plan"; : >| "$TMP/step.log"
SRS_TEST_SEARCH_GRACE_S=60 nice -n 19 "$SRS" burner search undervolt --yes --run-id kill1 --start -30 --to -80 --seconds 1 --final-check 0 >"$TMP/out.kill" 2>&1 &
RPID=$!
for i in $(seq 1 200); do grep -q '^-50 ' "$TMP/step.log" 2>/dev/null && break; sleep 0.1; done
sleep 0.5
nice -n 19 "$SRS" burner search undervolt --yes --run-id busy1 --seconds 1 >"$TMP/out.busy" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "another search is running" "$TMP/out.busy" && ok "one search at a time: a second search does not start (exit 2)" || { bad "second search: exit $rc"; cat "$TMP/out.busy"; }
grep -q '"value":-50' "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" 2>/dev/null && ok "the marker for -50 mV is on disk while the step runs" || bad "no marker during the step"
CN=$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-03-00.0.json
printf '{"format":"srs-burner-crash","axis":"undervolt","card":"0000:03:00.0","value":-70,"started":"2026-11-25T10:00:00+0100"}\n' >| "$CN"
"$SRS" burner search forget-crash --yes >"$TMP/f.out" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "a search is running; nothing was removed" "$TMP/f.out" && [ -f "$CN" ] && grep -q '"value":-50' "$MK" 2>/dev/null && ok "forget-crash while a search runs: refused (it takes the search lock first); neither the note nor the marker is removed" || { bad "forget during a search: exit $rc"; cat "$TMP/f.out"; }
rm -f "$CN"
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -80 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "a search is running now (kill1" "$TMP/p.out" && grep -q "values (6)" "$TMP/p.out" && ok "--plan works while a search runs (and says so); the running search's marker is not taken for a crash" || { bad "plan during a search: exit $rc"; cat "$TMP/p.out"; }
spid=$(tail -1 "$TMP/step.pids")
kill -9 "$RPID"; wait "$RPID" 2>/dev/null; RPID=
for i in $(seq 1 30); do kill -0 "$spid" 2>/dev/null || break; sleep 0.1; done
kill -0 "$spid" 2>/dev/null && bad "the step test outlived its runner (no parent-death signal)" || ok "the step test died with its killed runner (parent-death signal), although it ignores SIGTERM"
while read -r p; do killstep "$p"; done <"$TMP/step.pids"; : >| "$TMP/step.pids"
waitfree && [ "$(vo)" = "0mV" ] && ok "killed -9 mid-step: SRS's GPU service put the start value back by itself (0 mV)" || bad "after the killed runner: $(vo)"
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -80 >"$TMP/p.out" 2>&1
grep -q "values (2): -30, -40 mV" "$TMP/p.out" && grep -q "a step at -50 mV never finished" "$TMP/p.out" && ok "the next search stops one step above the step that never finished (-30, -40)" || { bad "plan after the crash"; cat "$TMP/p.out"; }
[ -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && [ ! -e "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-03-00.0.json" ] && ok "  ... --plan only reads: the marker stays as it is" || bad "  ... the plan changed the marker"
"$SRS" burner status 2>/dev/null | grep -q "Last Search.*did not finish: the step at -50 mV was running" && ok "  ... burner status says so (Last Search)" || bad "  ... burner status: $("$SRS" burner status 2>&1 | grep -i search)"
nice -n 19 "$SRS" burner search undervolt --plan --start -50 --to -80 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "never finished" "$TMP/p.out" && ok "  ... a search that would start at it is refused" || { bad "  ... start at the crash: exit $rc"; cat "$TMP/p.out"; }
w0=$(grep -c . "$LOG")
search "" --start -50 --events   # (--events: no plan first, so the search itself reads the marker and refuses)
[ "$RC" = 2 ] && grep -q "never finished" "$TMP/err.$N" && [ "$(grep -c . "$LOG")" = "$w0" ] && [ -f "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-03-00.0.json" ] && [ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "  ... a real search refuses it too, nothing written; the marker became the card's lasting note" || { bad "  ... real search at the crash: exit $RC"; show; }
"$SRS" burner search forget-crash --yes >"$TMP/f.out" 2>&1 && grep -q "NOT proven safe" "$TMP/f.out" && ok "forget-crash: warned (not proven safe), forgotten" || { bad "forget-crash"; cat "$TMP/f.out"; }
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -80 >"$TMP/p.out" 2>&1
grep -q "values (6)" "$TMP/p.out" && ok "  ... the full plan again" || bad "  ... plan after forgetting"

echo "== a marker with a value no search writes (99999 mV): an unknown value"
printf '{"format":"srs-burner-step","axis":"undervolt","card":"0000:03:00.0","value":99999,"started":"2026-11-25T10:00:00+0100","pid":1}\n' >| "$MK"
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -40 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "cannot read" "$TMP/p.out" && ok "--plan: refused, at a value SRS cannot read (not a step at +99999 mV)" || { bad "99999 marker: exit $rc"; cat "$TMP/p.out"; }
"$SRS" burner search forget-crash --yes >/dev/null 2>&1

echo "== a marker SRS cannot read: a step at an unknown value never finished - kept, and no search until it is forgotten"
printf '{"format":"srs-burner-st' >| "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json"
nice -n 19 "$SRS" burner search undervolt --plan --start -30 --to -40 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "cannot read" "$TMP/p.out" && ok "--plan: refused, at an unknown value (even a short, shallow search)" || { bad "plan with a damaged marker: exit $rc"; cat "$TMP/p.out"; }
"$SRS" burner status 2>/dev/null | grep -q "Last Search.*did not finish, at a value SRS cannot read" && ok "  ... burner status says so" || bad "  ... status: $("$SRS" burner status 2>&1 | grep 'Last Search')"
w0=$(grep -c . "$LOG")
search "" --start -30 --to -40 --events
[ "$RC" = 2 ] && [ "$(grep -c . "$LOG")" = "$w0" ] && grep -q '"unknown":true' "$XDG_STATE_HOME/srs/burner-crash-undervolt-0000-03-00.0.json" 2>/dev/null &&
    [ ! -e "$XDG_STATE_HOME/srs/burner-step-0000-03-00.0.json" ] && ok "  ... a real search refuses too, writes nothing, and the marker became an unknown-value note (never deleted silently)" || { bad "  ... search with a damaged marker: exit $RC"; show; }
grep -q "can crash the PC or the graphics driver" "$TMP/err.$N" && ok "  ... --events --yes still printed the warning (on standard error)" || bad "  ... --events: no warning"
"$SRS" burner search forget-crash --yes >"$TMP/f.out" 2>&1 && grep -q "value SRS cannot read" "$TMP/f.out" && ok "  ... forget-crash says what it forgets, then the full plan again" || { bad "  ... forget unknown"; cat "$TMP/f.out"; }

echo "== --plan creates nothing (no folder, no lock)"
fresh=$TMP/fresh
env XDG_STATE_HOME="$fresh/state" XDG_DATA_HOME="$fresh/data" nice -n 19 "$SRS" burner search undervolt --plan >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$fresh" ] && ok "--plan with no state folder: shown, and no folder or lock file made" || { bad "--plan made files: exit $rc $(find "$fresh" 2>/dev/null | head -5)"; }

echo "== searches that do not start (nothing written)"
fixture -121; start
search ""
[ "$RC" = 2 ] && grep -q "could not put this card back by itself" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "a card at -121 mV (below the floor): no automatic return, so no search" || { bad "no-auto-return: exit $RC"; show; }
fixture; start
search "" --to -120
[ "$RC" = 2 ] && grep -q "past the suggested floor (-110 mV)" "$TMP/err.$N" && ok "--to -120 without the typed value: refused" || { bad "--to -120: exit $RC"; show; }
search "" --to -120 --confirm to=-120
[ "$RC" = 2 ] && grep -q "past the deepest value SRS's GPU service writes (-110 mV" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "--to -120 typed, but past the service's floor (-110 mV): refused" || { bad "--to -120 confirmed: exit $RC"; show; }
printf 'voltage_floor_mv = -150\n' >| "$LIM"
search "" --to -130
[ "$RC" = 2 ] && grep -q "past the suggested floor" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "floor moved to -150 by the administrator: --to -130 still needs the typed value" || { bad "--to -130: exit $RC"; show; }
nice -n 19 "$SRS" burner search undervolt --plan --to -130 --confirm to=-130 >"$TMP/p.out" 2>&1
grep -q "values (14): 0, .*-130 mV" "$TMP/p.out" && ok "  ... with --confirm to=-130 the plan reaches -130 mV" || { bad "  ... confirmed plan"; cat "$TMP/p.out"; }
nice -n 19 "$SRS" burner search undervolt --plan --to -130 --confirm to=-120 >"$TMP/p.out" 2>&1; [ $? = 2 ] && ok "  ... a --confirm that does not match is refused" || bad "  ... wrong confirm accepted"
rm -f "$LIM"
mkdir -p "$R/run"; python3 -I -c 'import socket,sys; s=socket.socket(socket.AF_UNIX); s.bind(sys.argv[1])' "$R/run/lactd.sock"
search ""
[ "$RC" = 2 ] && grep -qi "lact" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "LACT running (and not allowed by the administrator): refused" || { bad "LACT: exit $RC"; show; }
rm -f "$R/run/lactd.sock"
mv "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/srsdef.keep"
search ""
[ "$RC" = 2 ] && grep -q "agreement" "$TMP/err.$N" && ok "without this user's agreement: refused" || { bad "no agreement: exit $RC"; show; }
mv "$TMP/srsdef.keep" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
echo | nice -n 19 "$SRS" burner search undervolt --start -30 --to -40 --seconds 1 >"$TMP/p.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "can crash the PC or the graphics driver" "$TMP/p.out" && grep -q "not started - run it in a terminal" "$TMP/p.out" && [ -z "$(writes)" ] && ok "without --yes and without a terminal: the warning, then nothing" || { bad "no --yes: exit $rc"; cat "$TMP/p.out"; }

echo "== burner status shows a return the kernel keeps postponing (review 3)"
fixture; start
ID0='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
: >"$TMP/h.out"
python3 -I "$HERE/burnerd-client.py" hold "$SOCK" "$TMP/h.out" 0 "{\"method\":\"tuning_session_begin\",$ID0}" "{\"method\":\"gpu_apply_settings\",$ID0,\"voltage_offset_mv\":-40,\"session\":\"@TOKEN@\"}" &
HP=$!
for i in $(seq 1 100); do grep -q HOLDING "$TMP/h.out" 2>/dev/null && break; sleep 0.05; done
kill -9 "$HP"; wait "$HP" 2>/dev/null
post=0
for k in $(seq 1 40); do   # a reset every 0.5 s: the return (due 8 s + 1.2 s after the client died) is postponed
    printf 'change@/devices/pci0000:00/0000:00:01.1/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/0000:03:00.0/drm/card0|SUBSYSTEM=drm|WEDGED=none|SEQNUM=%s\n' "$RANDOM" >>"$UEV"
    sleep 0.5
    [ $((k % 4)) = 0 ] && "$SRS" burner status 2>/dev/null | grep -q "Tuning Session.*its return is postponed: it waits for .* without a GPU reset of this card" && { post=1; break; }
done
[ "$post" = 1 ] && ok "a given-up session whose return waits for quiet: burner status says it is postponed, and when it gives up" || bad "postponed: $("$SRS" burner status 2>&1 | grep 'Tuning Session')"
waitfree && [ "$(vo)" = "0mV" ] && ok "  ... once quiet, the service put 0 mV back" || bad "  ... after the resets: $(vo)"

echo "== the event stream and the history"
fixture; start
printf -- '-50 exit 11\n' >| "$TMP/plan"
nice -n 19 "$SRS" burner search undervolt --yes --events --run-id ev1 --start -30 --to -60 --seconds 1 --final-check 1 --final-load 1 >"$TMP/ev.out" 2>"$TMP/ev.err"
grep -q "can crash the PC or the graphics driver" "$TMP/ev.err" && ok "--events --yes: the warning is printed, on standard error (standard output is the event stream)" || bad "--events: no warning on stderr"
python3 -I -c 'import json,sys
L=[json.loads(l) for l in open(sys.argv[1]) if l.strip()]
K=[e["event"] for e in L]
assert K[0]=="search_start" and K[-1]=="search_end", K
assert all(e["run"]=="ev1" for e in L)
s=L[0]; assert s["values"]==[-30,-40,-50,-60] and s["card"]=="0000:03:00.0" and s["kernel_watch"]=="on", s
r=[e for e in L if e["event"]=="step_result"]; assert [e["verdict"] for e in r]==["pass","pass","fail"] and r[2]["failure"]=="compute-errors", r
assert any(e["event"]=="sample" and e["gflops"]>0 and e["hot_c"]==74 for e in L)
assert any(e["event"]=="quiet_wait" for e in L) and any(e["event"]=="step_back" and e["value"]==-40 and e["ok"] for e in L)
assert any(e["event"]=="final_check" and e["value"]==-20 for e in L) and any(e["event"]=="session_end" and e["ok"] for e in L)
e=L[-1]; assert e["ending"]=="failure" and e["last_good"]==-40 and e["suggestion"]==-20 and e["checked"] is True and e["end_value"]==0 and e["returned"] is True, e
' "$TMP/ev.out" && ok "--events: one JSON line per event (start, samples, results, quiet wait, step back, final check, end)" || { bad "event stream"; head -c 2000 "$TMP/ev.out"; tail -3 "$TMP/ev.err"; }
cmp -s "$TMP/ev.out" "$RUNS/ev1.jsonl" && ok "  ... the run's event log holds the same lines (the window follows it)" || bad "  ... event log differs"
"$SRS" burner history --json >"$TMP/h.json" && js "$TMP/h.json" 'd[0]["run"] == "ev1" and d[0]["suggestion"] == -20 and d[0]["checked"] is True and len(d) >= 20' && ok "burner history --json: newest first, every run" || { bad "history json"; head -c 600 "$TMP/h.json"; }
"$SRS" burner history | grep -q "suggested -20 mV (checked)" && ok "burner history: the text table" || bad "history text"

# ---------------------------------------------------------------- 3.0 triple check
vos() { writes | tr '|' '\n' | grep '^vo' | paste -sd' '; }
recf() { python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["ending"], d["failure"], "sug", d["suggestion"], "part", d["partial_suggestion"], "ret", d["card_returned"], [(s["value"], s["verdict"], s["failure"]) for s in d["steps"]])' "$1" 2>&1; }
killsteps() { [ -f "$TMP/step.pids" ] && while read -r p; do killstep "$p"; done <"$TMP/step.pids"; : >| "$TMP/step.pids"; }

echo "== the runner stalled past the session's timeout during a step: no pass, nothing sent after the loss (M1, H1)"
fixture; start
printf '' >| "$TMP/plan"
runner stall1 --seconds 2 --final-check 0
waitfor "$TMP/step.log" . && sleep 0.3
kill -STOP "$RPID"; sleep 11; kill -CONT "$RPID"   # 8 s without a heartbeat + the 1.2 s quiet wait: the service put 0 mV back
wait "$RPID"; RC=$?; RPID=
js "$REC" 'd["steps"][0]["verdict"] != "pass" and d["steps"][0]["failure"] in ("session-ended", "session-unconfirmed") and d["ending"] == "no-verdict" and d["suggestion"] is None' &&
    [ "$(vos)" = "vo -30 vo 0" ] && [ "$(vo)" = "0mV" ] && ok "stalled 11 s in a 2 s step: no pass ($(python3 -I -c 'import json,sys; print(json.load(open(sys.argv[1]))["steps"][0]["failure"])' "$REC")), and nothing was sent after the service's own return (vo -30, vo 0)" || { bad "stall in a step: exit $RC, $(vos)"; recf "$REC"; tail -6 "$TMP/out.stall1"; }
grep -q "the search sent no change after that" "$TMP/out.stall1" && ok "  ... it says the service ended the session and that the search sent nothing after it" || { bad "  ... stall wording"; tail -8 "$TMP/out.stall1"; }
fixture; SVCQ=6000 start
printf -- '-50 svcreset\n' >| "$TMP/plan"
SRS_TEST_SEARCH_QUIET_MS=100 runner stall2 --seconds 1 --final-check 2 --final-load 1
waitfor "$RUNS/stall2.jsonl" '"event":"step_result".*"value":-50' 300 && sleep 0.6   # in the step back's retries: the service still waits 6 s
kill -STOP "$RPID"; sleep 16; kill -CONT "$RPID"   # the session is given up (8 s) and returned (after the 6 s wait): it no longer exists
wait "$RPID"; RC=$?; RPID=
[ "$(vos)" = "vo -30 vo -40 vo -50 vo 0" ] && [ "$(vo)" = "0mV" ] && js "$REC" 'd["failure"] == "service-reset" and d["card_returned"] is True and d["suggestion"] is None and d["partial_suggestion"] == -20' && [ "$RC" = 1 ] &&
    ok "stalled in the step back's reset-wait retries: no change was sent without the session after its return (vo ... -50, vo 0, nothing after); the final check could not run, so only a partial suggestion (-20 mV), exit 1" || { bad "stall in the retries: exit $RC, $(vos), $(vo)"; recf "$REC"; tail -6 "$TMP/out.stall2"; }
start   # (the normal quiet wait again)
fixture; start
search "-30 drift\n" --to -30 --final-check 0
js "$REC" 'd["steps"][0]["verdict"] == "none" and d["steps"][0]["failure"] == "session-unconfirmed" and "not the tested -30 mV" in d["steps"][0]["detail"] and d["suggestion"] is None' && [ "$RC" = 1 ] &&
    ok "the card read 0 mV after a step that passed at -30 mV: no pass (session-unconfirmed), nothing suggested" || { bad "drift: exit $RC"; recf "$REC"; }
# RTM review L85: another program STAGES a core clock offset (+150 MHz) during -50 mV: no verdict, and no step back to
# -40 mV - that commit would send the staged +150 MHz to the card; the session's return writes every start value
fixture; start
search "-50 stagesclk 150\n"
expect "a core clock offset of +150 MHz staged by another program during -50 mV: no verdict (session-unconfirmed)" 1 no-verdict session-unconfirmed none False
[ "$(vos)" = "vo -30 vo -40 vo -50 vo 0" ] && grep -q '"event":"step_back".*"skipped":true' "$RUNS/t$N.jsonl" && grep -q "No step back to -40 mV: another program changed or staged" "$TMP/out.$N" \
    && ok "  ... no step back (vo -30, -40, -50, then the session's return vo 0): it says why" || { bad "  ... step back after a staged value: $(vos)"; show; }
[ "$(sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")" = "0Mhz" ] && js "$REC" 'd["card_returned"] is True' && ok "  ... the card ends on +0 MHz (the return wrote the start values)" || bad "  ... sclk at the end: $(sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$D0/pp_od_clk_voltage.committed")"

echo "== the service's reset watch does not listen: no search, unless --without-service-watch (M2)"
fixture; SRS_BURNERD_TEST_UEVENTS=/nonexistent/srs-test-uevents start
search ""
[ "$RC" = 2 ] && grep -q "reset watch does not listen" "$TMP/err.$N" && grep -q "without-service-watch" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "the watch does not listen: refused (exit 2), names the option, nothing written" || { bad "no watch: exit $RC"; show; }
search "" --to -40 --without-service-watch
[ "$RC" = 0 ] && grep -q "LESS SAFE" "$TMP/out.$N" && js "$REC" 'd["service_watch"] is False' && [ "$(vo)" = "0mV" ] && ok "--without-service-watch: it runs, says plainly that this is LESS SAFE, the record says service_watch false" || { bad "without watch: exit $RC"; show; }
start

echo "== SRS's GPU service cannot keep the session on its disk: no search (safety L1)"
fixture; start
chmod 500 "$STATE"
search ""
chmod 700 "$STATE"
[ "$RC" = 2 ] && grep -q "could not note the search's tuning session in its state folder" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "kept_on_disk false: refused (exit 2), nothing written" || { bad "not kept: exit $RC"; show; }

echo "== folders that cannot be written: no search; a write that fails during the search ends it without a verdict (tests M1, M2)"
fixture; start
for f in "$XDG_STATE_HOME/srs" "$RUNS" "$RESULTS"; do
    chmod 500 "$f"
    search ""
    chmod 700 "$f"
    [ "$RC" = 2 ] && grep -q "SRS cannot write files in $f" "$TMP/err.$N" && [ -z "$(writes)" ] && ok "$(basename "$f") read-only: refused before the session (exit 2), nothing written" || { bad "read-only $f: exit $RC"; show; }
done
search "-40 rostate\n"
chmod 700 "$XDG_STATE_HOME/srs"
js "$REC" 'd["ending"] == "no-verdict" and d["failure"] == "files-unwritable" and d["suggestion"] is None and d["partial_suggestion"] is None' && [ "$(vos)" = "vo -30 vo -40 vo 0" ] && [ "$RC" = 1 ] &&
    grep -q "Warning: the step marker .* could not be written" "$TMP/out.$N" && ok "the state folder becomes read-only mid-search: -50 mV is not set (no marker), no verdict, nothing suggested" || { bad "marker mid-search: exit $RC, $(vos)"; recf "$REC"; show; }
"$SRS" burner search forget-crash --yes >/dev/null 2>&1   # (the marker of -40 mV could not be removed while the folder was read-only)
fixture; start
search "-40 roruns\n"
chmod 700 "$RUNS"
grep -q "Warning: the run record .* could not be written" "$TMP/out.$N" && ! grep -q "^Run record:" "$TMP/out.$N" && [ "$(vos)" = "vo -30 vo -40 vo 0" ] && [ "$RC" = 1 ] &&
    ok "the runs folder becomes read-only mid-search: the search ends, it says the run record could not be written and names no record path" || { bad "record mid-search: exit $RC, $(vos)"; show; }

echo "== the card's folder cannot be read (not gone): no verdict (tests L2)"
fixture; start
SRS_TEST_CARD_UNREADABLE=-50 search ""
expect "unreadable before -50 mV: no verdict (card-unreadable), not card-gone" 1 no-verdict card-unreadable none False

echo "== the step test's output: a helper left behind, a last line without newline, a stray \"tool\" line, another PCI domain (tests L1, L5, L3)"
for c in "orphan|a helper in its group keeps the pipe" "orphansid|a helper in a session of its own keeps the pipe" "nonl|the result line without its newline" \
         "toolline|a later line merely containing \"tool\"" "domain|a ring timeout of 10000:03:00.0 (another card)"; do
    IFS='|' read -r act what <<<"$c"
    fixture; start
    t0=$(date +%s)
    search "-30 $act\n" --to -30 --final-check 0
    t1=$(date +%s)
    js "$REC" 'd["steps"][0]["verdict"] == "pass"' && [ $((t1 - t0)) -lt 20 ] && ok "$what: the step passed ($((t1 - t0)) s)" || { bad "$what: $((t1 - t0)) s"; recf "$REC"; show; }
    killsteps
done

echo "== the step test cannot be started: no new process, no pipe (tests table 4, 5)"
fixture; start
printf '' >| "$TMP/plan"
( ulimit -u 1; exec nice -n 19 "$SRS" burner search undervolt --yes --run-id nofork --start -30 --to -40 --seconds 1 --final-check 0 >"$TMP/out.nofork" 2>&1 ); RC=$?
js "$RUNS/nofork.json" 'd["steps"][0]["failure"] == "not-started" and "no new process" in d["steps"][0]["detail"] and d["card_returned"] is True' && [ "$(vo)" = "0mV" ] && [ ! -e "$MK" ] &&
    ok "no new process (RLIMIT_NPROC 1): not-started, no verdict, the card back, no marker" || { bad "no fork: exit $RC"; recf "$RUNS/nofork.json"; tail -5 "$TMP/out.nofork"; }
fixture; start
SRS_TEST_STEP_NOPIPE=1 search ""
js "$REC" 'd["steps"][0]["failure"] == "not-started" and "no pipe" in d["steps"][0]["detail"] and d["card_returned"] is True' && [ ! -e "$MK" ] && ok "no pipe (test switch): not-started, the card back, no marker" || { bad "no pipe"; recf "$REC"; }

echo "== SIGINT and SIGHUP stop the search; Stop with a step test that ignores SIGTERM (tests table 8, 9)"
for sig in INT HUP; do
    fixture; start
    printf '' >| "$TMP/plan"; : >| "$TMP/step.log"
    id=sig$(printf '%s' "$sig" | tr 'A-Z' 'a-z')   # (a run name is lower-case)
    ( exec nice -n 19 "$SRS" burner search undervolt --yes --run-id "$id" --start -30 --to -80 --seconds 8 --final-check 0 >"$TMP/out.$id" 2>&1 ) & RPID=$!
    waitfor "$TMP/step.log" . && sleep 1
    kill -"$sig" "$RPID"; wait "$RPID"; RC=$?; RPID=
    js "$RUNS/$id.json" 'd["failure"] == "stopped" and d["card_returned"] is True' && [ "$(vo)" = "0mV" ] && [ "$RC" = 1 ] && ok "SIG$sig: stopped, the card back at 0 mV" || { bad "SIG$sig: exit $RC"; recf "$RUNS/$id.json"; tail -4 "$TMP/out.$id"; }
done
fixture; start
printf -- '-30 hang\n' >| "$TMP/plan"
SRS_TEST_SEARCH_GRACE_S=60 runner stophang --seconds 30 --final-check 0
waitfor "$TMP/step.log" . && sleep 1
t0=$(date +%s%N); "$SRS" burner search stop >/dev/null 2>&1; wait "$RPID"; RC=$?; RPID=; t1=$(date +%s%N)
js "$REC" 'd["failure"] == "stopped" and d["card_returned"] is True' && [ $(( (t1 - t0) / 1000000 )) -lt 12000 ] && ok "Stop with a step test that ignores SIGTERM: ended in $(( (t1 - t0) / 1000000 )) ms (SIGKILL after 5 s), the card back" || { bad "stop hang: $(( (t1 - t0) / 1000000 )) ms"; recf "$REC"; }
killsteps

echo "== standard output closed: every line of the event log is JSON (tests L4)"
fixture; start
printf '' >| "$TMP/plan"
nice -n 19 "$SRS" burner search undervolt --yes --run-id closed --start -30 --to -30 --seconds 1 --final-check 0 >&- 2>"$TMP/err.closed"
python3 -I -c 'import json,sys
n = 0
for l in open(sys.argv[1], "rb"):
    json.loads(l.decode("utf-8", "strict")); n += 1
assert n > 3' "$RUNS/closed.jsonl" && js "$RUNS/closed.json" 'd["steps"][0]["verdict"] == "pass"' && ok "with standard output closed: the event log holds only JSON lines (the words went to /dev/null)" || { bad "closed stdout"; head -c 600 "$RUNS/closed.jsonl"; }

echo "== five searches started at once: exactly one runs (tests table 14)"
fixture; start
printf '' >| "$TMP/plan"
P=()
for k in 1 2 3 4 5; do nice -n 19 "$SRS" burner search undervolt --yes --run-id "c$k" --start -30 --to -40 --seconds 2 --final-check 0 >"$TMP/c$k.out" 2>&1 & P[$k]=$!; done
r2=0 rn=0
r2=0 rn=0 rl=0
for k in 1 2 3 4 5; do wait "${P[$k]}"; rc=$?; if [ $rc = 2 ]; then r2=$((r2 + 1)); grep -q "another search is running" "$TMP/c$k.out" && rl=$((rl + 1)); elif [ $rc = 1 ] || [ $rc = 0 ]; then rn=$((rn + 1)); fi; done
# (a loser can also be refused earlier, by the service's door: 4 connections per user at a time)
[ $r2 = 4 ] && [ $rn = 1 ] && [ $rl -ge 1 ] && [ "$(vos)" = "vo -30 vo -40 vo 0" ] && ok "five at once: one ran (-30, -40, back to 0), four did not start ($rl of them: another search is running)" || bad "five at once: $r2 refused, $rn ran, $(vos)"

echo "== the final check's pause and loads: a reset, a restart of the service, Stop (tests table 1, 1a-c, 2)"
for c in "kmsg|a ring timeout of this card in the pause" "restart|SRS's GPU service restarted in the pause" "stop|Stop in the pause" "loadrestart|SRS's GPU service restarted during a load"; do
    IFS='|' read -r act what <<<"$c"
    fixture; start
    printf -- '-50 exit 11\n' >| "$TMP/plan"
    if [ "$act" = loadrestart ]; then runner "fp$act" --to -50 --seconds 1 --final-check 6 --final-load 3 --final-pause 1; waitfor "$RUNS/fp$act.jsonl" '"event":"final_check"' 400 && sleep 1
    else runner "fp$act" --to -50 --seconds 1 --final-check 4 --final-load 1 --final-pause 6; waitfor "$RUNS/fp$act.jsonl" '"event":"final_result"' 400 && sleep 1; fi
    case "$act" in
        kmsg) printf '3,9100,9000000000,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3\n' >>"$KMSG" ;;
        restart|loadrestart) start ;;
        stop) "$SRS" burner search stop >/dev/null 2>&1 ;;
    esac
    wait "$RPID"; RC=$?; RPID=
    case "$act" in
        kmsg) js "$REC" 'd["steps"][-1]["failure"] == "kernel-reset" and "during the pause" in d["steps"][-1]["detail"] and "FAILED" in d["final_check"] and d["suggestion"] is None' ;;
        restart|loadrestart) js "$REC" 'd["steps"][-1]["failure"] == "service-restarted" and "withdrawn" in d["final_check"] and d["suggestion"] is None and d["partial_suggestion"] is None' ;;
        stop) js "$REC" 'd["suggestion"] is None and d["partial_suggestion"] == -20 and d["card_returned"] is True' && [ ! -e "$MK" ] &&
              # 3.1.0 (owner): how far the final check got - in the record, the summary and the events
              js "$REC" '"1 of 4 loads passed" in d["final_check"] and "(1 of its 4 loads passed)" in d["summary"]' &&
              grep -q '"event":"search_start".*"final_load_s":1,"final_pause_s":6' "$RUNS/fp$act.jsonl" &&
              grep -q '"event":"search_end".*"final_passed":1,"final_total":4' "$RUNS/fp$act.jsonl" &&
              # 3.1.0 (review of 0031b1d): the steps ended on a failing value (-50 mV), so ending / failure stay the step's
              # (the safe return and the suggestion depend on them); why the final check ended is its own field - in the
              # event and the record - and its line names the Stop, not the last load's "passed"
              js "$REC" 'd["ending"] == "failure" and d["failure"] == "compute-errors" and d["final_check_end"] == "stopped"' &&
              js "$REC" 'd["final_check"] == "not finished after 1 s: 1 of 4 loads passed (stopped (no verdict))"' &&
              grep -q '"event":"search_end","t_s":[0-9.]*,"run":"fpstop","ending":"failure","failure":"compute-errors".*"final_check_end":"stopped"' "$RUNS/fp$act.jsonl" &&
              grep -q '^Final check: not finished after 1 s: 1 of 4 loads passed (stopped (no verdict))$' "$TMP/out.fp$act" ;;
    esac && [ "$RC" = 1 ] && waitfree && [ "$(vo)" = "0mV" ] && ok "$what: as the rules say (exit 1), the card back at 0 mV" || { bad "$what: exit $RC, $(vo)"; recf "$REC"; }
done

echo "== 3.1.0 (review of 0031b1d): the temperature limit during the final check, after the steps ended on a failing value"
# -50 mV fails (wrong results); the final check of the suggestion -20 mV reaches the temperature limit (exit 15) in its
# first load. ending / failure stay the failing step's; final_check_end names the temperature limit (event and record)
fixture; start
search "-50 exit 11\n-20 exit 15\n" --to -50
js "$REC" 'd["ending"] == "failure" and d["failure"] == "compute-errors" and d["final_check_end"] == "temperature-limit" and d["suggestion"] is None and d["partial_suggestion"] == -20' &&
    python3 -I -c 'import json,sys
e = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
s = [x for x in e if x["event"] == "search_end"]
sys.exit(0 if len(s) == 1 and s[0]["ending"] == "failure" and s[0]["failure"] == "compute-errors" and s[0]["final_check_end"] == "temperature-limit" else 1)' "$RUNS/t$N.jsonl" &&
    [ "$RC" = 1 ] && [ "$(vo)" = "0mV" ] &&
    ok "the temperature limit in the final check after a failing step: ending failure (compute-errors) kept, final_check_end temperature-limit (record and event), partial -20 mV, exit 1, back at 0 mV" ||
    { bad "temperature limit in the final check: exit $RC, $(vo)"; recf "$REC"; show; }
fixture; start
search "" --final-check 0
js "$REC" 'd["final_check_end"] == "" and d["ending"] == "completed"' && ! grep -q 'final_check_end' "$RUNS/t$N.jsonl" &&
    ok "  ... a search whose final check did not end early (none asked for): final_check_end empty in the record, not in the event" || { bad "final_check_end without a final check"; recf "$REC"; }

echo "== SRS's GPU service gone during a step, then running again before the search's last try (tests table 3)"
fixture; start
rm -f "$TMP/got-term"
printf -- '-30 termflag\n' >| "$TMP/plan"
SRS_TEST_SEARCH_GRACE_S=120 runner back1 --to -30 --seconds 60 --final-check 0
waitfor "$TMP/step.log" . && sleep 1
kill -9 "$DPID"; wait "$DPID" 2>/dev/null; DPID=
for i in $(seq 1 400); do [ -e "$TMP/got-term" ] && break; sleep 0.1; done
start
wait "$RPID"; RC=$?; RPID=
grep -q "SRS's GPU service answers again: it put the start values back" "$TMP/out.back1" && js "$REC" 'd["card_returned"] is True and d["failure"] == "service-gone"' && [ ! -e "$MK" ] && [ "$(vo)" = "0mV" ] &&
    ok "the service answers again at the last try: it put the start values back, confirmed, no marker left" || { bad "last try: exit $RC"; recf "$REC"; tail -6 "$TMP/out.back1"; }
killsteps

echo "== Codex review run 3"
RT='3,1,1,-;amdgpu 0000:03:00.0: [drm] *ERROR* ring gfx_0.0.0 timeout, signaled seq=1, emitted seq=3'
# F7: the made-up kernel log inside the made-up root, so the shim writes the line at the service's 2nd write (the commit
# of -30 mV): it is in the log before the service answers, so before the step test starts - no timing margin
fixture; : >| "$R/kmsg"; FAKE_SYSFS_CREATE="2:kmsg=$RT" start
SRS_TEST_KMSG=$R/kmsg search ""
expect "F7: a ring timeout logged while -30 mV was being SET counts for that step (the runner's cursor is from before the write)" 1 failure kernel-reset none False
# F8: a kernel line too long for the runner's reader during the step at -30 mV: lost, so the step has no verdict
fixture; start
search "-30 kmsglong\n"
expect "F8: a kernel line the reader had to drop during the step at -30 mV: no verdict (kernel-log-gap), nothing suggested" 1 no-verdict kernel-log-gap none False
# F2: after the failure at -60 mV the kernel log keeps showing ring timeouts: no step back, no final check
fixture; start
SRS_TEST_SEARCH_QUIET_MAX_S=3 search "-60 kmsgflood 10\n"
# (3.0 RTM final fixes, the assistant's call queued for the owner: the suggestion is WITHDRAWN - no longer kept as "not checked")
expect "F2: a failure at -60 mV, then ring timeouts every 0.4 s: not quiet within its time - the suggestion is withdrawn (exit 1)" 1 failure kernel-reset none False
[ "$(writes | tr '|' '\n' | grep '^vo' | paste -sd' ')" = "vo -30 vo -40 vo -50 vo -60 vo 0" ] && js "$REC" '"not run (the reset watches were not quiet after the failure) - the suggestion is withdrawn" in d["final_check"] and "suggests nothing" in d["summary"]' &&
    grep -q "SRS writes nothing more: no step back and no final check" "$TMP/out.$N" && grep -q "The suggestion -30 mV is withdrawn" "$TMP/out.$N" && [ ! -e "$RES" ] &&
    ok "  ... nothing written after the failure but the session's return (no step back to -50, no final check), it says why, no result record" || { bad "  ... writes: $(writes)"; show; }
killsteps
# the same without a final check (--final-check 0): withdrawn too, not a suggestion "not asked for"
fixture; start
SRS_TEST_SEARCH_QUIET_MAX_S=3 search "-60 kmsgflood 10\n" --final-check 0
expect "F2: the same with --final-check 0: the suggestion is withdrawn too (exit 1)" 1 failure kernel-reset none False
[ ! -e "$RES" ] && grep -q "The suggestion -30 mV is withdrawn" "$TMP/out.$N" && ok "  ... no result record, it says why" || { bad "  ... --final-check 0: $(writes)"; show; }
killsteps
# F20: the state folder takes a file but cannot be opened for its sync (mode 0300): the marker is not known to be on the disk
fixture; start
chmod 300 "$XDG_STATE_HOME/srs"
search ""
chmod 700 "$XDG_STATE_HOME/srs"
expect "F20: the marker's folder cannot be synced: the search ends without a verdict before the first value is set" 1 no-verdict files-unwritable none False
[ -z "$(writes | tr '|' '\n' | grep '^vo -')" ] && grep -q "step marker" "$TMP/out.$N" && [ ! -e "$MK" ] && ok "  ... no value was set, it says the step marker could not be written, no marker left" || { bad "  ... F20: $(writes)"; show; }
# F23: a run name used before is refused before anything is opened
fixture; start
search ""
nice -n 19 "$SRS" burner search undervolt --yes --run-id "t$N" --start -30 --to -40 --seconds 1 --final-check 0 >"$TMP/again.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "a search named t$N ran already" "$TMP/again.out" && js "$RES" 'd["checked"] is True' && [ "$(writes | tr '|' '\n' | grep -c '^vo')" = 8 ] &&
    ok "F23: --run-id t$N again: refused (exit 2), the first run's result kept, nothing written" || { bad "F23: exit $rc"; cat "$TMP/again.out"; }
# F14: a scripted step test (test mode) without a test socket: refused before the agreement and the service are looked at
env -u SRS_BURNERD_SOCKET HOME="$TMP/noagree" XDG_CONFIG_HOME="$TMP/noagree/.config" nice -n 19 "$SRS" burner search undervolt --yes --events --run-id noso --start -30 --to -40 --seconds 1 >"$TMP/noso.out" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "test mode: a search runs only on a made-up /sys (SRS_TEST_SYSFS_ROOT) through a test socket" "$TMP/noso.out" &&
    ok "F14: a scripted step test without a test socket: refused (exit 2)" || { bad "F14: exit $rc"; cat "$TMP/noso.out"; }
# F6: the card's values change at the question: what runs must be what was shown and confirmed
fixture; start
python3 -I - "$SRS" "$D0/pp_od_clk_voltage" "$TMP/f6.out" <<'PYEOF'
import os, pty, sys, time, select
srs, od, out = sys.argv[1:4]
pid, fd = pty.fork()
if pid == 0:
    os.execv(srs, [srs, "burner", "search", "undervolt", "--run-id", "f6", "--start", "-30", "--to", "-40", "--seconds", "1", "--final-check", "0"])
buf = b""; sent = 0; t0 = time.time()
while time.time() - t0 < 60:
    r, _, _ = select.select([fd], [], [], 0.3)
    if r:
        try: d = os.read(fd, 4096)
        except OSError: break
        if not d: break
        buf += d
    if not sent and b"Type yes" in buf:
        t = open(od).read().replace("OD_VDDGFX_OFFSET:\n0mV", "OD_VDDGFX_OFFSET:\n-20mV")   # another program sets -20 mV meanwhile
        open(od, "w").write(t)
        os.write(fd, b"yes\n"); sent = 1
_, st = os.waitpid(pid, 0)
open(out, "wb").write(buf)
sys.exit(os.WEXITSTATUS(st) if os.WIFEXITED(st) else 99)
PYEOF
rc=$?
[ $rc = 2 ] && grep -q "changed since the plan above was shown" "$TMP/f6.out" && [ -z "$(writes)" ] &&
    ok "F6: the card's voltage changed while the question waited: the search does not start (exit 2), nothing written" || { bad "F6: exit $rc, writes $(writes)"; tail -5 "$TMP/f6.out"; }

echo "== ONE whole chain with the REAL step test (gpu-burn) on lavapipe: 3 steps of 2 s, 2 threads, nice 19"
LVP=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json
if [ "${SRS_TEST_SKIP_LAVAPIPE:-0}" = 1 ]; then
    echo "  skip  SRS_TEST_SKIP_LAVAPIPE=1 (make test-asan: the chain runs once, in make test-search)"
elif [ -f "$LVP" ]; then
    fixture; start
    env -u SRS_TEST_STEP_CMD VK_DRIVER_FILES=$LVP VK_ICD_FILENAMES=$LVP VK_LOADER_LAYERS_DISABLE='~implicit~' DISABLE_MANGOHUD=1 LP_NUM_THREADS=2 \
        SRS_GPU_SOFTWARE_ONLY=1 SRS_TEST_GB_NMAX=64 SRS_TEST_STEP_NO_PCI=1 SRS_TEST_KWATCH_TAIL_S=0.5 \
        SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_CUDA_RTC=/nonexistent/libnvrtc.so SRS_HIP_LIB=/nonexistent/libamdhip64.so SRS_HIP_BLAS=/nonexistent \
        SRS_OPENCL_LIB=/nonexistent/libOpenCL.so SRS_CLBLAST_LIB=/nonexistent/libclblast.so LD_DEBUG=libs LD_DEBUG_OUTPUT="$TMP/ld" \
        timeout 120 nice -n 19 "$SRS" burner search undervolt --yes --run-id lvp --start 0 --to -20 --seconds 2 --final-check 0 >"$TMP/lvp.out" 2>&1
    RC=$?
    REC=$RUNS/lvp.json
    if [ "$RC" = 1 ] && js "$REC" 'd["steps_done"] == 3 and [s["verdict"] for s in d["steps"]] == ["pass","pass","pass"] and all(s["gflops"] > 0 and s["errors"] == 0 for s in d["steps"]) and d["last_good"] == -20 and d["suggestion"] is None'; then
        ok "lavapipe: 0, -10, -20 mV each passed the real GPU Burnin (results compared, 0 errors); -20 + 20 mV margin leaves no undervolt to suggest"
    else bad "lavapipe chain: exit $RC"; tail -8 "$TMP/lvp.out"; [ -f "$REC" ] && head -c 1200 "$REC"; fi
    [ "$(vo)" = "0mV" ] && [ "$(writes | tr '|' '\n' | grep '^vo' | paste -sd' ')" = "vo 0 vo -10 vo -20 vo 0" ] && ok "  ... through SRS's GPU service step by step, and back to 0 mV" || bad "  ... writes: $(writes)"
    grep -q "lavapipe\|llvmpipe" "$RUNS/lvp.log" 2>/dev/null || grep -q '"device":"llvmpipe' "$RUNS/lvp.jsonl" 2>/dev/null || true
    if cat "$TMP/ld".* 2>/dev/null | grep "calling init" | grep -Eq 'libvulkan_radeon|libvulkan_intel|libvulkan_nouveau|libamdhip64|libcuda\.so|libnvcuda|libOpenCL|libamdocl|libnvidia|libhsa-runtime|libRusticl|libpocl|zluda'; then
        bad "  ... a real GPU library was loaded"
    else ok "  ... no real GPU library was loaded (LD_DEBUG=libs of the runner and its step tests)"; fi
else
    echo "  skip  no lavapipe ICD ($LVP)"
fi

echo "== safety net"
cat "$LOG" >>"$TMP/all-writes.log"
grep -q BLOCKED "$TMP/all-writes.log" && bad "a write to a REAL /sys, /proc/sys or /dev path was attempted" || ok "no write ever reached a real /sys, /proc/sys or /dev path"
grep -q 'power1_cap' "$TMP/all-writes.log" && bad "the power limit was written by a search" || ok "no search ever wrote the power limit"
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
exit $fail
