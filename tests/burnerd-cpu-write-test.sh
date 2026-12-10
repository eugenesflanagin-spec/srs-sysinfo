#!/usr/bin/env bash
# tests/burnerd-cpu-write-test.sh - chain D (4.0 CPU writes) Task 6: the CPU session's boost / EPP / highest clock
# (cpu_boost_set) inside A's ONE CPU session, through A's extension points (bcp_ext, IR-2): begin's boost block, every write read
# back whole, the refusals that never write (epp-locked, outside-limits, pstate-tool-running/-new, state-unwritable) and the one
# that never ends the session (sysfs-refused), the safety stop (readback-mismatch: the whole return at once), the return of every
# kind SRS touched in the owner's order (CO first, then the clocks: highest clocks -> EPP -> boost -> one more highest-clock pass),
# only the kinds SRS touched, the CO search path untouched, the watchdog, a restart in the same boot, an earlier boot (no write at
# start; a reading that still shows a test value needs accept_current), a failed return tried again.
# (Task 11) The PBO limits in the same session: cpu_limits_set, the read-back of all four limits from a made-up PM table (0x540104) through
# chain C's reader, the return order CO -> limits -> clocks, the limits tier of the record, earlier_boot and status "limits".
#
#   tests/burnerd-cpu-write-test.sh SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ      (tests/burnerd-write-test.sh runs it at its end)
#
# SAFETY: the service is its TEST build (srs-burnerd-dtest: the test build + chain D's made-up cpufreq tree, tests/fake_hw_d.c) on
# a made-up /sys and /proc in a scratch folder, with FAKE-SYSFS.SO preloaded: it plays the ryzen_smu driver and the cpufreq files
# there and refuses (and logs as BLOCKED / FORBIDDEN) anything else - the test fails on a BLOCKED, FORBIDDEN or INTERLEAVED line.
# Runs as the normal user, never the installed service, never the real socket, never root, no sudo. Helpers are ended by their own
# PID only. No load.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}; FCF=${3:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] && [ -x "$FCF" ] || { echo "usage: $0 SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM"); FCF=$(abs "$FCF")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsd.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsd.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; cat "$TMP/all.log" >"$(dirname "$BIN")/burnerd-cpu-write.log" 2>/dev/null; chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
rm -f "$(dirname "$BIN")/burnerd-cpu-write.log"   # (fix round 1, M-9) never a stale log for tests/never-list-test.sh
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text (as in A's burnerd-co-write-test.sh)
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 2500 "$1"; echo; }; }
jget() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
print(eval(sys.argv[2]))' "$1" "$2" 2>/dev/null; }

echo "== the CPU session's boost / EPP / highest clock (4.0 chain D Task 6)"
R=$TMP/root
LOG=$TMP/writes.log
SMU=$R/sys/kernel/ryzen_smu_drv
CF=$R/sys/devices/system/cpu/cpufreq
ST=$TMP/state
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
machine() {   # an 8-core one-CCD Raphael (as A's test), the boot's id, /proc/cpuinfo
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "$MODEL" >"$R/proc/cpuinfo"
    local i t cpu
    for i in 0 1 2 3 4 5 6 7; do
        for t in 0 1; do
            cpu=$((i + t * 8))
            mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
            echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"
            echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
            echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"
            echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
        done
    done
}
driver() {   # the made-up ryzen_smu folder: codename 20, CCD 0's eight cores at -10
    mkdir -p "$SMU"
    echo 20 >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    local i
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 -10\n' "$i" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cpufreq() { "$FCF" "$R" governor=powersave epp=balance_performance "$@" || { bad "the made-up cpufreq tree could not be built"; exit 1; }; }   # [key=value ...]
fresh() { machine; driver; cpufreq "$@"; }
co_of() { awk -v c="0x00${1}00000" '$1 == c { print $2 }' "$SMU/fake_co"; }
rd() { cat "$CF/$1" 2>/dev/null; }                     # rd policy3/scaling_max_freq
pmax() { rd "policy$1/scaling_max_freq"; }
allmax() { local p o=""; for p in $(seq 0 15); do o="$o $(pmax "$p")"; done; echo $o; }
allepp() { local p o=""; for p in $(seq 0 15); do o="$o $(rd "policy$p/energy_performance_preference")"; done; echo $o; }
rep() { local i o=""; for i in $(seq 1 16); do o="$o $1"; done; echo $o; }
S5053=$(rep 5053000); S4201=$(rep 4201000)

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
V=$("$BIN" --cpu-agreement-version)
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"; chmod 644 "$CPUC"
start() {   # start [ENV=VALUE...]   (chain D's ext: SRS_BURNERD_TEST_EXT=d)
    stop
    : >"$LOG"
    env SRS_BURNERD_TEST_EXT=d "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; cat "$TMP/daemon.log" >>"$TMP/all-daemon.log" 2>/dev/null; }
crash() { [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; cat "$LOG" >>"$TMP/all.log" 2>/dev/null; cat "$TMP/daemon.log" >>"$TMP/all-daemon.log" 2>/dev/null; }
newboot() { BOOTN=$((BOOTN + 1)); printf '0123abcd-4567-89ab-cdef-%012d\n' "$BOOTN" >"$R/proc/sys/kernel/random/boot_id"; }
BOOTN=0
ask() { $CL ask "$SOCK" "$@"; }
TOKEN=
begin() { ask "{\"method\":\"cpu_co_session_begin\"${1:+,$1}}" >"$TMP/b.json"; TOKEN=$(jget "$TMP/b.json" 'd["result"]["session"] if d.get("ok") else ""'); }
bset() { ask "{\"method\":\"cpu_boost_set\",\"session\":\"$TOKEN\",$1}" >"$TMP/s.json"; }
cset() { ask "{\"method\":\"cpu_co_set\",\"session\":\"$TOKEN\",\"core\":$1,\"co\":$2}" >"$TMP/c.json"; }
hb() { ask "{\"method\":\"cpu_co_heartbeat\",\"session\":\"$TOKEN\"}" >"$TMP/h.json"; }
cend() { ask "{\"method\":\"cpu_co_session_end\",\"session\":\"$TOKEN\"}" >"$TMP/e.json"; }
status() { ask '{"method":"status"}' >"$TMP/st.json"; }
nlines() { wc -l <"$LOG"; }
cfw() { grep -c 'cpufreq/' "$LOG"; }                                    # cpufreq writes in the log
cfw_since() { tail -n +$(($1 + 1)) "$LOG" | grep 'cpufreq/'; }          # cpufreq lines after line N
rec() { cat "$ST/cpu-co-session" 2>/dev/null; }
recv() { rec | sed -n "s/^$1 = //p"; }
# order NAME LINE-FROM PATTERN...: the patterns' FIRST matches after LINE-FROM appear in this order (each must match)
order() {
    local what=$1 from=$2; shift 2
    local last=0 p n
    for p in "$@"; do
        n=$(tail -n +$((from + 1)) "$LOG" | grep -n -m1 -E "$p" | cut -d: -f1)
        if [ -z "$n" ] || [ "$n" -le "$last" ]; then bad "$what: '$p' is not after the previous one (line ${n:-none}, previous $last)"; tail -n +$((from + 1)) "$LOG" | head -40; return 1; fi
        last=$n
    done
    ok "$what"
}
is_boost() { [ "$(rd boost)" = "$1" ]; }
is_allmax() { [ "$(allmax)" = "$1" ]; }
is_allepp() { [ "$(allepp)" = "$1" ]; }
no_rec() { [ ! -e "$ST/cpu-co-session" ]; }
waitfor() {   # waitfor SECONDS COMMAND...: until COMMAND succeeds (every 0.1 s; COMMAND reads the files anew each time)
    local n=$(($1 * 10)); shift
    while [ "$n" -gt 0 ]; do "$@" && return 0; sleep 0.1; n=$((n - 1)); done
    return 1
}

fresh
start || exit 1

echo "== begin-d"
begin
jsok "$TMP/b.json" 'd["ok"] is True and isinstance(d["result"]["boost"], dict) and d["result"]["boost"]["boost"] == 1 and d["result"]["boost"]["epp"] == "balance_performance" and d["result"]["boost"]["epp_locked"] is False' \
    "begin: the boost block (boost 1, EPP balance_performance, not locked)"
jsok "$TMP/b.json" '[(c["core"], c["max_mhz"], c["top_mhz"], c["min_mhz"]) for c in d["result"]["boost"]["cores"]] == [(i, 5053, 5053, 2983) for i in range(8)]' "begin: the 8 cores' highest clock 5053 MHz (top 5053, lowest 2983)"
jsok "$TMP/b.json" 'd["result"]["limits"] is None and d["result"]["limits_code"] == "limits-unreadable" and "PM table" in d["result"]["limits_why"] and "start" in d["result"] and d["result"]["kept_on_disk"] is True' \
    "begin without a PM table: \"limits\":null, limits_code limits-unreadable (the why names the PM table), and A's members as before"
[ -z "$(recv lim_start)" ] && [ -z "$(recv lim_cur)" ] && ok "... and the record has no limits tier" || { bad "a limits tier without start values"; rec; }
[ "$(recv boost_start)" = 1 ] && [ "$(recv touched)" = "-" ] && [ "$(recv max_start)" = "0:5053000,1:5053000,2:5053000,3:5053000,4:5053000,5:5053000,6:5053000,7:5053000" ] \
    && [ "$(recv epp_start | tr ',' '\n' | grep -c ':balance_performance$')" = 16 ] && [ "$(recv write_kind)" = "-" ] && [ "$(recv pstools)" = "-" ] \
    && ok "the record holds the boost tier: boost_start 1, the 16 policies' EPP, the 8 highest clocks, touched -, write_kind -, pstools -" || { bad "the record after begin"; rec; }
[ "$(cfw)" = 0 ] && ok "begin wrote no cpufreq file" || { bad "begin wrote a cpufreq file"; cat "$LOG"; }

echo "== boost-off (H1: boost-moves-max)"
n0=$(nlines)
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["boost"]["boost"] == 0 and all(c["max_mhz"] == 4201 and c["top_mhz"] == 4201 for c in d["result"]["boost"]["cores"])' \
    "boost off: ok, the whole state read back (boost 0, every highest clock clamped to the boost-off top 4201 MHz) - NOT a safety stop"
[ "$(rd boost)" = 0 ] && [ "$(allmax)" = "$S4201" ] && ok "the made-up kernel: boost 0, every policy shows 4201000" || bad "kernel after boost off: $(rd boost) / $(allmax)"
t=$(recv touched)
case ",$t," in *,boost,*) case ",$t," in *,max,*) ok "record: touched has boost and max (the boost write moves the highest clocks): $t";; *) bad "touched lacks max: $t";; esac;; *) bad "touched lacks boost: $t";; esac
[ "$(recv boost_cur)" = 0 ] && [ "$(recv max_cur)" = "0:4201000,1:4201000,2:4201000,3:4201000,4:4201000,5:4201000,6:4201000,7:4201000" ] && [ "$(recv write_kind)" = boost ] && [ "$(recv write_what)" = "boost:0" ] \
    && ok "record: boost_cur 0, max_cur = what the kernel shows (4201000), write_kind boost, write_what boost:0" || { bad "record after boost off"; rec; }
[ "$(cfw_since "$n0" | grep -c 'cpufreq/boost	0	ok')" = 1 ] && [ "$(cfw_since "$n0" | wc -l)" = 1 ] && ok "one cpufreq write: boost 0" || { bad "the writes of boost off"; cfw_since "$n0"; }
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "end put boost back on, every highest clock reads its start value 5053000" || bad "after end: boost $(rd boost), max $(allmax)"
[ "$(cfw_since "$n0" | grep -c 'scaling_max_freq')" = 0 ] && ok "no highest-clock write was needed (each core's request was never changed: boost brought it back)" || { bad "highest-clock writes in the return"; cfw_since "$n0"; }
[ ! -e "$ST/cpu-co-session" ] && ok "the record is gone (the start values are back)" || { bad "the record stayed"; rec; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is True and [k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "boost"] and d["result"]["cpu"]["last_return"]["kinds"][0].get("skipped") is True and d["result"]["cpu"]["last_return"]["kinds"][1]["ok"] is True' \
    "last_return ok; kinds: co (skipped: no CO written) first, then boost ok"

echo "== boost-moves-max under sysfs-max-lost-on-boost (the extra highest-clock pass)"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-max-lost-on-boost || exit 1
begin; bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is True' "boost off: ok"
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "boost on, every highest clock reads 5053000 again" || bad "after end: boost $(rd boost), max $(allmax)"
order "the log: boost 1 first, then the highest clocks written back after it (the extra pass)" "$n0" 'cpufreq/boost	1	ok' 'policy0/scaling_max_freq	5053000	ok'
[ "$(cfw_since "$n0" | grep -c 'scaling_max_freq	5053000	ok')" = 16 ] && ok "the extra pass wrote all 16 policies once (both threads of each core)" || { bad "extra pass writes"; cfw_since "$n0"; }

echo "== return-clamp-pass (M2): boost off + Core 2 at 4000 MHz, then end"
stop; fresh; start || exit 1
begin; bset '"boost":false'; bset '"max_mhz":4000,"core":2'
jsok "$TMP/s.json" 'd["ok"] is True and [c["max_mhz"] for c in d["result"]["boost"]["cores"]] == [4201, 4201, 4000, 4201, 4201, 4201, 4201, 4201]' "Core 2 at 4000 MHz (boost off): read back"
[ "$(pmax 2)" = 4000000 ] && [ "$(pmax 10)" = 4000000 ] && ok "both threads of Core 2 (policy2, policy10) show 4000000" || bad "core 2: $(pmax 2) / $(pmax 10)"
[ "$(recv write_what)" = "max:2:4000000" ] && ok "record: write_what max:2:4000000" || bad "write_what $(recv write_what)"
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true"
order "the log order: highest clocks (Core 2's two threads) -> boost" "$n0" 'policy2/scaling_max_freq	5053000	ok' 'policy10/scaling_max_freq	5053000	ok' 'cpufreq/boost	1	ok'
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && [ "$(allepp)" = "$(rep balance_performance)" ] && ok "every value reads its start value (boost 1, 5053000 everywhere, EPP balance_performance)" || bad "after end: $(rd boost) / $(allmax) / $(allepp)"
[ "$(cfw_since "$n0" | grep -c 'energy_performance_preference')" = 0 ] && ok "EPP not touched: not written" || bad "EPP written"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["ok"] is True' "last_return ok"

echo "== EPP (touched) then end: highest clocks -> EPP -> boost"
begin; n0=$(nlines); bset '"boost":false,"epp":"power","max_mhz":3000,"core":5'
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["boost"]["boost"] == 0 and d["result"]["boost"]["epp"] == "power" and d["result"]["boost"]["cores"][5]["max_mhz"] == 3000' "one request: boost off, EPP power, Core 5 at 3000 MHz - all read back"
order "the request's own order: boost -> EPP -> the highest clock" "$n0" 'cpufreq/boost	0	ok' 'energy_performance_preference	power	ok' 'policy5/scaling_max_freq	3000000	ok'
[ "$(recv epp_cur | tr ',' '\n' | grep -c ':power$')" = 16 ] && ok "record: epp_cur power on all 16 policies" || bad "epp_cur $(recv epp_cur)"
n0=$(nlines)
cend
order "the return: highest clock -> EPP -> boost" "$n0" 'policy5/scaling_max_freq	5053000	ok' 'energy_performance_preference	balance_performance	ok' 'cpufreq/boost	1	ok'
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && [ "$(allepp)" = "$(rep balance_performance)" ] && ok "every value at its start again" || bad "after end: $(rd boost) / $(allmax) / $(allepp)"

echo "== max-all, max-outside"
begin; n0=$(nlines)
bset '"max_mhz":4000'
jsok "$TMP/s.json" 'd["ok"] is True and all(c["max_mhz"] == 4000 for c in d["result"]["boost"]["cores"])' "max_mhz 4000 without core: every core reads 4000 MHz"
[ "$(cfw_since "$n0" | grep -c 'scaling_max_freq	4000000	ok')" = 16 ] && [ "$(allmax)" = "$(rep 4000000)" ] && ok "all 16 policies written once and read back" || { bad "max-all writes"; cfw_since "$n0"; }
n0=$(nlines)
bset '"max_mhz":9000,"core":3'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "5053 MHz" in d["error"] and "Core 3" in d["error"]' "9000 MHz on Core 3: outside-limits, naming the top in effect now (5053 MHz)"
bset '"max_mhz":2000,"core":3'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "2983 MHz" in d["error"]' "2000 MHz: outside-limits, naming the lowest clock (2983 MHz)"
bset '"max_mhz":4000,"core":8'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "no-such-core"' "Core 8 (the CPU has 0-7): no-such-core"
bset '"boost":false,"max_mhz":9000,"core":3'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits"' "boost off + 9000 MHz in one request: refused before ANY write (the boost write is not made)"
[ "$(nlines)" = "$n0" ] && [ "$(rd boost)" = 1 ] && ok "nothing was written for any of these refusals" || { bad "a refusal wrote"; cfw_since "$n0"; }
bset '"boost":false'; bset '"max_mhz":4500,"core":1'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "4201 MHz" in d["error"]' "boost off, then 4500 MHz: outside-limits naming the boost-off top 4201 MHz (the top in effect NOW)"
bset '"max_mhz":5053,"core":1'
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["boost"]["cores"][1]["max_mhz"] == 4201' "5053 MHz on Core 1 = its START value: allowed above the top in effect now (the kernel keeps the request, shows 4201)"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "every value at its start again" || bad "after end: $(rd boost) / $(allmax)"

echo "== pstate-tool"
mkdir -p "$R/proc/4300"; printf '/usr/libexec/power-profiles-daemon\0' >"$R/proc/4300/cmdline"
begin; n0=$(nlines)
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "pstate-tool-running" and "power-profiles-daemon" in d["error"] and "ignore_pstate_tool" in d["error"]' "power-profiles-daemon running: pstate-tool-running, naming it"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "written despite pstate-tool-running"
bset '"boost":false,"ignore_pstate_tool":true'
jsok "$TMP/s.json" 'd["ok"] is True' "the same with ignore_pstate_tool: ok"
[ "$(recv pstools)" = "power-profiles-daemon" ] && ok "record: pstools = power-profiles-daemon" || bad "pstools $(recv pstools)"
mkdir -p "$R/proc/4301"; printf 'python3\0/usr/sbin/tuned\0-l\0' >"$R/proc/4301/cmdline"
n0=$(nlines)
bset '"boost":true'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "pstate-tool-new" and "tuned" in d["error"] and "power-profiles" not in d["error"]' "tuned started since: pstate-tool-new, naming only the new one"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "written despite pstate-tool-new"
rm -rf "$R/proc/4300" "$R/proc/4301"
cend

echo "== epp-locked, epp-unknown"
stop; fresh; cpufreq governor=performance epp=performance; start || exit 1
begin; n0=$(nlines)
jsok "$TMP/b.json" 'd["result"]["boost"]["epp_locked"] is True and "performance" in d["result"]["boost"]["epp_why"]' "begin under the performance governor: epp_locked, epp_why names it"
bset '"epp":"power"'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "epp-locked" and "performance" in d["error"]' "EPP power under the performance governor: epp-locked"
hb
jsok "$TMP/h.json" 'd["ok"] is True' "... and the session is still open"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || { bad "epp-locked wrote"; cfw_since "$n0"; }
cend
stop; fresh; start || exit 1
begin; n0=$(nlines)
bset '"epp":"default"'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "epp-unknown"' "EPP default (a word SRS cannot put back as it reads): epp-unknown"
bset '"epp":"turbo"'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "epp-unknown"' "EPP turbo: epp-unknown"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "epp-unknown wrote"
cend
stop; fresh; cpufreq epp=default; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"]["epp_locked"] is True' "a start EPP that is not one of the four words SRS puts back (default) locks EPP for the whole PC"
cend

echo "== sysfs-refused-unchanged"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-eio-unchanged || exit 1
begin; n0=$(nlines)
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "sysfs-refused" and "EIO" in d["error"]' "every write fails with EIO, nothing changes: sysfs-refused, naming EIO"
hb
jsok "$TMP/h.json" 'd["ok"] is True' "... the session stays open"
[ "$(cfw_since "$n0" | wc -l)" = 1 ] && [ "$(rd boost)" = 1 ] && ok "... one write tried, nothing returned (no other write), boost still 1" || { bad "after sysfs-refused"; cfw_since "$n0"; }
t=$(recv touched); case ",$t," in *,boost,*) bad "touched names boost after a refusal that changed nothing: $t";; *) ok "touched does not name boost after a refusal that changed nothing ($t)";; esac
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true (nothing to put back)"

echo "== boost-mismatch (sysfs-max-off-by-mhz-once): the safety stop"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-max-off-by-mhz-once || exit 1
begin; n0=$(nlines)
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True' "the highest clocks show 5 MHz more than the kernel should: readback-mismatch, returned true"
jsok "$TMP/s.json" 'any(x["item"] == "max" and x["want"] == 4201000 and x["got"] == 4206000 for x in d["differs"])' "differs names a highest clock: want 4201000, got 4206000"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "the items named read their start values again (boost 1, 5053000)" || bad "after the stop: $(rd boost) / $(allmax)"
hb
jsok "$TMP/h.json" 'd["ok"] is False and d["code"] == "no-session"' "the session has ended"

echo "== co-search-unaffected"
stop; fresh; start || exit 1
begin; cset 3 -28
jsok "$TMP/c.json" 'd["ok"] is True' "a CO-only session: Core 3 at -28"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
[ "$(cfw)" = 0 ] && ok "the log has NO cpufreq write" || { bad "the CO path wrote a cpufreq file"; grep 'cpufreq/' "$LOG"; }
[ "$(co_of 3)" = -10 ] && ok "Core 3 back at -10" || bad "core 3 $(co_of 3)"

echo "== return-order-co-boost (M2)"
begin; cset 3 -28; bset '"boost":false'; bset '"max_mhz":4000,"core":2'
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
order "the log order: CO (Core 3 back) -> highest clock -> boost" "$n0" 'rsmu_cmd	0x06' 'policy2/scaling_max_freq	5053000	ok' 'cpufreq/boost	1	ok'
[ "$(co_of 3)" = -10 ] && [ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "every value at its start" || bad "after end"
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "boost"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"]) and "skipped" not in d["result"]["cpu"]["last_return"]["kinds"][0]' \
    "last_return.kinds: co ok (not skipped), then boost ok"

echo "== return-only-touched"
begin; bset '"boost":false'
for p in $(seq 0 15); do printf 'power\n' >"$CF/policy$p/energy_performance_preference"; done   # another program changes EPP after begin
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true (EPP is not SRS's to put back)"
[ "$(cfw_since "$n0" | grep -c 'energy_performance_preference')" = 0 ] && [ "$(allepp)" = "$(rep power)" ] && ok "EPP not written (SRS did not touch it); it stays as the other program set it" || { bad "EPP written"; cfw_since "$n0"; }
cpufreq

echo "== boost-only-foreign-co (H1: no CO written by SRS -> no CO pass)"
begin; bset '"boost":false'
sed -i 's/^0x00400000 .*/0x00400000 -20/' "$SMU/fake_co"   # another program changes Core 4's CO
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
[ "$(tail -n +$((n0 + 1)) "$LOG" | grep -c 'rsmu_cmd	0x06')" = 0 ] && [ "$(co_of 4)" = -20 ] && ok "no CO written (bcp_co_touched is 0): Core 4 stays at the other program's -20" || { bad "a CO write in a boost-only session's return"; tail -n +$((n0 + 1)) "$LOG"; }
driver

echo "== limits-unreadable (Task 11: no PM table in the made-up driver, so no start values)"
begin; n0=$(nlines)
ask "{\"method\":\"cpu_limits_set\",\"session\":\"$TOKEN\",\"ppt_w\":120}" >"$TMP/l.json"
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "limits-unreadable" and "no limits part" in d["error"]' "cpu_limits_set without start values: limits-unreadable"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "cpu_limits_set wrote"
ask '{"method":"cpu_boost_set","session":"0123456789abcdef0123456789abcdef","boost":false}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "no-session"' "cpu_boost_set naming another session: no-session (A's check)"
cend

echo "== state-unwritable (the record cannot be written: nothing is written)"
stop; fresh; start SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=2 || exit 1
begin; n0=$(nlines)
jsok "$TMP/b.json" 'd["ok"] is True and isinstance(d["result"]["boost"], dict)' "begin (two record writes: A's and the boost tier's)"
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "state-unwritable"' "the record write before the boost write fails: state-unwritable"
[ "$(cfw_since "$n0" | wc -l)" = 0 ] && [ "$(rd boost)" = 1 ] && ok "... nothing written" || bad "a write without the record"
hb; jsok "$TMP/h.json" 'd["ok"] is True' "... the session stays open"
stop; rm -f "$ST/cpu-co-session"

echo "== the watchdog puts boost back (no heartbeat)"
fresh; start SRS_BURNERD_TEST_HEARTBEAT_MS=1500 || exit 1
begin; bset '"boost":false'; bset '"max_mhz":4000,"core":2'
[ "$(rd boost)" = 0 ] && ok "boost off, Core 2 at 4000" || bad "the set before the watchdog"
waitfor 8 is_boost 1 && waitfor 3 is_allmax "$S5053" && ok "within the heartbeat time: boost 1 and every highest clock at its start, with no client request" || bad "the watchdog: boost $(rd boost), max $(allmax)"
waitfor 3 no_rec && ok "the record is gone" || bad "the record stayed after the watchdog"
grep -q "no heartbeat" "$TMP/daemon.log" && ok "the log names the watchdog" || bad "no watchdog line in the log"

echo "== restart in the same boot (SIGKILL): the tier comes back with the session; the watchdog returns it"
stop; fresh; start SRS_BURNERD_TEST_HEARTBEAT_MS=2500 || exit 1
begin; bset '"boost":false'; bset '"epp":"power"'
crash
[ "$(recv boost_cur)" = 0 ] && ok "after SIGKILL the record names boost_cur 0" || bad "record after crash"
start SRS_BURNERD_TEST_HEARTBEAT_MS=2500 || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open"' "the session is back (same boot)"
waitfor 10 is_boost 1 && waitfor 3 is_allepp "$(rep balance_performance)" && waitfor 3 is_allmax "$S5053" \
    && ok "no heartbeat: boost, EPP and every highest clock back at their start values" || bad "after the restart: $(rd boost) / $(allepp) / $(allmax)"
waitfor 3 no_rec && ok "the record is gone" || bad "the record stayed"

echo "== an earlier boot (a kexec keeps the reading): no write at start; a test value still shown needs accept_current"
stop; fresh; start || exit 1
begin; bset '"boost":false'
crash
newboot   # the made-up cpufreq is NOT reset: as if the new kernel came up with the old values (fail-closed)
start || exit 1
[ "$(cfw)" = 0 ] && ok "nothing written at the start" || { bad "a write at start"; cat "$LOG"; }
[ -e "$ST/cpu-co-prev" ] && ok "the earlier boot's record is cpu-co-prev" || bad "no cpu-co-prev"
begin
[ -e "$ST/cpu-boost-prev" ] && [ "$(stat -c %a "$ST/cpu-boost-prev")" = 600 ] && grep -qx "uid = $ME" "$ST/cpu-boost-prev" && grep -qx "boost_cur = 0" "$ST/cpu-boost-prev" \
    && ok "the boost evidence is kept in D's own state file cpu-boost-prev (mode 600, its owner, the tier)" || { bad "cpu-boost-prev"; ls -l "$ST"; }
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset" and "cpu-boost-not-reset" in d["result"]["boost_why"] and "accept_current" in d["result"]["boost_why"]' \
    "begin: the session opens for CO, but \"boost\":null - boost still reads the earlier session's test value 0 (cpu-boost-not-reset; accept_current)"
bset '"boost":true'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "boost-read-only"' "cpu_boost_set in that session: boost-read-only"
cend
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["boost"]["boost"] == 0 and d["result"]["boost_code"] is None' "begin with accept_current: the boost block, boost 0 kept as the START value"
[ ! -e "$ST/cpu-boost-prev" ] && ok "the owner's accept_current dropped cpu-boost-prev" || bad "cpu-boost-prev stayed after the owner's accept_current"
cend
[ "$(rd boost)" = 0 ] && ok "end: boost stays 0 (the accepted start value)" || bad "boost $(rd boost)"
begin
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "the next begin: no longer asked (the evidence was taken care of)"
cend
cpufreq

echo "== a failed return is tried again (it decides from the read)"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-eio-unchanged-after-1 SRS_BURNERD_TEST_CPU_RETRY_MS=500 || exit 1
begin; bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is True' "boost off (the first cpufreq write works)"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "restart the PC" in d["result"]["why"]' "end: every later write fails: returned false, 'restart the PC'"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "returning" and d["result"]["cpu"]["last_return"]["kinds"][1]["kind"] == "boost" and d["result"]["cpu"]["last_return"]["kinds"][1]["ok"] is False' \
    "the session is returning; last_return.kinds names boost not ok"
[ -e "$ST/cpu-co-session" ] && ok "the record stays (the evidence)" || bad "the record is gone"
n0=$(nlines)
cpufreq   # the made-up PC is back at its start values by itself (as another program would have put them)
waitfor 6 no_rec && ok "a retry read the start values back and ended the session (no write needed)" || bad "the retry did not end it"
[ "$(cfw_since "$n0" | grep -c 'ok$')" = 0 ] && ok "the retry wrote nothing that was already at its start" || { bad "the retry wrote"; cfw_since "$n0"; }


echo "== (fix round 1, I-1) the earlier boot's boost evidence is never lost"
earlier() {   # a session with boost off and the given extra request, SIGKILL, a new boot whose kernel kept the reading
    stop; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-boost-prev"; fresh; start "$@" || exit 1
    begin; bset '"boost":false'; crash; newboot
}
earlier
start || exit 1; stop; start || exit 1   # a second start of the service in the same boot
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "a second start in the same boot: still boost:null, cpu-boost-not-reset (read back from cpu-boost-prev)"
cend; stop; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "after a boost:null begin and another restart: still boost:null (the evidence was not cleared)"
cend
cpufreq boost=0 mode=passive epp=none   # the reading cannot be compared (passive mode)
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset" and "passive" in d["result"]["boost_why"] and "evidence is kept" in d["result"]["boost_why"]' \
    "a begin that cannot compare (passive mode): boost:null, the reason, the evidence kept"
cend
[ -e "$ST/cpu-boost-prev" ] && ok "... cpu-boost-prev is still there" || bad "an uncompared begin dropped the evidence"
begin '"accept_current":true'   # (final review M-2) the owner answers, but nothing could be compared: the evidence must stay
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["boost"] is None' "(M-2) the owner's accept_current while the power files cannot be compared: still boost:null"
cend
[ -e "$ST/cpu-boost-prev" ] && ok "(M-2) ... and cpu-boost-prev is KEPT (nothing was compared, so nothing is cleared)" || bad "(M-2) an accept_current with nothing compared cleared the evidence"
cpufreq boost=0   # active again, still the test value
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "active mode again, boost still 0: still cpu-boost-not-reset (M-2: no acknowledgement was recorded either)"
cend
cpufreq   # boost 1 again: the kernel's own value
begin
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "the kernel shows its own values again: the boost block, after a real comparison"
cend
[ ! -e "$ST/cpu-boost-prev" ] && ok "... and only now is cpu-boost-prev dropped" || bad "cpu-boost-prev stayed after a clean comparison"
echo "   an EPP write in flight when the PC went down"
stop; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev"; fresh; start || exit 1
begin; crash
sed -i -e 's/^touched = -$/touched = epp/' -e 's/^write_kind = -$/write_kind = epp/' -e 's/^write_what = -$/write_what = epp:power/' "$ST/cpu-co-session"
for p in $(seq 0 15); do printf 'power\n' >"$CF/policy$p/energy_performance_preference"; done   # the write landed
newboot; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset" and "EPP reads power" in d["result"]["boost_why"]' \
    "the earlier record names an EPP write in flight (epp:power) and the policies read power: cpu-boost-not-reset"
cend
echo "   the other-user rule (SRS_BURNERD_TEST_PEER_UID)"
earlier
printf 'allowed_uids = %s, 4242\n' "$ME" >| "$CONF"
start SRS_BURNERD_TEST_PEER_UID=4242 || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "another user (4242): cpu-boost-not-reset"
cend; begin '"accept_current":true'
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict) and d["result"]["boost"]["boost"] == 0' "4242 chooses accept_current: the boost block (boost 0 as its start)"
cend
[ -e "$ST/cpu-boost-prev" ] && ok "... but cpu-boost-prev is KEPT (the owner's evidence)" || bad "another user's accept dropped the owner's evidence"
begin
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "... 4242 again in this run: not asked again (acknowledged)"
cend
stop; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "the owner (user $ME) is still asked"
cend
stop; start SRS_BURNERD_TEST_PEER_UID=0 || exit 1
begin '"accept_current":true'
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "root chooses accept_current: the boost block"
cend
[ ! -e "$ST/cpu-boost-prev" ] && ok "... and root's choice drops cpu-boost-prev" || bad "root's accept kept cpu-boost-prev"
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"
stop; start || exit 1
begin
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "the owner's next begin: the boost block"
cend
cpufreq
echo "   a cpu-boost-prev that cannot be trusted"
stop; printf 'boot = x\nboost_start = 7\n' >"$ST/cpu-boost-prev"; chmod 600 "$ST/cpu-boost-prev"; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset" and "cannot be trusted" in d["result"]["boost_why"]' "a damaged cpu-boost-prev: boost:null (nothing can be compared), never \"no evidence\""
jsok "$TMP/b.json" 'd["result"]["boost_code"] == "cpu-boost-not-reset" and "accept_current_boost" in d["result"]["boost_why"]' "(M-3) ... and the why names accept_current_boost, its own answer"
cend; begin '"accept_current":true'
jsok "$TMP/b.json" 'd["result"]["boost"] is None and d["result"]["boost_code"] == "cpu-boost-not-reset"' "(M-3) accept_current (the CO question's answer) does NOT clear a damaged boost record: still boost:null"
cend
[ -e "$ST/cpu-boost-prev" ] && ok "(M-3) ... the damaged file stays until its own question is answered" || bad "(M-3) accept_current dropped the damaged cpu-boost-prev"
begin '"accept_current":true,"accept_current_boost":true'
jsok "$TMP/b.json" 'isinstance(d["result"]["boost"], dict)' "accept_current_boost: the boost block"
cend
[ ! -e "$ST/cpu-boost-prev" ] && ok "... and the damaged file is dropped by its own answer" || bad "the damaged cpu-boost-prev stayed"
begin '"accept_current_boost":"yes"'
jsok "$TMP/b.json" 'd["ok"] is False and "accept_current_boost must be true or false" in d["error"]' "accept_current_boost must be true or false"

echo "== (fix round 1, I-2) boost off at the start: the highest clock is not changed"
stop; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-boost-prev"; fresh; cpufreq boost=0; start || exit 1
begin; n0=$(nlines)
jsok "$TMP/b.json" 'd["result"]["boost"]["boost"] == 0 and all(c["max_mhz"] == 4201 for c in d["result"]["boost"]["cores"])' "begin with boost off: every core shown at the boost-off top"
bset '"max_mhz":4000,"core":2'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "max-start-unknown" and "can'"'"'t be put back exactly while boost was off at the start" in d["error"]' "4000 MHz (below the top): max-start-unknown"
bset '"boost":true'
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["boost"]["boost"] == 1' "boost itself can still change: on"
n1=$(nlines)
bset '"max_mhz":4500,"core":2'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "max-start-unknown"' "4500 MHz with boost on now: still max-start-unknown"
[ "$(nlines)" = "$n1" ] && [ "$(cfw_since "$n0" | grep -c scaling_max_freq)" = 0 ] && ok "no highest-clock write at all" || { bad "a max write"; cfw_since "$n0"; }
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned (boost back off)"
[ "$(rd boost)" = 0 ] && [ "$(allmax)" = "$S4201" ] && [ "$(rd policy2/fake_req_max)" = 5053000 ] && ok "boost 0 again, every core at 4201, Core 2's kept request untouched (5053000)" || bad "after end: $(rd boost) / $(allmax) / req $(rd policy2/fake_req_max)"

echo "== (fix round 1, I-4) a combined request is checked against the top AFTER its boost item"
stop; fresh; start || exit 1
begin; n0=$(nlines)
bset '"boost":false,"max_mhz":4500,"core":1'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "outside-limits" and "4201 MHz" in d["error"] and "after the boost change" in d["error"]' "boost off + 4500 MHz: outside-limits naming 4201 MHz (the top after the boost change)"
[ "$(nlines)" = "$n0" ] && [ "$(rd boost)" = 1 ] && ok "... nothing written (boost still 1)" || { bad "a write before the refusal"; cfw_since "$n0"; }
bset '"boost":false,"max_mhz":4100,"core":1'
jsok "$TMP/s.json" 'd["ok"] is True and d["result"]["boost"]["cores"][1]["max_mhz"] == 4100' "boost off + 4100 MHz (below the boost-off top): applied"
cend

echo "== (fix round 1, I-3) SRS's own boost return moves a highest clock"
stop; fresh; cpufreq req_max=3000000; start FAKE_SYSFS_FAULT=sysfs-boost-moves-max || exit 1
begin; bset '"boost":false'
[ "$(recv touched)" = "boost" ] && ok "every core below the nominal clock: boost off moves no highest clock (touched = boost)" || bad "touched $(recv touched)"
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned"
order "the boost write moved the highest clocks; they are written back after it" "$n0" 'cpufreq/boost	1	ok' 'policy2/scaling_max_freq	3000000	ok'
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$(rep 3000000)" ] && ok "every highest clock back at its start 3000 MHz" || bad "after end: $(allmax)"
grep -q "it moved a highest clock" "$TMP/daemon.log" && ok "the log says the boost writer's verdict brought the highest clocks in" || bad "no log line"
stop; fresh; cpufreq req_max=3000000; start FAKE_SYSFS_FAULT=sysfs-boost-moves-max,sysfs-eio-unchanged-after-2 || exit 1
begin; bset '"boost":false'; cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "restart the PC" in d["result"]["why"]' "the highest clocks cannot be written back after it: NOT clean, returned false, 'restart the PC'"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][1]["ok"] is False and "max" in d["result"]["cpu"]["last_return"]["kinds"][1]["touched"]' "last_return: boost not ok, touched now names max"
stop; rm -f "$ST/cpu-co-session"

echo "== (fix round 1, I-5) saved:false in D's return"
fresh; start SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=4 || exit 1
begin; bset '"boost":false'   # record writes 1-4: begin (A, D), the set (before, after)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned (the start values are written anyway)"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "boost and the highest clocks are back" || bad "after end: $(rd boost) / $(allmax)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][1]["saved"] is False' "last_return.kinds: the boost entry says saved:false"
stop; rm -f "$ST/cpu-co-session"

echo "== (fix round 1, I-5) a combined CO + boost session"
fresh; start FAKE_SYSFS_FAULT=smu-set-ignore-once || exit 1
begin; bset '"boost":false'; cset 3 -28
jsok "$TMP/c.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True' "a CO safety stop after a boost write: readback-mismatch, returned true"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && [ "$(co_of 3)" = -10 ] && ok "both kinds back (CO -10, boost 1)" || bad "after the CO stop: $(rd boost) / $(co_of 3)"
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "boost"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"])' "last_return: co ok, boost ok"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-max-off-by-mhz-once || exit 1
begin; cset 3 -28; n0=$(nlines); bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True and d["kinds"][0]["kind"] == "co" and "skipped" not in d["kinds"][0]' "a boost safety stop after a CO write: both returned, co not skipped"
order "CO first, then the clocks" "$n0" 'cpufreq/boost	0	ok' 'rsmu_cmd	0x06' 'cpufreq/boost	1	ok'
[ "$(co_of 3)" = -10 ] && [ "$(rd boost)" = 1 ] && ok "CO -10, boost 1" || bad "after the boost stop"
stop; fresh; start SRS_BURNERD_TEST_HEARTBEAT_MS=1500 || exit 1
begin; cset 3 -28; bset '"boost":false'
co3() { [ "$(co_of 3)" = -10 ]; }
waitfor 8 is_boost 1 && waitfor 3 co3 && waitfor 3 is_allmax "$S5053" && ok "the watchdog returns both kinds (CO -10, boost 1, the highest clocks)" || bad "watchdog both: $(co_of 3) / $(rd boost)"
stop; fresh; start SRS_BURNERD_TEST_HEARTBEAT_MS=2500 || exit 1
begin; cset 3 -28; bset '"boost":false'; crash
start SRS_BURNERD_TEST_HEARTBEAT_MS=2500 || exit 1
waitfor 10 is_boost 1 && waitfor 3 co3 && waitfor 3 no_rec && ok "a same-boot restart: the watchdog returns both kinds, the record is gone" || bad "restart both: $(co_of 3) / $(rd boost)"

echo "== (fix round 1) the permanent fault: sysfs-max-off-by-mhz"
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-max-off-by-mhz SRS_BURNERD_TEST_CPU_RETRY_MS=500 || exit 1
begin; bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is False and "restart the PC" in d["why"]' "every highest clock reads 5 MHz off for good: readback-mismatch, returned false, 'restart the PC'"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "returning" and d["result"]["cpu"]["last_return"]["ok"] is False' "the session is returning (tried again)"
stop; cpufreq; start || exit 1   # the PC shows its start values again; the service starts again in the same boot
waitfor 6 no_rec && ok "the kept return is tried again at the start, reads the start values and ends the session" || bad "the retry did not end it"

echo "== (fix round 2) the settle after the boost return (the kernel raises the highest clocks later)"
stop; rm -f "$ST/cpu-co-session"; fresh; start FAKE_SYSFS_FAULT=sysfs-boost-lag:300 || exit 1
begin; bset '"boost":false'; n0=$(nlines); d0=$(wc -l <"$TMP/daemon.log")
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "the raise lags 300 ms: returned true"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "every highest clock at its start after the lag" || bad "after end: $(allmax)"
! tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -q "did not settle" && [ "$(cfw_since "$n0" | grep -c scaling_max_freq)" = 0 ] \
    && ok "it settled (no timeout) and no highest clock had to be written" || { bad "the 300 ms lag did not settle"; tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -i boost; }
stop; fresh; start FAKE_SYSFS_FAULT=sysfs-boost-lag:1500 || exit 1
begin; bset '"boost":false'; d0=$(wc -l <"$TMP/daemon.log")
cend
tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -q "did not settle" && ok "the raise lags 1500 ms: the settle times out after 1000 ms (that try is not clean)" || bad "no settle timeout in the log"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][1]["tries"] >= 2' "the timed-out try did not count as clean: the return took another try"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "every value at its start in the end (read back by the later try)" || bad "after end: $(allmax)"
stop; fresh; start || exit 1
begin; bset '"boost":false'
for p in $(seq 0 15); do chmod 000 "$CF/policy$p"; done   # every policy read fails from here on (the made-up kernel writes its files whole, by rename, so a file mode would not hold)
d0=$(wc -l <"$TMP/daemon.log")
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "restart the PC" in d["result"]["why"]' "every read fails: NOT clean, returned false, 'restart the PC'"
tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -q "did not settle" && ok "... the settle never counted a failed read" || bad "no settle line"
stop; for p in $(seq 0 15); do chmod 755 "$CF/policy$p"; done; rm -f "$ST/cpu-co-session"

echo "== (Task 7) status-d: protocol 1.9, cpu-boost-tune-v1, the boost block inside \"cpu\""
stop; fresh; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["protocol_minor"] >= 9 and all(w in d["result"]["capabilities"] for w in ["cpu-boost-tune-v1", "cpu-co-tune-v1", "cpu-co-read-v1"])' "status: protocol_minor >= 9; cpu-boost-tune-v1, cpu-co-tune-v1 and cpu-co-read-v1"
jsok "$TMP/st.json" 'd["result"]["capabilities"].index("cpu-boost-tune-v1") > d["result"]["capabilities"].index("cpu-co-tune-v1")' "D's word comes after A's"
jsok "$TMP/st.json" 'd["result"]["cpu"]["agreement_needed"] == '"$V"' and d["result"]["cpu"]["boost"]["write"] == "ok" and d["result"]["cpu"]["boost"]["why"] == "" and d["result"]["cpu"]["boost"]["start"] is None and d["result"]["cpu"]["boost"]["cur"] is None and d["result"]["cpu"]["boost"]["epp_locked"] is False and d["result"]["cpu"]["boost"]["epp_why"] == ""' \
    "no session: boost.write ok, start and cur null, epp not locked, agreement_needed = the agreement version"
begin; bset '"boost":false,"max_mhz":4000,"core":2'
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["boost"]["start"]["boost"] == 1 and d["result"]["cpu"]["boost"]["cur"]["boost"] == 0 and d["result"]["cpu"]["boost"]["start"]["epp"] == "balance_performance" and d["result"]["cpu"]["boost"]["start"]["cores"][2]["max_mhz"] == 5053 and d["result"]["cpu"]["boost"]["cur"]["cores"][2]["max_mhz"] == 4000 and len(d["result"]["cpu"]["boost"]["cur"]["cores"]) == 8' \
    "a session: boost.start (boost 1, EPP, Core 2 at 5053) and boost.cur (boost 0, Core 2 at 4000)"
cend
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["boost"]["start"] is None and d["result"]["cpu"]["boost"]["cur"] is None' "the session ended: start and cur null again"
stop; fresh; cpufreq governor=performance; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["boost"]["epp_locked"] is True and "performance" in d["result"]["cpu"]["boost"]["epp_why"]' "the performance governor: epp_locked true, epp_why names it"
stop; fresh; printf 'cpu_agreement = 0\n' >| "$CPUC"; start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["boost"]["write"] == "read-only" and d["result"]["cpu"]["boost"]["why"] != ""' "no agreement: boost.write read-only, with a reason"
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"

echo "== (Task 7) unknown-method-list"
stop; fresh; start || exit 1
ask '{"method":"nope"}' >"$TMP/u.json"
jsok "$TMP/u.json" 'd["ok"] is False and d["error"].startswith("unknown method") and "cpu_limits_set" in d["error"] and "cpu_boost_set" in d["error"] and "cpu_co_session_end" in d["error"] and len(d["error"]) < 1024' "the unknown-method sentence names cpu_limits_set and cpu_boost_set (and stays short)"

echo "== (Task 7) gui-dies-co-boost (M2): CO -> highest clock -> boost, no client request"
stop; fresh; start SRS_BURNERD_TEST_HEARTBEAT_MS=1000 || exit 1
begin; cset 3 -28; bset '"boost":false'; bset '"max_mhz":4000,"core":2'
n0=$(nlines)
co3() { [ "$(co_of 3)" = -10 ]; }
waitfor 3 is_boost 1 && waitfor 3 co3 && waitfor 3 is_allmax "$S5053" && ok "within 3 s: CO -10, boost 1 and every highest clock at its start (no heartbeat, no request)" || bad "gui dies: $(co_of 3) / $(rd boost) / $(allmax)"
order "the watchdog's log order: CO -> highest clock -> boost" "$n0" 'rsmu_cmd	0x06' 'policy2/scaling_max_freq	5053000	ok' 'cpufreq/boost	1	ok'
waitfor 3 no_rec
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "boost"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"])' "last_return.kinds: co ok, then boost ok"

echo "== (Task 7) return-fails-boost: a failed kind does not block the others"
stop; fresh; start || exit 1
begin; cset 3 -28; bset '"boost":false'
crash
start FAKE_SYSFS_FAULT=sysfs-eio-unchanged SRS_BURNERD_TEST_HEARTBEAT_MS=60000 || exit 1
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "restart the PC" in d["result"]["why"]' "end: returned false, 'restart the PC' (the boost kind fails)"
[ "$(co_of 3)" = -10 ] && ok "CO was still returned (Core 3 at -10)" || bad "CO not returned: $(co_of 3)"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][0]["kind"] == "co" and d["result"]["cpu"]["last_return"]["kinds"][0]["ok"] is True and d["result"]["cpu"]["last_return"]["kinds"][1]["kind"] == "boost" and d["result"]["cpu"]["last_return"]["kinds"][1]["ok"] is False and d["result"]["cpu"]["last_return"]["kinds"][1]["tries"] == 3 and "why" in d["result"]["cpu"]["last_return"]["kinds"][1]' \
    "last_return.kinds: co ok, boost ok:false with 3 tries and a why"
grep -q "restart the PC" "$TMP/daemon.log" && ok "the log says 'restart the PC'" || bad "no 'restart the PC' in the log"

echo "== (Task 7) restart-same-boot-d: the status shows the restored tier"
stop; fresh; rm -f "$ST/cpu-co-session"; start SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
begin; bset '"boost":false'
crash
start SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["boost"]["start"]["boost"] == 1 and d["result"]["cpu"]["boost"]["cur"]["boost"] == 0' "the same-boot restart: the session is back and boost.start / boost.cur come from the restored tier"
waitfor 10 is_boost 1 && waitfor 3 no_rec && ok "no heartbeat: boost returned within the timeout" || bad "restart: boost $(rd boost)"

echo "== (Task 7) restart-new-boot-boost: earlier_boot names CO and boost; nothing is written at start"
stop; fresh; rm -f "$ST"/cpu-*; start || exit 1
begin; cset 3 -28; bset '"boost":false'
crash; newboot
driver; cpufreq   # the made-up SMU and cpufreq are back at their start values (the PC restarted; the new boot id stays)
: >"$LOG"
start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["core"] == 3 and d["result"]["cpu"]["earlier_boot"]["co"] == -28 and d["result"]["cpu"]["earlier_boot"]["boost"]["touched"][:2] == ["co", "boost"] and d["result"]["cpu"]["earlier_boot"]["boost"]["start"]["boost"] == 1 and d["result"]["cpu"]["earlier_boot"]["boost"]["cur"]["boost"] == 0' \
    "earlier_boot: Core 3 at -28 (A's), and boost: touched co, boost (and max), start boost 1, cur boost 0 (D's)"
[ "$(nlines)" = 0 ] && ok "nothing written at start (no SMU line, no cpufreq line)" || { bad "a write at start"; cat "$LOG"; }
begin
jsok "$TMP/b.json" 'd["ok"] is True and isinstance(d["result"]["boost"], dict)' "the PC shows its start values: the next begin opens normally"
cend; stop; rm -f "$ST"/cpu-*

echo "== (Task 7) earlier-boot-a-record: an A-format record is shown CO-only"
stop; fresh; start SRS_BURNERD_TEST_EXT= || exit 1
begin; cset 3 -28
crash; newboot; driver; cpufreq
start || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["earlier_boot"]["core"] == 3 and d["result"]["cpu"]["earlier_boot"]["co"] == -28 and d["result"]["cpu"]["earlier_boot"].get("boost") is None' "an A-format record: earlier_boot has Core 3 -28 and no boost part"
stop; rm -f "$ST"/cpu-*

echo "== (Task 7) sigterm-d: a clean stop with boost set keeps the record and writes nothing"
stop; fresh; start || exit 1
begin; bset '"boost":false'
n0=$(nlines)
kill -TERM "$DPID"; wait "$DPID" 2>/dev/null; DPID=
[ -e "$ST/cpu-co-session" ] && [ "$(recv boost_cur)" = 0 ] && ok "SIGTERM: the record is kept (boost_cur 0)" || bad "the record after SIGTERM"
[ "$(wc -l <"$LOG")" = "$n0" ] && [ "$(rd boost)" = 0 ] && ok "nothing was written at stop (boost still 0)" || bad "a write at stop"
cat "$LOG" >>"$TMP/all.log"; rm -f "$ST"/cpu-*; fresh

echo "== (Task 7) boost_code in the begin answer; the nominal clock unreadable at the return"
stop; fresh; start || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["boost_code"] is None and d["result"]["boost"] is not None' "begin: boost_code null when the boost block is there"
cend
begin; bset '"boost":false'
rm -f "$R/sys/devices/system/cpu/cpu0/acpi_cppc/nominal_freq"   # the nominal clock can no longer be read
d0=$(wc -l <"$TMP/daemon.log")
cend
tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -q "nominal clock could not be read.*this try is not clean" && ok "the nominal clock unreadable: that try is NOT clean, and the log names the nominal clock" || bad "no 'nominal ... not clean' line in the log"
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["last_return"]["kinds"][1]["tries"] >= 2' "the settle did not pass on the first try (it is not vacuously true): the return took another try, which decided from a read"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && ok "every value at its start in the end (read back by the later try)" || bad "after end: $(rd boost) / $(allmax)"
tail -n +$((d0 + 1)) "$TMP/daemon.log" | grep -q "clean only with two equal whole-state reads" && ok "(fix round 1, M-3) the later try did NOT count one in-range read as clean: it confirmed with two equal reads 65 ms apart" || bad "no 'two equal whole-state reads' line: the later try was clean on a single read"
stop; rm -f "$ST"/cpu-*; fresh

echo "== (Task 7 fix round 1, I-1) a status read that hangs in the power files does not stall the return"
stop; fresh; rm -f "$ST"/cpu-*; start SRS_BURNERD_TEST_HEARTBEAT_MS=1000 || exit 1
begin; bset '"boost":false'
cp "$CF/boost" "$TMP/boost.save"; mkfifo "$TMP/bfifo"; ln "$TMP/bfifo" "$TMP/bfifo.keep"
rm -f "$CF/boost"; ln "$TMP/bfifo" "$CF/boost"          # a read of cpufreq/boost now blocks (no writer)
timeout 20 $CL ask "$SOCK" '{"method":"status"}' >"$TMP/slow.json" 2>/dev/null &   # bounded: a read-under-lock mutant gives a FAIL, not a hang
SLOWPID=$!
sleep 0.3
rm -f "$CF/boost"; cp "$TMP/boost.save" "$CF/boost"      # the return reads the real file; the status read stays blocked on the old inode
waitfor 6 is_boost 1 && waitfor 4 no_rec && ok "the watchdog's return finished (boost back, record gone) while a status read was hung" || bad "the return stalled behind a hung status read: boost $(rd boost), record $(ls $ST/cpu-co-session 2>&1)"
exec 8<>"$TMP/bfifo.keep"; echo 0 >&8; exec 8>&-          # release the hung read (a read-write open never blocks)
sleep 0.5; kill "$SLOWPID" 2>/dev/null; wait "$SLOWPID" 2>/dev/null
rm -f "$TMP/bfifo" "$TMP/bfifo.keep"
if [ -n "$DPID" ]; then   # a bounded stop of OUR service (recorded PID only)
    kill "$DPID" 2>/dev/null
    for i in $(seq 1 50); do kill -0 "$DPID" 2>/dev/null || break; sleep 0.1; done
    kill -0 "$DPID" 2>/dev/null && { bad "the service did not stop; killed by its PID"; kill -9 "$DPID" 2>/dev/null; }
    wait "$DPID" 2>/dev/null; DPID=
fi
stop; rm -f "$ST"/cpu-*; fresh

# ======================================================================================================== chain D Task 11: the PBO limits
# The made-up PM table: tests/fake_hw_d.c's limit handler rewrites the four LIMIT floats of ROOT's pm_table (C's indexes: PPT 2,
# TDC 8, EDC 61, Tctl 10) when a limit is stored, so chain C's reader decodes what the made-up SMU stored. The service's reads
# are counted through its test hook (SRS_TEST_CPUTUNE_PMLOG: one line per real table read; the made-up driver logs no reads).
PMT=$SMU/pm_table
PMLOG=$TMP/pmreads.log
pmtab() {   # pmtab PPT TDC EDC TCTL [VERSION]: 426 floats (0x6A8 bytes); VCORE / PPT / hotspot sane, the four limits at C's indexes
    python3 -I - "$PMT" "$SMU/pm_table_version" "$1" "$2" "$3" "$4" "${5:-0x540104}" <<'EOF'
import struct, sys
t = [0.0] * 426
t[3], t[11], t[271], t[275] = 45.0, 52.0, 1.10, 1.10
# a value "w0x447A0001" is the float of that raw 32-bit word (the BIOS "Motherboard" 1000 W / 1000 A is 0x447A0001 = 1000.00006, release fix)
t[2], t[8], t[61], t[10] = (struct.unpack("<f", struct.pack("<I", int(x[1:], 16)))[0] if x.startswith("w0x") else float(x) for x in sys.argv[3:7])
open(sys.argv[1], "wb").write(struct.pack("<426f", *t))
open(sys.argv[2], "wb").write(struct.pack("<I", int(sys.argv[7], 0)))
EOF
}
pmv() { python3 -I -c 'import struct, sys
t = struct.unpack("<426f", open(sys.argv[1], "rb").read()[:1704])
v = t[{"ppt": 2, "tdc": 8, "edc": 61, "tctl": 10}[sys.argv[2]]]
print(int(v) if v == int(v) else v)' "$PMT" "$1" 2>/dev/null; }
alllim() { echo "$(pmv ppt) $(pmv tdc) $(pmv edc) $(pmv tctl)"; }
is_alllim() { [ "$(alllim)" = "$1" ]; }
lset() { ask "{\"method\":\"cpu_limits_set\",\"session\":\"$TOKEN\",$1}" >"$TMP/l.json"; }
lsets_since() { tail -n +$(($1 + 1)) "$LOG" | grep -E '	status 0x[0-9A-F]+ (set|ignored|busy) (ppt|tdc|edc|tctl) '; }
pmreads() { if [ -f "$PMLOG" ]; then wc -l <"$PMLOG"; else echo 0; fi; }
lstart() { rm -f "$PMLOG"; start SRS_TEST_CPUSEE_PM_MIN_MS=0 SRS_TEST_CPUTUNE_PMLOG="$PMLOG" "$@"; }   # [ENV=VALUE...]: the limiter's second shortened (test hook)
lfresh() { stop; fresh; rm -f "$ST"/cpu-*; pmtab 88 75 150 89; }
S88="88 75 150 89"

echo "== (Task 11) status-limits: before the first begin"
lfresh; lstart || exit 1
status
jsok "$TMP/st.json" '(L := d["result"]["cpu"]["limits"]) is not None and L["write"] == "ok" and L["why"] == "" and L["tjmax"] is None and L["tjmax_source"] == "not-read-yet" and L["start"] is None and L["cur"] is None and L["floor"] == {"ppt": 40, "tdc": 30, "edc": 40, "tctl": 60} and L["max"] == {"ppt": 1000, "tdc": 500, "edc": 500, "tctl": None}' \
    "status: cpu.limits (write ok, tjmax null with tjmax_source not-read-yet, start / cur null, the floors in code, the administrator's maxima: Tctl no line = null)"
jsok "$TMP/st.json" '(c := d["result"]["capabilities"]) is not None and "cpu-limits-tune-v1" in c and c.index("cpu-limits-tune-v1") == c.index("cpu-boost-tune-v1") + 1 and d["result"]["protocol_minor"] >= 9' "caps: cpu-limits-tune-v1 right after cpu-boost-tune-v1; protocol_minor >= 9"
[ "$(pmreads)" = 0 ] && ok "status read no PM table" || bad "status read the PM table ($(pmreads))"

echo "== (Task 11) begin-lim: the limits block from the PM table (PPT 88 W, TDC 75 A, EDC 150 A, Tctl 89 C)"
begin
jsok "$TMP/b.json" '(L := d["result"]["limits"]) is not None and d["ok"] is True and (L["ppt"], L["tdc"], L["edc"], L["tctl"]) == (88, 75, 150, 89) and L["tjmax"] is None and L["tjmax_source"] == "none" and d["result"]["limits_code"] is None and d["result"]["limits_why"] == ""' \
    "begin: limits {ppt 88, tdc 75, edc 150, tctl 89}, tjmax null (no fused field: R-10), limits_code null"
jsok "$TMP/b.json" '(L := d["result"]["limits"]) is not None and L["max"] == {"ppt": 1000, "tdc": 500, "edc": 500, "tctl": 89} and L["floor"] == {"ppt": 40, "tdc": 30, "edc": 40, "tctl": 60} and L["read_only"] == []' \
    "begin: max (Tctl = its start value, as no fused maximum is read), floor, nothing read-only"
[ "$(recv lim_start)" = "88,75,150,89" ] && [ "$(recv lim_cur)" = "88,75,150,89" ] && [ "$(recv lim_touched)" = 0 ] && [ "$(recv lim_write)" = "-" ] && [ "$(recv touched)" = "-" ] && ok "the record holds the limits tier: lim_start = lim_cur = 88,75,150,89, lim_touched 0, lim_write -; touched -" || { bad "the record after begin"; rec; }
[ "$(pmreads)" = 2 ] && ok "lim-tjmax-once (H2): the begin made ONE limits read (two agreeing real table reads) and no other" || bad "PM reads at begin: $(pmreads)"
status
jsok "$TMP/st.json" '(L := d["result"]["cpu"]["limits"]) is not None and L["tjmax_source"] == "none" and L["tjmax"] is None and L["start"] == {"ppt": 88, "tdc": 75, "edc": 150, "tctl": 89} and L["cur"] == L["start"]' "status in the session: tjmax_source none, start = cur = the begin's values"
[ "$(pmreads)" = 2 ] && ok "lim-tjmax-once: a status request makes no PM read" || bad "status read the PM table: $(pmreads)"

echo "== (Task 11) lim-set-ok: PPT 120"
n0=$(nlines)
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"] == {"ppt": 120, "tdc": 75, "edc": 150, "tctl": 89}' "PPT 120: ok; all four limits read back (120, 75, 150, 89)"
[ "$(lsets_since "$n0" | wc -l)" = 1 ] && lsets_since "$n0" | grep -q 'status 0x01 set ppt 120' && ok "one limit set line: set ppt 120" || { bad "the limit set lines"; lsets_since "$n0"; }
[ "$(alllim)" = "120 75 150 89" ] && ok "the made-up PM table reads PPT 120 (the others unchanged)" || bad "PM table after the set: $(alllim)"
[ "$(recv lim_touched)" = 1 ] && ok "record: lim_touched 1 (the limits tier's own marker)" || { bad "lim_touched $(recv lim_touched)"; rec; }
t=$(recv touched); case ",$t," in *,lim,*) bad "the boost lines' touched names lim: $t";; *) ok "the boost lines' touched does not name lim ($t)";; esac
[ "$(recv lim_cur)" = "120,75,150,89" ] && [ "$(recv lim_start)" = "88,75,150,89" ] && [ "$(recv lim_write)" = "ppt:120" ] && [ "$(recv write_kind)" = "-" ] && [ "$(recv write_what)" = "-" ] \
    && ok "record: lim_cur 120,75,150,89, lim_start unchanged, lim_write ppt:120 (the applied write); the boost lines untouched (write_kind -, write_what -)" || { bad "record after the set"; rec; }
[ -z "$(tail -n +$((n0 + 1)) "$LOG" | grep 'rsmu_cmd' | grep -vE '	0x5[6-9] arg ')" ] && ok "no SMU message but the limit set (no \"get\" message: the read-back is the PM table)" || { bad "another SMU message during the set"; tail -n +$((n0 + 1)) "$LOG" | grep rsmu_cmd; }
r1=$(pmreads)
status
[ "$(pmreads)" = "$r1" ] && ok "lim-tjmax-once: a status request between sets makes no PM read" || bad "status between sets read the PM table"
mv "$PMT" "$PMT.real"; mkfifo "$PMT"                       # a trap: anything that opens pm_table now blocks (no writer)
timeout 10 $CL ask "$SOCK" '{"method":"status"}' >"$TMP/st2.json" 2>/dev/null; rc=$?
exec 8<>"$PMT"; exec 8>&-                                   # release a reader if there was one (a read-write open never blocks)
rm -f "$PMT"; mv "$PMT.real" "$PMT"
[ $rc = 0 ] && jsok "$TMP/st2.json" 'd["ok"] is True and d["result"]["cpu"]["limits"]["cur"]["ppt"] == 120' "lim-tjmax-once: with pm_table a FIFO trap, status still answers at once (it never opens the table)" || bad "status blocked on the pm_table trap (rc $rc)"
mv "$PMT" "$PMT.real"; mkfifo "$PMT"
: >"$TMP/lim-pmlog"
timeout 10 env LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/limits-smu.log" SRS_TEST_CPUTUNE_PMLOG="$TMP/lim-pmlog" "$BIN" --limits >"$TMP/limits.out" 2>&1; rc=$?
exec 8<>"$PMT"; exec 8>&-
rm -f "$PMT"; mv "$PMT.real" "$PMT"
[ $rc = 0 ] && [ ! -s "$TMP/lim-pmlog" ] && grep -q 'cpu-tctl-max' "$TMP/limits.out" && ! grep -qE 'ryzen_smu|pm_table|rsmu_cmd|smu_args' "$TMP/limits-smu.log" 2>/dev/null \
    && ok "lim-tjmax-once: the --limits process with pm_table a FIFO trap: exits 0 at once, no PM read, no SMU file opened" || { bad "--limits (rc $rc)"; cat "$TMP/limits.out"; cat "$TMP/limits-smu.log" 2>/dev/null | head; }
grep -q 'only lower' "$TMP/limits.out" && ok "--limits says Tctl is only lowered from its start value (no fused maximum is read)" || { bad "--limits Tctl line"; grep -i tctl "$TMP/limits.out"; }
: >"$TMP/ctl.log"   # the control: the same shim DOES log a write to a ROOT-PREFIXED SMU file (the service's own paths), so the checks above can fail
env LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/ctl.log" SRS_TEST_SYSFS_ROOT="$R" python3 -I -c 'import os, sys
fd = os.open(sys.argv[1], os.O_WRONLY); os.write(fd, bytes(24)); os.close(fd)' "$SMU/smu_args" 2>/dev/null   # (one process opens and writes: the shim tracks the fd)
grep -q 'smu_args' "$TMP/ctl.log" && ok "... control: a planted write to the root-prefixed smu_args IS in the made-up SMU log" || { bad "control: the planted root-prefixed SMU write was not logged"; cat "$TMP/ctl.log"; }
n0=$(nlines)
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end: returned true"
[ "$(alllim)" = "$S88" ] && lsets_since "$n0" | grep -q 'set ppt 88' && [ "$(lsets_since "$n0" | wc -l)" = 1 ] && ok "end: PPT written back to 88 (one limit write: only the one that differs); every limit at its start" || { bad "after end: $(alllim)"; lsets_since "$n0"; }
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "lim", "boost"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"]) and d["result"]["cpu"]["last_return"]["kinds"][1].get("skipped") is None' \
    "last_return.kinds: co, lim (ok, not skipped), boost - in that order"
no_rec && ok "the record is gone" || { bad "the record stayed"; rec; }

echo "== (Task 11) lim-not-touched: a session with the limits tier but no limit write"
begin; n0=$(nlines)
cend
[ -z "$(lsets_since "$n0")" ] && ok "no limit write at end" || bad "a limit write in a session that changed none"
status
jsok "$TMP/st.json" '(k := d["result"]["cpu"]["last_return"]["kinds"]) is not None and [x["kind"] for x in k] == ["co", "lim", "boost"] and k[1].get("skipped") is True' "last_return: lim skipped (not touched)"

echo "== (Task 11) lim-no-tjmax / lim-lower-tctl: Tctl only lower than its start value (89 C)"
begin; n0=$(nlines)
lset '"tctl_c":89'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["tctl"] == 89' "Tctl 89 (its start value): ok"
[ -z "$(lsets_since "$n0")" ] && ok "... nothing written (already at that value)" || bad "a write for the value it already had"
lset '"tctl_c":85'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["tctl"] == 85' "Tctl 85: ok"
lset '"tctl_c":80'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["tctl"] == 80' "Tctl 80: ok (lower)"
[ "$(pmv tctl)" = 80 ] && ok "the made-up PM table reads Tctl 80" || bad "Tctl reads $(pmv tctl)"
n1=$(nlines)
lset '"tctl_c":90'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "only lower than the start value" in d["error"] and "89" in d["error"]' "Tctl 90: outside-limits, \"only lower than the start value\" (89 C)"
[ "$(nlines)" = "$n1" ] && ok "... nothing written" || bad "a write for Tctl 90"
lset '"tctl_c":89'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["tctl"] == 89' "Tctl back to its start value 89: allowed"
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is True' "end: returned"

echo "== (Task 11) lim-floor and the administrator's maximum"
begin; n0=$(nlines)
lset '"ppt_w":39'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "lowest 40 W" in d["error"]' "PPT 39: outside-limits, \"lowest 40 W\""
lset '"tdc_a":501'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "highest 500 A" in d["error"]' "TDC 501: outside-limits, \"highest 500 A\" (the default maximum)"
lset '"ppt_w":120,"edc_a":39'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "EDC" in d["error"]' "PPT 120 + EDC 39 in one request: refused before ANY write"
[ "$(nlines)" = "$n0" ] && ok "... nothing written by the three refusals" || { bad "a refused request wrote"; lsets_since "$n0"; }
cend

echo "== (Task 11) lim-agreement-v1: limit writes need the agreement of this build"
begin
printf 'cpu_agreement = 1\n' >| "$CPUC"
n0=$(nlines)
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "no-cpu-agreement"' "agreement version 1 in cpu.conf: cpu_limits_set refused (no-cpu-agreement)"
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "a write under agreement 1"
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"
cend

echo "== (Task 11) lim-high-legal (M16): a PPT limit of 1000 W decodes; 1000 -> 990 -> back"
lfresh; pmtab 1000 75 150 89; lstart || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["limits"]["ppt"] == 1000' "begin: PPT 1000 W read (C's range covers it)"
lset '"ppt_w":990'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 990' "PPT 990: set and read back"
[ "$(pmv ppt)" = 990 ] && ok "the made-up PM table reads 990" || bad "PPT reads $(pmv ppt)"
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is True' "end: returned"
[ "$(pmv ppt)" = 1000 ] && ok "PPT back at 1000" || bad "PPT after end: $(pmv ppt)"

echo "== (release ruling 2026-12-10) lim-start-top: BIOS \"Motherboard\" limits (raw word 0x447A0001 = 1000.00006): PPT / TDC / EDC may go up to max(maximum, start)"
lfresh; pmtab w0x447A0001 w0x447A0001 w0x447A0001 89; lstart || exit 1
begin
jsok "$TMP/b.json" '(L := d["result"]["limits"])["ppt"] == 1000 and L["tdc"] == 1000 and L["edc"] == 1000 and L["tctl"] == 89' "begin: 0x447A0001 reads as PPT 1000 W, TDC 1000 A, EDC 1000 A (in range: the release fix)"
jsok "$TMP/b.json" 'd["result"]["limits"]["max"] == {"ppt": 1000, "tdc": 1000, "edc": 1000, "tctl": 89}' "begin: max = max(the default maximum, the start value): TDC / EDC 1000 A (not 500), Tctl its start"
lset '"tdc_a":995'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["tdc"] == 995' "TDC 995 A (above the 500 A maximum, below the 1000 A start): allowed, set and read back"
lset '"edc_a":700'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["edc"] == 700' "EDC 700 A: allowed"
n1=$(nlines)
lset '"tdc_a":1001'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "highest 1000 A (its start value)" in d["error"]' "TDC 1001 A (above max(500, 1000)): outside-limits, \"highest 1000 A (its start value)\""
lset '"tctl_c":90'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "outside-limits" and "only lower than the start value" in d["error"]' "Tctl 90: still only lower than its start value (89 C)"
[ "$(nlines)" = "$n1" ] && ok "... nothing written by the two refusals" || { bad "a refused request wrote"; lsets_since "$n1"; }
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is True' "end: returned"
[ "$(alllim)" = "1000.0000610351562 1000 1000 89" ] && ok "every limit back at its start value (PPT never written: still the raw word; TDC / EDC written back as 1000)" || bad "after end: $(alllim)"
lfresh; pmtab 88 75 150 89; lstart || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["limits"]["max"] == {"ppt": 1000, "tdc": 500, "edc": 500, "tctl": 89}' "a start below the maximum: max stays the maximum (1000 W, 500 A, 500 A)"
cend

echo "== (Task 11) lim-pm-unknown-version: a PM table version SRS does not know"
lfresh; pmtab 88 75 150 89 0x540105; lstart || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"] is None and d["result"]["limits_code"] == "limits-unreadable" and "0x540105" in d["result"]["limits_why"] and isinstance(d["result"]["boost"], dict)' \
    "begin: the session opens (CO, boost) with limits null, limits-unreadable naming version 0x540105"
[ "$(pmreads)" = 0 ] && ok "... and the table itself was never read (the version gate comes first: no SMU transfer)" || bad "the table was read: $(pmreads)"
n0=$(nlines)
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "limits-unreadable"' "cpu_limits_set: limits-unreadable"
[ -z "$(lsets_since "$n0")" ] && ok "... no set line" || bad "a limit set on an unknown table"
cend

echo "== (Task 11) lim-ignored: the SMU says OK and stores nothing"
lfresh; lstart FAKE_SYSFS_FAULT=smu-lim-ignore || exit 1
begin; lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and d["returned"] is True and {"what": "ppt", "want": 120, "got": 88} in d["differs"]' "readback-mismatch, returned:true, differs names PPT (want 120, got 88)"
[ "$(alllim)" = "$S88" ] && ok "every limit at its start value" || bad "limits: $(alllim)"
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "no-session"' "the session is gone (no-session)"
no_rec && ok "the record is gone" || bad "the record stayed"

echo "== (final review M-4) lim-not-sent: refused before any write (the precheck fails at that moment) is a refusal, never a safety stop"
lfresh; lstart || exit 1
begin
n0=$(nlines)
echo 99 >"$SMU/codename"   # after the begin: the driver's codename file now names a CPU SRS does not know, so the precheck refuses the message
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "limit-not-sent" and "stays open" in d["error"] and "Nothing was sent" in d["error"]' "(M-4) limit-not-sent: a refusal that says the session stays open"
[ -z "$(lsets_since "$n0")" ] && ok "(M-4) ... no limit was written" || { bad "a write"; lsets_since "$n0"; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["limits"]["cur"] == {"ppt": 88, "tdc": 75, "edc": 150, "tctl": 89}' "(M-4) ... the session is still open, limits as at the start"
echo 20 >"$SMU/codename"
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is True' "(M-4) the same change once the driver reads right again: applied (the session was never ended)"
cend
[ "$(alllim)" = "$S88" ] && ok "end: every limit back" || bad "limits: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11) lim-clamp (owner Q-D3): a firmware clamp is a mismatch"
lfresh; lstart FAKE_SYSFS_FAULT=smu-lim-clamp:ppt:200 || exit 1
begin; lset '"ppt_w":300'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and {"what": "ppt", "want": 300, "got": 200} in d["differs"] and d["returned"] is True' "PPT 300 stored as 200: readback-mismatch (want 300, got 200), returned"
[ "$(alllim)" = "$S88" ] && ok "PPT written back to 88" || bad "limits: $(alllim)"

echo "== (Task 11) lim-wrong-field (H1): the value lands in TDC"
lfresh; lstart FAKE_SYSFS_FAULT=smu-lim-wrong-field-once || exit 1
begin; n0=$(nlines); lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and {"what": "tdc", "want": 75, "got": 120} in d["differs"] and d["returned"] is True' "readback-mismatch names TDC (want 75, got 120: a limit SRS did not ask for), returned:true"
[ "$(alllim)" = "$S88" ] && lsets_since "$n0" | grep -q 'set tdc 75' && ok "after the return TDC reads its START value 75: the return wrote TDC though SRS never asked for it" || { bad "after the wrong field: $(alllim)"; lsets_since "$n0"; }

echo "== (Task 11) lim-out-of-range (#47): a read-back outside the PM table's range is \"not read\", never a match"
lfresh; lstart FAKE_SYSFS_FAULT=smu-lim-wrong-field-once || exit 1
begin; n0=$(nlines); lset '"edc_a":140'   # the value lands in Tctl: 140 C, above the THM limit row's top (115), so C's reader marks it out of range
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and {"what": "tctl", "want": 89, "got": None} in d["differs"] and {"what": "edc", "want": 140, "got": 150} in d["differs"] and d["returned"] is True' \
    "readback-mismatch: Tctl not read (got null: out of range), EDC want 140 got 150; returned:true"
[ "$(alllim)" = "$S88" ] && lsets_since "$n0" | grep -q 'set tctl 89' && ok "the return wrote Tctl back to 89 (an unreadable limit counts as differing); every limit at its start" || { bad "after the out-of-range read-back: $(alllim)"; lsets_since "$n0"; }

echo "== (Task 11) lim-foreign-args: another program's argument lands before SRS's command"
lfresh; lstart || exit 1
c0=$(grep -c 'smu_args' "$LOG"); begin; nb=$(( $(grep -c 'smu_args' "$LOG") - c0 )); cend; stop
lfresh; lstart FAKE_SYSFS_FAULT=smu-foreign-args-after-$((nb + 1)):0x00030D40 || exit 1   # 200 000 mW = 200 W, on the command after the begin's
begin; n0=$(nlines); lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "readback-mismatch" and {"what": "ppt", "want": 120, "got": 200} in d["differs"] and d["returned"] is True' "readback-mismatch naming PPT (want 120, got 200: the other program's value), returned"
tail -n +$((n0 + 1)) "$LOG" | grep -q 'foreign ok' && ok "... the foreign argument did land (the fault fired)" || bad "the foreign argument did not land (nb $nb)"
[ "$(alllim)" = "$S88" ] && ok "every limit reads its start value" || bad "limits: $(alllim)"

echo "== (Task 11) lim-tool-ask-again (M13): every limit change asks again while the SMU program runs"
lfresh; lstart || exit 1
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
begin '"ignore_smu_tool":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 88' "begin beside ZenTune with ignore_smu_tool: the limits block"
n0=$(nlines)
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "smu-tool-running" and "ZenTune" in d["error"] and "can restart the PC at once" in d["error"]' "without the flag: smu-tool-running naming ZenTune, \"can restart the PC at once\""
[ "$(nlines)" = "$n0" ] && ok "... nothing written" || bad "a write without the flag"
lset '"ppt_w":120,"ignore_smu_tool":true'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 120' "with ignore_smu_tool: it runs"
lset '"ppt_w":110'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "smu-tool-running"' "the next limit change asks again"
cend; rm -rf "$R/proc/4242"
[ "$(alllim)" = "$S88" ] && ok "end: every limit back" || bad "limits: $(alllim)"

echo "== (Task 11) lim-read-only-family: Granite Ridge"
lfresh; echo 23 >"$SMU/codename"; lstart || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["limits"]["write"] == "read-only" and d["result"]["cpu"]["limits"]["why"] != ""' "status: limits.write read-only, with a reason"
begin
jsok "$TMP/b.json" 'd["ok"] is False and d["code"] == "cpu-read-only"' "begin: cpu-read-only (A's write gate), so no limits part exists"
n0=$(nlines)
ask '{"method":"cpu_limits_set","session":"0123456789abcdef0123456789abcdef","ppt_w":120}' >"$TMP/l.json"
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "no-session"' "cpu_limits_set: no-session"
[ -z "$(lsets_since "$n0")" ] && ok "no limit set line on Granite Ridge" || bad "a limit set on Granite Ridge"
echo 20 >"$SMU/codename"

echo "== (Task 11) lim-limiter: the PM table's once-a-second limiter as shipped (no test shortening): only real reads count"
lfresh; rm -f "$PMLOG"; start SRS_TEST_CPUTUNE_PMLOG="$PMLOG" || exit 1
begin
jsok "$TMP/b.json" 'd["result"]["limits"]["ppt"] == 88' "begin under the 1 s limiter: the limits block"
ask '{"method":"cpu_pm_read"}' >"$TMP/pm.json"    # chain C's reader fills the shared one-second slot just before the set
r0=$(pmreads); t0=$(date +%s%N)
lset '"ppt_w":120,"tdc_a":80'
t1=$(date +%s%N)
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 120 and d["result"]["limits"]["tdc"] == 80' "PPT 120 + TDC 80 under the 1 s limiter: both set and read back from REAL reads"
[ "$(pmreads)" -ge $((r0 + 4)) ] && [ $(( (t1 - t0) / 1000000 )) -ge 1500 ] && ok "... each read-back waited for fresh tables: $(( $(pmreads) - r0 )) real reads, $(( (t1 - t0) / 1000000 )) ms" || bad "the read-back did not wait for real reads ($(( $(pmreads) - r0 )) reads, $(( (t1 - t0) / 1000000 )) ms)"
cend
jsok "$TMP/e.json" 'd["result"]["returned"] is True' "end under the 1 s limiter: returned"
[ "$(alllim)" = "$S88" ] && ok "every limit back" || bad "limits: $(alllim)"

echo "== (Task 11) gui-dies-all-kinds (M2): CO -> PPT -> Tctl -> highest clock -> boost, no client request"
lfresh; lstart SRS_BURNERD_TEST_HEARTBEAT_MS=1000 || exit 1
begin; cset 3 -28; lset '"ppt_w":120'; lset '"tctl_c":80'; bset '"boost":false'; bset '"max_mhz":4000,"core":2'
jsok "$TMP/s.json" 'd["ok"] is True' "the five changes are in (CO, PPT, Tctl, boost, highest clock)"
n0=$(nlines)
co3() { [ "$(co_of 3)" = -10 ]; }
waitfor 3 is_boost 1 && waitfor 3 co3 && waitfor 3 is_allmax "$S5053" && waitfor 3 is_alllim "$S88" && ok "within 3 s: CO -10, PPT 88, Tctl 89, boost 1, every highest clock at its start" || bad "gui dies: $(co_of 3) / $(alllim) / $(rd boost) / $(allmax)"
order "the watchdog's log order: CO -> PPT -> Tctl -> highest clock -> boost" "$n0" 'rsmu_cmd	0x06' 'set ppt 88' 'set tctl 89' 'policy2/scaling_max_freq	5053000	ok' 'cpufreq/boost	1	ok'
waitfor 3 no_rec
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "lim", "boost"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"])' "last_return.kinds: co, lim, boost - all ok, in that order"

echo "== (Task 11) return-fails-limits: a limit that cannot be put back does not block the other kinds"
lfresh; lstart FAKE_SYSFS_FAULT=smu-lim-ignore-after-1 || exit 1
begin; cset 3 -28; lset '"ppt_w":120'; bset '"boost":false'
jsok "$TMP/l.json" 'd["ok"] is True' "PPT 120 is in (the first limit set works)"
cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is False and "restart the PC" in d["result"]["why"]' "end: returned false, \"restart the PC\""
status
jsok "$TMP/st.json" '(k := d["result"]["cpu"]["last_return"]["kinds"]) is not None and [x["kind"] for x in k] == ["co", "lim", "boost"] and k[0]["ok"] is True and k[1]["ok"] is False and "why" in k[1] and k[2]["ok"] is True' "last_return.kinds: co ok, lim ok:false (with a why), boost ok"
[ "$(co_of 3)" = -10 ] && [ "$(rd boost)" = 1 ] && [ "$(pmv ppt)" = 120 ] && ok "CO and boost are back; PPT still 120 (the made-up SMU ignores the return's writes)" || bad "after the failed limit return: $(co_of 3) / $(rd boost) / $(pmv ppt)"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11) restart-new-boot-all-kinds: earlier_boot names CO, the limits and boost; nothing is written at start"
lfresh; lstart || exit 1
begin; cset 3 -28; lset '"ppt_w":120'; bset '"boost":false'
crash; newboot
driver; cpufreq; pmtab 88 75 150 89   # the PC restarted: the made-up SMU, cpufreq and PM table are back at their start values
: >"$LOG"
lstart || exit 1
status
jsok "$TMP/st.json" '(e := d["result"]["cpu"]["earlier_boot"]) is not None and e["core"] == 3 and e["co"] == -28 and e["limits"]["start"] == {"ppt": 88, "tdc": 75, "edc": 150, "tctl": 89} and e["limits"]["cur"]["ppt"] == 120 and e["limits"]["touched"] is True and e["boost"]["cur"]["boost"] == 0 and e["boost"]["touched"][:2] == ["co", "boost"] and "lim" not in e["boost"]["touched"]' \
    "earlier_boot: Core 3 at -28 (A's), limits start 88 / cur PPT 120 (touched), boost cur 0 (D's)"
[ "$(nlines)" = 0 ] && [ "$(pmreads)" = 0 ] && ok "nothing written and no PM read at start" || { bad "a write or a PM read at start"; cat "$LOG"; }
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 88' "the next begin opens normally (limits from the PM table: 88)"
cend; stop; rm -f "$ST"/cpu-*

echo "== (Task 11) restart-same-boot-lim: a SIGKILL after a limit change; the same boot brings the limits tier back and the watchdog returns it"
lfresh; lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
begin; lset '"ppt_w":120'; lset '"tctl_c":80'
crash
lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["limits"]["start"] == {"ppt": 88, "tdc": 75, "edc": 150, "tctl": 89} and d["result"]["cpu"]["limits"]["cur"] == {"ppt": 120, "tdc": 75, "edc": 150, "tctl": 80}' \
    "the same-boot restart: the session is back with its limits tier (start 88 / 89, cur 120 / 80)"
waitfor 10 is_alllim "$S88" && waitfor 3 no_rec && ok "no heartbeat: the watchdog puts PPT and Tctl back (read from the restored tier), the record is gone" || bad "restart-same-boot-lim: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (final review, Task 11 parked) restart-same-boot-lim-codename: the codename cannot be read at the restore, then can: the return still puts the limits back"
lfresh; lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
begin; lset '"ppt_w":120'
crash
mv "$SMU/codename" "$SMU/codename.gone"
lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
mv "$SMU/codename.gone" "$SMU/codename"   # readable again before the watchdog (3 s) returns the session
waitfor 12 is_alllim "$S88" && waitfor 3 no_rec && ok "the restore's codename read failed (-1), the return asked again and put PPT back" || bad "codename retry: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11 fix round 1, I-1) lim-boost-null: a session whose boost part is null still sets and returns a limit"
lfresh; rm -f "$CF/boost"; lstart || exit 1   # no boost switch: boost-read-only
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["boost"] is None and d["result"]["boost_code"] == "boost-read-only" and d["result"]["limits"]["ppt"] == 88 and d["result"]["limits_code"] is None' \
    "begin without a boost switch: boost null (boost-read-only), the limits block all the same"
lset '"ppt_w":120'
jsok "$TMP/l.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 120' "PPT 120: ok, read back"
[ -z "$(recv boost_start)" ] && [ "$(recv lim_touched)" = 1 ] && [ "$(recv lim_write)" = "ppt:120" ] && [ "$(recv lim_cur)" = "120,75,150,89" ] \
    && ok "the record: no boost tier; the limits tier with its own lim_touched 1 and lim_write ppt:120" || { bad "the record of a limits-only session"; rec; }
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["limits"]["cur"]["ppt"] == 120 and d["result"]["cpu"]["boost"]["start"] is None' "status: limits.cur PPT 120, boost.start null"
crash
lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
waitfor 10 is_alllim "$S88" && waitfor 3 no_rec && ok "a same-boot restart of a limits-only session: the watchdog puts PPT back, the record is gone" || bad "limits-only restart: $(alllim)"
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "lim"] and all(k["ok"] for k in d["result"]["cpu"]["last_return"]["kinds"])' "last_return.kinds: co, lim (no boost part, no boost entry)"
begin; lset '"tdc_a":80'; cend
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["returned"] is True' "end of a limits-only session: returned"
[ "$(alllim)" = "$S88" ] && ok "TDC back at 75" || bad "limits: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11 fix round 1, M-8) the kernel-power program warning after a limit write"
lfresh; lstart || exit 1
mkdir -p "$R/proc/4300"; printf '/usr/libexec/power-profiles-daemon\0' >"$R/proc/4300/cmdline"
begin; lset '"ppt_w":120'
bset '"boost":false'
jsok "$TMP/s.json" 'd["ok"] is False and d["code"] == "pstate-tool-running" and "is running" in d["error"]' "power-profiles-daemon there from the start: pstate-tool-running after a limit write (a limit write is not a power-settings change)"
cend; rm -rf "$R/proc/4300"

echo "== (Task 11 fix round 1, M1) a request cut short after a limit was applied says so"
lfresh; lstart SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=5 || exit 1   # begin: A's record, the boost tier, the limits tier; PPT: before and after; TDC's record write fails
begin; n0=$(nlines); lset '"ppt_w":120,"tdc_a":80'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "state-unwritable" and d["applied"] == {"ppt": 120, "tdc": 75, "edc": 150, "tctl": 89} and "Nothing more was sent" in d["error"] and "Nothing was sent" not in d["error"]' \
    "PPT applied, TDC's record write fails: state-unwritable with applied (PPT 120, TDC 75 ...) and \"Nothing more was sent\""
[ "$(pmv ppt)" = 120 ] && [ "$(pmv tdc)" = 75 ] && [ "$(lsets_since "$n0" | wc -l)" = 1 ] && ok "the made-up SMU: PPT 120, TDC untouched (one set line)" || { bad "after the cut-short request: $(alllim)"; lsets_since "$n0"; }
cend
[ "$(alllim)" = "$S88" ] && ok "end puts PPT back (written anyway, the record cannot be saved)" || bad "limits: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11 fix round 1, I-2) restart-new-boot-lim-not-reset: an earlier boot's test limits still in the CPU"
lfresh; lstart || exit 1
begin; bset '"boost":false'; lset '"ppt_w":120'
crash; newboot
driver; cpufreq   # cpufreq and the CO are back at their start values, but the PM table still holds PPT 120 (the SMU was not reset: a kexec)
: >"$LOG"
lstart || exit 1
status
jsok "$TMP/st.json" '(e := d["result"]["cpu"]["earlier_boot"]) is not None and "lim" not in e["boost"]["touched"] and e["boost"]["write"] == "boost:0" and e["limits"]["write"] == "ppt:120" and e["limits"]["touched"] is True' \
    "(Minor 6) earlier_boot.boost carries no limit data (touched without lim, write boost:0); earlier_boot.limits has the limit write ppt:120"
begin
jsok "$TMP/b.json" 'd["ok"] is True and isinstance(d["result"]["boost"], dict) and d["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset" and "did not reset" in d["result"]["limits_why"] and "PPT reads 120" in d["result"]["limits_why"]' \
    "begin: the CO and boost parts open; limits null with cpu-limits-not-reset (PPT reads 120: the PC did not reset it)"
lset '"ppt_w":110'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "cpu-limits-not-reset"' "cpu_limits_set in that session: cpu-limits-not-reset"
cend
[ -z "$(lsets_since 0)" ] && [ "$(pmv ppt)" = 120 ] && ok "no limit was written (nothing at start, nothing at end)" || { bad "a limit write"; lsets_since 0; }
[ -e "$ST/cpu-limits-prev" ] && ok "the evidence is kept (cpu-limits-prev)" || bad "the evidence is gone"
begin '"accept_current":true'   # (Task 12 fix round 1, I-3) the CO / boost answer alone does not accept the limits
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset" and "accept_current_limits" in d["result"]["limits_why"]' \
    "(I-3) begin with accept_current only: limits stay null with cpu-limits-not-reset (the why names accept_current_limits)"
[ -e "$ST/cpu-limits-prev" ] && ok "(I-3) ... and accept_current does not clear the limits evidence" || bad "accept_current cleared cpu-limits-prev"
cend
begin '"accept_current_limits":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 120 and d["result"]["limits_code"] is None' "begin with accept_current_limits: the current values (PPT 120) are the start values"
[ ! -e "$ST/cpu-limits-prev" ] && ok "the owner's accept_current_limits clears the evidence" || bad "the evidence stayed"
cend
[ "$(pmv ppt)" = 120 ] && [ -z "$(lsets_since 0)" ] && ok "end: nothing to put back (PPT 120 is now the start value)" || bad "after accept_current_limits: $(alllim)"
stop; rm -f "$ST"/cpu-*

echo "== (final review) cpu-limits-prev is reloaded after a same-boot service restart, and a damaged one is asked about"
lfresh; lstart || exit 1
begin; lset '"ppt_w":120'
crash; newboot
driver; cpufreq   # the PM table still holds PPT 120 (a kexec)
lstart || exit 1; stop; lstart || exit 1   # the service started twice in this boot
begin
jsok "$TMP/b.json" 'd["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset"' "after another service start in the same boot: the limits evidence was reloaded (still cpu-limits-not-reset)"
cend
[ -e "$ST/cpu-limits-prev" ] && ok "  ... cpu-limits-prev is still there" || bad "the evidence was lost at a restart"
stop; printf 'boot = x\nlim_start = 7\n' >"$ST/cpu-limits-prev"; chmod 600 "$ST/cpu-limits-prev"   # a damaged file
lstart || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset" and "cannot be trusted" in d["result"]["limits_why"]' \
    "a damaged cpu-limits-prev: limits null with its own question (never silently cleared, never an endless block)"
lset '"ppt_w":110'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "cpu-limits-not-reset"' "  ... cpu_limits_set is refused while it is open"
cend
begin '"accept_current":true'
jsok "$TMP/b.json" 'd["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset"' "  ... the CO / boost answer does not clear it"
cend
[ -e "$ST/cpu-limits-prev" ] && ok "  ... the damaged file stays" || bad "accept_current cleared the damaged cpu-limits-prev"
begin '"accept_current_limits":true'
jsok "$TMP/b.json" 'isinstance(d["result"]["limits"], dict) and d["result"]["limits_code"] is None' "  ... its own answer (accept_current_limits) opens the limits part"
cend
[ ! -e "$ST/cpu-limits-prev" ] && ok "  ... and clears it" || bad "the damaged file stayed after its own answer"
stop; rm -f "$ST"/cpu-*

echo "== (Task 11 fix round 1, I-2 correction) restart-new-boot-lim-partial: PPT and TDC changed, only TDC reset -> still asks"
lfresh; lstart || exit 1
begin; lset '"ppt_w":120,"tdc_a":80'
crash; newboot
driver; cpufreq; pmtab 120 75 150 89   # TDC back at 75 (reset), PPT still the test value 120
: >"$LOG"
lstart || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"] is None and d["result"]["limits_code"] == "cpu-limits-not-reset" and "PPT reads 120" in d["result"]["limits_why"] and "TDC" not in d["result"]["limits_why"]' \
    "begin: cpu-limits-not-reset although TDC was reset (PPT still reads its test value 120): a partial reset asks too"
lset '"ppt_w":110'
jsok "$TMP/l.json" 'd["ok"] is False and d["code"] == "cpu-limits-not-reset"' "cpu_limits_set: cpu-limits-not-reset"
cend
[ -z "$(lsets_since 0)" ] && [ "$(alllim)" = "120 75 150 89" ] && ok "no limit was written" || { bad "a limit write"; lsets_since 0; }
begin '"accept_current_limits":true'
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 120 and d["result"]["limits"]["tdc"] == 75' "accept_current_limits: the current values (PPT 120, TDC 75) are the start values"
cend; stop; rm -f "$ST"/cpu-*

echo "== (Task 11 fix round 1, I-2) restart-new-boot-lim-reset: values that differ from the earlier boot's are a real reset"
lfresh; lstart || exit 1
begin; lset '"ppt_w":120'
crash; newboot
driver; cpufreq; pmtab 95 75 150 89   # the PC reset the limits (here to another BIOS value, not the test value 120)
: >"$LOG"
lstart || exit 1
begin
jsok "$TMP/b.json" 'd["ok"] is True and d["result"]["limits"]["ppt"] == 95 and d["result"]["limits_code"] is None' "begin: no question; the limits block reads PPT 95 as its start"
[ ! -e "$ST/cpu-limits-prev" ] && ok "the evidence is cleared after a real comparison" || bad "the evidence stayed after a reset"
cend; stop; rm -f "$ST"/cpu-*

echo "== (Task 11) restart-same-boot-older-record (M3): a record without the limits tier (as a build before Task 11 wrote it)"
stop; fresh; rm -f "$ST"/cpu-*; rm -f "$PMT" "$SMU/pm_table_version"; lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
begin; cset 3 -28; bset '"boost":false'
[ -z "$(recv lim_start)" ] && [ -n "$(recv boost_start)" ] && ok "the record: A's keys and the boost tier, no limits tier" || { bad "the record"; rec; }
crash
pmtab 120 75 150 89   # now the PM table is there (and PPT is not at 88): this build could read limits, but the record says SRS changed none
n0=0; : >"$LOG"
lstart SRS_BURNERD_TEST_HEARTBEAT_MS=3000 || exit 1
status
jsok "$TMP/st.json" 'd["result"]["cpu"]["session"]["state"] == "open" and d["result"]["cpu"]["limits"]["start"] is None' "the same-boot restart restores the session (limits: none in it)"
co3() { [ "$(co_of 3)" = -10 ]; }
waitfor 10 is_boost 1 && waitfor 3 co3 && waitfor 3 no_rec && ok "no heartbeat: CO and boost returned" || bad "older record: $(co_of 3) / $(rd boost)"
[ -z "$(lsets_since 0)" ] && [ "$(pmv ppt)" = 120 ] && ok "no limit written (a kind SRS never touched is never written)" || { bad "a limit write for an older record"; lsets_since 0; }
status
jsok "$TMP/st.json" '[k["kind"] for k in d["result"]["cpu"]["last_return"]["kinds"]] == ["co", "boost"]' "last_return.kinds: co, boost (no lim entry: the session had no limits part)"
stop; rm -f "$ST"/cpu-* "$PMT" "$SMU/pm_table_version"

echo "== (release ruling 2026-12-10, Fable B1) remove-returns: --remove puts an open CPU session of THIS boot back before it removes the service"
stop; lfresh; lstart || exit 1
begin; cset 3 -28; lset '"ppt_w":120'; bset '"boost":false'
[ "$(co_of 3)" = -28 ] && [ "$(pmv ppt)" = 120 ] && is_boost 0 && ok "the session holds core 3 CO -28, PPT 120 W, boost off" || bad "the session's values: $(co_of 3) / $(pmv ppt) / $(rd boost)"
stop   # a plain stop (SIGTERM): nothing is written, the record stays for the next start of the service in this boot
[ -e "$ST/cpu-co-session" ] && [ "$(co_of 3)" = -28 ] && [ "$(pmv ppt)" = 120 ] && is_boost 0 && ok "a plain stop (SIGTERM) writes nothing: the record and the values stay" || { bad "after the stop"; rec; }
rmrun() {   # rmrun NAME [ENV=VALUE...]: srs-burnerd --remove (the test build) on the made-up hardware; the settings files are put back afterwards
    local n=$1; shift
    cp "$CONF" "$TMP/conf.keep"; cp "$CPUC" "$TMP/cpuc.keep"; : >"$LOG"; : >"$TMP/systemctl.log"
    env SRS_BURNERD_TEST_EXT=d "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" timeout 120 "$BIN" --remove >"$TMP/rm-$n.out" 2>"$TMP/rm-$n.err"; RMRC=$?
    # (the systemctl stand-in is a shell script; in the test build it inherits the shim, and the shell's own look at /dev/tty is refused
    # by the shim - that one line is the stand-in's, never srs-burnerd's, and is left out of the log; stop() adds the rest to the whole log the
    # no-forbidden check reads)
    grep -v -x "$(printf '/dev/tty\t(open for writing)\tBLOCKED')" "$LOG" >"$LOG.f"; cat "$LOG.f" >|"$LOG"; rm -f "$LOG.f"
    cat "$TMP/rm-$n.err" >>"$TMP/all-daemon.log"
    mkdir -p "${CONF%/*}"; chmod 755 "${CONF%/*}"   # --remove removes the settings folder once it is empty
    cp "$TMP/conf.keep" "$CONF"; cp "$TMP/cpuc.keep" "$CPUC"; chmod 644 "$CONF" "$CPUC"
}
rmrun ok
[ "$RMRC" = 0 ] && ok "--remove: exit 0" || { bad "--remove: exit $RMRC"; cat "$TMP/rm-ok.out" "$TMP/rm-ok.err"; }
grep -q 'its start values (CO, limits, boost and highest clocks) were put back and read back before the service was removed' "$TMP/rm-ok.out" && ok "  ... it says the start values were put back" || { bad "  ... no such line"; cat "$TMP/rm-ok.out"; }
grep -q 'WARNING: a CPU session is open' "$TMP/rm-ok.err" && { bad "  ... it still warned \"restart the PC\""; cat "$TMP/rm-ok.err"; } || ok "  ... and no \"restart the PC\" warning"
[ "$(co_of 3)" = -10 ] && [ "$(pmv ppt)" = 88 ] && is_boost 1 && [ "$(allmax)" = "$S5053" ] && ok "  ... core 3 CO -10, PPT 88 W, boost on, highest clocks: every start value" || bad "  ... after --remove: $(co_of 3) / $(pmv ppt) / $(rd boost)"
order "  ... in the return's order: CO, then the limits, then the clocks" 0 'rsmu_cmd	0x06' 'set ppt 88' 'cpufreq/boost	1	ok'
no_rec && ok "  ... the record is gone" || { bad "  ... the record stayed"; rec; }
grep -qx 'fake-systemctl.sh stop -- srs-burnerd.service' "$TMP/systemctl.log" && ok "  ... after the service was stopped (systemctl stop)" || { bad "  ... systemctl calls"; cat "$TMP/systemctl.log"; }
grep -q '^<[0-9]>srs-burnerd:' "$TMP/rm-ok.err" && { bad "  ... the service's journal lines reached the removal's terminal"; cat "$TMP/rm-ok.err"; } || ok "  ... no raw journal lines (<5>srs-burnerd: ...) on the removal's terminal"
grep -q "^Putting an open CPU session's start values back (this can take up to a minute)\.\.\.$" "$TMP/rm-ok.out" && ok "  ... (review M-a) it says first that it puts the values back (a removal can wait here)" || { bad "  ... no first line"; cat "$TMP/rm-ok.out"; }
grep -qE 'CPU (limits|CO|boost) return' "$ST/cpu-remove.log" 2>/dev/null && ok "  ... (review M-b) the return's own lines went to the log (test build: cpu-remove.log; the release build: the system log)" || { bad "  ... the return's log lines"; head "$ST/cpu-remove.log" 2>/dev/null; }
echo "== remove-returns: systemctl stop fails - no return beside a service that may still run; the warning says why"
stop; lfresh; lstart || exit 1
begin; lset '"ppt_w":120'
stop
mkdir -p "$TMP/scfail"; : >"$TMP/scfail/fail"
rmrun scfail FAKE_SYSTEMCTL_DIR="$TMP/scfail"
[ -z "$(grep -E '	(set|ignored|busy) (ppt|tdc|edc|tctl) |rsmu_cmd	0x5[6-9]' "$LOG")" ] && ok "the stop failed: no limit written by --remove" || { bad "a write beside a service that was not stopped"; grep -E 'rsmu_cmd|set ' "$LOG" | head; }
grep -q 'the service could not be stopped, so SRS did not try' "$TMP/rm-scfail.err" && grep -q 'restart the PC' "$TMP/rm-scfail.err" && ok "  ... the warning says why (the service could not be stopped) and to restart the PC" || { bad "  ... the warning"; cat "$TMP/rm-scfail.err"; }
rm -rf "$TMP/scfail"
echo "== (review M-e) remove-returns: a srs-burnerd still answers on the socket (started by hand) - no return beside it; the warning says why"
stop; lfresh; lstart || exit 1
begin; lset '"ppt_w":120'
rmrun live
[ -z "$(grep -E '	(set|ignored|busy) ppt 88' "$LOG")" ] && [ "$(pmv ppt)" = 120 ] && ok "a live service on the socket: --remove wrote nothing (PPT still 120: the live service owns the session)" || { bad "--remove wrote beside a live service"; grep 'ppt' "$LOG" | head; }
grep -q 'still answers on .*so SRS did not try' "$TMP/rm-live.err" && ok "  ... and the warning names it" || { bad "  ... the warning"; cat "$TMP/rm-live.err"; }
cend; stop
echo "== remove-returns: no state folder (the service was never set up) - nothing about it on the terminal"
stop; lfresh
rmrun nostate SRS_BURNERD_STATE="$TMP/no-such-state"
[ "$RMRC" = 0 ] && ! grep -qi 'state folder\|CPU session' "$TMP/rm-nostate.err" && ok "no state folder: exit 0, nothing said about a state folder or a CPU session" || { bad "--remove without a state folder (exit $RMRC)"; cat "$TMP/rm-nostate.err"; }
echo "== remove-returns: a return that fails (the made-up SMU ignores the limit message) - the warning stays; bounded"
stop; lfresh; lstart || exit 1
begin; lset '"ppt_w":120'
stop
t0=$(date +%s)
rmrun fail FAKE_SYSFS_FAULT=smu-lim-ignore
t1=$(date +%s)
[ "$RMRC" = 0 ] && ok "--remove still removes the service: exit 0" || { bad "--remove: exit $RMRC"; cat "$TMP/rm-fail.err"; }
grep -q 'WARNING: a CPU session is open and putting its start values back did not succeed' "$TMP/rm-fail.err" && grep -q 'restart the PC to be sure the BIOS values are back' "$TMP/rm-fail.err" \
    && grep -q '(details: cpu-remove.log in the state folder)' "$TMP/rm-fail.err" \
    && ok "  ... the warning: the return did not succeed, restart the PC" || { bad "  ... the warning"; cat "$TMP/rm-fail.err"; }
grep -q 'were put back and read back' "$TMP/rm-fail.out" && bad "  ... it claimed the values were put back" || ok "  ... and it does not claim they were put back"
[ $((t1 - t0)) -le 75 ] && ok "  ... bounded: --remove ended after $((t1 - t0)) s (no new try after 30 s; a try under way ends)" || bad "  ... --remove took $((t1 - t0)) s"
[ "$(grep -c 'set ppt 88\|ignored ppt 88' "$LOG")" -ge 2 ] && ok "  ... the return was tried more than once" || { bad "  ... tries: $(grep -c 'ppt 88' "$LOG")"; grep 'ppt' "$LOG" | head; }
no_rec && ok "  ... the records go with the service (as before; the warning names the restart)" || { bad "  ... the record stayed"; rec; }
echo "== remove-returns: no session - --remove writes nothing to the CPU"
stop; lfresh; rm -f "$ST"/cpu-*
rmrun none
[ "$RMRC" = 0 ] && [ -z "$(grep -E 'rsmu_cmd|set (ppt|tdc|edc|tctl)|cpufreq/' "$LOG")" ] && ! grep -q 'CPU session' "$TMP/rm-none.out" "$TMP/rm-none.err" && ok "no CPU session: exit 0, no CPU write, nothing said about a CPU session" || { bad "--remove without a session"; cat "$TMP/rm-none.out" "$TMP/rm-none.err"; grep -E 'rsmu_cmd|cpufreq' "$LOG" | head; }
echo "== remove-returns: an earlier boot's record is only evidence - --remove writes nothing"
stop; lfresh; lstart || exit 1
begin; cset 3 -28
crash; newboot
rmrun prev
[ -z "$(grep -E '	(set|ignored|busy) |rsmu_cmd	0x06' "$LOG")" ] && ok "an earlier boot's record: no CPU write" || { bad "an earlier boot's record was written back"; grep -E 'rsmu_cmd|set ' "$LOG" | head; }

echo "== no-forbidden"
stop
if grep -E 'FORBIDDEN|BLOCKED|INTERLEAVED' "$TMP/all.log" >/dev/null 2>&1; then bad "the made-up log has a FORBIDDEN / BLOCKED / INTERLEAVED line:"; grep -E 'FORBIDDEN|BLOCKED|INTERLEAVED' "$TMP/all.log" | head
else ok "no FORBIDDEN, BLOCKED or INTERLEAVED line in the whole made-up log"; fi
grep -q 'cpufreq/boost' "$TMP/all.log" && grep -q 'energy_performance_preference' "$TMP/all.log" && grep -q 'scaling_max_freq' "$TMP/all.log" \
    && ok "... and the log holds boost, EPP and highest-clock writes (an empty log cannot pass)" || bad "the log lacks the cpufreq writes"
grep -qE 'runtime error|ERROR: AddressSanitizer' "$TMP/all-daemon.log" && { bad "a sanitizer report in the service's log"; grep -A5 'runtime error\|Sanitizer' "$TMP/all-daemon.log" | head -30; } || ok "no sanitizer report in the service's log"

[ $fail = 0 ] && echo "burnerd-cpu-write: ALL OK" || echo "burnerd-cpu-write: SOME FAILED"
exit $fail
