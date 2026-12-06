#!/usr/bin/env bash
# tests/burnerd-co-write-test.sh - srs-burnerd's CPU CO session (4.0 chain A Task 7): cpu_co_session_begin, cpu_co_set (every
# write read back on every core), cpu_co_heartbeat and cpu_co_session_end (the start values back), through the made-up
# ryzen_smu driver of tests/fake_sysfs.c on a made-up 8-core one-CCD Raphael (codename 20, core ids 0-7, L3 id 0, an
# "8-Core" desktop model name). The refusals (no agreement, read-only CPUs, outside the limits, SMU tools running, another
# tool's SMU lock held, the state folder not writable), the safety stops (a set on the wrong core, ignored, busy, core 0's
# echo), core 0's "not confirmed" (V3), the GPU's records untouched, and chain D's extension points with the test stub
# (tests/bcp_ext_stub.c, SRS_BURNERD_TEST_EXT=1).
#
#   tests/burnerd-co-write-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO      (tests/burnerd-write-test.sh runs it at its end)
#
# SAFETY: the service is its TEST build on a made-up /sys and /proc in a scratch folder, with FAKE-SYSFS.SO preloaded: it
# plays the ryzen_smu driver there and refuses (and logs as BLOCKED) any open of the REAL /sys/kernel/ryzen_smu_drv - the
# test fails on a BLOCKED, FORBIDDEN or INTERLEAVED line. The lock files of ZenSMU and linux-ryzen-undervolt are made-up ones
# under the scratch root, never /run/lock/zensmu.lock or /var/run/ruv.lock. Runs as the normal user, never the installed
# service, never the real socket. Helper processes are ended by their own PID only. No load.
#
# SRS_TEST_UPDATE_GOLDEN=1 writes the golden answers (tests/burnerd_cpu_golden) instead of comparing them.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
GOLD=$HERE/burnerd_cpu_golden
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsw.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsw.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
HPIDS=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; for p in $HPIDS; do kill "$p" 2>/dev/null; done; chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 2500 "$1"; echo; }; }
jget() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
print(eval(sys.argv[2]))' "$1" "$2" 2>/dev/null; }

R=$TMP/root
LOG=$TMP/writes.log
SMU=$R/sys/kernel/ryzen_smu_drv
ST=$TMP/state
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
machine() {   # machine NCORES [L3-OF-THE-SECOND-HALF] [MODEL]   cores i = CPUs i and i + NCORES; the boot's id; /proc/cpuinfo
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "${3:-$MODEL}" >"$R/proc/cpuinfo"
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
driver() {   # driver CODENAME [CO0 .. CO7]   the made-up ryzen_smu folder; fake_co: CCD 0's eight cores (default -10 each)
    mkdir -p "$SMU"
    echo "$1" >"$SMU/codename"; shift
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    local i v
    for i in 0 1 2 3 4 5 6 7; do v=${1:--10}; [ $# -gt 0 ] && shift; printf '0x00%d00000 %d\n' "$i" "$v" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cos() {   # the made-up SMU's CO of CCD 0's cores, "c0 c1 ... c7" (what the CPU really has now)
    python3 -I -c 'import sys
v = {}
for l in open(sys.argv[1]):
    p = l.split()
    if len(p) >= 2 and p[0].startswith("0x00") and p[0].endswith("00000"):
        try: v[int(p[0][4])] = int(p[1])
        except ValueError: pass
print(" ".join(str(v.get(i)) for i in range(8)))' "$SMU/fake_co"; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
mkdir -p "$ST"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
V=$("$BIN" --cpu-agreement-version)
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"   # no GPU agreement: a CPU session never needs it
agree() { printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"; chmod 644 "$CPUC"; }
start() {   # start [ENV=VALUE...]
    stop
    : >"$LOG"
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
# the PC restarts after a failed return: the BIOS values are back by themselves, and Task 8's start moves the kept record away
reboot() { stop; rm -f "$ST/cpu-co-session"; }
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; cat "$TMP/daemon.log" >>"$TMP/all-daemon.log" 2>/dev/null; }
ask() { $CL ask "$SOCK" "$@"; }
nset() { grep -c 'rsmu_cmd	0x06' "$LOG"; }
ncmd() { grep -c 'rsmu_cmd	' "$LOG"; }
nlines() { wc -l <"$LOG"; }
TOKEN=
begin() {   # begin [EXTRA-FIELDS]   -> $TMP/b.json, TOKEN
    ask "{\"method\":\"cpu_co_session_begin\"${1:+,$1}}" >"$TMP/b.json"
    TOKEN=$(jget "$TMP/b.json" 'd["result"]["session"] if d.get("ok") else ""')
}
cset() { ask "{\"method\":\"cpu_co_set\",\"session\":\"$TOKEN\",\"core\":$1,\"co\":$2${3:+,$3}}" >"$TMP/s.json"; }
cend() { ask "{\"method\":\"cpu_co_session_end\",\"session\":\"$TOKEN\"}" >"$TMP/e.json"; }
status() { ask '{"method":"status"}' >"$TMP/st.json"; }
ALL10="-10 -10 -10 -10 -10 -10 -10 -10"
# norm FILE: the answer or record with its random and boot-bound words replaced, for the golden comparison
norm() { python3 -I -c 'import re,sys
t = open(sys.argv[1]).read()
t = re.sub(r"[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}", "BOOT", t)
t = re.sub(r"\b[0-9a-f]{32}\b", "TOKEN", t)
t = re.sub(r"\b[0-9a-f]{16}\b", "PUB", t)
t = re.sub(r"hb_boot_ms = [0-9]+", "hb_boot_ms = HB", t)
t = re.sub(r"(?m)^uid = [0-9]+$", "uid = UID", t)
sys.stdout.write(t)' "$1"; }
golden() {   # golden NAME FILE: the normalised FILE is byte-identical to tests/burnerd_cpu_golden/NAME
    norm "$2" >"$TMP/g.$1"
    if [ "${SRS_TEST_UPDATE_GOLDEN:-}" = 1 ]; then mkdir -p "$GOLD"; cp "$TMP/g.$1" "$GOLD/$1"; ok "golden $1 written"; return; fi
    cmp -s "$TMP/g.$1" "$GOLD/$1" && ok "ext-none-identical: $1 is byte-identical to the golden one (tests/burnerd_cpu_golden/$1)" \
        || { bad "ext-none-identical: $1 differs from the golden one"; diff "$GOLD/$1" "$TMP/g.$1" | head -20; }
}

machine 8; driver 20
rm -f "$CPUC"
start || exit 1

echo "== begin-no-agreement"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "no-cpu-agreement" and "CPU agreement" in d["error"]' "no cpu.conf: refused no-cpu-agreement"
[ "$(ncmd)" = 0 ] && ok "... and nothing at all was sent to the SMU (no read, no write)" || { bad "the SMU was asked without the agreement"; cat "$LOG"; }
printf 'cpu_agreement = %s\ncolour = red\n' "$V" >| "$CPUC"; chmod 644 "$CPUC"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-conf-bad" and "colour" in d["error"]' "a cpu.conf with an unknown key: cpu-conf-bad, naming it"
printf 'cpu_agreement = %s\n' "$((V + 1))" >| "$CPUC"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "no-cpu-agreement" and "this build needs" in d["error"]' "another agreement version: no-cpu-agreement"
[ "$(ncmd)" = 0 ] && ok "... still nothing sent" || bad "the SMU was asked"

echo "== begin-ok"
agree
begin
jsok "$TMP/b.json" 'd["ok"] is True and len(d["result"]["session"]) == 32 and len(d["result"]["id"]) == 16 and d["result"]["floor"] == -30 and d["result"]["cap"] == 0 and d["result"]["smu_tools"] is None and d["result"]["kept_on_disk"] is True' \
    "begin: a session (32 hex) and its public id (16 hex), floor -30 (cpu.conf has none), cap 0, no SMU tools, kept on disk"
jsok "$TMP/b.json" '[(c["core"], c["co"]) for c in d["result"]["start"]] == [(i, -10) for i in range(8)]' "begin: start lists the 8 cores at -10"
[ "$(nset)" = 0 ] && [ "$(ncmd)" = 16 ] && ok "begin read every core (two passes, 16 commands) and wrote nothing" || { bad "begin's SMU commands"; cat "$LOG"; }
[ -f "$ST/cpu-co-session" ] && [ "$(stat -c %a "$ST/cpu-co-session")" = 600 ] && grep -qx "phase = open" "$ST/cpu-co-session" && grep -qx "start = 0:-10,1:-10,2:-10,3:-10,4:-10,5:-10,6:-10,7:-10" "$ST/cpu-co-session" \
    && grep -qx "uid = $ME" "$ST/cpu-co-session" && grep -qx "tools = -" "$ST/cpu-co-session" \
    && ok "the record cpu-co-session: mode 600, phase open, the start values, the user, no tools" || { bad "the record after begin"; cat "$ST/cpu-co-session"; }
golden begin.json "$TMP/b.json"
golden record-open.txt "$ST/cpu-co-session"
FIRST=$TOKEN

echo "== one-session, heartbeat"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-session-active"' "a second begin while one is open: cpu-session-active (only one CPU session at a time)"
TOKEN=$FIRST
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True and d["result"]["state"] == "open"' "heartbeat: {\"state\":\"open\"}"
ask '{"method":"cpu_co_heartbeat","session":"0123456789abcdef0123456789abcdef"}' >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "heartbeat with another token: no-session"
ask '{"method":"tuning_session_heartbeat","session":"'"$TOKEN"'"}' >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "the CPU session's token is not a GPU session (the two are separate)"

echo "== set-outside"
n0=$(ncmd); l0=$(nlines)
cset 3 -31
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "-30" in d["error"]' "core 3 to -31 (below the floor -30): outside-limits"
cset 3 1
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits"' "core 3 to +1 (positive): outside-limits"
cset 9 -20
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "no-such-core"' "core 9 (the CPU has 0-7): no-such-core"
ask '{"method":"cpu_co_set","session":"0123456789abcdef0123456789abcdef","core":3,"co":-20}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "no-session"' "a set naming another session: no-session"
[ "$(ncmd)" = "$n0" ] && ok "nothing was sent for any refusal (not even a read)" || { bad "a refused set sent a command"; tail -n +$((l0 + 1)) "$LOG"; }

echo "== set-ok"
cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["core"] == 3 and d["result"]["co"] == -28 and "unconfirmed" not in d["result"]' "set core 3 to -28: ok"
jsok "$TMP/s.json" '[(c["core"], c["co"]) for c in d["result"]["readback"]] == [(i, -28 if i == 3 else -10) for i in range(8)]' "the read-back: core 3 = -28, every other core -10"
tail -n +$((l0 + 1)) "$LOG" >"$TMP/l.set"
[ "$(grep -c 'rsmu_cmd	0x06' "$TMP/l.set")" = 1 ] && grep -q 'rsmu_cmd	0x06 arg 0x0030FFE4	status 0x01 set core-mask 0x00300000 co -28' "$TMP/l.set" \
    && [ "$(grep -c 'rsmu_cmd	0xD5' "$TMP/l.set")" = 16 ] && [ "$(grep 'rsmu_cmd' "$TMP/l.set" | head -1 | grep -c '0x06')" = 1 ] \
    && ok "the log: one set (0x06, core 3's mask, -28), then 16 reads (every core, two passes)" || { bad "the set's commands"; cat "$TMP/l.set"; }
grep -qx "phase = applied" "$ST/cpu-co-session" && grep -qx "cur = 0:-10,1:-10,2:-10,3:-28,4:-10,5:-10,6:-10,7:-10" "$ST/cpu-co-session" && grep -qx "write_core = 3" "$ST/cpu-co-session" \
    && ok "the record: phase applied, cur core 3 = -28" || { bad "the record after the set"; cat "$ST/cpu-co-session"; }
golden set.json "$TMP/s.json"
golden record-applied.txt "$ST/cpu-co-session"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["session"]["uid"] == '"$ME"' and [(c["core"], c["start"], c["cur"]) for c in d["result"]["cpu"]["session"]["cores"]][3] == (3, -10, -28) and d["result"]["cpu"]["last_return"] is None' \
    "status: cpu.session open, its cores (start / cur), no last return"

echo "== end-returns"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and [(c["core"], c["co"]) for c in d["result"]["cores"]] == [(i, -10) for i in range(8)]' "end: returned, every core reads -10"
[ "$(cos)" = "$ALL10" ] && ok "the made-up SMU: every core -10 again" || bad "the made-up SMU after end: $(cos)"
[ ! -e "$ST/cpu-co-session" ] && ok "the record is gone (the start values are back)" || { bad "the record is still there"; cat "$ST/cpu-co-session"; }
golden end.json "$TMP/e.json"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["last_return"]["ok"] is True and "kinds" not in d["result"]["cpu"]["last_return"]' \
    "status: no session; last_return ok, no \"kinds\" (no ext registered)"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "the ended session's token: no-session"

echo "== set-start-always, positive start (never written), the floor narrowed by the request"
driver 20 -10 -10 -10 -10 -10 -35 3 -10
begin
jsok "$TMP/b.json" 'd["ok"] is True and [c["co"] for c in d["result"]["start"]][5:7] == [-35, 3]' "begin: core 5 starts at -35, core 6 at +3"
cset 5 -35
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["co"] == -35' "core 5 to its start value -35: accepted although below the floor (the return of a core)"
cset 5 -34
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits"' "core 5 to -34: outside-limits (only the start value itself is allowed past the floor)"
n0=$(nset)
cset 6 -5
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "positive" in d["error"]' "core 6 (start +3) to -5: refused, a core whose start CO is positive is never written"
cset 6 3
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits"' "core 6 to its own start +3: refused too (a positive CO is never sent)"
[ "$(nset)" = "$n0" ] && ok "nothing was written to core 6" || bad "core 6 was written"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
[ "$(cos)" = "-10 -10 -10 -10 -10 -35 3 -10" ] && ok "the made-up SMU as at the start" || bad "after end: $(cos)"
driver 20
begin '"co_floor":-20'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["floor"] == -20' "begin with co_floor -20: the session's floor is -20 (stricter than cpu.conf's -30)"
cset 2 -25
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits"' "... a set to -25 is outside it"
cend
begin '"co_floor":-45'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["floor"] == -30' "begin with co_floor -45: the floor stays -30 (a request can only tighten it)"
cend
printf 'cpu_agreement = %s\ncpu_co_floor = -25\n' "$V" >| "$CPUC"
begin '"co_floor":-28'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["floor"] == -25' "cpu.conf floor -25, co_floor -28: -25"
cend
agree
stop

echo "== wrong-core, set-ignored, set-busy (safety stops: the session ends and the start values go back at once)"
start FAKE_SYSFS_FAULT=smu-set-wrong-core-once || exit 1
begin; cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True and sorted((x["core"], x["want"], x["got"]) for x in d["differs"]) == [(3, -28, -10), (4, -10, -28)]' \
    "wrong-core: readback-mismatch naming 2 cores (3: want -28 got -10; 4: want -10 got -28), returned"
[ "$(cos)" = "$ALL10" ] && ok "every core is -10 again: the return wrote the hit core 4 too (decided from the read)" || bad "after wrong-core: $(cos)"
grep -q 'rsmu_cmd	0x06 arg 0x0040FFF6	status 0x01 set core-mask 0x00400000 co -10' "$LOG" && ok "... the log shows the return's set of core 4 to -10" || { bad "no return set of core 4"; grep 0x06 "$LOG"; }
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "... and the session is gone"
start FAKE_SYSFS_FAULT=smu-set-ignore-once || exit 1
begin; cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True and [(x["core"], x["want"], x["got"]) for x in d["differs"]] == [(3, -28, -10)]' \
    "set-ignored: readback-mismatch (core 3 still -10), returned"
start FAKE_SYSFS_FAULT=smu-set-busy-once || exit 1
begin; cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "write-failed" and d["returned"] is True and "0xFC" in d["error"]' "set-busy: write-failed (status 0xFC), returned"
[ "$(ncmd)" = 49 ] && ok "... ruling 1: the -2 result (sent, outcome unknown) was read back: 16 at begin + the set + 16 read-back + the return's 16 = 49 commands" || bad "set-busy: $(ncmd) commands, not 49"
[ "$(cos)" = "$ALL10" ] && ok "every core -10" || bad "after busy: $(cos)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["last_return"]["ok"] is True' "status: no session, the last return ok"

start || exit 1
begin
printf 'processor\t: 0\nmodel name\t: AMD Ryzen 9 7945HX 16-Core Processor\n\n' >"$R/proc/cpuinfo"   # the CPU's own gate in cs_smu_set refuses now
cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "write-failed" and d["returned"] is True and d["differs"] == []' "CS_NOT_SENT (the set refused before rsmu_cmd): write-failed, the session ends, returned"
[ "$(nset)" = 0 ] && [ "$(ncmd)" = 32 ] && ok "... nothing was sent for the set and no read-back followed it (16 at begin + the return's 16 = 32)" || { bad "CS_NOT_SENT: sets $(nset), commands $(ncmd)"; grep rsmu_cmd "$LOG" | tail -3; }
printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "$MODEL" >"$R/proc/cpuinfo"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "... the session is gone"

echo "== core0-unconfirmed (V3), core0-echo-mismatch"
driver 20 0 -10 -10 -10 -10 -10 -10 -10
# 16 reads at begin, 1 set + 16 reads, at end 16 reads + 1 set: the 51st command and every later read of core 0 is the echo
start FAKE_SYSFS_FAULT=smu-read-echo-core0-after-50 || exit 1
begin; cset 0 -2
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["readback"][0]["co"] == -2' "core 0 (start 0, its BIOS value) to -2: ok"
[ "$(ncmd)" = 33 ] && ok "(33 commands so far, as the fault's count expects)" || bad "the command count before end is $(ncmd), not 33"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and d["result"]["unconfirmed"] == [0] and "core 0 reads 0, which an unanswered read also gives (SRS cannot read the SMU'"'"'s reply register); not confirmed" in d["result"]["note"]' \
    "end: returned, \"unconfirmed\":[0] and the \"not confirmed\" sentence"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is True and d["result"]["cpu"]["last_return"]["unconfirmed"] == [0] and "not confirmed" in d["result"]["cpu"]["last_return"]["note"]' \
    "last_return carries unconfirmed [0] and the sentence too"
[ "$(cos | cut -d' ' -f1)" = 0 ] && ok "(the made-up SMU: core 0 really is 0 again)" || bad "core 0: $(cos)"
# the echo starts BEFORE the return's own first read: core 0 (really -2) reads 0 = its start value; it is written anyway
start FAKE_SYSFS_FAULT=smu-read-echo-core0-after-33 || exit 1
begin; cset 0 -2
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and d["result"]["unconfirmed"] == [0]' "core0-echo-at-return: returned with core 0 not confirmed"
[ "$(cos | cut -d' ' -f1)" = 0 ] && grep -q 'rsmu_cmd	0x06 arg 0x00000000	status 0x01 set core-mask 0x00000000 co 0' "$LOG" \
    && ok "... core 0 was written back to 0 although it read 0 (an echo reads 0 too): really 0 again" || { bad "core 0 left at $(cos | cut -d' ' -f1)"; grep 0x06 "$LOG"; }
driver 20
start FAKE_SYSFS_FAULT=smu-read-echo-core0-after-16 || exit 1
begin; cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and (0, -10, 0) in [(x["core"], x["want"], x["got"]) for x in d["differs"]]' \
    "core 0 starts at -10 and then reads 0 (the echo): readback-mismatch naming core 0 (want -10, got 0)"
jsok "$TMP/s.json" 'd["returned"] is False and "restart the PC" in d["error"]' "... returned is false: SRS cannot see core 0 back while it reads 0, and says to restart the PC"
[ "$(cos)" = "$ALL10" ] && ok "(the made-up SMU: every core is -10 really; the return wrote core 3 and core 0's start)" || bad "after the echo: $(cos)"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "... the session is gone"
reboot; start || exit 1

echo "== smu-tool"
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
: >"$LOG"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "smu-tool-running" and "ZenTune" in d["error"]' "ZenTune running: smu-tool-running, naming it"
[ "$(ncmd)" = 0 ] && ok "... nothing sent" || bad "commands were sent"
begin '"ignore_smu_tool":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["smu_tools"] == "ZenTune"' "with ignore_smu_tool: begun, smu_tools ZenTune"
grep -qx "tools = ZenTune" "$ST/cpu-co-session" && grep -q "ZenTune" "$TMP/daemon.log" && ok "the record and the log keep the program the user carried on with" || { bad "tools not kept"; cat "$ST/cpu-co-session"; }
cset 3 -20
jsok "$TMP/s.json" 'd["ok"] is True' "a set with the same program running: ok (confirmed at begin)"
mkdir -p "$R/proc/4243"; printf '/usr/bin/ryzenadj\0--stapm-limit\0' >"$R/proc/4243/cmdline"
n0=$(nset)
cset 3 -22
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "smu-tool-new" and "RyzenAdj" in d["error"] and "ZenTune" not in d["error"]' "RyzenAdj appears: smu-tool-new naming only the new one"
[ "$(nset)" = "$n0" ] && ok "... nothing written" || bad "written despite a new SMU tool"
cset 3 -22 '"ignore_smu_tool":true'
jsok "$TMP/s.json" 'd["ok"] is True' "the same set with ignore_smu_tool: ok"
grep -qx "tools = ZenTune, RyzenAdj" "$ST/cpu-co-session" && ok "the record keeps both" || { bad "tools after the second"; cat "$ST/cpu-co-session"; }
cend
rm -rf "$R/proc/4242" "$R/proc/4243"

echo "== other tools' SMU locks (ZenSMU, linux-ryzen-undervolt): held = refused with the name, held briefly = it waits and goes on"
holdlock() {   # holdlock FILE SECONDS: another program holds FILE's flock for SECONDS (its PID in HPID)
    rm -f "$TMP/held"
    python3 -I -c 'import fcntl,sys,time
f = open(sys.argv[1]); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[3], "w").write("held"); time.sleep(float(sys.argv[2]))' "$1" "$2" "$TMP/held" &
    HPID=$!; HPIDS="$HPIDS $HPID"
    for i in $(seq 1 100); do [ -f "$TMP/held" ] && return 0; sleep 0.02; done
    bad "the lock holder did not start"
}
for L in "run/lock/zensmu.lock:ZenSMU" "var/run/ruv.lock:linux-ryzen-undervolt"; do
    F=$R/${L%%:*}; NAME=${L#*:}
    : >"$F"; chmod 644 "$F"
    begin
    holdlock "$F" 8
    n0=$(nset); t0=$(date +%s%N)
    cset 3 -24
    t1=$(date +%s%N)
    jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "smu-tool-locked" and "'"$NAME"'" in d["error"]' "$NAME's lock held: refused (smu-tool-locked), naming $NAME"
    [ $(( (t1 - t0) / 1000000 )) -ge 4500 ] && [ "$(nset)" = "$n0" ] && ok "... after waiting about 5 s; nothing written" || bad "waited $(( (t1 - t0) / 1000000 )) ms, sets $(nset) (were $n0)"
    kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
    holdlock "$F" 1
    t0=$(date +%s%N)
    cset 3 -24
    t1=$(date +%s%N)
    jsok "$TMP/s.json" 'd["ok"] is True' "$NAME's lock held for 1 s: the set waits for it and goes on"
    [ $(( (t1 - t0) / 1000000 )) -ge 500 ] && ok "... (it waited $(( (t1 - t0) / 1000000 )) ms)" || bad "it did not wait: $(( (t1 - t0) / 1000000 )) ms"
    wait "$HPID" 2>/dev/null
    cend
    jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
    rm -f "$F"
done

echo "== I1 (P1): a lock path that is not a root-owned plain file is no lock: never opened blocking, never waited on"
F=$R/run/lock/zensmu.lock
fastset() {   # fastset CORE CO: a set with a client timeout of 8 s; MS = how long it took
    local t0 t1
    t0=$(date +%s%N)
    timeout 8 $CL ask "$SOCK" "{\"method\":\"cpu_co_set\",\"session\":\"$TOKEN\",\"core\":$1,\"co\":$2}" >"$TMP/s.json"
    t1=$(date +%s%N); MS=$(( (t1 - t0) / 1000000 ))
    timeout 1 sh -c "exec 3>'$F'" 2>/dev/null   # (a service stuck opening a FIFO for reading would be let go here)
}
begin
mkfifo "$F"
fastset 3 -24
jsok "$TMP/s.json" 'd["ok"] is True' "a FIFO at ZenSMU's lock path: the set goes on (the FIFO is not a lock)"
[ "$MS" -lt 1500 ] && ok "... at once ($MS ms): the FIFO is opened without blocking" || bad "the set with a FIFO took $MS ms"
fastset 3 -26
[ "$(grep -c 'zensmu.lock.*not taken as a lock' "$TMP/daemon.log")" = 1 ] && ok "... said once in the log, not at every set" || { bad "the FIFO warning"; grep 'not taken' "$TMP/daemon.log"; }
rm -f "$F"; mkdir "$F"
fastset 3 -20
jsok "$TMP/s.json" 'd["ok"] is True' "a folder at the lock path: not a lock" ; [ "$MS" -lt 1500 ] || bad "the folder case took $MS ms"
rmdir "$F"; : >"$TMP/elsewhere"; ln -s "$TMP/elsewhere" "$F"
holdlock "$TMP/elsewhere" 8
fastset 3 -22
jsok "$TMP/s.json" 'd["ok"] is True' "a symbolic link at the lock path (its target held): not a lock (never followed)"; [ "$MS" -lt 1500 ] || bad "the link case took $MS ms"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; rm -f "$F"
cend
stop; start SRS_BURNERD_TEST_LOCK_OWNER_UID=4242 || exit 1
: >"$F"; chmod 644 "$F"
begin
holdlock "$F" 8
fastset 3 -24
jsok "$TMP/s.json" 'd["ok"] is True' "a held lock file NOT owned by root (the test build's stand-in owner is 4242): not a lock, the set goes on"
[ "$MS" -lt 1500 ] && grep -q 'zensmu.lock.*not taken as a lock' "$TMP/daemon.log" && ok "... at once ($MS ms), and the log says why" || bad "the foreign-owner case: $MS ms"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
rm -f "$F"
stop; start || exit 1

echo "== I5 (P3): a return waiting on a held lock: status answers at once; the return gives up within its one deadline, honestly"
: >"$F"; chmod 644 "$F"
begin; cset 3 -28
holdlock "$F" 30
n0=$(nset)
te0=$(date +%s%N)
( cend; date +%s%N >"$TMP/end.t" ) &
EP=$!
sleep 0.5
t0=$(date +%s%N); timeout 5 $CL ask "$SOCK" '{"method":"status"}' >"$TMP/st2.json"; t1=$(date +%s%N)
[ $(( (t1 - t0) / 1000000 )) -lt 1000 ] && js "$TMP/st2.json" 'd["result"]["cpu"]["session"]["state"] == "returning"' \
    && ok "status from another connection during the return: answered in $(( (t1 - t0) / 1000000 )) ms, the session shown as returning" \
    || { bad "status during the return took $(( (t1 - t0) / 1000000 )) ms"; head -c 400 "$TMP/st2.json"; echo; }
wait "$EP"
te=$(( ($(cat "$TMP/end.t") - te0) / 1000000 ))
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"] and "restart the PC" in d["result"]["why"]' \
    "End while ZenSMU's lock stays held: returned false, naming ZenSMU and \"restart the PC\""
[ "$te" -lt 6000 ] && ok "... within the return's one lock deadline ($te ms; well under the watchdog's 10 s)" || bad "End took $te ms"
[ "$(nset)" = "$n0" ] && [ "$(cos | cut -d' ' -f4)" = -28 ] && ok "... and nothing was written while the lock was held (core 3 still -28)" || bad "written under a held lock: $(cos)"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; rm -f "$F"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed"' "... a new begin is refused until the PC restarts"
reboot; driver 20; start || exit 1

echo "== the lock's holder (fix round 1b): a return waits only for a ROOT holder; an unprivileged one never blocks it"
# the made-up /proc/locks names the holder of the lock file (its dev:inode) as pid 4321; /proc/4321/status gives its uid
devino() { python3 -I -c 'import os,sys; s = os.stat(sys.argv[1]); print("%02x:%02x:%d" % (os.major(s.st_dev), os.minor(s.st_dev), s.st_ino))' "$F"; }
pidstatus() {   # pidstatus REAL-UID [EFFECTIVE-UID]: the made-up /proc/4321/status
    local e=${2:-$1}
    mkdir -p "$R/proc/4321"; printf 'Name:\tholder\nUid:\t%s\t%s\t%s\t%s\nGid:\t0\t0\t0\t0\n' "$1" "$e" "$e" "$e" >"$R/proc/4321/status"
}
holder() {   # holder REAL-UID [EFFECTIVE-UID]: the made-up /proc/locks and /proc/4321/status say pid 4321 holds ZenSMU's lock
    local di
    di=$(devino)
    printf '1: FLOCK  ADVISORY  WRITE 4321 %s 0 EOF\n1: -> FLOCK  ADVISORY  WRITE 4400 %s 0 EOF\n2: POSIX  ADVISORY  WRITE 4401 00:00:1 0 EOF\n' "$di" "$di" >"$R/proc/locks"
    pidstatus "$@"
}
# endcase TITLE WANT-RETURNED: begin, core 3 to -28, End while the lock is held as the made-up /proc says; returned as wanted,
# nothing written when honoured, every core -10 when passed
endcase() {
    jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is '"$2"' and ('"$2"' or ("ZenSMU" in d["result"]["why"] and "restart the PC" in d["result"]["why"]))' "$1"
    if [ "$2" = False ]; then [ "$(nset)" = "$n0" ] && ok "... nothing written while the lock counts" || bad "written while the lock counted"
    else [ "$(cos)" = "$ALL10" ] && ok "... every core -10 again" || bad "not returned: $(cos)"; fi
}
: >"$F"; chmod 644 "$F"
# (a) a ROOT holder (the test build's stand-in: this user) blocks the return, as before
begin; cset 3 -28
holdlock "$F" 30; holder "$ME"
n0=$(nset)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"]' "a root holder of ZenSMU's lock: the return waits and fails honestly, naming ZenSMU"
[ "$(nset)" = "$n0" ] && ok "... nothing written while root holds it" || bad "written under a root-held lock"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
reboot; driver 20; start || exit 1
# (b) + (c) a NON-root holder (uid 4242) still blocks a set, but never the return
begin; cset 3 -28
holdlock "$F" 30; holder 4242
n0=$(nset)
cset 4 -20
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "smu-tool-locked" and "ZenSMU" in d["error"]' "a non-root holder still blocks a SET (smu-tool-locked, naming ZenSMU)"
[ "$(nset)" = "$n0" ] && ok "... nothing written for it" || bad "the set was written"
te0=$(date +%s%N)
cend
te=$(( ($(date +%s%N) - te0) / 1000000 ))
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... but not the RETURN: returned, every core back"
[ "$(cos)" = "$ALL10" ] && [ "$te" -lt 2000 ] && ok "... at once ($te ms), the made-up SMU at -10 on every core" || bad "the return with a non-root holder: $te ms, $(cos)"
grep -q 'held by a non-root process (uid 4242): ignored for safety' "$TMP/daemon.log" && ok "... and the log says: lock held by a non-root process (uid 4242): ignored for safety" || { bad "no log line"; grep -i 'non-root' "$TMP/daemon.log"; }
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
# (fix round 2) the setuid case: the REAL uid decides (a user who runs su / passwd keeps their real uid)
begin; cset 3 -28; holdlock "$F" 30; holder 4242 "$ME"; n0=$(nset); cend
endcase "a holder with real uid 4242 and effective uid root (setuid): decided by the real uid - passed for the return" True
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
begin; cset 3 -28; holdlock "$F" 30; holder "$ME" 4242; n0=$(nset); cend
endcase "a holder with real uid root and effective uid 4242: root - the lock counts" False
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
reboot; driver 20; start || exit 1
# (fix round 2) a dead holder pid (no /proc/4321; its forked child may keep the lock): not identified - the lock counts
begin; cset 3 -28; holdlock "$F" 30; holder 4242; rm -rf "$R/proc/4321"; n0=$(nset); cend
endcase "the holder's pid is gone (not identified): the lock counts, the return fails honestly" False
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
reboot; driver 20; start || exit 1
# (fix round 2) /proc/locks served in short reads (a seq_file): the holder's line comes after more than 4 KB
servelocks() {   # servelocks UID: a FIFO at ROOT/proc/locks, served by a writer that sends 9 KB, waits, then the holder's line
    rm -f "$R/proc/locks"; mkfifo "$R/proc/locks"; pidstatus "$1"
    python3 -I -c 'import os,sys,time
filler = "".join("%d: POSIX  ADVISORY  WRITE 999 00:1d:%d 0 EOF\n" % (i, 100000 + i) for i in range(1, 200)).encode()
while True:
    fd = os.open(sys.argv[1], os.O_WRONLY); os.write(fd, filler); time.sleep(0.05)
    os.write(fd, ("200: FLOCK  ADVISORY  WRITE 4321 %s 0 EOF\n" % sys.argv[2]).encode()); os.close(fd); time.sleep(0.02)' "$R/proc/locks" "$(devino)" &
    WP=$!; HPIDS="$HPIDS $WP"
}
begin; cset 3 -28; holdlock "$F" 30; servelocks 4242; n0=$(nset); cend
kill "$WP" 2>/dev/null; wait "$WP" 2>/dev/null
endcase "/proc/locks in short reads, a NON-root holder's line past 9 KB: read to the end, seen - passed for the return" True
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
begin; cset 3 -28; holdlock "$F" 30; servelocks "$ME"; n0=$(nset); cend
kill "$WP" 2>/dev/null; wait "$WP" 2>/dev/null
endcase "/proc/locks in short reads, a ROOT holder's line past 9 KB: seen - the lock counts" False
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
rm -f "$R/proc/locks"
reboot; driver 20; start || exit 1
# (fix round 2) a truncated /proc/locks (it does not end with a whole line): not known - the lock counts
begin; cset 3 -28; holdlock "$F" 30; holder 4242; printf '1: FLOCK  ADVISORY  WRITE 4321 %s 0 EO' "$(devino)" >"$R/proc/locks"; n0=$(nset); cend
endcase "a truncated /proc/locks (a non-root holder's line cut short): the lock counts" False
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
reboot; driver 20; start || exit 1
# (d) /proc/locks cannot be read: as before (the holder is not known, so the lock counts)
begin; cset 3 -28
holdlock "$F" 30; holder 4242; chmod 000 "$R/proc/locks"
n0=$(nset)
cend
chmod 644 "$R/proc/locks"
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"]' "/proc/locks unreadable: the lock counts as before (the return fails honestly, naming ZenSMU)"
[ "$(nset)" = "$n0" ] && ok "... nothing written" || bad "written with /proc/locks unreadable"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
rm -rf "$R/proc/locks" "$R/proc/4321" "$F"
reboot; driver 20; start || exit 1

echo "== I3: the record fails partway through a return try: every core is read back before the locks go"
stop; start SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=6 || exit 1
begin; cset 3 -28; cset 4 -28
l0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and [(c["core"], c["co"]) for c in d["result"]["cores"]][3:5] == [(3, -10), (4, -28)]' \
    "returned false; the answer's cores are current (core 3 back at -10, core 4 still -28 - its record could not be written, so it was not sent)"
tail -n +$((l0 + 1)) "$LOG" | python3 -I -c 'import sys
l = [x for x in sys.stdin.read().split("\n") if "rsmu_cmd\t" in x]
i = [k for k, x in enumerate(l) if "0x06 arg 0x0030FFF6" in x]
sys.exit(0 if i and len(l) >= i[0] + 17 and all("0xD5" in x for x in l[i[0] + 1:i[0] + 17]) and not any("0x0040FFF6" in x for x in l) else 1)' \
    && ok "ruling 1 on the return: the set of core 3 is followed by 16 reads; core 4 was never sent" || { bad "I3: the return's commands"; tail -n +$((l0 + 1)) "$LOG" | grep rsmu_cmd; }
reboot; driver 20; start || exit 1

echo "== I4 (P5): an unreliable read-back after a set: the return still writes the core whose set was in flight"
stop; start FAKE_SYSFS_FAULT=smu-echo-after-34 || exit 1
begin; cset 3 -28; cset 5 -26
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch"' "the set of core 5 is followed by reads that are never answered: readback-mismatch"
grep -q 'rsmu_cmd	0x06 arg 0x0050FFF6' "$LOG" && [ "$(cos)" = "$ALL10" ] \
    && ok "the return wrote core 5 back to -10 (and core 3): the made-up SMU is at -10 on every core" || { bad "core 5 not returned: $(cos)"; grep 0x06 "$LOG"; }
js "$TMP/s.json" 'd["returned"] is False and "restart the PC" in d["error"]' && ok "... and says truthfully that it cannot confirm it (the reads stay unanswered)" || bad "the answer claims a return it cannot see"
reboot; driver 20; start || exit 1

echo "== read-only-cpu, co-unreadable"
stop
machine 16 8 "AMD Ryzen 9 7950X 16-Core Processor"; driver 20
start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-read-only" and "core numbering" in d["error"]' "two CCDs: cpu-read-only (\"core numbering\")"
[ "$(nset)" = 0 ] && ok "... no set" || bad "a set on two CCDs"
stop
machine 8; driver 23
start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-read-only" and "read-only" in d["error"]' "Granite Ridge: cpu-read-only (\"read-only\")"
[ "$(ncmd)" = 0 ] && ok "... nothing sent at all" || bad "commands on Granite Ridge"
stop
driver 20
start FAKE_SYSFS_FAULT=smu-busy || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "co-unreadable"' "the SMU busy for every read: co-unreadable"
[ "$(nset)" = 0 ] && ok "... no set" || bad "a set while unreadable"
start || exit 1

echo "== state-unwritable"
chmod 500 "$ST"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "state-unwritable"' "a read-only state folder: begin refused (state-unwritable)"
chmod 700 "$ST"
begin
chmod 500 "$ST"
n0=$(ncmd); l0=$(nlines)
cset 3 -28
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "state-unwritable"' "the state folder read-only before a set: refused (state-unwritable)"
[ "$(ncmd)" = "$n0" ] && [ "$(nset)" = 0 ] && ok "... nothing sent (the record comes first)" || { bad "sent without the record"; tail -n +$((l0 + 1)) "$LOG"; }
chmod 700 "$ST"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
# the return writes the record before every one of its sets too: without it nothing is sent, and it says so
begin; cset 3 -28
chmod 500 "$ST"
n0=$(nset)
cend
chmod 700 "$ST"
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "state folder" in d["result"]["why"] and "restart the PC" in d["result"]["why"]' \
    "a read-only state folder at End: returned false, naming the state folder and \"restart the PC\""
[ "$(nset)" = "$n0" ] && [ "$(cos | cut -d' ' -f4)" = -28 ] && ok "... no SMU write without the record (core 3 still -28)" || bad "the return wrote without its record: sets $(nset) (were $n0), $(cos)"
# I2 (P2): after a failed return, no new session may take the left-over values as its start, and the evidence stays
cp "$ST/cpu-co-session" "$TMP/rec.kept"
n0=$(ncmd)
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed" and "restart the PC" in d["error"]' "I2 (P2): a begin after a failed return: refused (cpu-return-failed, restart the PC)"
cmp -s "$ST/cpu-co-session" "$TMP/rec.kept" && grep -q '3:-28' "$ST/cpu-co-session" && [ "$(ncmd)" = "$n0" ] \
    && ok "... the kept record (core 3 at -28, the evidence) is not overwritten, and nothing was sent" || { bad "I2: the record changed or commands were sent"; cat "$ST/cpu-co-session"; }
rm -f "$ST/cpu-co-session"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed"' "... still refused with the record taken away: the failed return holds until the service (the PC) restarts"
reboot; driver 20; start || exit 1

echo "== gpu-untouched"
begin; cset 3 -28; cend
[ ! -e "$ST/tuned" ] && ok "after CPU writes there is no \"tuned\" note (the GPU start-up profile's unclean-shutdown guard): never bb_note_tuned" || { bad "a tuned note exists"; cat "$ST/tuned"; }
! grep -q 'bb_note_tuned' "$HERE/../burnerd_cpu.c" && ok "burnerd_cpu.c never names bb_note_tuned" || bad "burnerd_cpu.c names bb_note_tuned"
stop; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["unclean_shutdown"] is None and d["result"]["session"] is None' "the GPU status: no unclean shutdown, no GPU session"

echo "== chain D's extension points (the test stub, SRS_BURNERD_TEST_EXT=1)"
start SRS_BURNERD_TEST_EXT=1 || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["stub_ext"] is True' "ext-begin: the stub's member is in the begin answer"
grep -qx "stub_key = 1" "$ST/cpu-co-session" && ok "ext-record: the stub's key is in the record" || { bad "ext-record"; cat "$ST/cpu-co-session"; }
cset 3 -28
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end with the stub: returned"
a=$(grep -n 'CPU CO return' "$TMP/daemon.log" | tail -1 | cut -d: -f1); b=$(grep -n 'stub ext: ret_after_co' "$TMP/daemon.log" | tail -1 | cut -d: -f1)
[ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ] && ok "ext-return-order: the log shows A's CO pass (line $a), then the stub's return (line $b)" || { bad "ext-return-order ($a, $b)"; cat "$TMP/daemon.log"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][0]["kind"] == "co" and d["result"]["cpu"]["last_return"]["kinds"][1]["kind"] == "stub"' "last_return.kinds: co first, then the stub's"
n0=$(nset)
begin; cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "ext-co-untouched: end of a session with no cpu_co_set: returned"
[ "$(nset)" = "$n0" ] && grep -q 'stub ext: ret_after_co' "$TMP/daemon.log" && ok "... no CO write at End (SRS wrote no CO); the stub's return ran" || bad "a CO write at End of an untouched session"
begin; cset 3 -28
kill -USR2 "$DPID"
for i in $(seq 1 100); do status; js "$TMP/st.json" 'd["result"]["cpu"]["session"] is None' && break; sleep 0.05; done
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["last_return"]["ok"] is True and d["result"]["cpu"]["last_return"]["kinds"][0]["kind"] == "co"' \
    "ext-return-now: bcp_return_now (the test build's SIGUSR2) ended the session and returned everything, CO first"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "after bcp_return_now: $(cos)"
stop

echo "== ext-none-identical (no stub): the answers and the record as the goldens, no \"kinds\""
start || exit 1
begin; cset 3 -28; cend
status
! grep -q 'stub' "$TMP/b.json" "$TMP/s.json" "$TMP/e.json" "$TMP/st.json" && js "$TMP/st.json" '"kinds" not in d["result"]["cpu"]["last_return"]' \
    && ok "no stub member, no \"kinds\" anywhere without an ext" || bad "an ext trace without the ext"
stop

echo "== safety net"
grep -q . "$TMP/all.log" && ! grep -q -e BLOCKED -e FORBIDDEN -e INTERLEAVED -e DENIED "$TMP/all.log" \
    && ok "no-forbidden: no BLOCKED, FORBIDDEN, INTERLEAVED or DENIED line in the whole log (the real driver never opened)" \
    || { bad "a BLOCKED / FORBIDDEN / INTERLEAVED / DENIED line"; grep -h -e BLOCKED -e FORBIDDEN -e INTERLEAVED -e DENIED "$TMP/all.log"; }
grep -q 'rsmu_cmd	0x07' "$TMP/all.log" && bad "an all-core message (0x07) was sent" || ok "only 0xD5 / 0x06 on rsmu_cmd (never 0x07)"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
