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
# the PC restarts (Task 8: for real, a new made-up boot id): the BIOS values are back by themselves (the caller resets the made-up
# SMU with driver), and the service's start moves a record of the earlier boot to cpu-co-prev (shown as "earlier_boot")
BOOTN=0
newboot() { BOOTN=$((BOOTN + 1)); printf '0123abcd-4567-89ab-cdef-%012d\n' "$BOOTN" >"$R/proc/sys/kernel/random/boot_id"; }
reboot() { stop; newboot; }
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; cat "$TMP/daemon.log" >>"$TMP/all-daemon.log" 2>/dev/null; }
# the service is killed (SIGKILL: no clean stop, as a crash or a kill by systemd's watchdog would end it)
crash() { [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; cat "$TMP/daemon.log" >>"$TMP/all-daemon.log" 2>/dev/null; }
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
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "cpu-session-returning"' "... the session takes no more requests: its return is tried again later (Task 8: cpu-session-returning)"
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

echo "== I3 / R-A (fix round 1): the record fails inside a return: the start values are written ANYWAY, said loudly, every core read back"
stop; start SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=6 || exit 1
begin; cset 3 -28; cset 4 -28
l0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and [(c["core"], c["co"]) for c in d["result"]["cores"]] == [(i, -10) for i in range(8)] and d["result"]["saved"] is False and "state not saved" in d["result"]["saved_why"]' \
    "R-A: the state folder failed at the return's 2nd record write, yet both cores were written back (returned, every core -10; saved false, \"state not saved\")"
[ "$(cos)" = "$ALL10" ] && ok "... the made-up SMU: every core -10" || bad "R-A: $(cos)"
tail -n +$((l0 + 1)) "$LOG" | python3 -I -c 'import sys
l = [x for x in sys.stdin.read().split("\n") if "rsmu_cmd\t" in x]
i = [k for k, x in enumerate(l) if "0x06 arg 0x0040FFF6" in x]
sys.exit(0 if any("0x06 arg 0x0030FFF6" in x for x in l) and i and len(l) >= i[-1] + 17 and all("0xD5" in x for x in l[i[-1] + 1:i[-1] + 17]) else 1)' \
    && ok "... core 3 and core 4 were sent, and the last set is followed by 16 reads (ruling 1)" || { bad "R-A: the return's commands"; tail -n +$((l0 + 1)) "$LOG" | grep rsmu_cmd; }
grep -q "CPU CO return.*the state folder could not be written (disk full?)" "$TMP/daemon.log" && ok "... said loudly in the log" || { bad "R-A: no log line"; tail -5 "$TMP/daemon.log"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is True and d["result"]["cpu"]["last_return"]["saved"] is False and "state not saved (disk full?)" in d["result"]["cpu"]["last_return"]["saved_why"]' \
    "... status: last_return ok, saved false, \"state not saved (disk full?)\" (the window shows it orange)"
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
# R-A (fix round 1): a return whose record cannot be written still writes the start values (the old record stays, whole)
begin; cset 3 -28
chmod 500 "$ST"
n0=$(nset)
cend
chmod 700 "$ST"
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and d["result"]["saved"] is False' \
    "a read-only state folder at End: the start values are written anyway (returned, saved false)"
[ "$(nset)" -gt "$n0" ] && [ "$(cos)" = "$ALL10" ] && ok "... core 3 written back to -10 without its record" || bad "R-A: sets $(nset) (were $n0), $(cos)"
# N4 (fix round 2): the read-only folder also kept the old record (removing it fails naturally: the test user cannot unlink in a
# mode-500 folder; as root a read-only remount does the same). Said in saved_why; the safe direction follows
[ -f "$ST/cpu-co-session" ] && js "$TMP/e.json" '"could not be removed" in d["result"]["saved_why"]' \
    && ok "N4: the old record could not be removed either: it stays, and saved_why says so" || { bad "N4: the kept record"; head -c 600 "$TMP/e.json"; ls "$ST"; }
T4=$TOKEN
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed" and "restart the PC" in d["error"]' "... a begin over it is refused (restart the PC: the safe direction)"
TOKEN=$T4
stop; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open"' "... a restart in the same boot takes it up again as a session"
n0=$(nset); cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... whose End finds the start values back"
[ "$(nset)" = "$n0" ] && [ ! -e "$ST/cpu-co-session" ] && ok "... writes nothing, and the record is gone" || bad "N4: after the restart: sets $(nset) (were $n0)"
# I2 (P2): after a failed return, no new session may take the left-over values as its start, and the evidence stays
: >"$F"; chmod 644 "$F"
begin; cset 3 -28; holdlock "$F" 30
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"]' "(a return that failed: ZenSMU's lock held - no made-up /proc/locks here, so its holder is not identified and the lock counts)"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; rm -f "$F"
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

# ==================================================================== Task 8: the watchdog, restarts, the earlier boot, status 1.7
F=$R/run/lock/zensmu.lock
HB1="SRS_BURNERD_TEST_HEARTBEAT_MS=1000"
holdcpu() {   # holdcpu OUT EVERY [LINE...]: a CPU session's client (burnerd-client.py hold-cpu) in the background; HC = its PID, HTOK / HPUB
    rm -f "$1"
    $CL hold-cpu "$SOCK" "$1" "$2" '{"method":"cpu_co_session_begin"}' "${@:3}" &
    HC=$!; HPIDS="$HPIDS $HC"
    for i in $(seq 1 100); do grep -q HOLDING "$1" 2>/dev/null && break; sleep 0.05; done
    grep -q HOLDING "$1" 2>/dev/null || { bad "the CPU session's client did not start"; cat "$1"; }
    head -1 "$1" >"$TMP/hc1.json"
    HTOK=$(jget "$TMP/hc1.json" 'd["result"]["session"] if d.get("ok") else ""'); HPUB=$(jget "$TMP/hc1.json" 'd["result"]["id"] if d.get("ok") else ""')
}
waitcos() {   # waitcos WANT SECONDS: the made-up SMU (fake_co, read directly: no request) reaches WANT; MS = how long it took
    local t0 i; t0=$(date +%s%N)
    for i in $(seq 1 $(( $2 * 20 ))); do [ "$(cos)" = "$1" ] && break; sleep 0.05; done
    MS=$(( ($(date +%s%N) - t0) / 1000000 )); [ "$(cos)" = "$1" ]
}
waitst() {   # waitst EXPR SECONDS: status until EXPR holds
    local i
    for i in $(seq 1 $(( $2 * 10 ))); do status; js "$TMP/st.json" "$1" && return 0; sleep 0.1; done
    return 1
}
C3="-10 -10 -10 -28 -10 -10 -10 -10"

echo "== gui-dies: the client dies after a set; the watchdog puts the start values back at once, with no request from anyone"
stop; driver 20; start "$HB1" || exit 1
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
sed -n 2p "$TMP/hc.out" | grep -q '"ok":true' && [ "$(cos)" = "$C3" ] && ok "begun (id $HPUB), core 3 at -28" || { bad "gui-dies: the set"; cat "$TMP/hc.out"; }
kill -9 "$HC"; wait "$HC" 2>/dev/null
waitcos "$ALL10" 3 && ok "gui-dies: every core reads -10 again $MS ms after the client died (heartbeat time 1 s; the made-up SMU read directly)" || bad "gui-dies: $(cos) after $MS ms"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["last_return"]["ok"] is True and d["result"]["cpu"]["last_return"]["id"] == "'"$HPUB"'"' \
    "gui-dies: status: no session; last_return ok, with the session's id"
grep -q "no heartbeat for 1 s" "$TMP/daemon.log" && ok "... the log says why (no heartbeat for 1 s)" || { bad "no watchdog line in the log"; tail -5 "$TMP/daemon.log"; }
[ ! -e "$ST/cpu-co-session" ] && ok "... and the record is gone" || bad "the record is still there"

echo "== heartbeat-keeps"
holdcpu "$TMP/hc.out" 0.3 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
sleep 3
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["session"]["id"] == "'"$HPUB"'"' "heartbeat-keeps: heartbeats every 0.3 s for 3 s keep the session open"
[ "$(cos)" = "$C3" ] && ok "... and core 3 at -28" || bad "heartbeat-keeps: $(cos)"
kill -9 "$HC"; wait "$HC" 2>/dev/null
waitcos "$ALL10" 3 && ok "... the client killed: returned ($MS ms)" || bad "not returned: $(cos)"

echo "== a set that waits for another tool's lock counts as a heartbeat when it ENDS"
: >"$F"; chmod 644 "$F"
begin
holdlock "$F" 1.6
cset 3 -24
jsok "$TMP/s.json" 'd["ok"] is True' "a set that waited about 1.6 s for ZenSMU's lock (longer than the 1 s heartbeat time): ok"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True and d["result"]["state"] == "open"' "... and the session is still open right after it (the heartbeat noted when the set ended)"
wait "$HPID" 2>/dev/null; rm -f "$F"
cend

echo "== the agreement withdrawn mid-session"
begin; cset 3 -28
rm -f "$CPUC"
cset 4 -20
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "no-cpu-agreement"' "a set after cpu.conf is removed: no-cpu-agreement"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True' "... a heartbeat still answers (a return never needs the agreement)"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... End puts the start values back without the agreement"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "after End: $(cos)"
agree
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
rm -f "$CPUC"; kill -9 "$HC"; wait "$HC" 2>/dev/null
waitcos "$ALL10" 3 && ok "... and the watchdog does too, the agreement withdrawn ($MS ms)" || bad "the watchdog with no agreement: $(cos)"
agree

echo "== return-fails: every set of the return is ignored (smu-set-ignore-after-1: only the session's own set counts)"
stop; start "$HB1" FAKE_SYSFS_FAULT=smu-set-ignore-after-1 || exit 1
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
[ "$(cos)" = "$C3" ] || bad "return-fails: the session's set: $(cos)"
kill -9 "$HC"; wait "$HC" 2>/dev/null
waitst 'd["result"]["cpu"]["last_return"] is not None' 8 || bad "return-fails: no last_return"
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is False and d["result"]["cpu"]["last_return"]["id"] == "'"$HPUB"'" and "restart the PC" in d["result"]["cpu"]["last_return"]["why"]' \
    "return-fails: last_return ok false, the session's id, \"restart the PC\""
grep -q "CPU CO return.*restart the PC to get the BIOS values back" "$TMP/daemon.log" && ok "... said loudly in the log (restart the PC)" || bad "no restart-the-PC line in the log"
[ "$(nset)" = 4 ] && ok "... 3 tries: the session's set + 3 return sets of core 3 (4 sets in all)" || { bad "return-fails: $(nset) sets, not 4"; grep 0x06 "$LOG"; }
[ "$(cos)" = "$C3" ] && ok "... core 3 really is still -28 (every return set ignored)" || bad "return-fails: $(cos)"
echo "== cpu-session-returning (a return that failed is tried again later; meanwhile the session takes no request)"
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "returning" and d["result"]["cpu"]["session"]["id"] == "'"$HPUB"'"' "status: the session is shown as returning"
for m in cpu_co_heartbeat cpu_co_session_end; do
    ask "{\"method\":\"$m\",\"session\":\"$HTOK\"}" >"$TMP/h.json"
    jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "cpu-session-returning"' "$m naming it: cpu-session-returning"
done
ask "{\"method\":\"cpu_co_set\",\"session\":\"$HTOK\",\"core\":3,\"co\":-20}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "cpu-session-returning"' "cpu_co_set naming it: cpu-session-returning"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed" and "still being tried" in d["error"] and "restart the PC" in d["error"]' \
    "a new begin: cpu-return-failed, saying the return is still being tried (fix round 1, M4), else restart the PC"
grep -qx "phase = returning" "$ST/cpu-co-session" && ok "the record is kept, phase returning (the evidence)" || { bad "the record"; cat "$ST/cpu-co-session"; }

echo "== a return that failed is tried again by the service's thread; once it succeeds, a new session may begin"
stop; driver 20; rm -f "$ST/cpu-co-session"; start "$HB1" SRS_BURNERD_TEST_CPU_RETRY_MS=1500 || exit 1
: >"$F"; chmod 644 "$F"
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
holdlock "$F" 4.5
kill -9 "$HC"; wait "$HC" 2>/dev/null
waitst 'd["result"]["cpu"]["last_return"] is not None' 8 || bad "no last_return"
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is False and "ZenSMU" in d["result"]["cpu"]["last_return"]["why"] and d["result"]["cpu"]["session"]["state"] == "returning"' \
    "ZenSMU's lock held (holder not identified: it counts): the watchdog's return fails honestly (naming ZenSMU), the session stays returning"
[ "$(cos)" = "$C3" ] && ok "... nothing written while the lock was held" || bad "written under the lock: $(cos)"
waitst 'd["result"]["cpu"]["last_return"]["ok"] is True' 10 && ok "the lock let go: the retry put the start values back" || { bad "no successful retry"; head -c 600 "$TMP/st.json"; echo; }
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["last_return"]["id"] == "'"$HPUB"'"' "... status: no session, last_return ok for the same session"
[ "$(cos)" = "$ALL10" ] && [ ! -e "$ST/cpu-co-session" ] && ok "... every core -10, the record gone" || bad "after the retry: $(cos)"
grep -q "tried again" "$TMP/daemon.log" && ok "... the log says it was tried again" || bad "no retry line in the log"
wait "$HPID" 2>/dev/null; rm -f "$F"
begin
jsok "$TMP/b.json" 'd["ok"] is True' "... and a new begin is accepted again (the latch holds only until a return succeeds)"
cend

echo "== I2 (fix round 1): the read stays unreliable at every retry: every core of the session is written back each time, the in-flight one too"
stop; driver 20; rm -f "$ST/cpu-co-session"; start "$HB1" FAKE_SYSFS_FAULT=smu-echo-after-34 SRS_BURNERD_TEST_CPU_RETRY_MS=1000 || exit 1
begin; cset 5 -28; cset 3 -26   # (16 + 17 commands, then core 3's set is the 34th: every later command is the echo)
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch"' "core 3's set is followed by unanswered reads: a safety stop"
for i in $(seq 1 60); do [ "$(grep -c 'its return is tried again now' "$TMP/daemon.log")" -ge 2 ] && break; sleep 0.1; done
sleep 0.5
c3=$(grep -c 'rsmu_cmd	0x06 arg 0x0030FFF6' "$LOG"); c5=$(grep -c 'rsmu_cmd	0x06 arg 0x0050FFF6' "$LOG"); c0=$(grep -c 'rsmu_cmd	0x06 arg 0x0000FFF6' "$LOG")
[ "$c3" -ge 6 ] && [ "$c3" = "$c5" ] && [ "$c0" = "$c3" ] && ok "core 3 (in flight) is written back as often as core 5 and an untouched core 0: $c3 times over the return and its retries" \
    || { bad "I2: core 3 written $c3 times, core 5 $c5, core 0 $c0"; grep -c 'tried again now' "$TMP/daemon.log"; }
grep -qx "phase = returning" "$ST/cpu-co-session" || bad "I2: no returning record"
crash
start "$HB1" FAKE_SYSFS_FAULT=smu-echo || exit 1
for i in $(seq 1 50); do grep -q 'rsmu_cmd	0x06 arg 0x0030FFF6' "$LOG" && break; sleep 0.1; done
grep -q 'rsmu_cmd	0x06 arg 0x0030FFF6' "$LOG" && ok "... and after a restart (phase returning, reads never answered): core 3 is written back too" || { bad "I2 restart: core 3 not written"; grep 0x06 "$LOG"; }
stop; rm -f "$ST/cpu-co-session"; driver 20; start || exit 1

echo "== restart-same-boot: the service is killed mid-session and started again in the same boot"
stop; start "SRS_BURNERD_TEST_HEARTBEAT_MS=2500" || exit 1
begin; cset 3 -28; PUB1=$(jget "$TMP/b.json" 'd["result"]["id"]')
crash
start "SRS_BURNERD_TEST_HEARTBEAT_MS=2500" || exit 1
[ "$(ncmd)" = 0 ] && ok "no SMU command at all at the start" || { bad "commands at the start"; cat "$LOG"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["session"]["id"] == "'"$PUB1"'" and d["result"]["cpu"]["session"]["uid"] == '"$ME"' and [c["cur"] for c in d["result"]["cpu"]["session"]["cores"]][3] == -28' \
    "status: the session is back (open, the same id, the user, core 3 at -28): the record the service wrote itself was trusted"
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True and d["result"]["state"] == "open"' "a heartbeat with the token keeps it"
sleep 1.5
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True' "... and again 1.5 s later"
grep -q "was open when srs-burnerd stopped" "$TMP/daemon.log" && ok "the log says the session goes on" || bad "no log line for the restored session"
waitcos "$ALL10" 5 && ok "without more heartbeats it is returned within the heartbeat time ($MS ms)" || bad "not returned after the restart: $(cos)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is True and d["result"]["cpu"]["last_return"]["id"] == "'"$PUB1"'"' "... last_return ok, the same id"

echo "== not-yours and root's exemption (a session restored after a restart, asked as another user)"
begin; cset 3 -28
crash
printf 'allowed_uids = %s, 4242\n' "$ME" >| "$CONF"
start SRS_BURNERD_TEST_PEER_UID=4242 || exit 1
for m in cpu_co_heartbeat cpu_co_session_end; do
    ask "{\"method\":\"$m\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
    jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "not-yours"' "user 4242 with the token of user $ME's session: $m refused (not-yours)"
done
ask "{\"method\":\"cpu_co_set\",\"session\":\"$TOKEN\",\"core\":4,\"co\":-20}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "not-yours"' "... cpu_co_set too"
[ "$(nset)" = 0 ] && [ "$(cos)" = "$C3" ] && ok "... nothing written" || bad "not-yours: written"
crash
start SRS_BURNERD_TEST_PEER_UID=0 || exit 1
ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"
jsok "$TMP/h.json" 'd["ok"] is True' "root with the token: allowed (root is exempt from not-yours)"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... root ends it: returned"
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
stop; start || exit 1

echo "== a kept record of a failed return is tried again after a restart in the same boot (its record trusted, phase returning)"
: >"$F"; chmod 644 "$F"
begin; cset 3 -28; holdlock "$F" 30
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is False' "(a return that failed: ZenSMU's lock held - no made-up /proc/locks here, so its holder is not identified and the lock counts)"
grep -qx "phase = returning" "$ST/cpu-co-session" && ok "the service's own record says returning" || { bad "no returning record"; cat "$ST/cpu-co-session"; }
crash
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; rm -f "$F"
start || exit 1
waitcos "$ALL10" 5 && ok "the same-boot record in phase returning: the return is tried again at the start ($MS ms)" || bad "no retry at the start: $(cos)"
waitst 'd["result"]["cpu"]["last_return"] is not None and d["result"]["cpu"]["last_return"]["ok"] is True' 5 && ok "... last_return ok" || bad "last_return after the retry"
[ ! -e "$ST/cpu-co-session" ] && ok "... and the record is gone" || bad "the record stays"
begin
jsok "$TMP/b.json" 'd["ok"] is True' "... a new begin is accepted"
cend

echo "== sigterm: a clean stop with a session open keeps the record and writes nothing"
begin; cset 3 -28
n0=$(ncmd)
stop
[ "$(ncmd)" = "$n0" ] && ok "no SMU command at the stop" || bad "the stop sent commands"
grep -qx "phase = applied" "$ST/cpu-co-session" && ok "the record stays (phase applied)" || bad "the record after SIGTERM"
[ "$(cos)" = "$C3" ] && ok "core 3 still -28" || bad "after SIGTERM: $(cos)"
start || exit 1
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... started again: the session is back and End returns it"

echo "== sigterm during a return (waiting on ZenSMU's lock, its holder not identified: it counts): the return ends first; a set still waiting sends nothing"
: >"$F"; chmod 644 "$F"
begin; cset 3 -28; holdlock "$F" 30
( cend ) & EP=$!
sleep 0.5
t0=$(date +%s%N); stop; ms=$(( ($(date +%s%N) - t0) / 1000000 ))
wait "$EP" 2>/dev/null
grep -qx "phase = returning" "$ST/cpu-co-session" && grep -q "CPU CO return (its client ended the session).*could NOT be confirmed" "$TMP/daemon.log" \
    && ok "SIGTERM while End's return waited for ZenSMU's lock: the return ended first (its outcome logged, the record says returning)" \
    || { bad "the stop cut the return off"; grep phase "$ST/cpu-co-session"; tail -3 "$TMP/daemon.log"; }
[ "$ms" -ge 1500 ] && ok "... the stop waited for it ($ms ms)" || bad "the stop did not wait: $ms ms"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
start || exit 1
waitcos "$ALL10" 5 && ok "... started again in the same boot: its return is tried again at once and succeeds ($MS ms)" || bad "after the restart: $(cos)"
waitst 'd["result"]["cpu"]["last_return"] is not None and d["result"]["cpu"]["last_return"]["ok"] is True' 5 || bad "no successful retry"
begin; holdlock "$F" 4.5
n0=$(nset); rm -f "$TMP/s.json"
( cset 3 -24 ) & SP=$!
sleep 0.4
t0=$(date +%s%N); stop; ms=$(( ($(date +%s%N) - t0) / 1000000 ))
wait "$SP" 2>/dev/null
[ "$(nset)" = "$n0" ] && [ "$(cos)" = "$ALL10" ] && grep -qx "phase = open" "$ST/cpu-co-session" \
    && ok "SIGTERM while a set waited for ZenSMU's lock: nothing was sent (core 3 still -10, the record still open)" || { bad "a set went on during the stop: $(cos)"; grep phase "$ST/cpu-co-session"; }
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "busy" and "stopping" in d["error"]' "... the set was waited for and answered (busy: the service is stopping), never cut off"
[ "$ms" -ge 3500 ] && ok "... the stop waited for it ($ms ms, longer than the 2 s the service gives connections at its end)" || bad "the stop did not wait for the set: $ms ms"
wait "$HPID" 2>/dev/null; rm -f "$F"
start || exit 1
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "... started again: the session is back and End returns it"

echo "== restart-new-boot: the record of an EARLIER boot is the crash evidence, never a write"
begin; cset 3 -28; PUB1=$(jget "$TMP/b.json" 'd["result"]["id"]'); BOOT1=$(cat "$R/proc/sys/kernel/random/boot_id")
crash; newboot; driver 20
start || exit 1
[ "$(ncmd)" = 0 ] && ok "no SMU command at all at the start (the BIOS values are back by themselves)" || { bad "commands at a new boot's start"; cat "$LOG"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"] is None and d["result"]["cpu"]["earlier_boot"]["core"] == 3 and d["result"]["cpu"]["earlier_boot"]["co"] == -28 and d["result"]["cpu"]["earlier_boot"]["phase"] == "applied"' \
    "status: no session; earlier_boot core 3, co -28, phase applied"
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["id"] == "'"$PUB1"'" and [(c["core"], c["co"]) for c in d["result"]["cpu"]["earlier_boot"]["start"]] == [(i, -10) for i in range(8)] and __import__("re").match(r"^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$", d["result"]["cpu"]["earlier_boot"]["time"]) and d["result"]["cpu"]["earlier_boot"]["boot"] == "'"$BOOT1"'"' \
    "earlier_boot: the session's id, the start values, the time (UTC) and the earlier boot's id"
[ -f "$ST/cpu-co-prev" ] && [ ! -e "$ST/cpu-co-session" ] && [ "$(stat -c %a "$ST/cpu-co-prev")" = 600 ] && ok "the record moved to cpu-co-prev (mode 600)" || bad "cpu-co-prev"
grep -q "earlier boot" "$TMP/daemon.log" && ok "the log names it" || bad "no log line for the earlier boot"
echo "== earlier-boot-cleared (only by a begin of the same user)"
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "smu-tool-running"' "(a begin refused: smu-tool-running)"
rm -rf "$R/proc/4242"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"] is not None' "... a refused begin keeps earlier_boot"
printf 'allowed_uids = %s, 4242\n' "$ME" >| "$CONF"
stop; start SRS_BURNERD_TEST_PEER_UID=4242 || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True' "(user 4242 begins a session)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"] is not None' "... another user's begin keeps it"
cend
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
stop; start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True' "a begin of the same user after a real reboot: accepted (no longer refused)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"] is None' "earlier-boot-cleared: that begin clears earlier_boot"
[ ! -e "$ST/cpu-co-prev" ] && ok "... and cpu-co-prev" || bad "cpu-co-prev stays"
cend

echo "== earlier-boot-writing"
begin; cset 3 -28; crash
sed -i 's/^phase = applied$/phase = writing/' "$ST/cpu-co-session"
newboot; driver 20; start || exit 1
[ "$(ncmd)" = 0 ] && ok "no SMU command at the start" || bad "commands at the start"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["phase"] == "writing" and d["result"]["cpu"]["earlier_boot"]["core"] == 3 and d["result"]["cpu"]["earlier_boot"]["co"] == -28' "phase writing: earlier_boot phase writing, core 3, co -28"
begin; cend

echo "== a record that cannot be trusted is never taken as a session, nor dropped while it may be this boot's"
begin; cset 3 -28; crash
sed -i 's/^floor = -30$/floor = 7/' "$ST/cpu-co-session"
start || exit 1
[ "$(ncmd)" = 0 ] && [ -f "$ST/cpu-co-session" ] && ok "a damaged record of this boot: nothing sent, the record left in place" || bad "the damaged record"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-return-failed" and "by hand" in d["error"]' "... a begin is refused (restart the PC; remove it by hand if it stays: fix round 1, M2)"
grep -q "cannot be trusted" "$TMP/daemon.log" && ok "... and the log says it cannot be trusted" || bad "no log line for the damaged record"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is False and "cannot be trusted" in d["result"]["cpu"]["last_return"]["why"]' "M2: status says so too (last_return ok false, \"cannot be trusted\")"
stop; newboot; driver 20; start || exit 1
[ "$(ncmd)" = 0 ] && [ ! -e "$ST/cpu-co-session" ] && [ -f "$ST/cpu-co-bad" ] && ok "after a reboot: moved aside to cpu-co-bad (kept), nothing sent" || { bad "the damaged record after a reboot"; ls -l "$ST"; }
! grep -q "back by themselves" "$TMP/daemon.log" && ok "... the log does not claim the BIOS values are back" || bad "the log still claims the BIOS values are back"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and "the last session'"'"'s record was damaged, so SRS cannot check the CO was reset" in d["error"]' \
    "I1 (known hole): with cpu-co-bad, begin needs accept_current (\"the last session's record was damaged ...\")"
[ -f "$ST/cpu-co-bad" ] && ok "... the refused begin keeps cpu-co-bad" || bad "cpu-co-bad gone on a refused begin"
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True' "... with accept_current: begun"
[ ! -e "$ST/cpu-co-bad" ] && ok "... and cpu-co-bad is cleared once begin is accepted" || bad "cpu-co-bad stays"
cend

echo "== I1 (fix round 1): kexec - a new boot id, but the CPU never reset: begin is refused until the user accepts the current values"
begin; cset 3 -28; PUB1=$(jget "$TMP/b.json" 'd["result"]["id"]')
stop; newboot   # (systemctl kexec stops the service with SIGTERM; no firmware runs, so the made-up SMU keeps core 3 at -28)
start || exit 1
[ "$(ncmd)" = 0 ] && ok "no SMU command at the start" || bad "commands at the start"
! grep -q "back by themselves" "$TMP/daemon.log" && grep -q "SRS checks at the next begin" "$TMP/daemon.log" \
    && ok "the log no longer claims the BIOS values are back: SRS checks at the next begin" || { bad "the earlier-boot log line"; grep -i "earlier boot" "$TMP/daemon.log"; }
n0=$(nset)
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and d["not_reset"] == [{"core": 3, "co": -28}] and "the CPU still has the last session'"'"'s test CO values on cores 3 - normally a restart puts the BIOS values back; if you copied these values into the BIOS yourself, choose Continue to keep them as the start values" in d["error"]' \
    "begin refused: cpu-co-not-reset, naming core 3 (-28), with the owner's words"
[ "$(nset)" = "$n0" ] && [ -f "$ST/cpu-co-prev" ] && [ "$(cos)" = "$C3" ] && ok "... nothing written; cpu-co-prev kept as evidence" || bad "a refused begin wrote or dropped the evidence"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["id"] == "'"$PUB1"'"' "... earlier_boot still shown"
printf 'allowed_uids = %s, 4242\n' "$ME" >| "$CONF"
stop; start SRS_BURNERD_TEST_PEER_UID=4242 || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset"' "another user's begin is refused too"
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
stop; start || exit 1
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["start"][3]["co"] == -28' "with accept_current: begun; the current values (core 3 at -28) are the start values"
grep -q "chose to keep the current CO values as the start values" "$TMP/daemon.log" && grep -q "evidence (cpu-co-prev): user id $ME, session $PUB1, phase applied, last write Core 3 at -28; cores still at test values: 3 (-28); cleared: user id $ME chose accept_current" "$TMP/daemon.log" \
    && ok "... the decision and the full evidence are logged" || { bad "the decision / evidence is not logged"; grep -i "evidence\|chose" "$TMP/daemon.log"; }
status
[ ! -e "$ST/cpu-co-prev" ] && js "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"] is None' && ok "... cpu-co-prev cleared once begin is accepted" || bad "cpu-co-prev after an accepted begin"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True and d["result"]["cores"][3]["co"] == -28' "... End: returned to those start values"
driver 20
echo "== I1: a partial return before the kexec: only the core still at its test value is named"
begin; cset 3 -28; cset 4 -24; stop; newboot
driver 20 -10 -10 -10 -10 -24   # (the return had put core 3 back; core 4 is still at -24)
start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and d["not_reset"] == [{"core": 4, "co": -24}] and "cores 4 " in d["error"]' "refused, naming core 4 only"
stop; start SRS_BURNERD_TEST_PEER_UID=0 || exit 1
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True' "root chooses accept_current: begun"
[ ! -e "$ST/cpu-co-prev" ] && grep -q "evidence (cpu-co-prev): user id $ME,.*cleared: user id 0 chose accept_current" "$TMP/daemon.log" && ok "... root's choice clears cpu-co-prev, logging the evidence first" || bad "root accept"
cend; stop; start || exit 1; driver 20
echo "== I1: phase writing - only the in-flight value (write_co) can be on the CPU"
begin; cset 3 -28; crash
sed -i -e 's/^phase = applied$/phase = writing/' -e 's/^cur = 0:-10,1:-10,2:-10,3:-28,/cur = 0:-10,1:-10,2:-10,3:-10,/' "$ST/cpu-co-session"
newboot; start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and d["not_reset"] == [{"core": 3, "co": -28}]' "refused, naming core 3 at its in-flight value -28"
printf 'allowed_uids = %s, 4242\n' "$ME" >| "$CONF"
stop; start SRS_BURNERD_TEST_PEER_UID=4242 || exit 1
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True' "ANOTHER user (4242) chooses accept_current: begun"
[ -f "$ST/cpu-co-prev" ] && ok "... but cpu-co-prev is KEPT (it is user $ME's evidence; fix round 2 ruling)" || bad "another user's accept removed the owner's evidence"
grep -q "earlier boot's CPU CO evidence (cpu-co-prev): user id $ME, session [0-9a-f]*, phase writing, last write Core 3 at -28; cores still at test values: 3 (-28); kept: user id 4242 chose accept_current" "$TMP/daemon.log" \
    && ok "... and the full evidence is logged (the record's user, id, phase, last write, the cores still at test values)" || { bad "no evidence line"; grep -i evidence "$TMP/daemon.log"; }
cend
begin
jsok "$TMP/b.json" 'd["ok"] is True' "... the same user again in this service run: no repeated warning (acknowledged in memory)"
cend
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
stop; start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset"' "the record's owner is still warned (the other user's acknowledgement is not the owner's)"
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True' "... the owner chooses accept_current: begun"
[ ! -e "$ST/cpu-co-prev" ] && grep -q "evidence (cpu-co-prev): user id $ME,.*cleared: user id $ME chose accept_current" "$TMP/daemon.log" \
    && ok "... and the owner's choice clears cpu-co-prev, logging the evidence first" || { bad "owner accept"; ls "$ST"; grep -i evidence "$TMP/daemon.log"; }
cend
driver 20
echo "== I1: a real reboot where the BIOS was changed meanwhile: accepted"
begin; cset 3 -28; crash; newboot
driver 20 -10 -10 -10 -15   # (a new BIOS value on core 3, not the test value)
start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["start"][3]["co"] == -15' "no core at a test value: begun, core 3 starts at -15"
cend; driver 20

echo "== N1 (fix round 2): an unusable cpu-co-prev is never taken as \"no record\": moved to cpu-co-bad, begin needs accept_current"
begin; cset 3 -28; crash; newboot; driver 20
start || exit 1
[ -f "$ST/cpu-co-prev" ] || bad "N1: no cpu-co-prev made"
stop
sed -i 's/^floor = -30$/floor = 7/' "$ST/cpu-co-prev"
start || exit 1
[ ! -e "$ST/cpu-co-prev" ] && [ -f "$ST/cpu-co-bad" ] && grep -q "cpu-co-prev cannot be used" "$TMP/daemon.log" && ok "a damaged cpu-co-prev is moved to cpu-co-bad at the start, and logged" || { bad "N1: the damaged cpu-co-prev"; ls "$ST"; }
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and d["record_damaged"] is True' "... begin is refused (record_damaged: nothing to compare)"
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True' "... with accept_current: begun"
[ ! -e "$ST/cpu-co-bad" ] && ok "... cpu-co-bad cleared" || bad "cpu-co-bad stays"
cend

echo "== N2 (fix round 2): a failed return that wrote nothing keeps the in-flight test value only in write_co: begin refuses after a kexec"
: >"$F"; chmod 644 "$F"
begin; cset 3 -28; holdlock "$F" 30
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is False' "(a return that wrote nothing: ZenSMU's lock held, holder not identified)"
# a first set whose read-back failed leaves cur at the start value: only write_co names the test value (phase returning)
sed -i 's/^cur = 0:-10,1:-10,2:-10,3:-28,/cur = 0:-10,1:-10,2:-10,3:-10,/' "$ST/cpu-co-session"
grep -qx "phase = returning" "$ST/cpu-co-session" && grep -qx "write_co = -28" "$ST/cpu-co-session" && grep -q "^cur = 0:-10,1:-10,2:-10,3:-10," "$ST/cpu-co-session" \
    || { bad "N2: the record"; cat "$ST/cpu-co-session"; }
crash; kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; rm -f "$F"
newboot   # (a kexec: core 3 is still -28)
start || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-co-not-reset" and d["not_reset"] == [{"core": 3, "co": -28}]' "begin refused, naming core 3 at its in-flight value (phase returning)"
begin '"accept_current":true'; cend; driver 20

echo "== status-1.7"
status
jsok "$TMP/st.json" 'd["result"]["protocol_minor"] >= 7 and "cpu-co-tune-v1" in d["result"]["capabilities"] and "cpu-co-read-v1" in d["result"]["capabilities"]' "protocol_minor >= 7, cpu-co-tune-v1 and still cpu-co-read-v1"
jsok "$TMP/st.json" 'sorted(d["result"]["cpu"].keys()) == sorted(["agreement", "floor", "floor_source", "write", "write_why", "session", "last_return", "earlier_boot"]) and d["result"]["cpu"]["write"] == "ok" and d["result"]["cpu"]["write_why"] == ""' \
    "status cpu: agreement, floor, floor_source, write ok (write_why empty), session, last_return, earlier_boot"
n0=$(ncmd); status; status
[ "$(ncmd)" = "$n0" ] && ok "status sends no SMU command (the write gate without the reading)" || bad "status sent SMU commands"
stop; machine 16 8 "AMD Ryzen 9 7950X 16-Core Processor"; driver 20; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["write"] == "read-only" and "core numbering" in d["result"]["cpu"]["write_why"]' "two CCDs: write read-only, with why"
[ "$(ncmd)" = 0 ] && ok "... nothing sent" || bad "status on two CCDs sent commands"
stop; machine 8; driver 20; start || exit 1

echo "== unknown-method-list"
ask '{"method":"cpu_co_nonsense"}' >"$TMP/u.json"
jsok "$TMP/u.json" 'd["ok"] is False and all(m in d["error"] for m in ("cpu_co_session_begin", "cpu_co_set", "cpu_co_heartbeat", "cpu_co_session_end"))' "an unknown method: the sentence names the four CPU session methods"

echo "== the watchdog ping goes on through every return (the main loop never runs one)"
NS=$TMP/notify.sock; rm -f "$NS" "$TMP/notify.log"
$CL notify "$NS" "$TMP/notify.log" >"$TMP/notify.out" 2>&1 & NPID=$!; HPIDS="$HPIDS $NPID"
for i in $(seq 1 50); do grep -q ready "$TMP/notify.out" 2>/dev/null && break; sleep 0.05; done
stop; start "$HB1" NOTIFY_SOCKET="$NS" WATCHDOG_USEC=400000 || exit 1
pings() { grep -c '^WATCHDOG=1' "$TMP/notify.log" 2>/dev/null || echo 0; }
: >"$F"; chmod 644 "$F"
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
holdlock "$F" 30
kill -9 "$HC"; wait "$HC" 2>/dev/null
sleep 1.3; p0=$(pings); sleep 2; p1=$(pings)
[ $((p1 - p0)) -ge 6 ] && ok "during the watchdog's return (waiting 3 s on ZenSMU's lock): $((p1 - p0)) pings in 2 s" || bad "only $((p1 - p0)) pings during the watchdog's return"
waitst 'd["result"]["cpu"]["last_return"] is not None' 5
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
stop; rm -f "$ST/cpu-co-session"; driver 20; start NOTIFY_SOCKET="$NS" WATCHDOG_USEC=400000 SRS_BURNERD_TEST_EXT=1 || exit 1
begin; cset 3 -28; holdlock "$F" 30
kill -USR2 "$DPID"
sleep 0.8; p0=$(pings); sleep 2; p1=$(pings)
[ $((p1 - p0)) -ge 6 ] && ok "during bcp_return_now (the test build's SIGUSR2, now run by the CPU thread): $((p1 - p0)) pings in 2 s" || bad "only $((p1 - p0)) pings during the SIGUSR2 return"
waitst 'd["result"]["cpu"]["last_return"] is not None' 5
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
! grep -q "not feeding the watchdog" "$TMP/daemon.log" && ok "... never \"not feeding the watchdog\"" || bad "the watchdog was not fed"
echo "== N3 (fix round 2): a slow driver (each set 1.5 s) and an unreliable read: End's return writes 8 cores for about 12 s; the watchdog is fed after every set"
stop; rm -f "$ST/cpu-co-session" "$F"; driver 20
start NOTIFY_SOCKET="$NS" WATCHDOG_USEC=400000 FAKE_SYSFS_FAULT=smu-echo-after-33,smu-set-pause-ms:1500 || exit 1
begin; cset 3 -28   # (16 + 17 commands; every later command is the echo, and every set takes 1.5 s)
n0=$(nset)
( cend ) >/dev/null 2>&1 & EP=$!   # (the client gives up after 10 s; the service's connection stays at work - the case that matters)
sleep 10.6; p0=$(pings); sleep 1.4; p1=$(pings)
wait "$EP" 2>/dev/null
for i in $(seq 1 60); do [ $(( $(nset) - n0 )) -ge 8 ] && status && js "$TMP/st.json" 'd["result"]["cpu"]["last_return"] is not None' && break; sleep 0.2; done
[ $(( $(nset) - n0 )) -ge 8 ] && ok "the return wrote all 8 cores, each set 1.5 s ($(( $(nset) - n0 )) sets)" || bad "N3: $(( $(nset) - n0 )) sets"
[ $((p1 - p0)) -ge 2 ] && ! grep -q "not feeding the watchdog" "$TMP/daemon.log" \
    && ok "past 10 s of one answer the watchdog is still fed ($((p1 - p0)) pings in 1.4 s): progress is noted after every set and record write" \
    || { bad "N3: $((p1 - p0)) pings past 10 s"; grep "watchdog" "$TMP/daemon.log"; }
stop; rm -f "$ST/cpu-co-session"; driver 20
kill "$NPID" 2>/dev/null; wait "$NPID" 2>/dev/null
stop; rm -f "$ST/cpu-co-session" "$F"; driver 20; start || exit 1

echo "== the return's read of /proc/locks is bounded in time and size (any doubt: the lock counts)"
: >"$F"; chmod 644 "$F"
begin; cset 3 -28; holdlock "$F" 30
rm -f "$R/proc/locks"; mkfifo "$R/proc/locks"; pidstatus 4242
python3 -I -c 'import os,sys,time
fd = os.open(sys.argv[1], os.O_WRONLY); os.write(fd, ("1: FLOCK  ADVISORY  WRITE 4321 %s 0 EOF" % sys.argv[2]).encode()); time.sleep(30)' "$R/proc/locks" "$(devino)" &
WP=$!; HPIDS="$HPIDS $WP"
n0=$(nset); te0=$(date +%s%N)
cend
te=$(( ($(date +%s%N) - te0) / 1000000 ))
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"]' "a /proc/locks that stalls mid-line (a non-root holder's line never ends): the lock counts (returned false, naming ZenSMU)"
[ "$te" -lt 5000 ] && [ "$(nset)" = "$n0" ] && ok "... End answered in $te ms (bounded), nothing written" || bad "the stalled /proc/locks: End took $te ms, sets $(nset) (were $n0)"
kill "$WP" 2>/dev/null; wait "$WP" 2>/dev/null; rm -f "$R/proc/locks"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
reboot; driver 20; start || exit 1
begin; cset 3 -28; holdlock "$F" 30; pidstatus 4242
python3 -I -c 'import sys
line = "%d: POSIX  ADVISORY  WRITE 999 00:1d:%d 0 EOF\n"
with open(sys.argv[1], "w") as f:
    n = 0; i = 0
    while n < 4300000:
        s = line % (i, 100000 + i); f.write(s); n += len(s); i += 1
    f.write("%d: FLOCK  ADVISORY  WRITE 4321 %s 0 EOF\n" % (i, sys.argv[2]))' "$R/proc/locks" "$(devino)"
n0=$(nset); cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "ZenSMU" in d["result"]["why"]' "a /proc/locks over 4 MB (a non-root holder's line at its end): not read, the lock counts"
[ "$(nset)" = "$n0" ] && ok "... nothing written" || bad "written with an oversized /proc/locks"
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null
rm -rf "$R/proc/locks" "$R/proc/4321" "$F"
reboot; driver 20; start || exit 1

echo "== chain D's hooks in Task 8 (the stub): load, the watchdog's order, status, earlier_boot; co_touched after a restart"
stop
[ -f "$ST/cpu-co-prev" ] || bad "(the earlier boot's record from the section above is missing)"
start "$HB1" SRS_BURNERD_TEST_EXT=1 || exit 1
# that record was written without the stub: the stub's rec_final refuses it (as a newer chain D build may refuse an older record)
[ ! -e "$ST/cpu-co-prev" ] && [ -f "$ST/cpu-co-bad" ] && grep -q "cpu-co-prev cannot be used (the stub's line stub_key is missing)" "$TMP/daemon.log" \
    && ok "N1: an earlier record the ext refuses is never taken as \"no record\": moved to cpu-co-bad" || { bad "N1 with the ext"; ls "$ST"; }
begin '"accept_current":true'; cend
holdcpu "$TMP/hc.out" 0 '{"method":"cpu_co_set","session":"@TOKEN@","core":3,"co":-28}'
kill -9 "$HC"; wait "$HC" 2>/dev/null
waitcos "$ALL10" 3 || bad "ext-watchdog: not returned"
waitst 'd["result"]["cpu"]["last_return"] is not None' 3
a=$(grep -n 'CPU CO return (its client sent no heartbeat' "$TMP/daemon.log" | tail -1 | cut -d: -f1); b=$(grep -n 'stub ext: ret_after_co (its client sent no heartbeat' "$TMP/daemon.log" | tail -1 | cut -d: -f1)
[ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ] && ok "ext-watchdog: the log shows A's CO pass (line $a), then the stub's (line $b)" || { bad "ext-watchdog ($a, $b)"; tail -8 "$TMP/daemon.log"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["stub_status"] is True and [k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "stub"]' "ext-status: the stub's member is inside \"cpu\"; kinds co, then stub"
stop; start "SRS_BURNERD_TEST_HEARTBEAT_MS=2500" SRS_BURNERD_TEST_EXT=1 || exit 1
begin; cset 3 -28; crash
start "SRS_BURNERD_TEST_HEARTBEAT_MS=2500" SRS_BURNERD_TEST_EXT=1 || exit 1
grep -q 'stub ext: load (same_boot 1)' "$TMP/daemon.log" && ok "ext-load: a same-boot restart calls the stub's load (same_boot 1)" || { bad "ext-load"; tail -5 "$TMP/daemon.log"; }
waitcos "$ALL10" 5 && grep -q 'rsmu_cmd	0x06 arg 0x0030FFF6' "$LOG" && ok "M8: after the restart, no heartbeat: A's CO pass runs (core 3 written back; co_touched comes from the record)" || { bad "M8: $(cos)"; grep 0x06 "$LOG"; }
begin; cset 3 -28; crash
# a crash between the record and the read-back: phase writing, cur still the start value - but the set reached the SMU
sed -i -e 's/^phase = applied$/phase = writing/' -e 's/^cur = 0:-10,1:-10,2:-10,3:-28,/cur = 0:-10,1:-10,2:-10,3:-10,/' "$ST/cpu-co-session"
grep -qx "phase = writing" "$ST/cpu-co-session" && grep -q "^cur = 0:-10,1:-10,2:-10,3:-10," "$ST/cpu-co-session" || bad "the phase-writing record was not made"
start "SRS_BURNERD_TEST_HEARTBEAT_MS=2500" SRS_BURNERD_TEST_EXT=1 || exit 1
waitcos "$ALL10" 5 && grep -q 'rsmu_cmd	0x06 arg 0x0030FFF6' "$LOG" && ok "M8: phase writing (the set in flight, cur still the start value): A's CO pass still runs (co_touched from the named write)" || { bad "M8 writing: $(cos)"; grep 0x06 "$LOG"; }
begin; cset 3 -28; crash; newboot; driver 20
start SRS_BURNERD_TEST_EXT=1 || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["stub_earlier"] is True' "ext-earlier: the stub's member is inside earlier_boot"
grep -q 'stub ext: load (same_boot 0)' "$TMP/daemon.log" && ok "... and its load was called with same_boot 0" || bad "ext-load at an earlier boot"
begin; cend
stop; start || exit 1
status
! grep -q 'stub' "$TMP/st.json" && ok "without the stub: no stub member in status" || bad "a stub member without the ext"
stop

echo "== safety net"
grep -q . "$TMP/all.log" && ! grep -q -e BLOCKED -e FORBIDDEN -e INTERLEAVED -e DENIED "$TMP/all.log" \
    && ok "no-forbidden: no BLOCKED, FORBIDDEN, INTERLEAVED or DENIED line in the whole log (the real driver never opened)" \
    || { bad "a BLOCKED / FORBIDDEN / INTERLEAVED / DENIED line"; grep -h -e BLOCKED -e FORBIDDEN -e INTERLEAVED -e DENIED "$TMP/all.log"; }
grep -q 'rsmu_cmd	0x07' "$TMP/all.log" && bad "an all-core message (0x07) was sent" || ok "only 0xD5 / 0x06 on rsmu_cmd (never 0x07)"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
