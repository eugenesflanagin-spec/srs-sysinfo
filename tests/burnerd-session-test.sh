#!/usr/bin/env bash
# tests/burnerd-session-test.sh - srs-burnerd's tuning session, automatic return, reset watch and "how it was" (SRS 3.0
# phase 5): killed clients, injected kernel device events (GPU resets), the quiet wait, the return through every check
# of the planner (and the loud refusal when it cannot), the records that outlive a restart of the service.
#
#   tests/burnerd-session-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burnerd-write-test.sh. The service is its TEST build on a made-up /sys, /proc and /run in a scratch
# folder, with FAKE-SYSFS.SO preloaded (a made-up amdgpu that records every write; a write-open of a REAL /sys, /proc/sys
# or /dev path is refused and logged as BLOCKED, and the test fails on it). The test build never opens the kernel's
# netlink socket: the kernel's device events come from a text file of this test (SRS_BURNERD_TEST_UEVENTS), and its
# state folder is this test's own (SRS_BURNERD_STATE). Runs as the normal user; helper processes are ended by their own
# PID only. Two parts run with the real waits (20 s without a heartbeat, 15 s quiet wait); the rest with shorter ones.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srss.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srss.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= HPID=
cleanup() { [ -n "$HPID" ] && kill -9 "$HPID" 2>/dev/null; [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text (eval of trusted
# test code, never of the service's answer)
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }
jget() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
print(eval(sys.argv[2]))' "$1" "$2" 2>/dev/null; }

R=$TMP/root
DRM=$R/sys/class/drm
D0=$DRM/card0/device
H0=$D0/hwmon/hwmon4
LOG=$TMP/writes.log
STATE=$TMP/state
UEV=$TMP/uevents
OD='OD_SCLK_OFFSET:
300Mhz
OD_MCLK:
0: 1375Mhz
1: 1375MHz
OD_RANGE:
SCLK_OFFSET:    -500Mhz       1000Mhz
MCLK:      97Mhz       1500Mhz
VDDGFX_OFFSET:    -200mv          0mv
OD_VDDGFX_OFFSET:
-100mV
'
mkcard() {   # mkcard N VENDOR DEVICE DRIVER PCI
    local d=$DRM/card$1/device
    mkdir -p "$d/power"
    printf '%s\n' "$2" >"$d/vendor"; printf '%s\n' "$3" >"$d/device"; printf '0x1eae\n' >"$d/subsystem_vendor"; printf '0x8811\n' >"$d/subsystem_device"
    printf '0xc0\n' >"$d/revision"; printf 'DRIVER=%s\nPCI_SLOT_NAME=%s\n' "$4" "$5" >"$d/uevent"; printf 'active\n' >"$d/power/runtime_status"
}
BOOT=11111111-2222-3333-4444-555555555555
fixture() {   # the card at -100 mV (inside the -110 mV floor), +300 MHz, 1375 MHz, 290 W of 212 .. 374 (factory 304: below it the
              # driver keeps whole watts, so a return reads exactly what it wrote; above it see "above the factory limit" below)
    rm -rf "$R"
    mkcard 0 0x1002 0x7550 amdgpu 0000:03:00.0
    printf '%s' "$OD" >"$D0/pp_od_clk_voltage"
    mkdir -p "$H0"
    printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    mkcard 2 0x1002 0x744c amdgpu 0000:0b:00.0      # a second AMD card (RDNA 3), for "another card"
    printf 'OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\nOD_RANGE:\nSCLK:     500Mhz       5000Mhz\nMCLK:     97Mhz       1500Mhz\nVDDGFX_OFFSET:    -450mv          0mv\n' >"$DRM/card2/device/pp_od_clk_voltage"
    mkdir -p "$DRM/card2/device/hwmon/hwmon7" "$R/proc/sys/kernel/random" "$R/run"
    printf '%s\n' "$BOOT" >"$R/proc/sys/kernel/random/boot_id"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
}
vo() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_VDDGFX_OFFSET:/{n;p}' "$f"; }
sclk() { f=$D0/pp_od_clk_voltage.committed; [ -f "$f" ] || f=$D0/pp_od_clk_voltage; sed -n '/^OD_SCLK_OFFSET:/{n;p}' "$f"; }
cap() { cat "$H0/power1_cap"; }
writes() { grep -v $'\tforeign' "$LOG" | cut -f2 | paste -sd'|'; }
nwrites() { grep -v $'\tforeign' "$LOG" | grep -c .; }
mark() { MARK=$(nwrites); }                      # mark, then since: the service's writes after the mark
since() { grep -v $'\tforeign' "$LOG" | tail -n +$((MARK + 1)) | cut -f2 | paste -sd'|'; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
LIM=$TMP/etc/srs-burner/limits.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
conf() { printf 'allowed_uids = %s\nagreement = 1\n' "${1:-$ME}" >| "$CONF"; chmod 644 "$CONF"; }
FAST="SRS_BURNERD_TEST_HEARTBEAT_MS=1500 SRS_BURNERD_TEST_QUIET_MS=1500"
start() {   # start [ENV=VALUE...]
    stop
    : >| "$UEV"   # the feed is read from its start: a new service hears only new events
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do [ "$(grep -c "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null)" -ge "$STARTS" ] && [ -S "$SOCK" ] && { STARTS=$((STARTS + 1)); return 0; }; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
STARTS=1
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
ask() { $CL ask "$SOCK" "$@"; }
ID0='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
ID2='"pci":"0000:0b:00.0","vendor_id":"0x1002","device_id":"0x744c","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
w() { ask "{\"method\":\"$1\",$ID0${2:+,$2}}" >"$TMP/a.json"; }
begin() { ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/b.json"; TOK=$(jget "$TMP/b.json" 'd["result"]["session"]'); }
status() { ask '{"method":"status"}' >"$TMP/s.json"; }
caps() { ask '{"method":"gpu_capabilities","pci":"0000:03:00.0"}' >"$TMP/c.json"; }
# a kernel device event, as the kernel sends it after amdgpu recovered a card (drm_dev_wedged_event); NUL written as |
reset_ev() { printf 'change@/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/%s/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/%s/drm/card0|SUBSYSTEM=drm|WEDGED=%s|PID=4242|TASK=kwin_wayland|SEQNUM=%s\n' \
    "${1:-0000:03:00.0}" "${1:-0000:03:00.0}" "${2:-none}" "$RANDOM" >>"$UEV"; }
hold() {   # hold SECONDS LINE...   a client that begins a session, sends LINEs and heartbeats (HPID); its answers in $TMP/h.out
          # (HOLD_BEGIN: more fields for its tuning_session_begin, such as "override_lact":true)
    : >"$TMP/h.out"
    $CL hold "$SOCK" "$TMP/h.out" "$1" "{\"method\":\"tuning_session_begin\",$ID0${HOLD_BEGIN:+,$HOLD_BEGIN}}" "${@:2}" &
    HPID=$!
    for i in $(seq 1 400); do grep -q HOLDING "$TMP/h.out" 2>/dev/null && return 0; sleep 0.05; done   # (4.2.1: up to 20 s - a power limit with the re-commit is five slow writes)
    bad "the session's client did not get going"; cat "$TMP/h.out"
}
kill_client() { kill -9 "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=; }
waitfor() {   # waitfor SECONDS EXPR   ask status until EXPR holds (python over d), at most SECONDS; 0 = it did
    local end=$(( $(date +%s) + $1 ))
    while [ "$(date +%s)" -le "$end" ]; do status; js "$TMP/s.json" "$2" && return 0; sleep 0.2; done
    return 1
}
waits_again() {   # waits_again WHAT CODE   the return was refused for a passing reason (CODE): the session waits (return-due), nothing written
    local m=$1
    if waitfor 8 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "return-due" and d["result"]["session"]["return_tries"] >= 1 and d["result"]["session"]["return_waits_for"] and d["result"]["session"]["return_gives_up_in_s"] > 0' &&
       [ -z "$(since)" ] && grep -q "<4>srs-burnerd: tuning session of user id $ME on the card at PCI 0000:03:00.0: the start values .* cannot be put back now ($2:" "$TMP/daemon.log"; then ok "$m"
    else bad "$m (writes after the mark: $(since))"; head -c 1500 "$TMP/s.json"; echo; tail -3 "$TMP/daemon.log"; fi
}
after_return() {   # after_return WHAT   the session is over and its outcome refused: the card was not written
    local m=$1
    waitfor 15 'd["result"]["session"] is None and d["result"]["last_return"] is not None' || { bad "$m: no outcome"; head -c 1500 "$TMP/s.json"; echo; return; }
    if js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "NOT put back" in d["result"]["last_return"]["message"]' && [ -z "$(since)" ] &&
       grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: the start values" "$TMP/daemon.log"; then ok "$m"
    else bad "$m (writes after the mark: $(since))"; head -c 1500 "$TMP/s.json"; echo; tail -3 "$TMP/daemon.log"; fi
}

fixture
conf
start $FAST || exit 1

echo "== a tuning session: begin, one at a time, only its client may change the card"
status
jsok "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"] is None and d["result"]["reset_watch"]["listening"] is True and "test feed" in d["result"]["reset_watch"]["source"] and d["result"]["reset_watch"]["quiet_wait_s"] == 1' "status: no session; the reset watch listens (the test feed, not netlink)"
begin
jsok "$TMP/b.json" 'd["ok"] is True and len(d["result"]["session"]) == 32 and d["result"]["start"] == {"voltage_offset_mv": -100, "sclk_offset_mhz": 300, "mclk_max_mhz": 1375, "power_limit_w": 290} and d["result"]["heartbeat_every_s"] == 5 and d["result"]["kept_on_disk"] is True and d["result"]["auto_return"] is True and d["result"]["override_lact"] is False and "driver" in d["result"]["note"]' "tuning_session_begin: a 32-digit name, the start values (what the driver's table showed), kept on disk, with its automatic return"
[ "$(nwrites)" = 0 ] && ok "beginning a session writes nothing to the card" || bad "a session begin wrote"
[ "$(stat -c %a "$STATE/session" 2>/dev/null)" = 600 ] && grep -q "^token = $TOK$" "$STATE/session" && grep -q "^boot = $BOOT$" "$STATE/session" && grep -q "^heartbeat_boottime_ms = [0-9]" "$STATE/session" && ok "the session record: root's only (0600), with the boot's id and the time of the last heartbeat (CLOCK_BOOTTIME)" || { bad "session record"; ls -l "$STATE"; }
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-active"' "a second session: refused (one at a time)"
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-active" and "only the program that holds it" in d["error"]' "a change without the session's name on its card: refused (session-active)"
w gpu_apply_power_limit "\"power_limit_w\":300,\"session\":\"0123456789abcdef0123456789abcdef\""
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-active"' "a change that names another session: refused"
[ "$(nwrites)" = 0 ] && ok "... nothing written" || bad "written without the session"
ask "{\"method\":\"gpu_apply_power_limit\",$ID2,\"power_limit_w\":300}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["code"] != "session-active"' "another card is not held by the session"
w gpu_apply_settings "\"power_limit_w\":300,\"voltage_offset_mv\":-80,\"session\":\"$TOK\""
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["after"]["power_limit_w"] == 300 and d["result"]["after"]["voltage_offset_mv"] == -80' "a change that names the session: made"
ask "{\"method\":\"tuning_session_heartbeat\",\"session\":\"$TOK\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["state"] == "open"' "heartbeat: open"
ask '{"method":"tuning_session_heartbeat","session":"0123456789abcdef0123456789abcdef"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "no-session"' "a heartbeat for an unknown session: no-session"
status; caps
jsok "$TMP/s.json" 'd["result"]["session"]["state"] == "open" and d["result"]["session"]["yours"] is True and d["result"]["session"]["return_in_s"] is None and "session" not in json.dumps(d["result"]["session"]["start"])' "status: the open session (the caller's), without its name"
js "$TMP/s.json" '"'"$TOK"'" not in json.dumps(d)' && ok "status never shows a session's name" || bad "the session name is in status"
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["session"] == "yours" and d["result"]["gpus"][0]["start_values"] == {"voltage_offset_mv": -100, "sclk_offset_mhz": 300, "mclk_max_mhz": 1375, "power_limit_w": 290}' "gpu_capabilities: the card's session is the caller's; \"how it was\" = the values before SRS's first change"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"keep\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["restore"] == "keep"' "end, keep: the card keeps its values"
[ "$(vo)" = "-80mV" ] && [ "$(cap)" = 300000000 ] && [ ! -e "$STATE/session" ] && ok "... -80 mV and 300 W stay; the record is gone" || bad "end keep: $(vo) $(cap)"
w gpu_apply_settings "\"power_limit_w\":310,\"session\":\"$TOK\""
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "no-session"' "a change naming the ended session: refused (no-session)"

echo "== a killed client: the start values come back after the quiet wait (heartbeat 1.5 s, quiet 1.5 s here)"
w gpu_apply_settings '"power_limit_w":290,"voltage_offset_mv":-100'
mark
hold 0.3 "{\"method\":\"gpu_apply_settings\",$ID0,\"voltage_offset_mv\":-60,\"sclk_offset_mhz\":200,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
grep -q '"after":{"voltage_offset_mv":-60,"sclk_offset_mhz":200,"mclk_max_mhz":1375,"power_limit_w":250}' "$TMP/h.out" && ok "the client changed the card in its session (-60 mV, +200 MHz, 250 W)" || { bad "the client's change"; cat "$TMP/h.out"; }
sleep 2
status; jsok "$TMP/s.json" 'd["result"]["session"]["state"] == "open"' "while it sends heartbeats the session stays open (longer than the 1.5 s timeout)"
kill_client
mark
t0=$(date +%s.%N)
waitfor 3 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' && ok "killed: after the heartbeat time the session is given up" || { bad "not given up"; cat "$TMP/s.json"; }
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-returning"' "while it is being given up, nothing else is written to the card (session-returning)"
waitfor 10 'd["result"]["session"] is None' || bad "the session did not end"
t1=$(date +%s.%N)
jsok "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "were put back" in d["result"]["last_return"]["message"]' "status: last_return ok, the start values were put back"
[ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "300Mhz" ] && [ "$(cap)" = 290000000 ] && ok "the card has its start values again: -100 mV, +300 MHz, 290 W" || bad "after the return: $(vo) $(sclk) $(cap)"
[ "$(since)" = "s 300|vo -100|m 1 1375|290000000|c" ] && ok "the return wrote exactly the values that differed, in the design's order (4.2.1: the power limit before the commit, the memory clock staged again as it is): $(since)" || bad "return writes: $(since)"
python3 -I -c 'import sys; sys.exit(0 if float(sys.argv[2]) - float(sys.argv[1]) >= 2.5 else 1)' "$t0" "$t1" && ok "not at once: heartbeat time + quiet wait (>= 3 s from the kill)" || bad "the return came too early"
grep -q "<4>srs-burnerd: the client of the tuning session on the card at PCI 0000:03:00.0 (user id $ME) stopped answering" "$TMP/daemon.log" && grep -q "<5>srs-burnerd: tuning session of user id $ME on the card at PCI 0000:03:00.0: the start values were put back" "$TMP/daemon.log" \
    && ok "the log: a warning when the client stopped answering, a notice when the values were put back" || { bad "log lines"; tail -5 "$TMP/daemon.log"; }

echo "== the reset watch: a GPU reset blocks writes (quiet 1.5 s here)"
reset_ev
sleep 0.4
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "reset-wait" and "just reset" in d["error"]' "a reset event of the card: the next change is refused (reset-wait)"
ask '{"method":"gpu_reset_events","pci":"0000:03:00.0"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'd["ok"] is True and len(d["result"]["events"]) == 1 and d["result"]["events"][0]["kind"] == "gpu-reset" and d["result"]["events"][0]["task"] == "kwin_wayland" and d["result"]["events"][0]["pid"] == 4242 and d["result"]["events"][0]["wedged"] == "none" and d["result"]["reset_watch"]["writes_wait_s"] >= 1' "gpu_reset_events: the reset, the program the kernel names, the wait left"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["reset_wait_s"] >= 1' "gpu_capabilities: reset_wait_s"
ask "{\"method\":\"gpu_apply_power_limit\",$ID2,\"power_limit_w\":300}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["code"] != "reset-wait"' "a reset of card0 does not block another card"
sleep 1.4
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is True' "after the quiet wait the change is made"
w gpu_apply_power_limit '"power_limit_w":290'
printf 'change@/devices/pci0000:00/0000:03:00.0/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/card0|SUBSYSTEM=drm|HOTPLUG=1\n' >>"$UEV"
printf 'change@/devices/pci0000:00/0000:03:00.0/drm/renderD128|ACTION=change|DEVPATH=/devices/pci0000:00/0000:03:00.0/drm/renderD128|SUBSYSTEM=drm|WEDGED=none\n' >>"$UEV"
sleep 0.4
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is True' "a screen hot-plug and a render node's event are not resets"
echo LOST >>"$UEV"
sleep 0.4
ask "{\"method\":\"gpu_apply_power_limit\",$ID2,\"power_limit_w\":300}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "reset-wait"' "events the kernel could not deliver (ENOBUFS) block every card"
status; jsok "$TMP/s.json" 'd["result"]["reset_watch"]["resets"] == 1 and d["result"]["reset_watch"]["events_lost"] == 1 and d["result"]["reset_watch"]["events_seen"] >= 3' "status counts the events seen, the resets and the lost events"
sleep 1.6
reset_ev 0000:03:00.0 rebind,bus-reset
sleep 0.4
ask '{"method":"gpu_reset_events","since_boot_s":0}' >"$TMP/e.json"
jsok "$TMP/e.json" '[e["kind"] for e in d["result"]["events"]] == ["gpu-reset", "events-lost", "gpu-wedged"] and d["result"]["events"][1]["pci"] is None' "a card that still needs recovery (WEDGED=rebind,bus-reset) is listed too; the lost events name no card"
sleep 1.6
w gpu_apply_power_limit '"power_limit_w":290'

echo "== a reset while the session is given up: the return waits for quiet after the reset"
mark
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
kill_client
waitfor 3 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' || bad "not given up"
mark
for k in 1 2 3; do reset_ev; sleep 0.8; done   # a reset every 0.8 s: never 1.5 s of quiet
status; jsok "$TMP/s.json" 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' "resets keep coming: no return yet"
[ -z "$(since)" ] && ok "... nothing written while the kernel reports resets" || bad "written during resets: $(since)"
waitfor 6 'd["result"]["session"] is None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] && ok "once quiet: the start power limit (290 W) is put back" || { bad "return after resets: $(since)"; cat "$TMP/s.json"; }

echo "== the return goes through every check; when it cannot, it says so loudly and leaves the card alone"
w gpu_apply_settings '"voltage_offset_mv":-100,"sclk_offset_mhz":300,"power_limit_w":290'
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"voltage_offset_mv\":-80,\"session\":\"@TOKEN@\"}"
printf 'voltage_floor_mv = -90\n' >| "$LIM"; chmod 644 "$LIM"   # the administrator made the floor stricter meanwhile
mark; kill_client
after_return "the floor moved to -90 mV during the session: -100 mV is below it, so nothing is written (below the floor never)"
[ "$(vo)" = "-80mV" ] && ok "... the card keeps -80 mV" || bad "vo $(vo)"
grep -q "below" "$TMP/s.json" && ok "... and the outcome says why (below the floor)" || bad "no reason"
rm -f "$LIM"
w gpu_apply_settings '"voltage_offset_mv":-100'
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":100,\"session\":\"@TOKEN@\"}"
mkdir -p "$R/proc/4242"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
mark; kill_client
waits_again "LACT started during the session: the return is refused (no \"test anyway\": the session was not begun with it), nothing written, NOT the one attempt: it waits" lact-running
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-returning" and "could not be put back yet" in d["error"] and "tries again" in d["error"]' "... meanwhile the card stays held, and the refusal says why and that it tries again"
rm -f "$R/run/lactd.sock"
waitfor 8 'd["result"]["session"] is None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "s 300|vo -100|m 1 1375|c" ] && [ "$(sclk)" = "300Mhz" ] \
    && ok "LACT stopped: after the next quiet wait the start values come back (s 300; the other lines staged again as they are, then c)" || { bad "return after LACT stopped: $(since)"; cat "$TMP/s.json"; }
: >"$R/run/lactd.sock"
w gpu_apply_settings '"sclk_offset_mhz":300'
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "lact-running" and "override_lact" in d["error"]' "while LACT runs, a session without \"test anyway\" is not begun (every change would need it, and so would the return)"
ask "{\"method\":\"tuning_session_begin\",$ID0,\"override_lact\":true}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "lact-running" and "allow-lact-override=1" in d["error"]' "... nor with it while root does not allow \"test anyway\""
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "no" and "LACT" in d["result"]["gpus"][0]["auto_return_why"]' "gpu_capabilities: auto_return \"no\" while LACT runs and root does not allow \"test anyway\""
printf 'allow_lact_override = 1\n' >| "$LIM"; chmod 644 "$LIM"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "test-anyway"' "... \"test-anyway\" once root allows it"
HOLD_BEGIN='"override_lact":true' hold 0
grep -q '"override_lact":true' "$TMP/h.out" && ok "a session begun with \"test anyway\" while LACT runs (root allows it)" || { bad "override session"; cat "$TMP/h.out"; }
mark; kill_client
waitfor 10 'd["result"]["session"] is None' >/dev/null
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "already had the start values" in d["result"]["last_return"]["message"]' && [ -z "$(since)" ] && ok "a session that changed nothing: nothing to put back, nothing written (also while LACT runs)" || { bad "unchanged session"; cat "$TMP/s.json"; }
HOLD_BEGIN='"override_lact":true' hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":150,\"override_lact\":true,\"session\":\"@TOKEN@\"}"
mark; kill_client
waitfor 10 'd["result"]["session"] is None' >/dev/null
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "s 300|vo -100|m 1 1375|c" ] && ok "begun with \"test anyway\": its return uses it too while LACT runs (design 7.v item 2, decided 2026-11-25)" || { bad "override return: $(since)"; cat "$TMP/s.json"; }
rm -f "$R/run/lactd.sock" "$LIM"
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":300,\"session\":\"@TOKEN@\"}" "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":200,\"session\":\"@TOKEN@\"}"
printf 'suspended\n' >"$D0/power/runtime_status"
mark; kill_client
waits_again "the card is asleep at the return: it is not woken, nothing written, and it waits (not the one attempt)" asleep
printf 'active\n' >"$D0/power/runtime_status"
waitfor 8 'd["result"]["session"] is None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(sclk)" = "300Mhz" ] \
    && ok "... the card woke up: the start values come back after the next quiet wait ($(since))" || { bad "return after waking: $(since)"; cat "$TMP/s.json"; }
w gpu_apply_settings '"sclk_offset_mhz":300'
# another program stages -150 mV in the driver's table during the return, on a line the return sets: the return stages
# its start value over it (-100 mV) and commits only values inside the limits; the card ends at its start values
stop; fixture; start $FAST FAKE_SYSFS_FOREIGN="5:vo -150" || exit 1   # (once the return has begun: the session's change is s 200, vo, m 1, c - and its
                                                                      # read-back would catch -150 on a line it wrote - then the return's s 300)
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":200,\"session\":\"@TOKEN@\"}"
mark; kill_client
waitfor 10 'd["result"]["session"] is None' >/dev/null
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "s 300|vo -100|m 1 1375|c" ] && [ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "300Mhz" ] \
    && ok "another program staged -150 mV on the voltage line during the return: the return stages that line's start value over it (s 300, vo -100, m 1 1375, c)" || { bad "foreign on a returned line: $(since)"; cat "$TMP/s.json"; }
# ... and on a line the return does not set (the LOWEST memory clock above the highest): its commit would carry it
stop; fixture; start $FAST FAKE_SYSFS_FOREIGN="4:m 0 1450" || exit 1
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":200,\"session\":\"@TOKEN@\"}"
mark; kill_client
after_return "another program staged a lowest memory clock above the highest meanwhile: the return's commit would carry it, so it is refused (foreign-value), nothing written"
grep -q "foreign-value" "$TMP/s.json" && [ "$(sclk)" = "200Mhz" ] && ok "... the outcome names it (foreign-value); the card keeps +200 MHz" || bad "foreign outcome"
stop; fixture; start $FAST || exit 1
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
printf '0x7551\n' >"$D0/device"
mark; kill_client
after_return "another card at the same address at the return: nothing written"
printf '0x7550\n' >"$D0/device"
grep -q "<3>" "$TMP/daemon.log" && ok "every refused return is an error line (<3>) in the service's log" || bad "no error lines"

echo "== the begin's dry run: no session whose automatic return could not happen (unless the user typed that it has none)"
stop; fixture; start $FAST || exit 1
sleep 1.6
printf 'voltage_floor_mv = -90\n' >| "$LIM"; chmod 644 "$LIM"   # the card's -100 mV is below this floor
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "no" and "the voltage offset" in d["result"]["gpus"][0]["auto_return_why"] and "below" in d["result"]["gpus"][0]["auto_return_why"]' "gpu_capabilities: auto_return \"no\" (the start voltage offset is below the floor now), with the reason"
ask "{\"method\":\"tuning_session_begin\",$ID0}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "no-auto-return" and "-100 mV" in d["error"] and "accept_no_return" in d["error"]' "tuning_session_begin: refused (no-auto-return), it names what could not be put back"
[ ! -e "$STATE/session" ] && [ "$(nwrites)" = 0 ] && ok "... no session, nothing written" || bad "no-auto-return began something"
ask "{\"method\":\"tuning_session_begin\",$ID0,\"accept_no_return\":true}" >"$TMP/b.json"
TOK=$(jget "$TMP/b.json" 'd["result"]["session"]')
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["auto_return"] is False and "below" in d["result"]["auto_return_why"] and "NO automatic return" in d["result"]["note"]' "with accept_no_return (the user typed it): begun, flagged \"no automatic return\""
grep -q "^no_return = 1$" "$STATE/session" && ok "... the flag is kept in the record" || bad "no_return not in the record"
status; jsok "$TMP/s.json" 'd["result"]["session"]["auto_return"] is False and d["result"]["session"]["auto_return_why"]' "status shows the session has no automatic return, and why"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"keep\"}" >/dev/null
rm -f "$LIM"
# the owner's card: LACT left -121 mV in the table, below the -110 mV floor. A commit would carry it, so no OverDrive value
# could be put back; the power limit (no commit) still could
sed -i 's/^-100mV$/-121mV/' "$D0/pp_od_clk_voltage"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "no" and all(x in d["result"]["gpus"][0]["auto_return_why"] for x in ("the voltage offset", "the core clock offset", "the memory clock")) and "the power limit" not in d["result"]["gpus"][0]["auto_return_why"]' "a value below the floor in the driver's table (LACT's -121 mV): voltage, core clock and memory clock could not be put back, the power limit could"
sed -i 's/^-121mV$/-100mV/' "$D0/pp_od_clk_voltage"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["auto_return"] == "yes" and d["result"]["gpus"][0]["auto_return_why"] is None' "inside every limit: auto_return \"yes\""

echo "== a return that keeps waiting gives up after its bound (1 h; 3 s here) and says so"
stop; fixture; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=3000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":200,\"session\":\"@TOKEN@\"}"
mkdir -p "$R/proc/4242"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
mark; kill_client
waitfor 15 'd["result"]["session"] is None and d["result"]["last_return"] is not None' >/dev/null
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "does not try any more" in d["result"]["last_return"]["message"] and "for 3 s" in d["result"]["last_return"]["message"]' && [ -z "$(since)" ] \
    && grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: the start values .* were NOT put back: for 3 s" "$TMP/daemon.log" \
    && ok "LACT never stopped: after the bound the return gives up - FAILED, an error line, nothing written" || { bad "give up: $(since)"; cat "$TMP/s.json"; }
rm -f "$R/run/lactd.sock"

echo "== a return postponed by resets that never stop gives up after its bound too, counted from the first postponement (3.0 phase 6 review 3)"
stop; fixture; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=3000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
kill_client
waitfor 3 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' || bad "not given up"
mark
post=0 gave=0
for k in $(seq 1 14); do   # a reset every 0.6 s for about 8 s: never 1.5 s of quiet
    reset_ev; sleep 0.6
    status
    js "$TMP/s.json" 'd["result"]["session"] is not None and d["result"]["session"]["return_postponed"] is True and "without a GPU reset" in d["result"]["session"]["return_waits_for"] and d["result"]["session"]["return_gives_up_in_s"] is not None' && post=1
    js "$TMP/s.json" 'd["result"]["session"] is None' && { gave=1; break; }
done
[ "$post" = 1 ] && ok "... status shows the postponed return: what it waits for, and when it gives up" || bad "postponed: $(cat "$TMP/s.json")"
[ "$gave" = 1 ] && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "never had the" in d["result"]["last_return"]["message"] and "for 3 s" in d["result"]["last_return"]["message"]' && [ -z "$(since)" ] \
    && grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: the start values .* were NOT put back: for 3 s the GPU service never had" "$TMP/daemon.log" \
    && ok "resets every 0.6 s, never quiet: after the bound (3 s here, 1 h by default) the return gives up - FAILED, an error line, nothing written" || { bad "postponed give up: $(since)"; cat "$TMP/s.json"; }
grep -q "<4>srs-burnerd: tuning session of user id $ME on the card at PCI 0000:03:00.0: its return is due but postponed" "$TMP/daemon.log" && ok "... the postponement itself is logged once" || bad "no postponement line"

echo "== the note \"returning = 1\" cannot be written: nothing is written to the card, the return waits"
stop; fixture; start $FAST || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
chmod 500 "$STATE"
mark; kill_client
waits_again "the state folder is not writable: the return does not write without its note (a restart could write twice), and waits" state-unwritable
grep -q "<3>srs-burnerd: the tuning session could not be written to .*the automatic return does not write without that note" "$TMP/daemon.log" && ok "... an error line says why" || bad "no error line for the note"
chmod 700 "$STATE"
waitfor 8 'd["result"]["session"] is None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] \
    && ok "... writable again: 290 W comes back after the next quiet wait" || { bad "return after the folder: $(since)"; cat "$TMP/s.json"; }

echo "== a GPU reset reported DURING a change stops its writes, and the set-back's too"
stop; fixture; start $FAST FAKE_SYSFS_DELAY_MS=700 || exit 1
sleep 1.6
mark
( sleep 0.3; reset_ev ) &
w gpu_apply_settings '"sclk_offset_mhz":200,"voltage_offset_mv":-80'
wait $! 2>/dev/null
jsok "$TMP/a.json" 'd["ok"] is False and "GPU reset" in d["error"] and "were not written" in d["error"] and "Nothing was committed" in d["error"]' "the reset came after the first write: the rest is not written, nothing committed, and the answer says why"
[ "$(since)" = "s 200" ] && ok "... only the write before the reset happened (s 200); the set-back waits too (not written into a resetting card)" || bad "writes during a reset: $(since)"
sleep 1.6

echo "== tuning_session_end with restore start"
stop; fixture; start $FAST || exit 1
sleep 1.6   # (a return waits the quiet time after the service's start: no reset history before it)
begin
w gpu_apply_settings "\"voltage_offset_mv\":-50,\"power_limit_w\":280,\"session\":\"$TOK\""
mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["pending"] is False and "were put back" in d["result"]["note"]' "end, start: put back at once (no reset, the service has run longer than the quiet wait)"
[ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] && [ "$(vo)" = "-100mV" ] && ok "... -100 mV and 290 W again: $(since)" || bad "end start: $(since)"
begin
w gpu_apply_settings "\"power_limit_w\":280,\"session\":\"$TOK\""
reset_ev; sleep 0.3; mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["pending"] is True and d["result"]["in_s"] >= 1' "end, start right after a reset: pending, the service puts them back after the quiet wait"
[ -z "$(since)" ] && ok "... nothing written at once" || bad "written right after a reset: $(since)"
waitfor 5 'd["result"]["session"] is None and d["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] && ok "... and after it, 290 W again" || { bad "pending return"; cat "$TMP/s.json"; }
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"keep\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "no-session" and "has ended" in d["error"]' "the ended session's name: no-session, with how it ended"
begin
w gpu_apply_settings "\"power_limit_w\":280,\"session\":\"$TOK\""
mkdir -p "$R/proc/4242"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"; mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["pending"] is True and "cannot be put back right now" in d["result"]["note"] and "lact-running" in d["result"]["note"]' "end, start while LACT runs (begun before it started): pending - not the one attempt; the service tries again by itself"
rm -f "$R/run/lactd.sock"
waitfor 6 'd["result"]["session"] is None and d["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] && ok "... LACT stopped: 290 W again" || { bad "pending end after LACT: $(since)"; cat "$TMP/s.json"; }
# above the factory limit SMU 14 keeps a whole percent of the firmware's limit: 374 W reads 373 W, and writing 373 W back
# reads 370 W. The return writes the start value and accepts one such step lower, as every change does (design 7.z 13)
printf '373000000\n' >"$H0/power1_cap"   # (as LACT left it: 374 W asked, 373 W kept)
begin
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["start"]["power_limit_w"] == 373' "a start power limit above the factory limit (373 W): put back"
[ "$(since)" = "vo -100|s 300|m 1 1375|373000000|c" ] && [ "$(cap)" = 370000000 ] && ok "... written as 373 W, read back one step lower (370 W), accepted like every change above the factory limit" || bad "above factory: $(since) $(cap)"
printf '290000000\n' >"$H0/power1_cap"

echo "== a restart of the service: the session goes on (same boot) or is dropped (another boot)"
begin
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
stop; start $FAST || exit 1
grep -q "<4>srs-burnerd: a tuning session of user id $ME on the card at PCI 0000:03:00.0 was open when srs-burnerd stopped" "$TMP/daemon.log" && ok "after a restart: the open session is taken up again (a warning in the log)" || bad "session not loaded"
ask "{\"method\":\"tuning_session_heartbeat\",\"session\":\"$TOK\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True' "... its client goes on with the same name"
stop; conf "$ME, 4321"; start $FAST SRS_BURNERD_TEST_PEER_UID=4321 || exit 1
ask "{\"method\":\"tuning_session_heartbeat\",\"session\":\"$TOK\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "not-yours"' "another user who knows the name: not-yours"
w gpu_apply_power_limit "\"power_limit_w\":260,\"session\":\"$TOK\""
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "not-yours"' "... cannot change the card with it either"
stop; conf
mark
# no client after the restart: the session is given up and its card put back - but not before 1.5 s after the start
start $FAST || exit 1
waitfor 8 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] \
    && ok "a restarted service whose session's client is gone puts the start values back" || { bad "restart return: $(since)"; cat "$TMP/s.json"; }
begin
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
stop
printf '99999999-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"   # the PC restarted
mark
start $FAST || exit 1
sleep 4
status
jsok "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"] is None' "a record of an earlier boot is dropped: no session, no return attempted"
[ -z "$(since)" ] && [ ! -e "$STATE/session" ] && grep -q "of an earlier boot was dropped" "$TMP/daemon.log" && ok "... nothing written, the record removed, the log says why" || bad "earlier boot: $(since)"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] is None' "\"how it was\" of the earlier boot is stale too"
printf '%s\n' "$BOOT" >"$R/proc/sys/kernel/random/boot_id"
# a service stopped (systemctl stop) with a session open, started again much later (10 min; 2 s here): dropped, not returned
stop; start $FAST SRS_BURNERD_TEST_STALE_MS=2000 || exit 1
begin
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
stop; sleep 2.5; mark
start $FAST SRS_BURNERD_TEST_STALE_MS=2000 || exit 1
sleep 3
status
jsok "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"] is None' "a session record whose last heartbeat is older than the limit: dropped, no return attempted"
[ -z "$(since)" ] && [ ! -e "$STATE/session" ] && grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: its record is older than that, so srs-burnerd was stopped for longer than 2 s" "$TMP/daemon.log" \
    && ok "... nothing written, the record removed, an error line says the start values are NOT put back" || bad "stale record: $(since)"
w gpu_apply_power_limit '"power_limit_w":250'
# a user id above 2^31 (uid_t is unsigned) in a record written a moment ago: taken up, and returned
stop
UP=$(awk '{printf "%d", $1 * 1000}' /proc/uptime)   # CLOCK_BOOTTIME in ms, as the service writes it
printf 'boot = %s\ntoken = 0123456789abcdef0123456789abcdef\nuid = 4294967294\npci = 0000:03:00.0\nids = 1002:7550:1eae:8811\npower_limit_w = 290\nheartbeat_boottime_ms = %s\n' "$BOOT" "$UP" >"$STATE/session"; chmod 600 "$STATE/session"
mark
start $FAST || exit 1
waitfor 8 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] \
    && grep -q "<4>srs-burnerd: a tuning session of user id 4294967294 on the card" "$TMP/daemon.log" && ok "a user id above 2^31 in the record is read as it is (4294967294), the session taken up and returned" || { bad "big uid: $(since)"; grep "4294967294\|cannot be used" "$TMP/daemon.log"; }
stop
printf 'boot = %s\ntoken = 0123\nuid = 1\npci = 0000:03:00.0\nids = 1002:7550:1eae:8811\n' "$BOOT" >"$STATE/session"; chmod 600 "$STATE/session"
start $FAST || exit 1
grep -q "<3>srs-burnerd: the tuning session record .* cannot be used" "$TMP/daemon.log" && [ ! -e "$STATE/session" ] && ok "a damaged session record: an error line, removed, never trusted" || bad "damaged record"
stop
printf 'boot = %s\ntoken = 0123456789abcdef0123456789abcdef\nuid = %s\npci = 0000:03:00.0\nids = 1002:7550:1eae:8811\npower_limit_w = 212\n' "$BOOT" "$ME" >"$STATE/session"; chmod 644 "$STATE/session"
start $FAST || exit 1
status; jsok "$TMP/s.json" 'd["result"]["session"] is None' "a session record others may read is not trusted (0644)"

echo "== the service dies DURING the automatic return (a write that hangs; the watchdog): after its restart it does not try again"
stop; fixture; start $FAST FAKE_SYSFS_DELAY_MS=1500 || exit 1   # (4.2.1: 1.5 s, not 2.5 s - the power limit with its re-commit is five writes, the client waits 10 s)
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
kill_client
for i in $(seq 1 100); do grep -q "^returning = 1" "$STATE/session" 2>/dev/null && break; sleep 0.1; done
grep -q "^returning = 1" "$STATE/session" && ok "right before the return writes, the record says so (returning = 1)" || { bad "no returning mark"; ls -la "$STATE"; cat "$TMP/h.out"; tail -8 "$TMP/daemon.log"; }
sleep 0.5
kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=   # in the middle of the slow write
mark
start $FAST || exit 1
sleep 5
status
jsok "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"]["ok"] is False and "stopped while it was putting them back" in d["result"]["last_return"]["message"]' "after the restart: no session, last_return FAILED (the service stopped during the return)"
[ -z "$(since)" ] && [ ! -e "$STATE/session" ] && grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: srs-burnerd stopped while" "$TMP/daemon.log" \
    && ok "... nothing written again (one attempt), the record removed, an error line in the log" || bad "a second attempt after the restart: $(since)"

echo "== \"how it was\": noted before SRS's first change of this boot, kept on disk, taken back when nothing reached the card"
stop; fixture; rm -f "$STATE"/start-*; start $FAST || exit 1
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] is None' "nothing changed since the PC started: no \"how it was\""
w gpu_apply_voltage_offset '"voltage_offset_mv":-150'
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] is None' "a first change the planner refuses (below the floor): none noted"
stop; start $FAST FAKE_SYSFS_FOREIGN="1:vo -150" || exit 1
w gpu_apply_settings '"mclk_max_mhz":1400,"sclk_offset_mhz":250'
jsok "$TMP/a.json" 'd["code"] == "foreign-value"' "(a first change refused right before its commit: another program staged -150 mV)"
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] is None' "... nothing reached the card: none noted"
stop; fixture; start $FAST || exit 1
w gpu_apply_power_limit '"power_limit_w":300'
w gpu_apply_voltage_offset '"voltage_offset_mv":-70'
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] == {"voltage_offset_mv": -100, "sclk_offset_mhz": 300, "mclk_max_mhz": 1375, "power_limit_w": 290}' "after two changes: the values before the FIRST one"
[ "$(stat -c %a "$STATE"/start-0000_03_00_0 2>/dev/null)" = 600 ] && ok "kept in the state folder (0600)" || { bad "start record"; ls -l "$STATE"; }
stop; start $FAST || exit 1
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"]["voltage_offset_mv"] == -100' "a restart of the service keeps it"
w gpu_reset_defaults
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"]["power_limit_w"] == 290' "back to factory settings does not move it"
stop; printf '0x7551\n' >"$D0/device"; start $FAST || exit 1
caps; jsok "$TMP/c.json" 'd["result"]["gpus"][0]["start_values"] is None' "another card at that address: not its \"how it was\""
printf '0x7550\n' >"$D0/device"

echo "== the session's public id and kept_on_disk (3.0 triple check)"
stop; fixture; start $FAST || exit 1
sleep 1.6
begin
SID=$(jget "$TMP/b.json" 'd["result"]["id"]')
jsok "$TMP/b.json" 'len(d["result"]["id"]) == 16 and all(c in "0123456789abcdef" for c in d["result"]["id"]) and d["result"]["id"] not in d["result"]["session"] and d["result"]["kept_on_disk"] is True' "tuning_session_begin: a public id of 16 hex digits (no part of the secret name), kept on disk"
grep -qx "id = $SID" "$STATE/session" && ok "... the record keeps the id" || bad "no id in the record: $(cat "$STATE/session")"
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
status
jsok "$TMP/s.json" "d['result']['last_return']['ok'] is True and d['result']['last_return']['session_id'] == '$SID'" "last_return names that session's public id"
grep -q "$TOK" "$TMP/s.json" && bad "the secret name is in status" || ok "... and never the secret name"
chmod 500 "$STATE"
begin
chmod 700 "$STATE"
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["kept_on_disk"] is False' "the state folder cannot take the record: kept_on_disk is false (before: true whenever a state folder existed)"
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"keep\"}" >/dev/null

echo "== a given-up session across a restart: still given up, its bound runs on (3.0 triple check)"
stop; fixture; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=20000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
GTOK=$(sed -n 's/^token = //p' "$STATE/session")
kill_client
waitfor 4 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' || bad "not given up"
for k in 1 2 3 4 5 6 7 8 9; do reset_ev; sleep 0.4; done   # postponed: never 1.5 s of quiet (the return fell due after 1.5 s)
grep -qx "given_up = 1" "$STATE/session" && grep -q "^due_since_boottime_ms = [0-9]" "$STATE/session" && ok "the record says the session was given up, and when its return fell due" || bad "record: $(cat "$STATE/session")"
mark
stop; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=20000 || exit 1
status
js "$TMP/s.json" 'd["result"]["session"] is not None and d["result"]["session"]["state"] in ("return-due", "returning") and d["result"]["session"]["return_gives_up_in_s"] is not None and d["result"]["session"]["return_gives_up_in_s"] <= 19' &&
    grep -q "<4>srs-burnerd: a tuning session of user id $ME on the card at PCI 0000:03:00.0 had been given up when srs-burnerd stopped" "$TMP/daemon.log" &&
    ok "after a restart: still given up (its return due, not open again), and its bound runs on (at most 19 s of 20 s left)" || { bad "given up after the restart"; cat "$TMP/s.json"; }
ask "{\"method\":\"tuning_session_heartbeat\",\"session\":\"$GTOK\"}" >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "session-returning"' "... its old name does not open it again (session-returning)"
waitfor 8 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] \
    && ok "... once quiet, the start values come back (290 W)" || { bad "return after the restart: $(since)"; cat "$TMP/s.json"; }
stop; fixture; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=3000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
kill_client
waitfor 4 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "given-up"' || bad "not given up"
reset_ev; sleep 0.4; reset_ev
stop; sleep 3.5; mark
start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=3000 || exit 1
sleep 2.5
status
jsok "$TMP/s.json" 'd["result"]["session"] is None and d["result"]["last_return"]["ok"] is False and "waited longer than 3 s" in d["result"]["last_return"]["message"]' "given up, and the service was stopped past the bound: no return, last_return FAILED"
[ -z "$(since)" ] && [ ! -e "$STATE/session" ] && grep -q "<3>srs-burnerd: TUNING SESSION OF USER ID $ME ON THE CARD AT PCI 0000:03:00.0: it had been given up, and its return waited longer than 3 s" "$TMP/daemon.log" \
    && ok "... nothing written, the record removed, an error line that says so (not \"stopped for longer than 10 min\")" || bad "past the bound: $(since)"

echo "== a GPU reset between the return's note and its first write: nothing reached the driver, the attempt is not spent (3.0 triple check)"
stop; fixture; start $FAST SRS_BURNERD_TEST_RETURN_PAUSE_MS=2000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
mark; kill_client
for i in $(seq 1 200); do grep -qx "returning = 1" "$STATE/session" 2>/dev/null && break; sleep 0.05; done
sleep 1.2; reset_ev   # in the pause, shortly before the first write
waitfor 6 'd["result"]["session"] is not None and d["result"]["session"]["state"] == "return-due" and d["result"]["session"]["return_tries"] >= 1' && ! grep -qx "returning = 1" "$STATE/session" && [ -z "$(since)" ] \
    && ok "the first write was stopped by the reset before the driver: the return waits again, and the record no longer says returning = 1" || { bad "unspent: $(since)"; cat "$TMP/s.json"; cat "$STATE/session" 2>&1 | tail -3; }
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|c" ] \
    && ok "... after the next quiet wait the start values come back (290 W)" || { bad "second try: $(since)"; cat "$TMP/s.json"; }

echo "== the postponement is said and cleared; readers fail closed (3.0 triple check)"
stop; fixture; start $FAST SRS_BURNERD_TEST_GIVE_UP_MS=30000 || exit 1
sleep 1.6
hold 0 "{\"method\":\"gpu_apply_settings\",$ID0,\"power_limit_w\":250,\"session\":\"@TOKEN@\"}"
mkdir -p "$R/proc/4242"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
kill_client
waitfor 8 'd["result"]["session"] is not None and d["result"]["session"]["return_tries"] >= 1 and d["result"]["session"]["return_postponed"] is False' \
    && ok "a return that was tried (refused while LACT runs): not shown as postponed any more" || { bad "postponed stays"; cat "$TMP/s.json"; }
rm -f "$R/run/lactd.sock"
waitfor 8 'd["result"]["session"] is None' >/dev/null
begin
w gpu_apply_settings "\"power_limit_w\":250,\"session\":\"$TOK\""
reset_ev; sleep 0.3
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
grep -q "<4>srs-burnerd: tuning session of user id $ME on the card at PCI 0000:03:00.0: its client asked for the start values, but the return is postponed" "$TMP/daemon.log" \
    && ok "end, start right after a reset: the postponement is logged (warning), as for a given-up session" || bad "no postponement line for the end"
waitfor 6 'd["result"]["session"] is None' >/dev/null
chmod 000 "$R/proc"
w gpu_apply_power_limit '"power_limit_w":250'
chmod 755 "$R/proc"
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "other-service" and "cannot read the list of running programs" in d["error"]' "the process list cannot be read: nothing written (it cannot tell whether CoreCtrl's helper runs)"
printf 'error\n' >"$D0/power/runtime_status"; caps
jsok "$TMP/c.json" 'd["result"]["gpus"][0]["asleep"] is True' "a power state of \"error\": the reader counts the card as asleep (as the writer)"
printf 'active\n' >"$D0/power/runtime_status"

echo "== the real waits (20 s without a heartbeat, 15 s quiet wait)"
stop; fixture; start || exit 1
reset_ev; sleep 0.3
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "reset-wait" and "15 s" in d["error"]' "a reset line: the next change is refused"
sleep 13.5
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is False and d["code"] == "reset-wait"' "... still refused 14 s after it"
sleep 2
w gpu_apply_power_limit '"power_limit_w":300'
jsok "$TMP/a.json" 'd["ok"] is True' "... and made 16 s after it"
hold 2 "{\"method\":\"gpu_apply_settings\",$ID0,\"voltage_offset_mv\":-60,\"session\":\"@TOKEN@\"}"
sleep 24
status; jsok "$TMP/s.json" 'd["result"]["session"]["state"] == "open"' "a client that sends a heartbeat every 2 s keeps its session open past the 20 s (24 s)"
kill_client
mark
sleep 15
status; jsok "$TMP/s.json" 'd["result"]["session"]["state"] == "open"' "killed: 15 s later the session is still open (20 s without a heartbeat)"
sleep 6.5
status; jsok "$TMP/s.json" 'd["result"]["session"]["state"] == "given-up" and d["result"]["session"]["return_in_s"] >= 9' "21.5 s: given up, the return after the 15 s quiet wait"
[ -z "$(since)" ] && ok "... nothing written yet" || bad "written too early: $(since)"
waitfor 17 'd["result"]["session"] is None' && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && [ "$(vo)" = "-100mV" ] && [ "$(cap)" = 300000000 ] \
    && ok "after the quiet wait the start values are back (-100 mV; 300 W was the card's value when the session began)" || { bad "real-wait return: $(since)"; cat "$TMP/s.json"; }

echo "== RTM fix F1 M2: the return's own commit is answered with an error (M29) - never the trial values committed again"
fresh() { stop; fixture; conf; rm -rf "$STATE"; mkdir -p "$STATE"; chmod 700 "$STATE"; }
fresh; start $FAST || exit 1
begin; w gpu_apply_voltage_offset "\"voltage_offset_mv\":-60,\"session\":\"$TOK\""
stop; mark; start $FAST FAKE_SYSFS_FAULT=commit-then-fails-once || exit 1   # (the return's commit is this service's first)
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
[ "$(since)" = "vo -100|s 300|m 1 1375|c|c" ] && [ "$(vo)" = "-100mV" ] && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' \
    && ok "the return's commit errors once: the start values, still staged, are committed once more (vo -100, the other lines as they are, c, c) - never vo -60 again; the card ends at -100 mV" \
    || { bad "F1 M2 retry: $(since) vo $(vo)"; cat "$TMP/s.json"; }
fresh; start $FAST || exit 1
begin; w gpu_apply_voltage_offset "\"voltage_offset_mv\":-60,\"session\":\"$TOK\""
stop; mark; start $FAST FAKE_SYSFS_FAULT=commit-then-fails || exit 1
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
[ "$(since)" = "vo -100|s 300|m 1 1375|c|c" ] && ! since | grep -q "vo -60" \
    && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "NOT put back" in d["result"]["last_return"]["message"] and "trial values" in d["result"]["last_return"]["message"] and "may or may not have reached" in d["result"]["last_return"]["message"] and "restore start" in d["result"]["last_return"]["message"] and "restore stock" in d["result"]["last_return"]["message"] and "committed the start values once more and that failed too" in d["result"]["last_return"]["message"]' \
    && ok "... and when the second commit errors too: nothing more is written (no vo -60), the outcome says the start values may or may not have reached the card" \
    || { bad "F1 M2 twice: $(since)"; cat "$TMP/s.json"; }
# (R2 review N7) the second try stops before its commit (another program staged -120 mV after the first commit): the
# outcome never says the start values were committed once more
fresh; start $FAST || exit 1
begin; w gpu_apply_voltage_offset "\"voltage_offset_mv\":-60,\"session\":\"$TOK\""
stop; mark; start $FAST FAKE_SYSFS_FAULT=commit-then-fails-once "FAKE_SYSFS_FOREIGN=4:vo -120" || exit 1
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
[ "$(since)" = "vo -100|s 300|m 1 1375|c" ] \
    && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "failed before its commit" in d["result"]["last_return"]["message"] and "committed the start values once more" not in d["result"]["last_return"]["message"] and "may or may not have reached" in d["result"]["last_return"]["message"]' \
    && ok "... and when the second try stops before its commit: no second c, and the outcome says it failed before its commit (never 'committed once more')" \
    || { bad "R2 N7: $(since)"; cat "$TMP/s.json"; }
# (R3 review B1) the second try's commit IS made and a step after it fails (the commit puts the power limit back, and the
# limit cannot be written back): never "failed before its commit"
fresh; start $FAST || exit 1
begin; w gpu_apply_voltage_offset "\"voltage_offset_mv\":-60,\"session\":\"$TOK\""
stop; mark; start $FAST FAKE_SYSFS_FAULT=commit-then-fails-once,commit-resets-cap,reject-cap || exit 1
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
cp "$TMP/s.json" "$TMP/b1.json"
[ "$(since)" = "vo -100|s 300|m 1 1375|c|c|290000000|290000000" ] \
    && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "failed before its commit" not in d["result"]["last_return"]["message"] and "that commit was made" in d["result"]["last_return"]["message"]' \
    && ok "... and when the second commit is made and the power-limit put-back after it fails: the outcome says the commit was made and what failed after it (never 'failed before its commit')" \
    || { bad "R3 B1: $(since)"; cat "$TMP/s.json"; }
# (R4) the first failure is the power-limit upload (old kernels: that write sends the staged table); the second try writes the
# limit again, then another program stages -120 mV and the check before the commit refuses: the outcome says that power-limit
# write may have sent the start values to the card
fresh; start $FAST || exit 1
begin; w gpu_apply_settings "\"voltage_offset_mv\":-60,\"power_limit_w\":250,\"session\":\"$TOK\""
js "$TMP/a.json" 'd["ok"] is True' || { bad "R4 trial"; cat "$TMP/a.json"; }
stop; mark; start $FAST FAKE_SYSFS_FAULT=cap-moves-then-fails-once "FAKE_SYSFS_FOREIGN=5:vo -120" || exit 1
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
[ "$(since)" = "vo -100|s 300|m 1 1375|290000000|290000000" ] \
    && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is False and "wrote the power limit again, but that failed before its commit" in d["result"]["last_return"]["message"] and "may or may not have reached the card" in d["result"]["last_return"]["message"]' \
    && ok "... and when the second try's power-limit write goes through and the check before its commit refuses: no c, and the outcome says that write may have sent the start values to the card" \
    || { bad "R4 item 5: $(since)"; cat "$TMP/s.json"; }

fresh; start $FAST || exit 1
begin; w gpu_apply_power_limit "\"power_limit_w\":250,\"session\":\"$TOK\""
stop; mark; start $FAST FAKE_SYSFS_FAULT=cap-moves-then-fails-once || exit 1
waitfor 12 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
! since | grep -q "^250000000\||250000000" && [ "$(cap)" = 290000000 ] && [ "$(since)" = "vo -100|s 300|m 1 1375|290000000|290000000" ] \
    && ok "a power-limit-only return whose write moved the limit and failed: the START value (290 W) is written once more - never the trial 250 W (4.2.1: the first try with the card's own values staged again before it)" \
    || { bad "F1 M2 power-only: $(since) cap $(cap)"; cat "$TMP/s.json"; }

echo "== RTM fix F1 L4: the return of a power limit alone is exempt from the power-limit-alone refusal (M30 / L46)"
fresh; start $FAST || exit 1; sleep 1.6   # (past the quiet wait after the service's start: the return runs at once)
begin; w gpu_apply_power_limit "\"power_limit_w\":250,\"session\":\"$TOK\""
sed -i 's/^0: 1375Mhz$/0: 1450Mhz/' "$D0/pp_od_clk_voltage"   # another program stages a lowest memory clock above the highest
mark; ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"
js "$TMP/a.json" 'd["ok"] is True' && [ "$(since)" = "290000000" ] && [ "$(cap)" = 290000000 ] \
    && ok "a value outside SRS's limits staged meanwhile: the start power limit (290 W) is still put back (putting start values back must always work)" || { bad "F1 L4: $(since)"; cat "$TMP/a.json"; }

echo "== RTM fix p1-F14: an end with restore=start while an admitted change is still on its way waits for it"
fresh; start $FAST SRS_BURNERD_TEST_GATE_PAUSE_MS=1200 || exit 1; sleep 1.6
begin
ask "{\"method\":\"gpu_apply_voltage_offset\",$ID0,\"voltage_offset_mv\":-60,\"session\":\"$TOK\"}" >"$TMP/race.json" & RP=$!
sleep 0.5; mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$TOK\",\"restore\":\"start\"}" >"$TMP/a.json"; wait $RP
waitfor 8 'd["result"]["session"] is None and d["result"]["last_return"] is not None'
[ "$(vo)" = "-100mV" ] && js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True' && grep -q "vo -60" "$LOG" \
    && ok "the change passed the session gate first (-60 mV written), the end waited for it and put -100 mV back - never 'already had the start values' with -60 left" \
    || { bad "p1-F14: vo $(vo) writes $(writes)"; cat "$TMP/a.json" "$TMP/s.json"; }

echo "== triage #4: a change that names the session must name the card the session began on (its ids too)"
fresh; start $FAST || exit 1
begin; printf '0x7551\n' >"$D0/device"; mark
ask "{\"method\":\"gpu_apply_voltage_offset\",\"pci\":\"0000:03:00.0\",\"vendor_id\":\"0x1002\",\"device_id\":\"0x7551\",\"subsystem_vendor_id\":\"0x1eae\",\"subsystem_device_id\":\"0x8811\",\"voltage_offset_mv\":-60,\"session\":\"$TOK\"}" >"$TMP/a.json"
js "$TMP/a.json" 'd["ok"] is False and d["code"] == "wrong-card" and "not the card this tuning session began on" in d["error"]' && [ -z "$(since)" ] \
    && ok "another card model at the session's address (a client that read the new ids): refused (wrong-card), nothing written" || { bad "#4: $(since)"; cat "$TMP/a.json"; }
printf '0x7550\n' >"$D0/device"

echo "== 3.1.0: the automatic return never puts back a start offset that crashed the card (the owner's hands-on test, 2026-12-01)"
# (a GPU reset often takes the desktop and SRS with it: then the service's own return is the one that runs. Before 3.1.0
# it put the plain start values back - also the ones that had just crashed the card)
stok() { sed -n 's/^token = //p' "$STATE/session"; }
gone_return() {   # gone_return: kill the client, wait for the automatic return's outcome (status in $TMP/s.json)
    mark; kill_client
    waitfor 10 'd["result"]["session"] is None and d["result"]["last_return"] is not None' || { bad "no outcome of the automatic return"; cat "$TMP/s.json"; }
}
fresh; start $FAST || exit 1
sleep 1.6
hold 0.3
reset_ev; sleep 1.7   # a GPU reset while the card has the session's start values (as the owner's plan stress test at -150 mV)
gone_return
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "but NOT the voltage offset -100 mV (the kernel reported a GPU reset of this card at" in d["result"]["last_return"]["message"] and "nor the core clock offset +300 MHz" in d["result"]["last_return"]["message"] and "0 mV and 0 MHz (factory)" in d["result"]["last_return"]["message"]' \
    && [ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] && [ "$(cap)" = 290000000 ] \
    && ok "a reset on the start values (-100 mV, +300 MHz), then the client died: both offsets back to 0 (factory), NOT the values that crashed the card; 290 W as it was" \
    || { bad "reset on the start values: the card is on $(vo) / $(sclk) / $(cap) (writes $(since))"; head -c 1500 "$TMP/s.json"; echo; }
[ "$(since)" = "s 0|vo 0|m 1 1375|c" ] && ok "... the power limit was not written and the memory clock only staged again as it was (s 0, vo 0, m 1 1375, c)" || bad "... writes: $(since)"
grep -q "<4>srs-burnerd: a GPU reset of the card at PCI 0000:03:00.0 during the tuning session of user id $ME, while the card had voltage offset -100 mV, core clock offset +300 MHz" "$TMP/daemon.log" \
    && grep -q "<4>srs-burnerd: tuning session of user id $ME on the card at PCI 0000:03:00.0: its automatic return does not put back a start value that crashed the card" "$TMP/daemon.log" \
    && ok "... the journal says it plainly: the reset and the values the card had, then what the return did not put back" || { bad "... journal"; tail -6 "$TMP/daemon.log"; }

fresh; start $FAST || exit 1
sleep 1.6
hold 0.3 "{\"method\":\"gpu_apply_settings\",$ID0,\"voltage_offset_mv\":-110,\"session\":\"@TOKEN@\"}"
reset_ev; sleep 1.7   # a reset at -110 mV, deeper than the start (-100 mV): the step crashed, not the start
gone_return
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "NOT" not in d["result"]["last_return"]["message"]' && [ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "300Mhz" ] \
    && ok "a reset at -110 mV (deeper than the start, -100 mV): the start values come back as before (-100 mV, +300 MHz)" || { bad "reset at a deeper value: $(vo) / $(sclk)"; head -c 1500 "$TMP/s.json"; echo; }
# ... and the next session that begins ON -110 mV: its client dies with no reset at all - -110 mV crashed the card in the
# earlier session, so it is not put back (the owner's second crash: the next search began on the value that crashed)
w gpu_apply_voltage_offset '"voltage_offset_mv":-110'
hold 0.3 "{\"method\":\"gpu_apply_settings\",$ID0,\"sclk_offset_mhz\":350,\"session\":\"@TOKEN@\"}"
gone_return
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "but NOT the voltage offset -110 mV" in d["result"]["last_return"]["message"] and "in an earlier session" in d["result"]["last_return"]["message"] and "core clock offset +" not in d["result"]["last_return"]["message"].split("but NOT")[1]' \
    && [ "$(vo)" = "0mV" ] && [ "$(sclk)" = "300Mhz" ] \
    && ok "a later session begun on -110 mV (it crashed the card in the earlier session), its client dead: 0 mV, not -110 mV; the core clock offset back to +300 MHz (never blamed)" \
    || { bad "crashed in an earlier session: $(vo) / $(sclk)"; head -c 1500 "$TMP/s.json"; echo; }

fresh; start $FAST || exit 1
sleep 1.6
HOLD_BEGIN='"memory_clock_up_only":true' hold 0.3 "{\"method\":\"gpu_apply_settings\",$ID0,\"mclk_max_mhz\":1450,\"session\":\"@TOKEN@\"}"
reset_ev; sleep 1.7   # a reset at 1450 MHz in a VRAM search's session (memory clock up only)
gone_return
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "NOT" not in d["result"]["last_return"]["message"]' && [ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "300Mhz" ] \
    && [ "$(since)" = "m 1 1375|vo -100|s 300|c" ] \
    && ok "a reset at 1450 MHz in a VRAM search's session: the memory clock back to 1375 MHz as it was; the offsets only staged again at the card's values (-100 mV, +300 MHz: not changed, never blamed)" \
    || { bad "VRAM session: $(vo) / $(sclk), writes $(since)"; head -c 1500 "$TMP/s.json"; echo; }

# 3.1.1 (review F3 of 3.1.0): a reset while nothing was changed blamed both offsets as they were - also a 0. The record
# then said "+0 MHz", and for 24 h every positive core clock offset counted as "as high as" it: a later session begun on
# +300 MHz whose client died got +300 MHz back as 0 MHz, "crashed at +0 MHz". An offset of 0 is factory: never noted
fresh; start $FAST || exit 1
sleep 1.6
w gpu_apply_settings '"sclk_offset_mhz":0'
hold 0.3
reset_ev; sleep 1.7   # a reset on the start values -100 mV, +0 MHz (nothing changed: both offsets would be blamed)
gone_return
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "but NOT the voltage offset -100 mV" in d["result"]["last_return"]["message"] and "core clock offset" not in d["result"]["last_return"]["message"].split("but NOT")[1]' \
    && [ "$(vo)" = "0mV" ] && [ "$(sclk)" = "0Mhz" ] \
    && ok "a reset on -100 mV, +0 MHz: the voltage offset back at 0 mV (it crashed the card), the core clock offset +0 MHz is never named as crashed" \
    || { bad "reset on -100 mV / +0 MHz: $(vo) / $(sclk)"; head -c 1500 "$TMP/s.json"; echo; }
grep -q "<4>srs-burnerd: a GPU reset of the card at PCI 0000:03:00.0 during the tuning session of user id $ME, while the card had voltage offset -100 mV, core clock offset +0 MHz.*noted for 24 h - an automatic return never puts back a voltage offset as deep as that" "$TMP/daemon.log" \
    && ok "... the journal: only the voltage offset is noted, not the core clock offset of 0" || { bad "... journal"; tail -4 "$TMP/daemon.log"; }
w gpu_apply_settings '"sclk_offset_mhz":300,"voltage_offset_mv":-50'
hold 0.3
gone_return   # a later session begun on -50 mV, +300 MHz; its client dies, no reset at all
js "$TMP/s.json" 'd["result"]["last_return"]["ok"] is True and "NOT" not in d["result"]["last_return"]["message"]' && [ "$(vo)" = "-50mV" ] && [ "$(sclk)" = "300Mhz" ] \
    && ok "... a later session begun on -50 mV, +300 MHz, its client dead: both put back as they were - +300 MHz is not \"as high as\" a crash at +0 MHz" \
    || { bad "... after a crash noted at +0 MHz: $(vo) / $(sclk)"; head -c 1500 "$TMP/s.json"; echo; }

fresh; start $FAST || exit 1
sleep 1.6
hold 0.3
reset_ev; sleep 1.7
mark
ask "{\"method\":\"tuning_session_end\",\"session\":\"$(stok)\",\"restore\":\"start\"}" >"$TMP/a.json"
kill_client
jsok "$TMP/a.json" 'd["ok"] is True and "NOT" not in d["result"]["note"]' "a reset on the start values, then the client ASKED for the start values: put back exactly, as before (the client avoids crashed values itself)"
[ "$(vo)" = "-100mV" ] && [ "$(sclk)" = "300Mhz" ] && ok "... -100 mV, +300 MHz" || bad "... the card is on $(vo) / $(sclk)"

echo "== safety"
cat "$LOG" >>"$TMP/all-writes.log" 2>/dev/null
grep -q BLOCKED "$TMP/all-writes.log" && bad "a write to a REAL /sys, /proc/sys or /dev path was attempted" || ok "no write ever went to a real /sys, /proc/sys or /dev path"
grep -q "netlink" "$TMP/daemon.log" && grep -q "cannot be received" "$TMP/daemon.log" && bad "the test build tried the kernel's netlink socket" || ok "the test build never opened the kernel's netlink socket"
grep -q '^PrivateUsers' "$HERE/../srs-burnerd.service.in" && bad "the unit has PrivateUsers= (uevents would never reach the service)" || ok "the unit has no PrivateUsers= (the uevents reach the service's network namespace)"
"$BIN" --paths | grep -qx "state     $STATE" && SRS_BURNERD_STATE=/var/lib/srs-burnerd "$BIN" --paths | grep -qx "state     (none: kept in memory only)" \
    && ok "the test build uses only the test's state folder, never the real one (/var/lib/srs-burnerd is refused)" || bad "state folder of the test build"
stop
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || { echo "SOME FAILED"; echo "--- service log (last 40 lines)"; tail -40 "$TMP/daemon.log"; }
exit $fail
