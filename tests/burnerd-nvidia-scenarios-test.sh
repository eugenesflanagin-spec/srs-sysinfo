#!/usr/bin/env bash
# tests/burnerd-nvidia-scenarios-test.sh - srs-burnerd's NVIDIA path in the middle of a change (SRS 3.0 phase 11 triple
# check; NVIDIA support is UNTESTED on real cards): the third reviewer's scenario scripts, ported with assertions. Things
# that happen BETWEEN two NVML calls of one change (the UUID changes, the card goes to sleep, a GPU reset is reported,
# nvidia-settings or LACT starts, the factory power limit drops, the card is lost, the service is killed), the two ways
# back (back to factory, the session's automatic return, Go back to how it was) trying every step and undoing none, the
# lock record (another boot, a state folder that cannot be written, a planted record), hostile values from the stand-in,
# two NVIDIA cards, two cards on one bus number in two PCI domains, a 10de card on nouveau, and the command line's two
# requests for values and a lock. Each of the five safety rechecks a mutation test showed untested has its own check.
#
#   tests/burnerd-nvidia-scenarios-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH]
#
# SAFETY: as tests/burnerd-nvidia-test.sh (tests/nvidia-test-lib.sh): the service's TEST build on a made-up /sys in a
# scratch folder, the write shim preloaded, NVML only the stand-in built here. The stand-in's scenario hooks write only
# under the made-up root (FAKE_SYSFS_ROOT) and end only the service process they live in. Nothing is installed.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}; CLI=${3:-}; REL=
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH]"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
[ -n "$CLI" ] && CLI=$(abs "$CLI")
HERE=$(cd "$(dirname "$0")" && pwd)
TMPTAG=srsns
. "$HERE/nvidia-test-lib.sh"
UEV=$R/uevents   # (under the made-up root: the stand-in's hook writes only there)
st() { echo "core=$(nvget core_off) mem=$(nvget mem_off) power=$(nvget power_mw) locked=$(nvget locked)"; }
hook() { nvset post_after="$1" post_path="$2" post_text="$3" post_append="${4:-0}" post_sleep_ms="${5:-0}"; }   # hook N PATH TEXT [APPEND] [SLEEP_MS]
errok() { js "$TMP/a.json" "d['ok'] is False and $1" && ok "$2" || { bad "$2 ($1)"; head -c 1500 "$TMP/a.json"; echo; echo "   NVML: $(sets)"; }; }
alive() { kill -0 "$DPID" 2>/dev/null && ok "$1: the service is still running" || { bad "$1: the service died"; tail -5 "$TMP/daemon.log"; }; }
no_intmin() { grep -q -- "-2147483648" "$1" && bad "$2: INT_MIN printed" || ok "$2: no INT_MIN in the text (\"not readable\")"; }
startu() { : >| "$UEV"; start SRS_BURNERD_TEST_UEVENTS="$UEV" "$@"; }

echo "== M6 a: the identity (UUID) is checked before EVERY write, not only the first"
fixture; startu || exit 1
printf 'uuid = GPU-99999999-other\n' >"$NV.at1"
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"memory_offset_mhz":200'
errok '"another card" in d["error"]' "the UUID changes after the first write: the second is refused (another card)"
[ "$(sets)" = "nvmlDeviceSetClockOffsets type 2 pstate 0 offset 200" ] && ok "  ... exactly one write reached NVML (memory +200); the core offset never did" || bad "  ... NVML calls: $(sets)"
[ "$(nvget mem_off)" = 200 ] && js "$TMP/a.json" '"did not fully work" in d["error"] or "Putting the earlier values back" in d["error"]' && ok "  ... the memory offset that stayed is said (it cannot be put back on another card)" || { bad "  ... what stayed: $(st)"; head -c 900 "$TMP/a.json"; }
grep -q "GPU-9999\|GPU-0000" "$TMP/a.json" "$TMP/daemon.log" && bad "  ... a UUID is in the answer or the log" || ok "  ... no UUID in the answer or the log"

echo "== M6 b: the card's sleep state is checked before every write"
nvstate; hook 1 "$R/sys/class/drm/card1/device/power/runtime_status" suspended
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"memory_offset_mhz":200'
errok '"asleep" in d["error"]' "the card goes to sleep after the first write: the second is refused"
[ "$(sets)" = "nvmlDeviceSetClockOffsets type 2 pstate 0 offset 200" ] && ok "  ... one write only; nothing is written to the sleeping card (not even the set-back)" || bad "  ... NVML calls: $(sets)"
sed -n '/POST-HOOK wrote/,$p' "$NVLOG" | tail -n +3 | grep -q "^nvmlDevice" && { bad "  ... NVML was asked about the sleeping card afterwards (it would wake it)"; sed -n '/POST-HOOK wrote/,$p' "$NVLOG" | head; } || ok "  ... and NVML is not asked about it again afterwards (the read-back would wake it)"
js "$TMP/a.json" '"NOT put back" in d["error"] and "memory clock offset" in d["error"]' && ok "  ... the memory offset that stays is named as NOT put back (RTM review M15)" || { bad "  ... the step that stays is not said"; head -c 900 "$TMP/a.json"; echo; }
printf 'active\n' >"$DRM/card1/device/power/runtime_status"
# (triage #18) the card goes to sleep right after the LAST write: the read-back does not ask NVML either (that would wake it)
nvstate; hook 1 "$R/sys/class/drm/card1/device/power/runtime_status" suspended
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":50'
sed -n '/POST-HOOK wrote/,$p' "$NVLOG" | tail -n +3 | grep -q "^nvmlDevice" && { bad "triage #18: NVML was asked about the card that fell asleep after the last write"; sed -n '/POST-HOOK wrote/,$p' "$NVLOG" | head; } \
    || ok "triage #18: the card falls asleep right after the last write: the read-back does not ask NVML (the sleep state is checked right before it)"
printf 'active\n' >"$DRM/card1/device/power/runtime_status"

echo "== M6 l: a GPU reset (or lost events) reported during the change stops the next write"
stop; fixture; startu || exit 1
hook 1 "$UEV" LOST 1 400
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"memory_offset_mhz":200'
errok '"GPU reset" in d["error"]' "the reset watch hears lost events after the first write: the second is refused"
[ "$(sets)" = "nvmlDeviceSetClockOffsets type 2 pstate 0 offset 200" ] && ok "  ... one write only (the set-back waits too)" || bad "  ... NVML calls: $(sets)"

echo "== M6 r: back to factory stops at a lost card (nothing more is even tried)"
stop; fixture core_off=120 mem_off=400 power_mw=300000 refuse=unlock_mem refuse_code=15; startu || exit 1
mark; w gpu_reset_defaults
errok '"lost or in need of a reset" in d["error"]' "NVML answers 'GPU is lost' on the memory lock reset: back to factory stops, said"
[ "$(sets)" = "nvmlDeviceResetGpuLockedClocks|nvmlDeviceResetMemoryLockedClocks" ] && ok "  ... no NVML change after it" || bad "  ... NVML calls: $(sets)"
calls=$(grep "FAILED" "$TMP/daemon.log" | tail -1 | sed 's/.*NVML calls: //')
[ "$calls" = "remove the core clock lock, remove a memory clock lock (refused)" ] && ok "  ... the steps after it were not tried at all (the log lists two)" || bad "  ... the log's steps: $calls"
no_intmin "$TMP/a.json" "  ... the answer"

echo "== M6 h: the lock record is of this boot only"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"; startu || exit 1
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":1000,"core_lock_max_mhz":2000'
did "nvmlDeviceSetGpuLockedClocks 1000 2000" "a lock 1000 .. 2000 MHz"
stop; printf 'aaaaaaaa-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"; startu || exit 1
caps
jsok "$TMP/c.json" "$NVQ['clock_lock']['srs_min_mhz'] is None" "another boot id (a restart of the PC): the record is not believed"
! ls "$STATE"/nv-lock-* >/dev/null 2>&1 && ok "  ... and it is removed" || bad "  ... the old record is still there"

echo "== M5: the lock record must be written first - no record, no lock"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"; startu || exit 1
mark; w gpu_apply_power_limit '"power_limit_w":440'
chmod 500 "$STATE"
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":1000,"core_lock_max_mhz":2000'
errok '"record of the lock" in d["error"] and "did not reach the card" in d["error"]' "a state folder that cannot be written: the lock is refused before NVML (not 'kept in memory only')"
[ "$(nsets)" = 0 ] && [ "$(nvget locked)" = none ] && ok "  ... NVML was not asked, the card is not locked" || bad "  ... $(sets) $(st)"
caps; jsok "$TMP/c.json" "$NVQ['clock_lock']['srs_min_mhz'] is None" "  ... and SRS claims no lock"
mark; w gpu_reset_locked_core_clock
js "$TMP/a.json" 'd["ok"] is True' && ok "  ... removing a lock still works" || bad "  ... unlock refused"
chmod 700 "$STATE"
stop; startu SRS_BURNERD_STATE= || exit 1
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":1000,"core_lock_max_mhz":2000'
refused state-unwritable "no state folder" "no state folder at all: a lock is refused, nothing asked of NVML"

echo "== L5: a planted record outside the card's clocks is not believed"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
printf 'boot = 11111111-2222-3333-4444-555555555555\nmin = 1\nmax = 99999\n' >"$STATE/nv-lock-0000_01_00_0"; chmod 600 "$STATE/nv-lock-0000_01_00_0"
startu || exit 1
caps
jsok "$TMP/c.json" "$NVQ['clock_lock']['srs_min_mhz'] is None" "a record of 1 .. 99999 MHz (the card lists 210 .. 3105): not believed"
! ls "$STATE"/nv-lock-* >/dev/null 2>&1 && grep -q "not believed, dropped" "$TMP/daemon.log" && ok "  ... dropped and said in the log" || bad "  ... record kept"

echo "== L1: a card lost in the middle of back to factory - the values that cannot be read are said, never INT_MIN"
stop; fixture core_off=120 mem_off=400 power_mw=300000 locked=1000-2000 lost_after=2; startu || exit 1
mark; w gpu_reset_defaults
errok '"not fully work" in d["error"] and "not readable" in d["error"]' "lost after two calls: stops, the unreadable values say 'not readable'"
no_intmin "$TMP/a.json" "  ... the answer"

echo "== L3: the factory power limit is read again right before the power write"
stop; fixture; startu || exit 1
printf 'power_default_mw = 350000\n' >"$NV.at1"
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"power_limit_w":400'
errok '"factory power limit now reads 350 W" in d["error"]' "the default drops to 350 W after the first write: 400 W is not written"
! sets | grep -q SetPowerManagementLimit && [ "$(nvget core_off)" = 0 ] && ok "  ... no power write; the core offset written before it was put back" || bad "  ... $(sets) $(st)"

echo "== L4: a driver that rounds an offset (within 15 MHz) is not a read-back error; past the ceiling it is"
nvstate nudge_core=5
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":100'
js "$TMP/a.json" 'd["ok"] is True and d["result"]["after"]["sclk_offset_mhz"] == 105 and "rounded" in d["result"]["note"]' && ok "+100 reads +105: accepted, the note says the driver rounded it" || { bad "rounding"; head -c 900 "$TMP/a.json"; }
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":300,"past_suggested_cap":true'
errok 'd["code"] == "read-back" and "+305 MHz" in d["error"]' "+300 reads +305 (above SRS's +300 ceiling): a read-back error, put back"
nvstate nudge_core=40
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":100'
errok 'd["code"] == "read-back"' "+100 reads +140 (40 MHz off): a read-back error"

echo "== L2: other tools are looked at again before every write of a change"
nvstate; hook 1 "$R/proc/4242/comm" nvidia-settings
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"memory_offset_mhz":200'
errok '"nvidia-settings" in d["error"] and "started during the change" in d["error"]' "nvidia-settings starts after the first write: the second is refused"
[ "$(sets)" = "nvmlDeviceSetClockOffsets type 2 pstate 0 offset 200|nvmlDeviceSetClockOffsets type 2 pstate 0 offset 0" ] && ok "  ... the memory offset SRS wrote is put back (SRS's own set-back), the core offset never written" || bad "  ... NVML calls: $(sets)"
rm -f "$R/proc/4242/comm"
nvstate; hook 1 "$R/run/lactd.sock" x
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"memory_offset_mhz":200'
errok '"LACT" in d["error"] and "started during the change" in d["error"]' "LACT's socket appears after the first write: the second is refused"
rm -f "$R/run/lactd.sock"

echo "== L8: 'another program may be changing this card' only where the card read something else"
nvstate refuse=set_power refuse_code=3
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"power_limit_w":350'
errok '"Another program" not in d["error"] and "earlier values were put back" in d["error"]' "NVML says NOT_SUPPORTED: no 'another program' sentence"
! sets | grep -q "SetPowerManagementLimit 450000" && [ "$(nvget power_mw)" = 450000 ] && ok "  ... the refused power step (power reads as before) is not rewritten (RTM review L62)" || bad "  ... L62 NOT_SUPPORTED: $(sets) $(st)"
echo "== RTM review L62: a step NVML answers with an error although it applied the value is put back too"
nvstate apply_fail=set_power refuse_code=3
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"power_limit_w":350'
errok '"reads differently from before now, so SRS put it back too" in d["error"] and "earlier values were put back" in d["error"]' "the power limit was applied (350 W) and NVML still answered NOT_SUPPORTED: put back as well"
[ "$(nvget power_mw)" = 450000 ] && [ "$(nvget core_off)" = 0 ] && sets | grep -q "SetPowerManagementLimit 450000" && ok "  ... the card is back on 450 W and +0 MHz (NVML: $(sets))" || bad "  ... L62: $(sets) $(st)"
nvstate ignore=set_core
mark; w gpu_apply_settings '"memory_offset_mhz":100,"sclk_offset_mhz":60'
errok 'd["code"] == "read-back" and "Another program may be changing this card" in d["error"]' "a value that reads back otherwise: the sentence is there"

echo "== L10: an open nvidia-settings does not block the two ways back (it does block a change)"
nvstate core_off=120 mem_off=400 power_mw=300000
printf 'nvidia-settings\n' >"$R/proc/4242/comm"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
refused other-service "is running" "a change while nvidia-settings runs: refused"
mark; w gpu_reset_defaults
js "$TMP/a.json" 'd["ok"] is True and "went ahead anyway" in d["result"]["note"]' && [ "$(nvget core_off)" = 0 ] && ok "back to factory while nvidia-settings runs: goes ahead, said" || { bad "factory with nvidia-settings"; head -c 900 "$TMP/a.json"; }
rm -f "$R/proc/4242/comm"

echo "== M2 + L10: the automatic return tries every step, undoes none, and is not blocked by nvidia-settings"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_settings\",$IDN,\"sclk_offset_mhz\":100,\"memory_offset_mhz\":300,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 60); do n=$(grep -c '"ok":true' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 2 ] && break; sleep 0.1; done
[ "$(nvget core_off)" = 100 ] && [ "$(nvget mem_off)" = 300 ] && ok "the session's change is on the card ($(st))" || bad "session change: $(st)"
nvset refuse=set_core; printf 'nvidia-settings\n' >"$R/proc/4242/comm"
mark; kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
for i in $(seq 1 60); do grep -q "SetClockOffsets type 0" "$NVLOG" && break; sleep 0.1; done; sleep 0.3
[ "$(nvget mem_off)" = 0 ] && [ "$(nvget core_off)" = 100 ] && ok "the core offset is refused at the return: the memory offset still went back to 0 and STAYS (not re-applied)" || bad "return: $(st)"
! grep -q "SetClockOffsets type 2 pstate 0 offset 300" "$NVLOG" && ok "  ... the session's +300 MHz memory offset was never written again" || bad "  ... the return re-applied the tuned values: $(sets)"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "Nothing is undone" in d["result"]["last_return"]["message"]' "  ... status: the return did not fully work, nothing undone, said"
rm -f "$R/proc/4242/comm"

echo "== M3: the factory limit drops during a session - the return leaves the start power out and puts the rest back"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_settings\",$IDN,\"sclk_offset_mhz\":100,\"memory_offset_mhz\":300,\"power_limit_w\":300,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 60); do n=$(grep -c '"ok":true' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 2 ] && break; sleep 0.1; done
nvset power_default_mw=350000
kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
for i in $(seq 1 60); do [ "$(nvget core_off)" = 0 ] && break; sleep 0.1; done; sleep 0.3
[ "$(nvget core_off)" = 0 ] && [ "$(nvget mem_off)" = 0 ] && [ "$(nvget power_mw)" = 300000 ] && ok "start 450 W, factory now 350 W: offsets back to 0, the 300 W stays (450 W is never written)" || bad "return: $(st)"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "left out" in d["result"]["last_return"]["message"]' "  ... status: the return worked, the power limit left out (said)"

echo "== RTM fix p1-F21 / p2-F12: a start power limit of 250.5 W (set with nvidia-smi) comes back as 250.5 W"
stop; fixture; nvset power_mw=250500; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_power_limit\",$IDN,\"power_limit_w\":240,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 60); do n=$(grep -c '"ok":true' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 2 ] && break; sleep 0.1; done
[ "$(nvget power_mw)" = 240000 ] || bad "p1-F21 session change: $(st)"
mark; kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
for i in $(seq 1 100); do [ "$(nvget power_mw)" != 240000 ] && break; sleep 0.1; done; sleep 0.3
ask '{"method":"status"}' >"$TMP/s.json"
[ "$(nvget power_mw)" = 250500 ] && grep -q "nvmlDeviceSetPowerManagementLimit 250500" "$NVLOG" && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "250.500 W" in d["result"]["last_return"]["message"]' \
    && ok "the return writes 250500 mW (not 250000) and its outcome says 250.500 W" || { bad "p1-F21: $(st) $(sets)"; cat "$TMP/s.json"; }

echo "== RTM review L39 / RTM fix F2 M2, M5: NVML fails once at ANY handle lookup of the return: the return still puts the start values back"
# l39 [N]   a session with +100 MHz core and +300 MHz memory whose client dies; with N, the stand-in answers the (N+1)-th handle
# lookup after the mark with an error (once). Leaves the return's lookups in $TMP/l39.log
l39() {
    stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
    startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
    rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
        "{\"method\":\"gpu_apply_settings\",$IDN,\"sclk_offset_mhz\":100,\"memory_offset_mhz\":300,\"session\":\"@TOKEN@\"}" &
    HPID=$!
    for i in $(seq 1 60); do n=$(grep -c '"ok":true' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 2 ] && break; sleep 0.1; done
    [ "$(nvget core_off)" = 100 ] && [ "$(nvget mem_off)" = 300 ] || bad "L39 session change: $(st)"
    mark; [ -n "${1:-}" ] && nvset lookup_fail_after="$1"
    kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
    for i in $(seq 1 100); do ask '{"method":"status"}' >"$TMP/s.json"; js "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && break; sleep 0.1; done
    grep GetHandleByPciBusId "$NVLOG" >"$TMP/l39.log"
}
l39
LOOKUPS=$(grep -c . "$TMP/l39.log")
[ "$(nvget core_off)" = 0 ] && [ "$(nvget mem_off)" = 0 ] && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$LOOKUPS" -ge 5 ] \
    && ok "a clean return puts the start values back with $LOOKUPS handle lookups (at least 5: its own read, the change's reads, each step's own)" \
    || { bad "clean L39 return: $(st), $LOOKUPS lookups"; cat "$TMP/s.json"; }
failn=
for N in $(seq 0 $((LOOKUPS - 1))); do
    l39 "$N"
    if ! grep -q "GetHandleByPciBusId_v2 .* -> 999" "$NVLOG" || [ "$(nvget core_off)" != 0 ] || [ "$(nvget mem_off)" != 0 ] || \
       ! js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True'; then failn="$failn $N($(st))"; fi
done
[ -z "$failn" ] && ok "  ... the error at each of those $LOOKUPS lookups in turn (the return's reads AND each step's own lookup): the return waits or asks again, and the start values come back every time" \
    || bad "  ... the start values stay after an error at lookup:$failn"

if [ -n "$CLI" ]; then
echo "== Go back to how it was (the command line) tries every step and undoes none"
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$XDG_CONFIG_HOME/srs"; printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-26\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"; startu || exit 1
T() { "$CLI" burner "$@" </dev/null; }
T apply --pci 0000:01:00.0 --sclk-offset 100 --memory-offset 300 --clock-lock 1000:2000 --yes >"$TMP/o.txt" 2>&1
[ "$(nvget core_off)" = 100 ] && [ "$(nvget locked)" = 1000-2000 ] && ok "a change and a lock: $(st)" || { bad "apply: $(st)"; cat "$TMP/o.txt"; }
nvset refuse=set_core
mark; T restore start --pci 0000:01:00.0 --yes >"$TMP/o.txt" 2>&1; rc=$?
[ $rc = 1 ] && [ "$(nvget mem_off)" = 0 ] && [ "$(nvget locked)" = none ] && ! grep -q "offset 300" "$NVLOG" \
    && ok "restore start with the core offset refused: memory back to 0, the lock still removed, nothing re-applied (exit 1)" || { bad "restore start: exit $rc $(st)"; cat "$TMP/o.txt"; echo "$(sets)"; }
grep -q "Nothing is undone" "$TMP/o.txt" && ok "  ... said: nothing undone" || { bad "  ... wording"; cat "$TMP/o.txt"; }
echo "== L7: values and a lock are two requests: a refused lock says what stayed"
nvstate refuse=lock
mark; T apply --pci 0000:01:00.0 --memory-offset 200 --clock-lock 1000:2000 --yes >"$TMP/o.txt" 2>&1; rc=$?
[ $rc = 1 ] && [ "$(nvget mem_off)" = 200 ] && grep -q "WERE changed and stay on the card" "$TMP/o.txt" && grep -q "memory clock offset +200 MHz" "$TMP/o.txt" \
    && ok "the lock refused by NVML: exit 1, 'the other values WERE changed and stay' with memory +200 MHz" || { bad "lock refused: exit $rc"; cat "$TMP/o.txt"; }
fi

echo "== two NVIDIA cards: each change, lock and record on its own card"
stop; fixture; mkcard 2 0x10de 0x2684 nvidia 0000:02:00.0; nvstate2; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
export NVML_STUB_STATE2=$NV2
startu || exit 1
mark; ask "{\"method\":\"gpu_apply_clock_offsets\",$IDN2,\"sclk_offset_mhz\":70}" >"$TMP/a.json"
js "$TMP/a.json" 'd["ok"] is True and d["result"]["pci"] == "0000:02:00.0"' && [ "$(nvget2 core_off)" = 70 ] && [ "$(nvget core_off)" = 0 ] && ok "+70 MHz on card B: only card B changed" || { bad "card B: A=$(nvget core_off) B=$(nvget2 core_off)"; head -c 600 "$TMP/a.json"; }
mark; ask "{\"method\":\"gpu_apply_locked_core_clock\",$IDN2,\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2000}" >"$TMP/a.json"
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":210,"core_lock_max_mhz":2520'
[ "$(nvget2 locked)" = 1000-2000 ] && [ "$(nvget locked)" = 210-2520 ] && [ -f "$STATE/nv-lock-0000_02_00_0" ] && [ -f "$STATE/nv-lock-0000_01_00_0" ] && ok "a lock on each: two cards, two records" || { bad "two locks: A=$(nvget locked) B=$(nvget2 locked)"; ls "$STATE"; }
ask '{"method":"gpu_capabilities"}' >"$TMP/c.json"
jsok "$TMP/c.json" 'sorted((g["pci"], g["nvidia"]["clock_lock"]["srs_min_mhz"]) for g in d["result"]["gpus"] if "nvidia" in g) == [("0000:01:00.0", 210), ("0000:02:00.0", 1000)]' "  ... gpu_capabilities: each card its own lock"
mark; ask "{\"method\":\"gpu_reset_defaults\",$IDN2}" >"$TMP/a.json"
[ "$(nvget2 core_off)" = 0 ] && [ "$(nvget2 locked)" = none ] && [ "$(nvget locked)" = 210-2520 ] && [ -f "$STATE/nv-lock-0000_01_00_0" ] && ! [ -f "$STATE/nv-lock-0000_02_00_0" ] && ok "back to factory on card B: card A keeps its lock and record" || bad "reset B: A=$(nvget locked) B=$(nvget2 locked)"
ls "$STATE"/start-* 2>/dev/null | grep -q 0000_01 && ls "$STATE"/start-* | grep -q 0000_02 && ok "  ... how it was: one record per card" || { bad "  ... start records"; ls "$STATE"; }
unset NVML_STUB_STATE2

echo "== two cards on one PCI bus number in two PCI domains: no curve (NVAPI cannot tell them apart)"
stop; fixture; mkcard 2 0x10de 0x2684 nvidia 0001:01:00.0; startu || exit 1
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and d["code"] == "curve-unavailable" and "another PCI domain" in d["error"]' "the service's own card list has the twin: refused"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
js "$TMP/a.json" 'd["ok"] is True and "another PCI domain" in d["result"]["note"]' && ok "  ... an offset is still written, the note says the curve could not be checked" || { bad "  ... offset with a twin"; head -c 600 "$TMP/a.json"; }
stop; fixture; nvstate2 pci=0001:01:00.0; export NVML_STUB_STATE2=$NV2; startu || exit 1
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and d["code"] == "curve-unavailable" and "NVAPI lists 2 cards on PCI bus 01" in d["error"]' "NVAPI itself lists two cards on bus 01: refused"
unset NVML_STUB_STATE2

echo "== a 10de card on nouveau: nothing NVIDIA is loaded"
stop; fixture; rm -rf "$DRM/card1"; mkcard 1 0x10de 0x2684 nouveau 0000:01:00.0; startu || exit 1
ask '{"method":"gpu_capabilities"}' >"$TMP/c.json"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":10'
js "$TMP/a.json" 'd["ok"] is False' && [ ! -s "$NVLOG" ] && ! grep -q nvml_stub "/proc/$DPID/maps" && ok "refused; the stand-in is not even loaded, no NVML call" || { bad "nouveau"; head -c 400 "$TMP/a.json"; }

echo "== hostile answers from the stand-in: everything fails closed, the service stays up"
stop; fixture; startu || exit 1
nvstate power_mw=4294967200 power_min_mw=4294967100 power_max_mw=4294967295 power_default_mw=4294967295
mark; w gpu_apply_power_limit '"power_limit_w":1'; errok 'True' "power values near 2^32: a power change is refused"; [ "$(nsets)" = 0 ] || bad "  ... NVML was asked: $(sets)"
mark; w gpu_reset_defaults; no_intmin "$TMP/a.json" "  ... back to factory's answer"
nvstate core_min=500 core_max=-500 power_min_mw=600000 power_max_mw=150000
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":10'; refused no-range "range" "inverted ranges: no range, refused"
nvstate power_default_mw=0
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["power_limit"]["default_w"] is None' "a default of 0 mW: not believed"
mark; w gpu_apply_power_limit '"power_limit_w":300'; refused no-range "default" "  ... a power change is refused (factory unknown)"
nvstate curve=shaped curve_points=255
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is True and len(d["result"]["points"]) == 255 and d["result"]["shaped"] is True' "a 255-point shaped curve is read whole"
{ grep -v '^name' "$NV"; printf 'name = RTX "q" \\ \001\033[31m \377\376 %s\n' "$(head -c 250 /dev/zero | tr '\0' 'A')"; } >"$NV.n"; mv "$NV.n" "$NV"
caps; js "$TMP/c.json" "len($NVQ['name']) < 64 and $NVQ['name'].startswith('RTX')" && ok "a hostile name (quotes, control bytes, invalid UTF-8, 250 characters): cut, the answer is valid JSON" || { bad "hostile name"; head -c 400 "$TMP/c.json"; }
if [ -n "$CLI" ]; then
    "$CLI" burner status --pci 0000:01:00.0 </dev/null >"$TMP/st.txt" 2>&1
    ! grep -q $'[\001\033]' "$TMP/st.txt" && ok "  ... burner status shows no control byte of it" || bad "  ... control bytes reached the command line's output"
fi
alive "after the hostile answers"

echo "== the service killed after the first write of a session's change: the start values come back after its restart"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
nvset post_after=1 post_kill=1
rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_settings\",$IDN,\"sclk_offset_mhz\":100,\"memory_offset_mhz\":300,\"power_limit_w\":300,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 50); do kill -0 "$DPID" 2>/dev/null || break; sleep 0.1; done
kill -0 "$DPID" 2>/dev/null && bad "the hook did not end the service" || ok "the service is gone right after its first write ($(st))"
wait "$DPID" 2>/dev/null; DPID=
kill -9 "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
start SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
for i in $(seq 1 80); do [ "$(nvget mem_off)" = 0 ] && break; sleep 0.1; done
[ "$(nvget mem_off)" = 0 ] && [ "$(nvget core_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] && ok "after the restart the start values are put back" || bad "after restart: $(st)"

echo "== two writers at once: one after the other"
stop; fixture; startu || exit 1
( ask "{\"method\":\"gpu_apply_clock_offsets\",$IDN,\"sclk_offset_mhz\":30}" >"$TMP/a1.json" ) &
p1=$!
ask "{\"method\":\"gpu_apply_clock_offsets\",$IDN,\"memory_offset_mhz\":300}" >"$TMP/a2.json"; wait $p1
js "$TMP/a1.json" 'd["ok"] is True' && js "$TMP/a2.json" 'd["ok"] is True' && [ "$(nvget core_off)" = 30 ] && [ "$(nvget mem_off)" = 300 ] && ok "both changes made, one at a time" || bad "two writers: $(st)"
stop

echo "== the session's return puts SRS's earlier lock back (not just 'removes a lock')"
stop; fixture; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"
startu SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":210,"core_lock_max_mhz":2520'
rm -f "$TMP/hold.out"; $CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_locked_core_clock\",$IDN,\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2000,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 60); do n=$(grep -c '"ok":true' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 2 ] && break; sleep 0.1; done
[ "$(nvget locked)" = 1000-2000 ] && ok "the session locked 1000 .. 2000 MHz over SRS's earlier 210 .. 2520" || bad "session lock: $(st)"
kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
for i in $(seq 1 60); do [ "$(nvget locked)" = 210-2520 ] && break; sleep 0.1; done
[ "$(nvget locked)" = 210-2520 ] && grep -q "min = 210" "$STATE"/nv-lock-* && ok "the client killed: the return put SRS's earlier lock back (210 .. 2520), and its record" || bad "return to earlier lock: $(st)"

if [ -n "$CLI" ]; then
echo "== the command line: bad options, no service, AMD-only features on the NVIDIA card - nothing is sent"
stop; fixture; startu || exit 1
P="--pci 0000:01:00.0"
for args in "--clock-lock 2000:1000" "--clock-lock abc" "--clock-lock 1000:" "--memory-offset 99999999999" "--memory-offset 1e3" \
            "--clock-lock 1000:2000 --clock-unlock" "--voltage-offset -50" "--power-limit 451 --confirm power=451"; do
    mark; "$CLI" burner apply $P $args --yes </dev/null >"$TMP/o.txt" 2>&1; rc=$?
    [ $rc = 2 ] && [ "$(nsets)" = 0 ] || { bad "burner apply $args: exit $rc, NVML: $(sets)"; cat "$TMP/o.txt"; }
done; ok "eight bad option sets (inverted or broken locks, huge or odd numbers, a voltage offset, power above factory): exit 2, nothing sent"
for args in "profile save nvtest $P" "startup set nvtest $P --yes" "find undervolt $P --yes"; do
    mark; "$CLI" burner $args </dev/null >"$TMP/o.txt" 2>&1; rc=$?
    [ $rc != 0 ] && [ "$(nsets)" = 0 ] || { bad "burner $args: exit $rc, NVML: $(sets)"; cat "$TMP/o.txt"; }
done; ok "profiles, the start-up profile and the searches on the NVIDIA card: refused (AMD cards only in this version), nothing sent"
stop
"$CLI" burner apply $P --sclk-offset 10 --yes </dev/null >"$TMP/o.txt" 2>&1; rc=$?
[ $rc = 2 ] && ok "no service: burner apply ends with exit 2 (nothing sent)" || { bad "apply with no service: exit $rc"; cat "$TMP/o.txt"; }
timeout 30 "$CLI" burner curve $P </dev/null >"$TMP/o.txt" 2>&1; rc=$?
[ $rc != 0 ] && [ $rc != 124 ] && ok "no service: burner curve ends with an error (exit $rc), it does not hang" || { bad "curve with no service: exit $rc"; cat "$TMP/o.txt"; }
timeout 30 "$CLI" burner status $P </dev/null >"$TMP/o.txt" 2>&1; rc=$?
[ $rc != 124 ] && ok "no service: burner status answers (exit $rc), it does not hang" || bad "status with no service hung"
fi

echo "== safety"
cat "$LOG" >>"$TMP/all-writes.log" 2>/dev/null
grep -q BLOCKED "$TMP/all-writes.log" 2>/dev/null && { bad "a write to a REAL /sys, /proc/sys or /dev path was tried"; grep BLOCKED "$TMP/all-writes.log"; } || ok "no write to a real /sys, /proc/sys or /dev path was ever tried"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "burnerd-nvidia-scenarios-test: all ok" || echo "burnerd-nvidia-scenarios-test: FAILURES"
exit $fail
