#!/usr/bin/env bash
# tests/burnerd-nvidia-test.sh - srs-burnerd's NVIDIA path (SRS 3.0): every request against a SCRIPTED stand-in for
# NVIDIA's NVML and NVAPI (tests/nvml_stub.c) on a made-up NVIDIA card - ranges, current values, refusals, the factory
# reset, a lost card, wrong ids, a shaped curve, the clock lock, the tuning session's automatic return, the identity
# check, the other NVIDIA tools, the never-load rules, the unit's NVIDIA drop-in. NVIDIA support is UNTESTED on real
# cards: this is the only test there is ("Mock tests pass").
#
#   tests/burnerd-nvidia-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH] [SRS-BURNERD-RELEASE-BUILD]
#
# SAFETY: runs as the normal user; the service is its TEST build on a made-up /sys, /proc and /run in a scratch folder,
# with FAKE-SYSFS.SO preloaded (a write-open of a REAL /sys, /proc/sys or /dev path is refused and logged as BLOCKED: the
# test fails on it). NVML is ONLY the stand-in built here, named by an absolute path (SRS_BURNERD_TEST_NVML_LIB); no real
# libnvidia-ml is ever loaded (the test checks the service's memory map), no /dev/nvidia* is opened, nothing is installed.
# Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}; CLI=${3:-}; REL=${4:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH] [RELEASE-BUILD]"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
[ -n "$CLI" ] && CLI=$(abs "$CLI")
[ -n "$REL" ] && REL=$(abs "$REL")
HERE=$(cd "$(dirname "$0")" && pwd)
TMPTAG=srsnv
. "$HERE/nvidia-test-lib.sh"   # the scratch folder, the made-up /sys, the stand-in NVML and the helpers

echo "== reading: NVML's values for the NVIDIA card only (never for the AMD card)"
fixture
start || exit 1
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'ok' and $NVQ['untested'] is True and $NVQ['core_offset'] == {'current_mhz': 0, 'range_mhz': [-1000, 1000]} and $NVQ['memory_offset'] == {'current_mhz': 0, 'range_mhz': [-2000, 3000]}" "the offsets and NVML's ranges"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["power_limit"] == {"current_w": 450, "range_w": [150, 600], "default_w": 450}' "the power limit: NVML's management limit, its constraints and its default"
jsok "$TMP/c.json" "$NVQ['clock_lock'] == {'range_mhz': [210, 3105], 'srs_min_mhz': None, 'srs_max_mhz': None, 'readable': False} and $NVQ['name'] == 'NVIDIA GeForce RTX 4090 (stub)'" "the lock's range (the supported clocks), SRS's lock: none, a lock is not readable"
jsok "$TMP/c.json" "$NVQ['limits'] == {'core_offset_ceiling_mhz': 300, 'core_offset_suggested_cap_mhz': 150, 'memory_offset_ceiling_mhz': 1000, 'power_ceiling': \"the card's default (factory) limit, as NVML reports it\", 'curve': 'read only', 'allow_lact_override': False}" "SRS's NVIDIA limits: +300 / +150 MHz core, +1000 MHz memory, power never above factory, the curve read only"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["tuning"] == "writable" and d["result"]["gpus"][0]["nvidia"]["can_change"] == ["core_offset", "memory_offset", "power_limit", "clock_lock", "factory_reset"] and d["result"]["gpus"][0]["start_values"] is None and d["result"]["gpus"][0]["auto_return"] == "yes"' "writable: the four NVIDIA values and the factory reset; a session would have its automatic return"
ask '{"method":"gpu_capabilities","pci":"0000:03:00.0"}' >"$TMP/c0.json"
jsok "$TMP/c0.json" '"nvidia" not in d["result"]["gpus"][0]' "the AMD card has no NVIDIA block"
grep -q "nvmlDeviceGetHandleByPciBusId_v2 0000:03:00.0" "$NVLOG" && bad "NVML was asked about the AMD card" || ok "NVML is never asked about the AMD card"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" '"nvidia-tuning-v1" in d["result"]["capabilities"] and d["result"]["protocol_minor"] >= 5' "status: nvidia-tuning-v1, protocol 1.5 or later"
grep -q SERIAL-ASKED "$NVLOG" && bad "the serial number was asked for" || ok "NVML's serial number is never asked for"
grep -q "GPU-00000000-1111" "$TMP/c.json" "$TMP/s.json" && bad "the UUID is in an answer" || ok "the card's UUID is in no answer"

echo "== the changes, in the planner's order, read back"
mark
w gpu_apply_settings '"sclk_offset_mhz":100,"memory_offset_mhz":500,"power_limit_w":400'
did "nvmlDeviceSetClockOffsets type 2 pstate 0 offset 500|nvmlDeviceSetClockOffsets type 0 pstate 0 offset 100|nvmlDeviceSetPowerManagementLimit 400000" "memory offset first, then core, power last"
jsok "$TMP/a.json" 'd["result"]["after"]["sclk_offset_mhz"] == 100 and d["result"]["after"]["memory_offset_mhz"] == 500 and d["result"]["after"]["power_limit_w"] == 400 and d["result"]["untested"] is True and "untested" in d["result"]["note"]' "read back as written; the answer says untested"
[ "$(nvget core_off)" = 100 ] && [ "$(nvget mem_off)" = 500 ] && [ "$(nvget power_mw)" = 400000 ] && ok "the stand-in holds the new values" || bad "stand-in state: $(cat "$NV")"
mark
w gpu_apply_clock_offsets '"sclk_offset_mhz":100'
did "" "the same core offset again: nothing written (NVML reads the card's own value)"
mark
w gpu_apply_clock_offsets '"memory_offset_mhz":-200'
did "nvmlDeviceSetClockOffsets type 2 pstate 0 offset -200" "gpu_apply_clock_offsets with only the memory offset"
mark
w gpu_apply_power_limit '"power_limit_w":450'
did "nvmlDeviceSetPowerManagementLimit 450000" "the power limit back to factory (450 W)"

echo "== the limits (each refused with nothing asked of NVML)"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":200'
refused needs-confirmation "+150 MHz" "core +200 MHz without past_suggested_cap: refused (needs the typed number)"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":200,"past_suggested_cap":true'
did "nvmlDeviceSetClockOffsets type 0 pstate 0 offset 200" "core +200 MHz with past_suggested_cap: written"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":301,"past_suggested_cap":true'
refused above-ceiling "+300 MHz" "core +301 MHz: above SRS's NVIDIA ceiling, refused even when confirmed"
mark; w gpu_apply_clock_offsets '"memory_offset_mhz":1001'
refused above-ceiling "+1000 MHz" "memory +1001 MHz: above SRS's NVIDIA ceiling"
mark; w gpu_apply_clock_offsets '"memory_offset_mhz":-2001'
refused out-of-range "-2000 .. +3000" "memory -2001 MHz: outside NVML's range"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":-1001'
refused out-of-range "-1000 .. +1000" "core -1001 MHz: outside NVML's range"
mark; w gpu_apply_power_limit '"power_limit_w":451,"above_factory_power":true'
refused above-factory "never sets a power limit above factory" "451 W (above factory 450 W): refused even with above_factory_power"
mark; w gpu_apply_power_limit '"power_limit_w":149'
refused out-of-range "150 .. 600 W" "149 W: below NVML's lowest"
mark; w gpu_apply_voltage_offset '"voltage_offset_mv":-50'
refused not-supported "no single voltage offset" "a voltage offset: NVIDIA has none (refused)"
mark; w gpu_apply_memory_clock '"mclk_max_mhz":1500'
refused not-supported "memory clock OFFSET" "a highest memory clock (AMD's): refused, names the offset"
ask "{\"method\":\"gpu_apply_vf_offsets\",$IDN,\"offsets\":\"1:100\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "bad-request" and "unknown method" in d["error"]' "Tux Burner's curve write (gpu_apply_vf_offsets): an unknown method"
ask "{\"method\":\"gpu_apply_locked_core_clock\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2000}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "not-supported" and "NVIDIA settings" in d["error"]' "a clock lock on the AMD card: refused (an NVIDIA setting)"
ask "{\"method\":\"gpu_apply_clock_offsets\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7550\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"memory_offset_mhz\":100}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "not-supported"' "a memory offset on the AMD card: refused"
[ ! -s "$LOG" ] && ok "nothing was written to the made-up AMD card's files" || { bad "AMD files written"; cat "$LOG"; }

echo "== the clock lock: inside the supported clocks, SRS's own record (NVML cannot read it back)"
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":210,"core_lock_max_mhz":2520'
did "nvmlDeviceSetGpuLockedClocks 210 2520" "lock 210 .. 2520 MHz"
jsok "$TMP/a.json" 'd["result"]["after"]["core_lock_min_mhz"] == 210 and d["result"]["after"]["core_lock_max_mhz"] == 2520 and d["result"]["lock_read_back"] is False and "cannot read a clock lock back" in d["result"]["note"]' "the answer: SRS's record of the lock, not read back (said)"
[ "$(nvget locked)" = "210-2520" ] && ok "the stand-in is locked 210 .. 2520" || bad "lock: $(nvget locked)"
ls "$STATE"/nv-lock-* >/dev/null 2>&1 && grep -q "min = 210" "$STATE"/nv-lock-* && ok "the record is kept in the state folder (a restart keeps it)" || bad "no lock record on disk"
caps
jsok "$TMP/c.json" "$NVQ['clock_lock']['srs_min_mhz'] == 210 and $NVQ['clock_lock']['srs_max_mhz'] == 2520" "gpu_capabilities shows SRS's lock"
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":2000,"core_lock_max_mhz":3200'
refused out-of-range "210 .. 3105 MHz" "a lock above the card's highest clock: refused"
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":2520,"core_lock_max_mhz":2000'
refused bad-request "above its highest" "a lock whose lowest is above its highest: refused"
ask "{\"method\":\"gpu_apply_locked_core_clock\",$IDN,\"core_lock_min_mhz\":1000}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and "core_lock_max_mhz is required" in d["error"]' "a lock needs both ends"
stop; start || exit 1
caps
jsok "$TMP/c.json" "$NVQ['clock_lock']['srs_min_mhz'] == 210" "after a restart of the service the lock record is still known (this boot)"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"]["memory_offset_mhz"] == 0 and d["result"]["gpus"][0]["start_values"]["sclk_offset_mhz"] == 0 and d["result"]["gpus"][0]["start_values"]["core_lock_min_mhz"] is None' "  ... and so is how it was, with its NVIDIA values (the start record's new lines read back)"
mark; w gpu_reset_locked_core_clock
did "nvmlDeviceResetGpuLockedClocks" "the lock removed (NVML's reset)"
[ "$(nvget locked)" = none ] && ! ls "$STATE"/nv-lock-* >/dev/null 2>&1 && ok "the card is unlocked and the record is gone" || bad "unlock: $(nvget locked)"

echo "== back to factory settings: every step, in order"
nvstate core_off=120 mem_off=400 power_mw=300000 locked=1000-2000 mem_locked=set
mark; w gpu_reset_defaults
did "nvmlDeviceResetGpuLockedClocks|nvmlDeviceResetMemoryLockedClocks|nvmlDeviceSetClockOffsets type 2 pstate 0 offset 0|nvmlDeviceSetClockOffsets type 0 pstate 0 offset 0|nvmlDeviceSetPowerManagementLimit 450000" "unlock, unlock memory, offsets 0, the default power limit"
[ "$(nvget core_off)" = 0 ] && [ "$(nvget mem_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] && [ "$(nvget locked)" = none ] && [ "$(nvget mem_locked)" = none ] && ok "the stand-in is at factory" || bad "factory: $(cat "$NV")"
nvstate core_off=120 mem_off=400 power_mw=300000 refuse=unlock_mem
mark; w gpu_reset_defaults
js "$TMP/a.json" 'd["ok"] is True and "no memory clock lock to remove" in d["result"]["note"]' && [ "$(nvget core_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] \
    && ok "the memory lock reset answers NOT_SUPPORTED: nothing to remove (a note, not a failure); the other steps ran" || { bad "reset, memory lock not supported"; cat "$TMP/a.json"; cat "$NV"; }
nvstate core_off=120 mem_off=400 power_mw=300000 refuse=unlock,unlock_mem
mark; w gpu_reset_defaults
js "$TMP/a.json" 'd["ok"] is True and "no core clock lock to remove" in d["result"]["note"] and "no memory clock lock to remove" in d["result"]["note"]' && [ "$(nvget core_off)" = 0 ] && [ "$(nvget mem_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] \
    && ok "both lock resets NOT_SUPPORTED and SRS holds no lock: back to factory works (said: nothing to remove)" || { bad "reset, both locks not supported"; cat "$TMP/a.json"; }
nvstate core_off=120 mem_off=400 power_mw=300000 refuse=unlock_mem refuse_code=4
mark; w gpu_reset_defaults
js "$TMP/a.json" 'd["ok"] is False and d["code"] == "write-failed" and "not fully work" in d["error"] and "Nothing is undone" in d["error"]' && [ "$(nvget core_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] \
    && ok "a lock reset refused for another reason (NO_PERMISSION): a failure, the other steps still ran, nothing undone, said plainly" || { bad "partial reset"; cat "$TMP/a.json"; cat "$NV"; }
nvstate
mark; w gpu_apply_locked_core_clock '"core_lock_min_mhz":1000,"core_lock_max_mhz":2000'
nvset refuse=unlock
mark; w gpu_reset_defaults
js "$TMP/a.json" 'd["ok"] is False and d["code"] == "write-failed" and "remove the core clock lock" in d["error"]' && [ "$(nvget locked)" = 1000-2000 ] && grep -q "min = 1000" "$STATE"/nv-lock-* \
    && ok "SRS holds a lock record and NVML says it cannot remove locks: a failure (SRS set one), the record is kept" || { bad "reset with SRS's lock not removable"; cat "$TMP/a.json"; }
nvset refuse=; mark; w gpu_reset_locked_core_clock
echo "== the power limit in milliwatts: never above NVML's exact default, back to factory writes it exactly"
nvstate power_mw=300000 power_default_mw=320600
caps
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["power_limit"]["default_w"] == 320' "a default of 320.6 W is shown as 320 W (rounded down, never above)"
mark; w gpu_apply_power_limit '"power_limit_w":321'
refused above-factory "factory limit" "321 W: above the exact default 320600 mW (it used to round to 321 W and pass)"
mark; w gpu_apply_power_limit '"power_limit_w":320'
did "nvmlDeviceSetPowerManagementLimit 320000" "320 W: below the exact default, written"
mark; w gpu_reset_defaults
did "nvmlDeviceResetGpuLockedClocks|nvmlDeviceResetMemoryLockedClocks|nvmlDeviceSetClockOffsets type 2 pstate 0 offset 0|nvmlDeviceSetClockOffsets type 0 pstate 0 offset 0|nvmlDeviceSetPowerManagementLimit 320600" "back to factory: NVML's default exactly, 320600 mW"
nvstate power_mw=4294967295 power_min_mw=4294967100 power_max_mw=4294967295 power_default_mw=4294967295
caps
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["power_limit"]["current_w"] is None and d["result"]["gpus"][0]["power_limit"]["range_w"] is None' "power values near 2^32 mW are not believed (no wrap-around to 0 W)"
nvstate power_mw=450 power_min_mw=150 power_max_mw=600 power_default_mw=450
caps
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["power_limit"]["current_w"] is None and d["result"]["gpus"][0]["power_limit"]["range_w"] is None' "a library that answers watts instead of milliwatts: no power range (not '1 .. 0 W')"
nvstate core_min=-2147483648 core_max=-2147483648 graphics_clocks=4294967295,0,2147483648 max_graphics_mhz=-1
caps
jsok "$TMP/c.json" "$NVQ['core_offset']['range_mhz'] is None and $NVQ['clock_lock']['range_mhz'] is None" "an INT_MIN offset range and clocks of 0 or above 2^31 MHz are not believed"

echo "== failures: refused by NVML, read-back mismatch, a lost card, another card"
nvstate refuse=set_power refuse_code=4
mark; w gpu_apply_settings '"sclk_offset_mhz":50,"power_limit_w":350'
js "$TMP/a.json" 'd["ok"] is False and d["code"] == "write-failed" and "no permission" in d["error"] and "earlier values were put back" in d["error"]' && [ "$(nvget core_off)" = 0 ] \
    && ok "NVML refuses the power limit (no permission): the core offset written before it is put back to 0" || { bad "refused power"; cat "$TMP/a.json"; cat "$NV"; }
nvstate ignore=set_core
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":60'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "read-back" and "reads +0 MHz, not +60 MHz" in d["error"]' "NVML takes the offset but the card reads another: read-back error"
nvstate lost_after=1
mark; w gpu_apply_settings '"sclk_offset_mhz":40,"memory_offset_mhz":100'
jsok "$TMP/a.json" 'd["ok"] is False and "lost or in need of a reset" in d["error"] and "Nothing more was written" in d["error"]' "the card is lost after the first change: stopped, nothing more written (not even the earlier values), said"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":10'
js "$TMP/a.json" 'd["ok"] is False and d["code"] in ("reset-wait", "nvml-unavailable")' && [ "$(nsets)" = 0 ] && ok "right after: no change is written (the quiet wait, or NVML cannot read it)" || { bad "after lost"; cat "$TMP/a.json"; }
ask '{"method":"gpu_reset_events","pci":"0000:01:00.0"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'any(e["kind"] == "gpu-lost" and e["wedged"] == "NVML" for e in d["result"]["events"])' "the reset watch lists a gpu-lost event (NVML)"
for i in 1 2 3 4 5; do caps; done
ask '{"method":"gpu_reset_events","pci":"0000:01:00.0"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'sum(1 for e in d["result"]["events"] if e["kind"] == "gpu-lost") == 1' "  ... a card that stays lost: one event in 5 s, not one per question (the list is not flooded)"
stop
nvstate pci_device_id=0x270410de
start || exit 1
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":10'
js "$TMP/a.json" 'd["ok"] is False and d["code"] in ("nvml-unavailable", "wrong-card") and "another card" in d["error"]' && [ "$(nsets)" = 0 ] && ok "NVML names another card at that address than the kernel: refused, nothing asked" || { bad "wrong ids"; cat "$TMP/a.json"; }
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'another card' in $NVQ['why'] and d['result']['gpus'][0]['tuning'] == 'read-only'" "gpu_capabilities: NVML unavailable for this card, why, read-only"
nvstate
mark
ask "{\"method\":\"gpu_apply_clock_offsets\",\"pci\":\"0000:01:00.0\",\"vendor_id\":\"0x10de\",\"device_id\":\"0x2685\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"sclk_offset_mhz\":10}" >"$TMP/a.json"
refused wrong-card "is not the one the request names" "the request names other ids than the card's: refused before NVML"

echo "== a curve shaped by another program; the curve read"
nvstate curve=shaped
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":30'
refused curve-shaped "shaped by another program" "an offset while another program shaped the curve: refused"
mark; w gpu_apply_power_limit '"power_limit_w":420'
did "nvmlDeviceSetPowerManagementLimit 420000" "the power limit still works (no offset)"
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is True and d["result"]["shaped"] is True and d["result"]["read_only"] is True and len(d["result"]["points"]) == 12 and d["result"]["points"][0]["voltage_mv"] == 700.0 and d["result"]["points"][0]["clock_mhz"] == 900.0' "gpu_vf_snapshot: 12 points, read only, shaped"
nvstate
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["result"]["shaped"] is False' "a flat curve: not shaped"
grep -q "NVAPI-UNKNOWN 0x0733e009" "$NVLOG" && bad "the curve WRITE interface was asked for" || ok "the curve's write interface (0x0733e009) is never asked for"
grep -q "bad version" "$NVLOG" && bad "an NVAPI struct with a wrong version" || ok "every NVAPI struct had the version the driver expects"
nvstate curve=none
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
jsok "$TMP/a.json" 'd["ok"] is True and "could not read the card" in d["result"]["note"]' "no NVAPI: the offset is written and the answer says the curve could not be checked"
ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and d["code"] == "curve-unavailable"' "no NVAPI: gpu_vf_snapshot says the curve is unavailable"
ask '{"method":"gpu_vf_snapshot","pci":"0000:03:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and d["code"] == "not-supported"' "gpu_vf_snapshot on the AMD card: refused"
ask '{"method":"gpu_vf_snapshot"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and "pci is required" in d["error"]' "gpu_vf_snapshot needs pci"

echo "== the gates: LACT, other NVIDIA tools, a sleeping card"
nvstate
: >"$R/run/lactd.sock"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
refused lact-running "LACT is running" "LACT runs: refused"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20,"override_lact":true'
refused lact-running "switched off for this" "LACT runs, test anyway but root did not allow it: refused"
rm -f "$R/run/lactd.sock"
for t in gwe nvidia-settings; do
    printf '%s\n' "$t" >"$R/proc/4242/comm"
    mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
    refused other-service "is running" "$t runs: refused"
done
printf 'gwenview\n' >"$R/proc/4242/comm"
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":25'
did "nvmlDeviceSetClockOffsets type 0 pstate 0 offset 25" "gwenview (an image viewer, not GreenWithEnvy) does not count"
rm -f "$R/proc/4242/comm"
printf 'suspended\n' >"$DRM/card1/device/power/runtime_status"
mark; caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'not-read'" "a sleeping NVIDIA card: NVML is not asked (it would wake it)"
grep -q "nvmlDeviceGetHandleByPciBusId_v2 0000:01:00.0" "$NVLOG" && bad "NVML asked about the sleeping card" || ok "... and NVML was not asked"
w gpu_apply_clock_offsets '"sclk_offset_mhz":20'
refused asleep "asleep" "a change on the sleeping card: refused"
printf 'active\n' >"$DRM/card1/device/power/runtime_status"

echo "== the tuning session's automatic return (and how it was)"
stop
nvstate core_off=50 mem_off=100 power_mw=420000
rm -f "$STATE"/start-* "$STATE"/session 2>/dev/null
start SRS_BURNERD_TEST_HEARTBEAT_MS=400 SRS_BURNERD_TEST_QUIET_MS=300 || exit 1
$CL hold "$SOCK" "$TMP/hold.out" 0 "{\"method\":\"tuning_session_begin\",$IDN}" \
    "{\"method\":\"gpu_apply_settings\",$IDN,\"sclk_offset_mhz\":120,\"memory_offset_mhz\":600,\"power_limit_w\":300,\"session\":\"@TOKEN@\"}" \
    "{\"method\":\"gpu_apply_locked_core_clock\",$IDN,\"core_lock_min_mhz\":1000,\"core_lock_max_mhz\":2000,\"session\":\"@TOKEN@\"}" &
HPID=$!
for i in $(seq 1 60); do n=$(grep -c '"ok"' "$TMP/hold.out" 2>/dev/null); [ "${n:-0}" -ge 3 ] && break; sleep 0.1; done
head -1 "$TMP/hold.out" >"$TMP/b.json"
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["auto_return"] is True and d["result"]["start"]["sclk_offset_mhz"] == 50 and d["result"]["start"]["memory_offset_mhz"] == 100 and d["result"]["start"]["power_limit_w"] == 420 and d["result"]["start"]["core_lock_min_mhz"] is None' "session begun: its start values are NVML's (core +50, memory +100, 420 W, no lock of SRS)"
[ "$(nvget core_off)" = 120 ] && [ "$(nvget locked)" = 1000-2000 ] && ok "the session's changes are on the stand-in card" || bad "session changes: $(cat "$NV")"
kill -9 "$HPID"; wait "$HPID" 2>/dev/null; HPID=
for i in $(seq 1 80); do [ "$(nvget core_off)" = 50 ] && [ "$(nvget locked)" = none ] && break; sleep 0.1; done
[ "$(nvget core_off)" = 50 ] && [ "$(nvget mem_off)" = 100 ] && [ "$(nvget power_mw)" = 420000 ] && [ "$(nvget locked)" = none ] \
    && ok "the client killed: after the quiet wait the service put the start values back (offsets, power) and removed its lock" || { bad "automatic return: $(cat "$NV")"; tail -5 "$TMP/daemon.log"; }
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' "status: the last return worked"
caps
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"]["sclk_offset_mhz"] == 50 and d["result"]["gpus"][0]["start_values"]["memory_offset_mhz"] == 100' "how it was: the values before SRS's first change"
grep -q "GPU-00000000" "$TMP/daemon.log" "$STATE"/* 2>/dev/null && bad "the UUID is in the log or the state folder" || ok "the UUID is in no log line and no state file"

echo "== a card that starts above factory power (another program's 500 W): no automatic return without NO RETURN; restore start skips it"
stop
nvstate power_mw=500000
rm -f "$STATE"/start-* "$STATE"/session 2>/dev/null
start || exit 1
ask "{\"method\":\"tuning_session_begin\",$IDN}" >"$TMP/b.json"
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "no-auto-return" and "factory" in d["error"]' "a session on it: no-auto-return (500 W cannot be written back), as for an AMD value outside the limits"
ask "{\"method\":\"gpu_capabilities\",\"pci\":\"0000:01:00.0\"}" >"$TMP/c.json"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "no"' "  ... gpu_capabilities says auto_return no"
mark; w gpu_apply_settings '"sclk_offset_mhz":40,"power_limit_w":400'
did "nvmlDeviceSetClockOffsets type 0 pstate 0 offset 40|nvmlDeviceSetPowerManagementLimit 400000" "  ... a change without a session still works (+40 MHz, down to 400 W)"
if [ -n "$CLI" ]; then
    export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config
    mkdir -p "$XDG_CONFIG_HOME/srs"; printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-11-26\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    mark; "$CLI" burner restore start --pci 0000:01:00.0 --yes </dev/null >"$TMP/rs.txt" 2>&1; rc=$?
    # (RTM review L33: exit 1 - not fully back on how it was, said plainly)
    [ $rc = 1 ] && grep -q "500 W, above this card's factory limit" "$TMP/rs.txt" && grep -q "Not fully back" "$TMP/rs.txt" && [ "$(nvget core_off)" = 0 ] && [ "$(nvget power_mw)" = 400000 ] \
        && ok "burner restore start: the offset goes back, the 500 W is not written back (said), the card keeps 400 W; exit 1 (not fully back)" || { bad "restore start above factory: exit $rc"; cat "$TMP/rs.txt"; }
fi

echo "== the start-up profile: refused for NVIDIA"
ask "{\"method\":\"set_boot_profile\",$IDN,\"name\":\"nv\",\"power_limit_w\":400}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "not-supported" and "AMD cards only" in d["error"]' "set_boot_profile on the NVIDIA card: refused (untested settings never at start-up)"

echo "== never load: no stand-in named, a release build, an AMD-only PC"
stop
nvstate
start SRS_BURNERD_TEST_NVML_LIB= SRS_BURNERD_TEST_NVAPI_LIB= || exit 1
: >"$NVLOG"
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'none was named' in $NVQ['why']" "the test build with no stand-in named: NVML is not loaded, it says why"
[ ! -s "$NVLOG" ] && ok "... and nothing NVML-like was called" || bad "NVML called without a stand-in"
: >"$TMP/maps.bad"; NV_MAPS_CHECKED=0
nv_maps_check "$DPID" "$TMP/maps.bad"; [ "$NV_MAPS_CHECKED" = 1 ] && [ ! -s "$TMP/maps.bad" ] && ok "no real NVIDIA / CUDA library in the service's memory (the real files, links resolved: $(echo $NV_REAL | wc -w) names)" || { bad "a real NVIDIA library is mapped into the test service (or its map was not read)"; cat "$TMP/maps.bad"; }
stop
rm -rf "$DRM/card1"
start || exit 1
caps >/dev/null; ask '{"method":"gpu_capabilities"}' >"$TMP/c.json"
grep -q "nvml_stub" "/proc/$DPID/maps" && bad "the stand-in was loaded on a PC with no NVIDIA card" || ok "an AMD-only PC: NVML is never loaded (not even the stand-in)"
stop
echo "== NVML must be the loaded NVIDIA driver's own, in a root-only file (3.0 phase 11 triple check)"
fixture
printf '555.55\n' >"$R/sys/module/nvidia/version"
start || exit 1
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'driver version 999.99' in $NVQ['why'] and '555.55' in $NVQ['why'] and d['result']['gpus'][0]['tuning'] == 'read-only'" "a driver version that is not the nvidia kernel module's: NVML is not used (another program's libnvidia-ml, or a driver updated without a restart)"
mark; caps; caps; caps
[ "$(grep -c nvmlInit_v2 "$NVLOG")" = 0 ] && ok "  ... and it is not loaded and started again for every question (the failure is kept for 5 s)" || { bad "NVML started again at once"; grep -c nvmlInit "$NVLOG"; }
mark; w gpu_apply_clock_offsets '"sclk_offset_mhz":10'
refused nvml-unavailable "not this driver's own" "  ... a change is refused, nothing asked of NVML"
stop; rm -f "$R/sys/module/nvidia/version"; start || exit 1
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'kernel module' in $NVQ['why'] and 'cannot be read' in $NVQ['why']" "no /sys/module/nvidia/version: NVML is not used (cannot be checked)"
stop; printf '999.99\n' >"$R/sys/module/nvidia/version"; chmod 775 "$STUB"; start || exit 1
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'only root may change' in $NVQ['why']" "a library file others may write: not used"
chmod 755 "$STUB"; sleep 5.5; mark; caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'only root may change' in $NVQ['why']" "  ... and not loaded again (its start-up code would run as root again) until the service starts again - not even after 5 s"
! grep -q nvmlInit_v2 "$NVLOG" && ok "  ... (no NVML call at all)" || bad "  ... the distrusted library was used again"
stop; start || exit 1; caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'ok'" "  ... after a restart of the service, with the file fixed: used"
stop; chmod 755 "$STUB"; mkdir -p "$TMP/wlib"; cp "$STUB" "$TMP/wlib/libnvml_stub.so"; chmod 755 "$TMP/wlib/libnvml_stub.so"; chmod 777 "$TMP/wlib"
start SRS_BURNERD_TEST_NVML_LIB="$TMP/wlib/libnvml_stub.so" || exit 1
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'unavailable' and 'only root may change' in $NVQ['why']" "a library in a folder others may write in: not used"
stop; rm -rf "$TMP/wlib"
echo "== gpu_vf_snapshot waits for the agreement (it loads NVAPI as root)"
fixture
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
start || exit 1
mark; ask '{"method":"gpu_vf_snapshot","pci":"0000:01:00.0"}' >"$TMP/v.json"
jsok "$TMP/v.json" 'd["ok"] is False and d["code"] == "no-agreement" and "NVAPI" in d["error"]' "no agreement: gpu_vf_snapshot is refused"
! grep -q "NvAPI_Initialize" "$NVLOG" && ok "  ... and NVAPI was not started" || bad "NVAPI started without the agreement"
caps
jsok "$TMP/c.json" "$NVQ['nvml'] == 'ok'" "  ... reading the card through NVML still works without it"
stop; printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"
echo "== the release build's loading path: NVML found by soname through the loader's search path (a test link with a soname of its own)"
if "$CC" -std=c11 -Wall -Wextra -Werror -Wno-format-truncation -D_DEFAULT_SOURCE -DBN_NVML_SONAME='"libsrs-test-nvml.so.1"' -DBN_NVAPI_SONAME='"libsrs-test-nvapi.so.1"' \
       -I"$HERE/.." -o "$TMP/rel-harness" "$HERE/nvml_release_harness.c" "$HERE/../burner_nvml.c" "$HERE/../burner_card.c" -ldl -lpthread; then
    mkdir -p "$TMP/rlib"; chmod 755 "$TMP/rlib"; cp "$STUB" "$TMP/rlib/libsrs-test-nvml.so.1"; chmod 755 "$TMP/rlib/libsrs-test-nvml.so.1"
    fixture
    env -u NVML_STUB_LOG LD_LIBRARY_PATH="$TMP/rlib" "$TMP/rel-harness" "$R" >"$TMP/rh.txt" 2>&1
    grep -qx "nv 1" "$TMP/rh.txt" && grep -qx "core 0 -1000 1000" "$TMP/rh.txt" && grep -qx "power 450 default 450 default_mw 450000" "$TMP/rh.txt" \
        && ! grep "^map: " "$TMP/rh.txt" | grep -vqF "$TMP/rlib/libsrs-test-nvml.so.1" \
        && ok "test_build 0: dlopen by soname found the scratch copy only (the release code path), checked it and read the card" || { bad "release loading path"; cat "$TMP/rh.txt"; }
    printf '1.0\n' >"$R/sys/module/nvidia/version"
    env -u NVML_STUB_LOG LD_LIBRARY_PATH="$TMP/rlib" "$TMP/rel-harness" "$R" >"$TMP/rh.txt" 2>&1
    grep -qx "nv -1" "$TMP/rh.txt" && grep -q "not this driver's own" "$TMP/rh.txt" && ok "  ... the same path with another driver version: refused" || { bad "release path version check"; cat "$TMP/rh.txt"; }
    env -u NVML_STUB_LOG LD_LIBRARY_PATH="$TMP/nonexistent" "$TMP/rel-harness" "$R" >"$TMP/rh.txt" 2>&1
    grep -qx "nv -1" "$TMP/rh.txt" && grep -q "not installed or could not be loaded" "$TMP/rh.txt" && ! grep -q "^map: " "$TMP/rh.txt" && ok "  ... no such library on the search path: says so, nothing mapped" || { bad "release path, no library"; cat "$TMP/rh.txt"; }
else bad "build the release-path harness"; fi
if [ -n "$REL" ]; then
    env SRS_TESTING=1 SRS_BURNERD_TEST_NVML_LIB="$STUB" "$REL" --paths >"$TMP/rel" 2>&1
    grep -q "libnvidia-ml.so.1, libnvidia-api.so.1 (only for an NVIDIA card)" "$TMP/rel" && ! grep -q nvml_stub "$TMP/rel" && ok "the release build ignores SRS_BURNERD_TEST_NVML_LIB (system sonames only)" || { bad "release build paths"; cat "$TMP/rel"; }
    grep -q "drop-in /etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" "$TMP/rel" && ok "the release build's drop-in place is /etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" || bad "drop-in path"
fi

if [ -n "$CLI" ]; then
echo "== the command line: burner status / plan / apply / curve / restore on the NVIDIA card"
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$XDG_CONFIG_HOME/srs"
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-26\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
fixture
rm -f "$STATE"/start-* "$STATE"/nv-lock-*   # "how it was" of the session above is this boot's too: begin afresh
start || exit 1
T() { "$CLI" burner "$@" </dev/null; }
T status --pci 0000:01:00.0 >"$TMP/st.txt" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "UNTESTED" "$TMP/st.txt" && grep -q "NVIDIA NVML" "$TMP/st.txt" && grep -q "Core Clock Offset" "$TMP/st.txt" && grep -q "Memory Clock Offset" "$TMP/st.txt" \
    && grep -q "never sets more on an NVIDIA card" "$TMP/st.txt" && ok "burner status: the NVIDIA card's values, its limits, UNTESTED said" || { bad "status: exit $rc"; cat "$TMP/st.txt"; }
T status --pci 0000:01:00.0 --json >"$TMP/st.json" 2>&1
jsok "$TMP/st.json" 'd["nvidia"]["untested"] is True and d["nvidia"]["nvml"] == "ok" and d["nvidia"]["core_offset_range_mhz"] == [-1000, 1000] and d["gpu"]["backend"] == "srs-burnerd-nvidia" and d["ranges"]["power_cap_w"] == [150, 600]' "burner status --json: the nvidia block, NVML's ranges and power limit"
grep -q "GPU-00000000" "$TMP/st.txt" "$TMP/st.json" && bad "the UUID in status" || ok "no UUID in status"
T plan --pci 0000:01:00.0 --sclk-offset 100 --memory-offset 500 --power-limit 400 >"$TMP/p.txt" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "1. memory clock offset +500 MHz" "$TMP/p.txt" && grep -q "2. core clock offset +100 MHz" "$TMP/p.txt" && grep -q "3. power limit 400 W" "$TMP/p.txt" \
    && ok "burner plan: the service's own order (memory, core, power)" || { bad "plan: exit $rc"; cat "$TMP/p.txt"; }
T plan --pci 0000:01:00.0 --power-limit 500 --json >"$TMP/p.json" 2>&1; rc=$?
[ $rc = 1 ] && js "$TMP/p.json" 'd["refused"]["code"] == "above-factory"' && ok "burner plan: above factory refused (exit 1), as the service would" || { bad "plan above factory: exit $rc"; cat "$TMP/p.json"; }
mark
T apply --pci 0000:01:00.0 --sclk-offset 200 --yes >"$TMP/ap.txt" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "confirm clock=200" "$TMP/ap.txt" && [ "$(nsets)" = 0 ] && ok "apply +200 MHz without --confirm: exit 2, asks for clock=200, nothing sent" || { bad "apply no confirm: exit $rc"; cat "$TMP/ap.txt"; }
T apply --pci 0000:01:00.0 --sclk-offset 200 --confirm clock=200 --yes >"$TMP/ap.txt" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "UNTESTED" "$TMP/ap.txt" && grep -q "What can go wrong" "$TMP/ap.txt" && [ "$(nvget core_off)" = 200 ] && ok "apply +200 MHz with --confirm clock=200: the warning (UNTESTED, what can go wrong), written" || { bad "apply confirm: exit $rc"; cat "$TMP/ap.txt"; }
T apply --pci 0000:01:00.0 --memory-offset 400 --power-limit 380 --yes >"$TMP/ap.txt" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(nvget mem_off)" = 400 ] && [ "$(nvget power_mw)" = 380000 ] && grep -q "Lower the power limit to 380 W" "$TMP/ap.txt" && ok "apply memory +400 and 380 W: both written, the power warning says lower" || { bad "apply mem/power: exit $rc"; cat "$TMP/ap.txt"; }
T apply --pci 0000:01:00.0 --clock-lock 1000:2520 --yes >"$TMP/ap.txt" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(nvget locked)" = 1000-2520 ] && grep -q "Lock the core clock between 1000 and 2520 MHz" "$TMP/ap.txt" && ok "apply --clock-lock 1000:2520: the lock warning, locked" || { bad "apply lock: exit $rc"; cat "$TMP/ap.txt"; }
T apply --pci 0000:03:00.0 --memory-offset 100 --yes >"$TMP/ap.txt" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "NVIDIA settings" "$TMP/ap.txt" && ok "a memory offset for the AMD card: refused by the command line (exit 2)" || { bad "AMD mem offset: exit $rc"; cat "$TMP/ap.txt"; }
T curve --pci 0000:01:00.0 >"$TMP/cv.txt" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "read only" "$TMP/cv.txt" && grep -q "700.0 mV" "$TMP/cv.txt" && grep -q "no way to change this curve" "$TMP/cv.txt" && ok "burner curve: the points, read only" || { bad "curve: exit $rc"; cat "$TMP/cv.txt"; }
T curve --pci 0000:01:00.0 --json >"$TMP/cv.json" 2>&1
jsok "$TMP/cv.json" 'd["read_only"] is True and len(d["points"]) == 12' "burner curve --json"
T curve --pci 0000:03:00.0 >"$TMP/cv.txt" 2>&1; rc=$?
[ $rc = 2 ] && ok "burner curve on the AMD card: exit 2" || bad "curve AMD: exit $rc"
T restore start --pci 0000:01:00.0 --yes >"$TMP/rs.txt" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(nvget core_off)" = 0 ] && [ "$(nvget mem_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] && [ "$(nvget locked)" = none ] \
    && ok "restore start: the values before SRS's first change (offsets 0, 450 W, the lock removed)" || { bad "restore start: exit $rc"; cat "$TMP/rs.txt"; cat "$NV"; }
nvstate core_off=50 mem_off=-100 power_mw=300000
T restore stock --pci 0000:01:00.0 --yes >"$TMP/rs.txt" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "NVML" "$TMP/rs.txt" && [ "$(nvget core_off)" = 0 ] && [ "$(nvget power_mw)" = 450000 ] && ok "restore stock: NVML's resets (the factory text names NVML)" || { bad "restore stock: exit $rc"; cat "$TMP/rs.txt"; }
stop
fi

echo "== set-up: the unit's NVIDIA drop-in only on a PC with an NVIDIA card, in two forms (the agreement decides)"
DROP=$TMP/dropin/srs-burnerd.service.d/50-srs-nvidia.conf
mkdir -p "$TMP/dropin"; chmod 755 "$TMP/dropin"
fixture
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"   # no agreement yet
: >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$DROP" ] && grep -qx 'PrivateDevices=no' "$DROP" && grep -qx 'DevicePolicy=closed' "$DROP" && grep -qx 'DeviceAllow=/dev/nvidiactl rw' "$DROP" \
    && ! grep -q '^CapabilityBoundingSet' "$DROP" && ! grep -q '^SystemCallFilter' "$DROP" && grep -q "refuses every NVIDIA change until the" "$TMP/su" && grep -q "UNTESTED" "$TMP/su" \
    && grep -q "daemon-reload" "$TMP/systemctl.log" && grep -q "try-restart -- srs-burnerd.service" "$TMP/systemctl.log" \
    && ok "--setup before the agreement: the drop-in gives the NVIDIA device files ONLY (no capability line; the unit holds CAP_SYS_ADMIN itself since 4.2.2), daemon-reload, a running service restarted, said untested" || { bad "setup drop-in (no agreement): exit $rc"; cat "$TMP/su"; cat "$DROP" 2>/dev/null; }
n=$(grep -cvE '^#|^\[Service\]$|^PrivateDevices=no$|^DevicePolicy=closed$|^DeviceAllow=/dev/nvidia(ctl|[0-7]) rw$' "$DROP")
[ "$n" = 0 ] && ok "  ... it holds nothing else" || { bad "the drop-in has $n other lines"; cat "$DROP"; }
ino=$(stat -c '%i %Y' "$DROP"); : >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(stat -c '%i %Y' "$DROP")" = "$ino" ] && ! grep -q "daemon-reload\|try-restart" "$TMP/systemctl.log" \
    && ok "a second --setup that changes nothing: the drop-in is not written again, no daemon-reload, no restart of a running service" || { bad "second setup: exit $rc"; cat "$TMP/systemctl.log"; }
: >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx 'CapabilityBoundingSet=CAP_SYS_ADMIN' "$DROP" && ! grep -q '^SystemCallFilter' "$DROP" && grep -q "a CAP_SYS_ADMIN line" "$TMP/su" \
    && grep -q "daemon-reload" "$TMP/systemctl.log" && grep -q "try-restart -- srs-burnerd.service" "$TMP/systemctl.log" \
    && ok "--setup --accept-agreement=1: the drop-in now adds the CAP_SYS_ADMIN line (no capset: nothing drops the capability any more), reload and restart" || { bad "setup drop-in (agreement): exit $rc"; cat "$TMP/su"; cat "$DROP"; }
n=$(grep -cvE '^#|^\[Service\]$|^PrivateDevices=no$|^DevicePolicy=closed$|^DeviceAllow=/dev/nvidia(ctl|[0-7]) rw$|^CapabilityBoundingSet=CAP_SYS_ADMIN$' "$DROP")
[ "$n" = 0 ] && ok "  ... it holds nothing else" || { bad "the drop-in has $n other lines"; cat "$DROP"; }
grep -q "^# TRIPWIRE: the unit holds CAP_SYS_ADMIN (4.2.2, with or without this file), so NEVER add @mount (or any mount-related" "$DROP" && grep -q "SystemCallFilter=~@keyring open_tree or (4.3) SystemCallFilter=~setns unshare io_uring_setup ... lines" "$DROP" && ok "  ... its TRIPWIRE comment (never @mount or open_tree, never drop RestrictNamespaces=, ~@privileged, ~@keyring open_tree or the 4.3 ~setns unshare io_uring_... line)" || bad "no TRIPWIRE in the drop-in"
U=$HERE/../srs-burnerd.service.in
grep -qx 'RestrictNamespaces=yes' "$U" && grep -qx 'SystemCallFilter=~@privileged @resources' "$U" && grep -qx 'SystemCallFilter=@system-service' "$U" \
    && grep -qx 'SystemCallFilter=~@keyring open_tree' "$U" && grep -q "NEVER remove the SystemCallFilter=~@privileged or ~@keyring open_tree lines" "$U" \
    && grep -qx 'SystemCallFilter=~setns unshare io_uring_setup io_uring_enter io_uring_register userfaultfd process_vm_readv process_vm_writev name_to_handle_at' "$U" \
    && grep -q "or the fourth line (~setns unshare io_uring_setup ...), and NEVER remove RestrictNamespaces=yes" "$U" \
    && ! grep -E '^SystemCallFilter=' "$U" | grep -q '@mount' && grep -q "^# TRIPWIRE: this unit holds CAP_SYS_ADMIN" "$U" && grep -q "NEVER add @mount" "$U" \
    && ok "the unit keeps the lines CAP_SYS_ADMIN's sandbox depends on (RestrictNamespaces=yes, ~@privileged, ~@keyring open_tree, the 4.3 ~setns unshare io_uring_... line, no @mount) and its TRIPWIRE says so" || bad "the unit's TRIPWIRE lines"
if command -v systemd-analyze >/dev/null; then   # the unit with the drop-in, parsed (nothing is installed or started)
    mkdir -p "$TMP/unit/srs"; printf '#!/bin/sh\nexit 0\n' >"$TMP/unit/srs/srs-burnerd"; chmod 755 "$TMP/unit/srs/srs-burnerd"
    sed "s|@LIBDIR@|$TMP/unit|g" "$HERE/../srs-burnerd.service.in" >"$TMP/unit/srs-burnerd.service"; cp "$HERE/../srs-burnerd.socket" "$TMP/unit/"
    mkdir -p "$TMP/unit/srs-burnerd.service.d"; cp "$DROP" "$TMP/unit/srs-burnerd.service.d/"
    (cd "$TMP/unit" && SYSTEMD_UNIT_PATH=$TMP/unit: timeout 60 systemd-analyze verify --man=no srs-burnerd.service) >"$TMP/verify" 2>&1 \
        && [ ! -s "$TMP/verify" ] && ok "systemd-analyze verify: the unit with the NVIDIA drop-in (with CAP_SYS_ADMIN) parses cleanly" || { bad "systemd-analyze verify"; cat "$TMP/verify"; }
else echo "  skip  systemd-analyze"; fi
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1
grep -qx 'CapabilityBoundingSet=CAP_SYS_ADMIN' "$DROP" && ok "--setup without --accept-agreement keeps an accepted agreement, and the capability" || bad "agreement not kept"
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; : >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1
! grep -q '^CapabilityBoundingSet' "$DROP" && grep -q "daemon-reload" "$TMP/systemctl.log" && ok "the agreement not kept (a settings file without it): --setup takes CAP_SYS_ADMIN away again" || { bad "capability kept without agreement"; cat "$DROP"; }
echo "== set-up: the drop-in's failures warn and set-up goes on"
chmod 775 "$TMP/dropin/srs-burnerd.service.d"; : >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "must be a folder that belongs to root" "$TMP/su" && grep -q "WARNING: the unit's NVIDIA drop-in" "$TMP/su" && grep -q "set-up goes on" "$TMP/su" \
    && grep -q "enable --now -- srs-burnerd.socket" "$TMP/systemctl.log" && grep -q "agreement = 1" "$CONF" && ! grep -q '^CapabilityBoundingSet' "$DROP" \
    && ok "a drop-in folder others may write in: not written, a warning, the set-up goes on (settings written, service switched on)" || { bad "drop-in folder writable: exit $rc"; cat "$TMP/su"; }
chmod 755 "$TMP/dropin/srs-burnerd.service.d"
mv "$TMP/dropin/srs-burnerd.service.d" "$TMP/dropin/real.d"; ln -s real.d "$TMP/dropin/srs-burnerd.service.d"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "must be a folder" "$TMP/su" && ! grep -q '^CapabilityBoundingSet' "$TMP/dropin/real.d/50-srs-nvidia.conf" && ok "a drop-in folder that is a symbolic link: not followed, a warning, set-up goes on" || { bad "symlinked drop-in folder: exit $rc"; cat "$TMP/su"; }
rm -f "$TMP/dropin/srs-burnerd.service.d"; mv "$TMP/dropin/real.d" "$TMP/dropin/srs-burnerd.service.d"
SRS_BURNERD_TEST_DROPIN=$TMP/nonexistent-parent/srs-burnerd.service.d/50-srs-nvidia.conf "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "cannot make" "$TMP/su" && grep -q "set-up goes on" "$TMP/su" && ok "no folder for the drop-in (no /etc/systemd/system): a warning, set-up goes on (exit 0)" || { bad "no drop-in parent: exit $rc"; cat "$TMP/su"; }
printf '#!/bin/sh\necho "$*" >>"%s"\ncase "$1" in daemon-reload) exit 1 ;; esac\nexit 0\n' "$TMP/systemctl2.log" >"$TMP/failing-systemctl.sh"; chmod 755 "$TMP/failing-systemctl.sh"
SRS_BURNERD_SYSTEMCTL=$TMP/failing-systemctl.sh SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "daemon-reload failed" "$TMP/su" && grep -qx 'CapabilityBoundingSet=CAP_SYS_ADMIN' "$DROP" && ok "systemctl daemon-reload fails: said (the drop-in takes effect after it), set-up goes on" || { bad "failing daemon-reload: exit $rc"; cat "$TMP/su"; }
grep -q "WARNING: the unit's NVIDIA drop-in .* is in place, but systemd has not taken it up yet" "$TMP/su" && ok "  ... with a WARNING that names it (RTM fix p2-F20)" || { bad "  ... no warning for the failed reload"; cat "$TMP/su"; }
: >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "daemon-reload" "$TMP/systemctl.log" && grep -q "try-restart -- srs-burnerd.service" "$TMP/systemctl.log" && grep -q "failed last time: done again now" "$TMP/su" \
    && ok "RTM fix p2-F20: the set-up run again with the drop-in already in place repeats the failed daemon-reload (and the restart)" || { bad "p2-F20 repair: exit $rc"; cat "$TMP/su" "$TMP/systemctl.log"; }
: >"$TMP/systemctl.log"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/su" 2>&1
! grep -q "daemon-reload\|try-restart" "$TMP/systemctl.log" && ok "  ... once it worked, a further set-up does not reload or restart again" || { bad "  ... reload repeated"; cat "$TMP/systemctl.log"; }
echo "== the capability is never given up at the service's start (4.2.2, the author's decision of 2026-12-18: the unit holds CAP_SYS_ADMIN for the NVMe power state)"
# Until 4.2.1 the service gave CAP_SYS_ADMIN up at its start without an NVIDIA card or an accepted agreement. It must not any more: the NVMe
# Get Features read needs it on every PC. The test build has no capabilities to observe, so this is a static check of the program and the
# unit: no capset / PR_CAPBSET_DROP call anywhere in srs_burnerd.c (a drop added again would fail here), no capset in the unit or the drop-in.
SRC=$HERE/../srs_burnerd.c
CAPRE='\bcapset\b|cap_set_proc|cap_set_flag|cap_drop_bound|PR_CAPBSET_DROP|SYS_capset'
BSRC=$(cd "$HERE/.." && sed -n 's/^BURNERD *:= *//p' Makefile | sed 's/\$(DIST)[^ ]*//g') || BSRC=
NBS=$(printf '%s\n' $BSRC | grep -c '\.c$')
if [ "$NBS" -lt 20 ]; then bad "the Makefile's BURNERD source list has only $NBS files (need 20 or more): the capset check would pass vacuously"
elif (cd "$HERE/.." && grep -hnE "$CAPRE" $BSRC) | grep -q .; then bad "a capability drop is back in the service sources"; (cd "$HERE/.." && grep -nE "$CAPRE" $BSRC)
else ok "no capset / cap_set_proc / cap_set_flag / cap_drop_bound / PR_CAPBSET_DROP anywhere in the $NBS BURNERD source files (the start-time drop of CAP_SYS_ADMIN is gone)"; fi
! { grep -hE '^SystemCallFilter=' "$U" "$DROP" 2>/dev/null; grep -hE '"SystemCallFilter=' "$SRC"; } | grep -qE '\bcapset\b'   && ok "neither the unit nor the drop-in allows capset (nothing drops the capability)" || bad "capset allowed again"
echo "== --remove: the drop-in first"
fixture
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >/dev/null 2>&1
chmod 555 "$TMP/etc/srs-burner"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --remove >"$TMP/su" 2>&1; rc=$?
chmod 755 "$TMP/etc/srs-burner"
[ $rc = 1 ] && [ ! -e "$DROP" ] && grep -q "cannot remove" "$TMP/su" && ok "--remove with a settings file it cannot remove: the drop-in is removed all the same (first), exit 1" || { bad "--remove order: exit $rc"; cat "$TMP/su"; }
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --remove >"$TMP/su" 2>&1
[ ! -e "$DROP" ] && ok "--remove removes it" || bad "--remove kept the drop-in"
rm -rf "$DRM/card1"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
mkcard 1 0x10de 0x2684 nvidia 0000:01:00.0
[ ! -e "$DROP" ] && ok "an AMD-only PC: --setup writes no drop-in" || bad "a drop-in on an AMD-only PC"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >/dev/null 2>&1; rm -rf "$DRM/card1"
SRS_BURNERD_TEST_DROPIN=$DROP "$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1
[ ! -e "$DROP" ] && grep -q "drop-in of the service's unit is removed" "$TMP/su" && ok "--setup on a PC without an NVIDIA card (any more) removes it" || { bad "drop-in kept"; cat "$TMP/su"; }
for f in "$HERE/../packaging/arch/srs-sysinfo.install" "$HERE/../packaging/debian/srs-sysinfo.prerm" "$HERE/../packaging/rpm/srs-sysinfo.spec"; do
    # (RTM review M25: the hooks name their paths once, srs_dropin=..., and run srs-burnerd --remove first; they are
    #  run as copies in tests/package-hooks-test.sh)
    { grep -q "rm -f /etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf" "$f" ||
      { grep -qx " *srs_dropin=/etc/systemd/system/srs-burnerd.service.d" "$f" && grep -qF 'rm -f "$srs_dropin/50-srs-nvidia.conf"' "$f"; }; } \
        || bad "$(basename "$f") does not remove the drop-in"
done; ok "the package remove hooks (Arch, Debian, RPM) remove the drop-in"
mkdir -p "$TMP/etc/srs-burner"; printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"

echo "== safety"
cat "$LOG" >>"$TMP/all-writes.log" 2>/dev/null
grep -q BLOCKED "$TMP/all-writes.log" 2>/dev/null && { bad "a write to a REAL /sys, /proc/sys or /dev path was tried"; grep BLOCKED "$TMP/all-writes.log"; } || ok "no write to a real /sys, /proc/sys or /dev path was ever tried"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "burnerd-nvidia-test: all ok" || echo "burnerd-nvidia-test: FAILURES"
exit $fail
