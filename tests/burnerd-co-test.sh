#!/usr/bin/env bash
# tests/burnerd-co-test.sh - srs-burnerd's one CPU request, cpu_co_read (SRS 3.2, design section 13): every core's Curve
# Optimizer value, read only, through the made-up ryzen_smu driver of tests/fake_sysfs.c. A good read (Raphael, all-core
# -25 with one core at -20), read without the GPU tuning agreement, a family not verified and an unknown one (no SMU
# command at all), no driver, the SMU busy with another program named (ZenTune in the made-up /proc), passes that
# disagree, the false OK of the driver, two CCDs (read, numbering not verified), and the request's refusals (no fields:
# no message ID, no core, no value). The status lists cpu-co-read-v1, protocol 1.6.
#
#   tests/burnerd-co-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO      (tests/burnerd-write-test.sh runs it at its end)
#
# SAFETY: as tests/burnerd-write-test.sh. The service is its TEST build on a made-up /sys and /proc in a scratch folder,
# with FAKE-SYSFS.SO preloaded: it plays the ryzen_smu driver there and refuses (and logs as BLOCKED) any open of the
# REAL /sys/kernel/ryzen_smu_drv - the test fails on a BLOCKED line. Runs as the normal user, never the installed
# service, never the real socket. Helper processes are ended by their own PID only. No load.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsc.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsc.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

R=$TMP/root
LOG=$TMP/writes.log
SMU=$R/sys/kernel/ryzen_smu_drv
machine() {   # machine NCORES [L3-OF-THE-SECOND-HALF]   cores i = CPUs i and i + NCORES; one L3 (0) unless the second half has another
    rm -rf "$R"; mkdir -p "$R/proc" "$R/run"
    local n=$1 i t cpu l3
    for i in $(seq 0 $((n - 1))); do
        l3=0; [ -n "${2:-}" ] && [ "$i" -ge $((n / 2)) ] && l3=$2
        for t in 0 1; do
            cpu=$((i + t * n))
            mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
            echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"
            echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
            echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"
            echo "$l3" >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
        done
    done
}
driver() {   # driver CODENAME   the made-up ryzen_smu folder; fake_co: every core -25, core 2 -20 (CCD 1 cores -15)
    mkdir -p "$SMU"
    echo "$1" >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 %d\n' "$i" $([ $i = 2 ] && echo -20 || echo -25) >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"   # no agreement: a read needs none
start() {   # start [ENV=VALUE...]
    stop
    : >"$LOG"
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; }
ask() { $CL ask "$SOCK" "$@"; }
co() { ask '{"method":"cpu_co_read"}' >"$TMP/a.json"; }
ncmd() { grep -c 'rsmu_cmd	' "$LOG"; }

echo "== a good read (Raphael, one CCD, 8 cores), no agreement"
machine 8; driver 20
start || exit 1
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["protocol_minor"] >= 6 and "cpu-co-read-v1" in d["result"]["capabilities"] and d["result"]["mode"] == "read-only"' \
    "status: protocol 1.6 or later, cpu-co-read-v1, read-only (no agreement)"
co
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["state"] == "ok" and d["result"]["codename"] == 20 and d["result"]["family"] == "Raphael" and d["result"]["layout_verified"] is True and d["result"]["tries"] == 1' \
    "cpu_co_read: ok, Raphael, layout verified, first try"
jsok "$TMP/a.json" '[(c["core"], c["co"]) for c in d["result"]["cores"]] == [(0,-25),(1,-25),(2,-20),(3,-25),(4,-25),(5,-25),(6,-25),(7,-25)]' \
    "every core's CO: -25, core 2 at -20"
jsok "$TMP/a.json" '[(r["core"], r["word"]) for r in d["result"]["raw"]][:3] == [(0,"0xFFFFFFE7"),(1,"0xFFFFFFE7"),(2,"0xFFFFFFEC")] and len(d["result"]["raw"]) == 8' \
    "the raw answer words of the last pass, sign-extended as the real SMU answers (0xFFFFFFE7 = -25, 0xFFFFFFEC = -20)"
[ "$(ncmd)" = 16 ] && grep -q '0xD5 arg 0x00700000	status 0x01 result 0xFFFFFFE7' "$LOG" && ! grep -q 'mp1_smu_cmd' "$LOG" \
    && ok "16 RSMU commands (message 0xD5, each core's mask, two passes); no MP1 command" || { bad "the commands"; cat "$LOG"; }
grep -v -e 'rsmu_cmd	0xD5 arg' -e 'smu_args	arg0' "$LOG" | grep -q . && { bad "something else was written"; cat "$LOG"; } || ok "nothing else written (only smu_args and rsmu_cmd)"
for q in '{"method":"cpu_co_read","msg":213}' '{"method":"cpu_co_read","core":2,"co":-30}' '{"method":"cpu_co_read","message_id":"0xD5"}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request" and d["error"].startswith("unknown request field")' || { bad "$q accepted"; cat "$TMP/r.json"; }
done
for q in '{"method":"cpu_co_write","core":2,"co":-30}' '{"method":"cpu_co_apply"}' '{"method":"smu_command","msg":213}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request" and d["error"].startswith("unknown method")' || { bad "$q accepted"; cat "$TMP/r.json"; }
done
[ "$(ncmd)" = 16 ] && ok "a message ID, a core or a value in the request is refused; a CO write or a raw SMU command is an unknown method; nothing sent for them" \
    || { bad "a refused request sent a command"; cat "$LOG"; }
stop

echo "== the SMU busy, passes that disagree, the driver's false OK"
start FAKE_SYSFS_FAULT=smu-busy || exit 1
co
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["state"] == "unreliable" and d["result"]["tries"] == 3 and d["result"]["busy"] is None and d["result"]["cores"] == []' \
    "busy: 3 tries, could not be read reliably, no values"
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
co
jsok "$TMP/a.json" 'd["result"]["state"] == "unreliable" and d["result"]["busy"] == "ZenTune"' "  ... with ZenTune running: named"
rm -rf "$R/proc/4242"
stop
start FAKE_SYSFS_FAULT=smu-busy-once || exit 1
co
jsok "$TMP/a.json" 'd["result"]["state"] == "ok" and d["result"]["tries"] == 2' "busy once: read on the second try"
stop
start FAKE_SYSFS_FAULT=smu-unstable || exit 1
co
jsok "$TMP/a.json" 'd["result"]["state"] == "unreliable" and "different values" in d["result"]["why"]' "two passes never agree: could not be read reliably"
stop
start FAKE_SYSFS_FAULT=smu-echo || exit 1
co
jsok "$TMP/a.json" 'd["result"]["state"] == "failed" and d["result"]["why"] == "the SMU did not answer this read message (0xD5)" and d["result"]["busy"] is None' \
    "every try refused with an echo by every core (the driver's false OK): failed, \"the SMU did not answer this read message (0xD5)\""
stop
cp "$SMU/fake_co" "$TMP/fake_co.all"; printf '0x00000000 -25\n0x00100000 -25\n' >"$SMU/fake_co"   # cores 2..7 not answered
start || exit 1
co
jsok "$TMP/a.json" 'd["result"]["state"] == "unreliable" and "came back unchanged" in d["result"]["why"]' "some cores echo, others answer: could not be read reliably"
stop
cp "$TMP/fake_co.all" "$SMU/fake_co"

echo "== two CCDs"
machine 16 8; driver 20
start || exit 1
co
jsok "$TMP/a.json" 'd["result"]["state"] == "ok" and d["result"]["layout_verified"] is False and d["result"]["cores"][8] == {"core": 8, "co": -15} and d["result"]["cores"][7]["co"] == -25' \
    "read, core 8 = CCD 1 core 0 (mask 0x10000000), numbering not verified"
stop

echo "== families not read, no driver"
machine 8
for cn in 23 12 14 21 4 99; do
    driver $cn
    start || exit 1
    co
    js "$TMP/a.json" 'd["ok"] is True and d["result"]["state"] == "not-yet" and d["result"]["cores"] == []' && [ "$(ncmd)" = 0 ] \
        || { bad "codename $cn: not 'not-yet' or a command was sent"; cat "$TMP/a.json" "$LOG"; }
    stop
done
ok "Granite Ridge, Vermeer, Cezanne, Phoenix (known, not verified), Matisse, an unknown codename: not read on this CPU yet, no SMU command"
rm -rf "$SMU"
start || exit 1
co
jsok "$TMP/a.json" 'd["ok"] is True and d["result"]["state"] == "no-driver" and d["result"]["codename"] is None' "no ryzen_smu folder: no-driver"
stop

echo "== safety net"
grep -q . "$TMP/all.log" && ! grep -q -e BLOCKED -e DENIED "$TMP/all.log" && ok "the real /sys/kernel/ryzen_smu_drv was never opened, nor any other file written" \
    || { bad "a BLOCKED / DENIED open"; grep -h -e BLOCKED -e DENIED "$TMP/all.log"; }
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
