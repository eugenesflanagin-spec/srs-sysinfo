#!/usr/bin/env bash
# tests/cpu-tune-test.sh - cpu_tune.c (4.0 chain A Task 9), the window's and the command line's side of the CPU CO session, through a
# tiny harness (tests/cpu_tune_harness.c) against srs-burnerd's TEST build on the made-up ryzen_smu driver (tests/fake_sysfs.c), and against
# tests/fake-srs-burnerd.py (mode v16 = a 3.2 service that does not know the CPU session; cpu17 = a stand-in that plays one).
# Covered: the round trip, the older service, no service, test mode that sends nothing, the SMU tools (running and enabled at boot), the CPU
# agreement in SRSDEF.ini, and the answers Task 8's fix rounds added: not-reset / accept_current, record_damaged, saved:false, returned:false
# with last_return, cpu-session-returning, a heartbeat during a service stop.
#
#   tests/cpu-tune-test.sh HARNESS SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: the service is its TEST build on a made-up /sys and /proc in a scratch folder with FAKE-SYSFS.SO preloaded (it refuses any open of the
# REAL /sys/kernel/ryzen_smu_drv); scratch ROOT, HOME and XDG_RUNTIME_DIR; the lock files are made-up ones under the scratch root. Runs as the
# normal user; never the installed service, the real socket, the real SMU or the zensmu / ruv locks; never sudo or pkexec. Helper processes are
# ended by their own PID only. No load.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HARN=${1:-}; BIN=${2:-}; SHIM=${3:-}
[ -x "$HARN" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 HARNESS SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
HARN=$(abs "$HARN"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsct.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsct.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=; FPID=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; [ -n "$FPID" ] && kill "$FPID" 2>/dev/null; chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE LINE EXPR: a Python expression over d (the harness's LINE-th JSON line); the expressions are this test's own text
js() { python3 -I -c 'import json,sys
L = open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")
d = json.loads(L[int(sys.argv[2]) - 1])
sys.exit(0 if eval(sys.argv[3]) else 1)' "$1" "$2" "$3" 2>/dev/null; }
jsok() { js "$1" "$2" "$3" && ok "$4" || { bad "$4 ($3)"; head -c 2500 "$1"; echo; }; }

export HOME=$TMP/home; mkdir -p "$HOME"
export XDG_CONFIG_HOME=$TMP/config
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
machine() {
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system"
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
driver() {   # driver CODENAME [CO0 .. CO7]
    mkdir -p "$SMU"
    echo "$1" >"$SMU/codename"; shift
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    local i v
    for i in 0 1 2 3 4 5 6 7; do v=${1:--10}; [ $# -gt 0 ] && shift; printf '0x00%d00000 %d\n' "$i" "$v" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cos() {
    python3 -I -c 'import sys
v = {}
for l in open(sys.argv[1]):
    p = l.split()
    if len(p) >= 2 and p[0].startswith("0x00") and p[0].endswith("00000"):
        try: v[int(p[0][4])] = int(p[1])
        except ValueError: pass
print(" ".join(str(v.get(i)) for i in range(8)))' "$SMU/fake_co"; }

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"; mkdir -p "$ST"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
V=$("$BIN" --cpu-agreement-version)
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"; chmod 644 "$CPUC"
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
crash() { [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
start() {
    stop; : >"$LOG"
    env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
BOOTN=0
newboot() { BOOTN=$((BOOTN + 1)); printf '0123abcd-4567-89ab-cdef-%012d\n' "$BOOTN" >"$R/proc/sys/kernel/random/boot_id"; }
nset() { grep -c 'rsmu_cmd	0x06' "$LOG"; }
ncmd() { grep -c 'rsmu_cmd	' "$LOG"; }
# h FILE: the harness reads its commands on stdin, one JSON line per command into FILE
h() { local f=$1; shift; printf '%s\n' "$@" | "$HARN" >"$f" 2>"$f.err"; }

# ---- an interactive harness: its commands go in through a FIFO, one JSON line comes back per command (the session lives between them)
HPID=
hstart() {   # hstart [VAR=VALUE ...]
    hend
    rm -f "$TMP/hin" "$TMP/hout"; mkfifo "$TMP/hin" "$TMP/hout"
    exec 8<>"$TMP/hout" 9<>"$TMP/hin"
    env "$@" "$HARN" <"$TMP/hin" >"$TMP/hout" 2>"$TMP/herr" 8>&- 9>&- &
    HPID=$!
}
hcmd() {   # hcmd COMMAND   -> $TMP/r.json
    printf '%s\n' "$1" >&9
    IFS= read -r -t 90 -u 8 REPLY || REPLY='{"cmd":"timeout"}'
    printf '%s\n' "$REPLY" >"$TMP/r.json"
}
hend() {
    exec 9>&- 2>/dev/null; exec 8>&- 2>/dev/null
    [ -n "$HPID" ] && { wait "$HPID" 2>/dev/null; HPID=; }
}
r() { jsok "$TMP/r.json" 1 "$1" "$2"; }
# a fake service (the 3.2 one that knows no CPU session, or the stand-in that plays one)
FSOCK=$TMP/run/fake.sock; FLOG=$TMP/fake.log
fstart() {   # fstart MODE
    fstop; : >"$FLOG"; rm -f "$FLOG.hb"
    FAKE_ROOT=$TMP/fakeroot python3 -I "$HERE/fake-srs-burnerd.py" "$FSOCK" "$FLOG" "$1" >"$TMP/fake.out" 2>&1 8>&- 9>&- &
    FPID=$!
    for i in $(seq 1 100); do [ -S "$FSOCK" ] && return 0; sleep 0.05; done
    bad "the fake service did not start"
}
fstop() { [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; FPID=; rm -f "$FSOCK"; }
ALL10="-10 -10 -10 -10 -10 -10 -10 -10"
OLDWORDS="the SRS GPU service running is an older one that cannot change CO; it is replaced at its next start"
# polled waits (a deadline of about 20 s each, never a fixed sleep): the service's retry succeeds / the watchdog's return has failed
hwait_check() { local i; for i in $(seq 1 40); do hcmd check; js "$TMP/r.json" 1 'd["rc"] == 0' && return 0; sleep 0.5; done; return 1; }
hwait_returning() { local i; for i in $(seq 1 40); do hcmd status; js "$TMP/r.json" 1 'd["sess_returning"] == 1 and d["last_have"] == 1' && return 0; sleep 0.5; done; return 1; }
holdlock() {   # holdlock FILE SECONDS: another program holds FILE's flock (its PID in LPID)
    rm -f "$TMP/held"
    python3 -I -c 'import fcntl,sys,time
f = open(sys.argv[1]); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[3], "w").write("held"); time.sleep(float(sys.argv[2]))' "$1" "$2" "$TMP/held" 8>&- 9>&- &
    LPID=$!
    for i in $(seq 1 100); do [ -f "$TMP/held" ] && return 0; sleep 0.02; done
    bad "the lock holder did not start"
}

machine; driver 20
start || exit 1

echo "== begin-set-end"
hstart
hcmd status
r 'd["rc"] == 0 and d["state"] == 5 and d["have_tune"] == 1 and d["proto_minor"] >= 7 and d["write_ok"] == 1 and d["agreement"] == '"$V"' and d["floor"] == -30 and d["floor_source"] == "default" and d["sess_open"] == 0 and d["last_have"] == 0 and d["prev"] == 0' "status: running, 1.7, cpu-co-tune-v1, writes ok, agreement, floor -30, no session, no last return, no earlier boot"
hcmd begin
r 'd["rc"] == 0 and d["open"] == 1 and len(d["pub"]) == 16 and d["floor"] == -30 and d["cap"] == 0 and d["n"] == 8 and d["start"] == [[i, -10] for i in range(8)] and d["tools"] == "" and d["ask"] == 0' "begin: open, id of 16 hex, floor -30, cap 0, eight cores at -10, no tools, nothing to ask"
PUB1=$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["pub"])')
hcmd status
r 'd["sess_open"] == 1 and d["sess_mine"] == 1 and d["sess_returning"] == 0 and d["sess_id"] == "'"$PUB1"'"' "status with the session open: it is mine, not returning, the same id"
hcmd "set 3 -28"
r 'd["rc"] == 0 and d["rb_state"] == 1 and d["rb"] == [[i, -28 if i == 3 else -10] for i in range(8)] and d["unconfirmed"] == 0' "set core 3 to -28: ok, the read-back lists every core"
[ "$(cos)" = "-10 -10 -10 -28 -10 -10 -10 -10" ] && ok "(the made-up SMU really has core 3 at -28)" || bad "the made-up SMU: $(cos)"
hcmd hb
r 'd["rc"] == 0 and d["open"] == 1 and d["hb_fail"] == 0' "heartbeat: the session lives"
hcmd "set 0 0"
r 'd["rc"] == 0 and d["unconfirmed"] == 1' "core 0 set to 0: ok, but 'not confirmed' is carried (an echo reads 0 too), never shown as confirmed"
hcmd "set 3 -40"
r 'd["rc"] == 1 and d["code"] == "outside-limits" and d["ask"] == 0 and d["open"] == 1' "a value below the floor: refused outside-limits (a safety net, nothing to ask), the session stays open"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1 and d["open"] == 0 and d["unsaved"] == 0 and d["unconfirmed"] in (0, 1)' "end: the start values are back, saved"
[ "$(cos)" = "$ALL10" ] && ok "(the made-up SMU: every core is back at -10)" || bad "after end: $(cos)"
hcmd status
r 'd["sess_open"] == 0 and d["last_have"] == 1 and d["last_ok"] == 1 and d["last_id"] == "'"$PUB1"'" and d["last_unsaved"] == 0' "status afterwards: no session, last_return ok for the same id"
hend
[ ! -s "$TMP/herr" ] && ok "(nothing on standard error)" || { bad "standard error"; cat "$TMP/herr"; }

echo "== SMU programs: warn, then the user decides"
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
: >"$LOG"; hstart
hcmd tools
r 'd["rc"] == 1 and d["running"] == "ZenTune" and d["boot"] == ""' "tools: ZenTune running"
hcmd begin
r 'd["rc"] == 1 and d["code"] == "smu-tool-running" and "ZenTune" in d["msg"] and d["ask"] == 1 and d["open"] == 0' "begin: refused smu-tool-running, ZenTune named, ask = SMU tool (Continue / Cancel), not open"
[ "$(ncmd)" = 0 ] && ok "... nothing reached the SMU" || bad "the SMU was asked"
hcmd "begin ignore"
r 'd["rc"] == 0 and d["open"] == 1 and d["tools"] == "ZenTune" and d["ask"] == 0 and d["code"] == ""' "begin again with ignore (Continue): open, tools ZenTune, the refusal cleared"
rm -rf "$R/proc/4242"
mkdir -p "$R/proc/4343"; printf 'ryzenadj\0--stapm-limit=1\0' >"$R/proc/4343/cmdline"
hcmd "set 2 -12"
r 'd["rc"] == 1 and d["code"] == "smu-tool-new" and "RyzenAdj" in d["msg"] and d["ask"] == 1 and d["open"] == 1' "a new program appears during the session: the set is refused smu-tool-new, asks, the session stays open"
hcmd "set 2 -12 ignore"
r 'd["rc"] == 0 and d["rb"][2] == [2, -12]' "the same set after Continue: ok"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end"
rm -rf "$R/proc/4343"; hend

echo "== not-reset: a restart that did not reset the CPU (kexec): ask, then continue with the current values"
hstart; hcmd begin; hcmd "set 3 -28"; hend
stop; newboot; start || exit 1   # SIGTERM: the record stays; the made-up SMU keeps core 3 at -28
[ "$(cos)" = "-10 -10 -10 -28 -10 -10 -10 -10" ] && ok "(the made-up SMU still has core 3 at -28)" || bad "the made-up SMU: $(cos)"
hstart
hcmd status
r 'd["prev"] == 1 and d["prev_core"] == 3 and d["prev_co"] == -28 and d["prev_phase"] == "applied" and len(d["prev_id"]) == 16 and d["prev_n"] == 8 and d["prev_start"][3] == [3, -10] and d["prev_cur"][3] == [3, -28]' "status: the earlier boot's record is there (core 3 at -28, phase applied, the start and the last values)"
: >"$LOG"
hcmd begin
r 'd["rc"] == 1 and d["code"] == "cpu-co-not-reset" and d["ask"] == 2 and d["not_reset"] == [[3, -28]] and d["record_damaged"] == 0 and d["open"] == 0 and "Continue" in d["msg"]' "begin: NOT silently refused - code cpu-co-not-reset, ask = keep the current values, core 3 at -28 named, the service's words with Continue"
[ "$(nset)" = 0 ] && ok "... nothing written" || bad "a write was sent"
hcmd begin
r 'd["rc"] == 1 and d["ask"] == 2' "begin again without the user's answer: still the question, never a silent success"
hcmd "begin accept"
r 'd["rc"] == 0 and d["open"] == 1 and d["start"][3] == [3, -28] and d["ask"] == 0 and d["not_reset"] == []' "Continue (accept_current): open with the current values as the start values (core 3 -28)"
hcmd "set 3 -20"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end"
[ "$(cos)" = "-10 -10 -10 -28 -10 -10 -10 -10" ] && ok "... core 3 is back at ITS start value -28 (what the user chose to keep)" || bad "after end: $(cos)"
hcmd status
r 'd["prev"] == 0' "the accepted begin cleared the earlier boot's record"
hend

echo "== a damaged earlier record: the same question, record_damaged"
stop; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; driver 20; newboot
printf 'this is not a record\n' >"$ST/cpu-co-prev"; chmod 600 "$ST/cpu-co-prev"
start || exit 1
hstart
hcmd begin
r 'd["rc"] == 1 and d["code"] == "cpu-co-not-reset" and d["ask"] == 2 and d["not_reset"] == [] and d["record_damaged"] == 1 and "damaged" in d["msg"]' "begin: record_damaged, ask = keep the current values, the service's words about the damaged record"
hcmd "begin accept"
r 'd["rc"] == 0 and d["open"] == 1 and d["record_damaged"] == 0' "Continue: open"
hcmd end; hend
[ ! -e "$ST/cpu-co-bad" ] && ok "... the damaged record is cleared" || bad "cpu-co-bad is still there"

echo "== saved: false (the state folder could not be written) is shown, not hidden"
stop; driver 20; start SRS_BURNERD_TEST_CPU_REC_FAIL_AFTER=6 || exit 1
hstart; hcmd begin; hcmd "set 3 -28"; hcmd "set 4 -28"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1 and d["unsaved"] == 1 and "state not saved" in d["saved_why"]' "end: the start values are back, and it says the state was not saved (the window shows this orange)"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "R-A: $(cos)"
hcmd status
r 'd["last_have"] == 1 and d["last_ok"] == 1 and d["last_unsaved"] == 1 and "state not saved" in d["last_saved_why"]' "status last_return: saved false, with the words"
hend

echo "== returned: false is checked against last_return before 'restart the PC'; cpu-session-returning"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start SRS_BURNERD_TEST_CPU_RETRY_MS=1000 || exit 1
F=$R/run/lock/zensmu.lock; : >"$F"; chmod 644 "$F"
hstart; hcmd begin; hcmd "set 3 -28"
holdlock "$F" 6
hcmd end
r 'd["rc"] == 1 and d["returned"] == 0 and d["open"] == 0 and "ZenSMU" in d["msg"] and "restart the pc" not in d["msg"].lower() and "again" in d["msg"]' "end under ZenSMU's lock: returned false; the words name ZenSMU AND say the service keeps trying (while the service is still working SRS never says 'restart the PC')"
[ "$(cos)" = "-10 -10 -10 -28 -10 -10 -10 -10" ] && ok "... nothing written while the lock was held" || bad "written under the lock: $(cos)"
hcmd status
r 'd["last_have"] == 1 and d["last_ok"] == 0 and d["sess_open"] == 1 and d["sess_returning"] == 1' "status: last_return not ok, the session is still returning"
hwait_check
r 'd["rc"] == 0 and d["returned"] == 1' "after the lock let go: ctune_return_check reads last_return for the same id: the start values are back"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "after the retry: $(cos)"
wait "$LPID" 2>/dev/null
hend
echo "-- the watchdog's return (no heartbeat), then requests meet cpu-session-returning"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start SRS_BURNERD_TEST_CPU_RETRY_MS=1000 SRS_BURNERD_TEST_HEARTBEAT_MS=1000 || exit 1
hstart; hcmd begin; hcmd "set 3 -28"
holdlock "$F" 7
hwait_returning || bad "the watchdog's return did not fail within the deadline"
hcmd "set 3 -20"
r 'd["rc"] == 1 and d["code"] == "cpu-session-returning" and d["returning"] == 1 and d["open"] == 1' "set: cpu-session-returning, refused (nothing sent to the SMU), the session still held (open 1, returning 1: end it / poll ctune_return_check)"
hcmd hb
r 'd["rc"] == 10 and d["code"] == "cpu-session-returning" and d["returning"] == 1 and d["open"] == 0 and "still" in d["msg"]' "heartbeat: HB_OVER (10), open 0, returning 1, the words say the service is still putting the values back (checked against status, as a gone session is)"
hcmd end
r 'd["rc"] == 1 and d["returned"] == 0 and "ZenSMU" in d["msg"] and "still" in d["msg"]' "end on that session (open 0, returning): not yet, the service is still putting them back, ZenSMU named"
hwait_check
r 'd["rc"] == 0 and d["returned"] == 1 and d["open"] == 0' "later: last_return ok for the same id: returned"
wait "$LPID" 2>/dev/null; hend

echo "== heartbeat while the service stops: busy or a dropped connection is retried, the session survives"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start || exit 1
hstart; hcmd begin; hcmd "set 3 -28"
stop   # SIGTERM: the record stays; the socket goes
hcmd hb
r 'd["rc"] == 11 and d["open"] == 1 and d["hb_fail"] == 1' "service stopped: the heartbeat gets no answer - HB_RETRY (11), the session is NOT lost, hb_fail 1"
start || exit 1   # the same boot: the record brings the session back
hcmd hb
r 'd["rc"] == 0 and d["open"] == 1 and d["hb_fail"] == 0' "the service is back (same boot): the next heartbeat lives again, the failure count is reset"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "after end: $(cos)"
hend
fstart cpu17
hstart "SRS_BURNERD_SOCKET=$FSOCK" "SRS_TEST_CO_GIVEUP_MS=1500"
hcmd begin
r 'd["rc"] == 0 and d["open"] == 1' "(the stand-in service: begin)"
printf 'busy' >"$FLOG.hb"
hcmd hb
r 'd["rc"] == 11 and d["open"] == 1 and d["code"] == "busy"' "a busy heartbeat answer: HB_RETRY, still open"
printf 'something-new' >"$FLOG.hb"
hcmd hb
r 'd["rc"] == 11 and d["open"] == 1' "a refusal this client does not know: also retry (fail closed: it is not read as 'all well' and not as 'lost')"
sleep 1.6
hcmd hb
r 'd["rc"] == 10 and d["open"] == 0 and d["code"] == "lost" and "20 s" in d["msg"] and "stopped" in d["msg"]' "no usable answer for longer than the service waits: HB_OVER (10), open 0, the words do not claim the return happened (a stopped service does it when it starts again)"
rm -f "$FLOG.hb"; hend; fstop

echo "== old-service: a 3.2 service answers 'unknown method'"
fstart v16
hstart "SRS_BURNERD_SOCKET=$FSOCK"
hcmd status
r 'd["rc"] != 0 and d["state"] == 4 and d["have_tune"] == 0 and d["proto_minor"] == 6 and d["msg"] == "'"$OLDWORDS"'"' "status: older service (GSD_OLD), no cpu-co-tune-v1, the older-service sentence"
hcmd begin
r 'd["rc"] == 1 and d["code"] == "old-service" and d["msg"] == "'"$OLDWORDS"'" and d["open"] == 0 and d["ask"] == 0' "begin: refused, code old-service, the sentence 'the SRS GPU service running is an older one that cannot change CO; it is replaced at its next start'"
grep -q cpu_co_session_begin "$FLOG" && ok "(the begin was sent and answered by the 3.2 service)" || bad "begin not sent"
python3 -I "$HERE/burnerd-client.py" ask "$FSOCK" '{"method":"cpu_co_read"}' >"$TMP/rd.json" 2>/dev/null
python3 -I -c 'import json,sys; d = json.loads(open(sys.argv[1]).read().split("\n")[0]); sys.exit(0 if d["ok"] is True and d["result"]["state"] == "no-driver" else 1)' "$TMP/rd.json" \
    && ok "(the 3.2 stand-in still answers cpu_co_read, as the real 3.2 service does)" || { bad "the v16 fake's cpu_co_read"; cat "$TMP/rd.json"; }
hend; fstop

echo "== no-service"
hstart "SRS_BURNERD_SOCKET=$TMP/run/nobody.sock"
hcmd begin
r 'd["rc"] == 2 and d["code"] == "no-service" and "not set up or not running" in d["msg"] and d["open"] == 0' "begin: nothing to talk to: rc 2, 'not set up or not running'"
hcmd status
r 'd["rc"] != 0 and d["state"] == 0 and "not set up or not running" in d["msg"]' "status: absent, same words"
hcmd "set 3 -10"
r 'd["rc"] == 2' "set without a session: not sent"
hend

echo "== test-mode-safe: a test names its own socket and a made-up root, or nothing is sent"
fstart v16
# (the real socket is never named here: were the guard to fail, a case that names it would talk to the real service)
hstart "SRS_BURNERD_SOCKET="; hcmd begin; hcmd status; cp "$TMP/r.json" "$TMP/r2.json"; hcmd begin; hend
r 'd["rc"] == 2 and d["code"] == "test-mode"' "begin with SRS_TESTING=1 and no test socket: not sent"
jsok "$TMP/r2.json" 1 'd["state"] == 6 and d["rc"] != 0 and "test mode" in d["msg"]' "... status: unchecked, 'test mode' (nothing real was asked)"
# the fake socket exists but is not named: its log stays empty. Named without SRS_TESTING=1, or without the made-up root: also nothing
hstart "SRS_BURNERD_SOCKET="; hcmd begin; hend
hstart "SRS_TESTING=" "SRS_BURNERD_SOCKET=$FSOCK"; hcmd begin; hcmd status; hend
hstart "SRS_TEST_SYSFS_ROOT=" "SRS_BURNERD_SOCKET=$FSOCK"; hcmd begin; hcmd status; hend
[ ! -s "$FLOG" ] && ok "the fake service's log is empty: not one request reached it" || { bad "a request reached the fake service in a test mode that must send nothing"; cat "$FLOG"; }
hstart "SRS_TESTING=" "SRS_BURNERD_SOCKET=$FSOCK"; hcmd begin
r 'd["rc"] == 2' "... (SRS_BURNERD_SOCKET without SRS_TESTING=1 is a test sign too: not sent)"
hend
[ ! -s "$FLOG" ] && ok "... and the log is still empty" || bad "the log has requests"
fstop

echo "== a service that answers nonsense, or refuses the user"
fstart garbage
hstart "SRS_BURNERD_SOCKET=$FSOCK"
hcmd begin
r 'd["rc"] == 4 and d["open"] == 0 and "20 s" in d["msg"]' "begin answered with a line that is not JSON: unknown (rc 4), the words say the service gives an unseen session up after 20 s"
hcmd status
r 'd["rc"] != 0 and d["state"] == 3' "status: bad answer, not 'running'"
hend; fstop
fstart denied
hstart "SRS_BURNERD_SOCKET=$FSOCK"
hcmd status
r 'd["rc"] != 0 and d["state"] == 2 and "not allowed" in d["msg"]' "a service that does not serve this user: denied"
hcmd begin
r 'd["rc"] == 1 and d["code"] == "not-allowed"' "begin: refused not-allowed (the service's code)"
hend; fstop

echo "== tools-boot: the boot-time SMU appliers, read-only"
W=$R/etc/systemd/system/multi-user.target.wants
mkdir -p "$W" "$R/etc/systemd/system/timers.target.wants"
ln -s /usr/lib/systemd/system/zensmu-apply.service "$W/zensmu-apply.service"
ln -s /usr/lib/systemd/system/other.service "$W/other.service"
printf 'x\n' >"$W/zentune-notalink.conf"
ln -s /nowhere "$R/etc/systemd/system/timers.target.wants/ryzenadj-boot.timer"
touch -d '2020-01-01' "$W" "$R/etc/systemd/system/timers.target.wants" "$R/etc/systemd/system"
b0=$(find "$R/etc" -printf '%p %T@ %y\n' | sort | md5sum)
hstart; hcmd tools; hend
jsok "$TMP/r.json" 1 'd["rc"] == 1 and d["running"] == "" and d["boot"] == "ryzenadj-boot.timer, zensmu-apply.service"' "tools: the links zensmu-apply.service and ryzenadj-boot.timer are found; other.service and a plain file named zentune... are not"
b1=$(find "$R/etc" -printf '%p %T@ %y\n' | sort | md5sum)
[ "$b0" = "$b1" ] && ok "the scan only read: no file or folder under ROOT/etc changed (names, times)" || bad "the scan changed something under ROOT/etc"
rm -f "$W/zensmu-apply.service" "$R/etc/systemd/system/timers.target.wants/ryzenadj-boot.timer"
hstart; hcmd tools; hend
r 'd["rc"] == 0 and d["boot"] == "" and d["running"] == ""' "no applier left: nothing found"
hstart "SRS_TEST_SYSFS_ROOT="; hcmd tools; hend
r 'd["rc"] == -1 and "unknown" in d["boot"] and d["running"] == ""' "a test with no made-up root reads nothing real: UNKNOWN (-1, 'unknown - could not check'), never 'none found'"

echo "== tools: a folder that cannot be looked into is UNKNOWN, not 'none found'"
chmod 000 "$R/etc/systemd/system"
hstart; hcmd tools; hend
chmod 755 "$R/etc/systemd/system"
r 'd["rc"] == -1 and "unknown" in d["boot"] and "could not check" in d["boot"]' "the units folder is unreadable: -1, 'unknown - could not check' (orange), not 'none found'"
hstart; hcmd tools; hend
r 'd["rc"] == 0 and d["boot"] == ""' "readable again, nothing enabled: none found"

echo "== the socket guard as a function: same file, a link to it, a hard link, another file"
SG=$TMP/sg; mkdir -p "$SG"; : >"$SG/real"; ln -s "$SG/real" "$SG/sym"; ln "$SG/real" "$SG/hard"; : >"$SG/other"
hstart
hcmd "isreal $SG/real $SG/real"; r 'd["rc"] == 1' "the same path: the real one"
hcmd "isreal $SG/sym $SG/real"; r 'd["rc"] == 1' "a symbolic link to it: the real one"
hcmd "isreal $SG/hard $SG/real"; r 'd["rc"] == 1' "a hard link (same device and inode; realpath alone misses it): the real one"
hcmd "isreal $SG/other $SG/real"; r 'd["rc"] == 0' "another file: not the real one"
hcmd "isreal $SG/nothing $SG/real"; r 'd["rc"] == 0' "a path that is not there: not the real one"
hend

echo "== answers accumulate: SMU program, then not-reset, Continue each once; Cancel forgets them"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start || exit 1
hstart; hcmd begin; hcmd "set 3 -28"; hend
stop; newboot; start || exit 1   # a kexec: core 3 stays at -28
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
hstart
hcmd begin
r 'd["rc"] == 1 and d["ask"] == 1' "begin: the SMU program question first"
hcmd "begin ignore"
r 'd["rc"] == 1 and d["ask"] == 2 and d["not_reset"] == [[3, -28]]' "Continue: now the not-reset question"
hcmd begin
r 'd["rc"] == 1 and d["ask"] == 2 and d["not_reset"] == [[3, -28]]' "begin without any answer after the tool Continue: it asks about the not-reset CPU, and never accepts the values on its own"
mkdir -p "$R/proc/4343"; printf 'ryzenadj\0--stapm-limit=1\0' >"$R/proc/4343/cmdline"
hcmd "begin accept"
r 'd["rc"] == 1 and d["ask"] == 1 and "RyzenAdj" in d["msg"]' "a new program (RyzenAdj) appeared after the Continue on ZenTune: the SMU program question is asked again (the not-reset answer is not applied either)"
rm -rf "$R/proc/4343"
hcmd "begin ignore"
r 'd["rc"] == 1 and d["ask"] == 2' "Continue on ZenTune again: back to the not-reset question"
hcmd cancel
hcmd begin
r 'd["rc"] == 1 and d["ask"] == 1' "Cancel forgot the first Continue: the SMU program question is asked again"
hcmd "begin ignore"
r 'd["rc"] == 1 and d["ask"] == 2' "Continue again: the not-reset question"
hcmd "begin accept"
r 'd["rc"] == 0 and d["open"] == 1 and d["tools"] == "ZenTune" and d["start"][3] == [3, -28]' "Continue on the not-reset question with only that answer given: the Continue on ZenTune (same program) is reused, the session begins (no loop between the two questions)"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end"
hcmd begin
r 'd["rc"] == 1 and d["ask"] == 1' "a later begin asks the SMU program question again (a success cleared the answers)"
hend; rm -rf "$R/proc/4242"

echo "== round 2 (owner ruling 2026-12-07): status last_return core0_unconfirmed - Core 0 moved by the session, started at 0, ambiguous return"
stop; driver 20 0; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start || exit 1
hstart; hcmd begin; hcmd "set 3 -12"; hcmd end; hcmd status
r 'd["last_have"] == 1 and d["last_ok"] == 1 and d["last_core0_unconf"] == 0' "Core 0 (start 0) never moved: last_return core0_unconfirmed false"
hcmd begin; hcmd "set 0 -4"; hcmd end; hcmd status
r 'd["last_have"] == 1 and d["last_ok"] == 1 and d["last_unconfirmed"] == 1 and d["last_core0_unconf"] == 1' "Core 0 (start 0) set to -4, put back to 0: last_return core0_unconfirmed true (ok stays true: the service's own word is the note)"
hend
stop; driver 20 0; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start FAKE_SYSFS_FAULT=smu-set-ignore-once || exit 1
hstart; hcmd begin; hcmd "set 0 -4"
r 'd["rc"] == 3' "a Core 0 set the made-up SMU ignores (no answer to trust): a safety stop"
hcmd status
r 'd["last_have"] == 1 and d["last_core0_unconf"] == 1' "... it was attempted, so the service may have written it: core0_unconfirmed true"
hend
stop; driver 20 -10; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start || exit 1
hstart; hcmd begin; hcmd "set 0 -4"; hcmd end; hcmd status
r 'd["last_have"] == 1 and d["last_core0_unconf"] == 0' "Core 0 started at -10 and was moved: the return reads -10, unambiguous: false"
hend

echo "== I-1: the Continue covers only the programs the user was shown (answered for ZenTune, RyzenAdj started before the begin)"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start || exit 1
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
mkdir -p "$R/proc/4343"; printf 'ryzenadj\0--stapm-limit=1\0' >"$R/proc/4343/cmdline"
hstart
hcmd "begin answered=ZenTune"
r 'd["rc"] == 1 and d["ask"] == 1 and d["open"] == 0 and "RyzenAdj" in d["msg"] and d["code"] == "smu-tool-running"' "answered for ZenTune only, RyzenAdj also running: no session is kept, the SMU program question is asked again and names RyzenAdj"
[ "$(nset)" = 0 ] && ok "... no CO was written" || bad "a CO was written"
hcmd status
r 'd["sess_open"] == 0' "... the service holds no session (it was ended at once)"
hcmd "begin answered=ZenTune"
r 'd["rc"] == 1 and d["ask"] == 1 and d["ask_tools"] != "" and "RyzenAdj" in d["ask_tools"] and "ZenTune" in d["ask_tools"]' "... the refusal names every program the question is about (what a Continue answers)"
hend
hstart SRS_TEST_CO_NO_PRECHECK=1
hcmd "begin answered=ZenTune"
r 'd["rc"] == 1 and d["ask"] == 1 and d["open"] == 0 and d["code"] == "smu-tool-running" and "RyzenAdj" in d["msg"] and "started after you chose" in d["msg"]' "(no rescan before the send: the service begins with both) the session that began is ended at once and the question is asked again, naming RyzenAdj"
[ "$(nset)" = 0 ] && ok "... no CO was written" || bad "a CO was written"
hcmd status
r 'd["sess_open"] == 0 and d["last_have"] == 1 and d["last_ok"] == 1' "... the service holds no session and says its start values are back"
hend
hstart
hcmd "begin answered=ZenTune,RyzenAdj"
r 'd["rc"] == 0 and d["open"] == 1 and sorted(d["tools"].split(", ")) == ["RyzenAdj", "ZenTune"]' "answered for both: the session begins, both named"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end"
hcmd "covered ZenTune,RyzenAdj ZenTune"; r 'd["rc"] == 0' "covered: a list with a program not answered is not covered"
hcmd "covered ZenTune ZenTune,RyzenAdj"; r 'd["rc"] == 1' "covered: the answered list may be longer"
hcmd "covered Zen ZenTune"; r 'd["rc"] == 0' "covered: a part of a name is not the name"
hcmd "covered unknown-program unknown-program"; r 'd["rc"] == 0' "covered: a name starting with unknown is never covered, even if named"
hcmd "covered ZenTune,unknown-x ZenTune,unknown-x"; r 'd["rc"] == 0' "covered: one unknown name in the list makes it not covered"
hend; rm -rf "$R/proc/4242" "$R/proc/4343"

echo "== the Continue on SMU programs expires (the window counted from the answer; a test shortens it to 1.5 s)"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; newboot; start || exit 1
hstart; hcmd begin; hcmd "set 3 -28"; hend
stop; newboot; start || exit 1
mkdir -p "$R/proc/4242"; printf 'python3\0/opt/zentune/src/Assets/daemon/daemon.py\0' >"$R/proc/4242/cmdline"
hstart "SRS_TEST_CO_CARRY_MS=1500"
hcmd begin
hcmd "begin ignore"
r 'd["rc"] == 1 and d["ask"] == 2' "Continue on ZenTune: the not-reset question"
sleep 1.7
hcmd "begin accept"
r 'd["rc"] == 1 and d["ask"] == 1' "after the window the answer is gone: the SMU program question is asked again"
hend; rm -rf "$R/proc/4242"

echo "== a safety stop: read-back does not match (a made-up SMU that puts the value on another core once)"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start FAKE_SYSFS_FAULT=smu-set-wrong-core-once || exit 1
hstart; hcmd begin; hcmd "set 3 -28"
r 'd["rc"] == 3 and d["open"] == 0 and d["code"] == "readback-mismatch" and len(d["differs"]) >= 1 and "does not match" in d["msg"]' "set: CTUNE_STOPPED (3), the session is over, differs lists the cores, the service's words kept"
STOPRET=$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["returned"])')
hcmd check
CHK=$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["rc"])')
[ "$STOPRET" = "$( [ "$CHK" = 0 ] && echo 1 || echo 0)" ] && ok "the stop's 'returned' agrees with last_return for this id (returned $STOPRET, check rc $CHK)" || bad "returned $STOPRET but check rc $CHK"
[ "$STOPRET" = 1 ] && [ "$(cos)" = "$ALL10" ] && ok "... and the made-up SMU is back at -10 on every core" || { [ "$STOPRET" = 1 ] && bad "returned but the SMU reads $(cos)"; }
r 'd["rc"] == 0 and d["returned"] == 1 and "does not match" in d["msg"] and "back" in d["msg"]' "the stop's reason is kept, with the confirmation added"
hend

echo "== a safety stop whose return fails: the client does not say 'done'"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start FAKE_SYSFS_FAULT=smu-echo-after-34 || exit 1
hstart; hcmd begin; hcmd "set 3 -28"; hcmd "set 5 -26"
r 'd["rc"] == 3 and d["open"] == 0 and d["returned"] == 0 and "restart the pc" not in d["msg"].lower() and "still" in d["msg"]' "set: CTUNE_STOPPED, returned 0, the service is still putting them back (status), and the words say restart if it does not succeed"
hcmd check
r 'd["rc"] == 1 and d["returned"] == 0 and d["returning"] == 1' "ctune_return_check: not confirmed, the service is still returning"
hend

echo "== a session the watchdog ended: a set meets CTUNE_LOST, a heartbeat meets no-session; both read last_return"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start SRS_BURNERD_TEST_HEARTBEAT_MS=1000 || exit 1
hwait_gone() { local i; for i in $(seq 1 60); do hcmd status; js "$TMP/r.json" 1 'd["sess_open"] == 0 and d["last_ok"] == 1 and d["last_id"] == "'"$1"'"' && return 0; sleep 0.5; done; return 1; }
hstart; hcmd begin; PUBL=$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["pub"])'); hcmd "set 3 -28"
hwait_gone "$PUBL" || bad "the watchdog did not return the session"
hcmd "set 3 -20"
r 'd["rc"] == 5 and d["open"] == 0 and d["code"] == "no-session" and d["returned"] == 1' "set after the watchdog's return: CTUNE_LOST (5), open 0, returned 1 from last_return"
hcmd begin; PUBL=$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["pub"])'); hcmd "set 3 -28"
hwait_gone "$PUBL" || bad "the watchdog did not return the second session"
hcmd hb
r 'd["rc"] == 10 and d["open"] == 0 and d["code"] == "no-session" and d["returned"] == 1' "heartbeat after the watchdog's return: HB_OVER (10), open 0, returned 1 from last_return"
[ "$(cos)" = "$ALL10" ] && ok "... every core -10" || bad "after the watchdog: $(cos)"
hend

echo "== a held lock at a set: smu-tool-locked asks Retry (never Continue)"
stop; driver 20; rm -f "$ST/cpu-co-session" "$ST/cpu-co-prev" "$ST/cpu-co-bad"; start || exit 1
F=$R/run/lock/zensmu.lock; : >"$F"; chmod 644 "$F"
hstart; hcmd begin; holdlock "$F" 8; hcmd "set 3 -24"
r 'd["rc"] == 1 and d["code"] == "smu-tool-locked" and d["ask"] == 3 and d["open"] == 1' "set: refused smu-tool-locked, ask = CTUNE_ASK_RETRY (3), the session stays open"
kill "$LPID" 2>/dev/null; wait "$LPID" 2>/dev/null
hcmd end; hend

echo "== return check against the status: still open, returning, nobody knows it, an earlier boot's record"
fstart cpu17
hstart "SRS_BURNERD_SOCKET=$FSOCK"
hcmd begin
touch "$FLOG.oldlast"
hcmd check
r 'd["rc"] == 2 and d["open"] == 1 and d["returned"] == 0 and "still holds" in d["msg"] and "restart the pc" not in d["msg"].lower()' "status shows this session open (another session's last_return is older): CHECK_HELD (2), open 1, end it again - not 'restart the PC'"
printf 'returning' >"$FLOG.state"
hcmd check
r 'd["rc"] == 1 and d["returning"] == 1 and d["returned"] == 0 and "still putting" in d["msg"] and "restart the pc" not in d["msg"].lower()' "status shows it returning: not yet, the service is still putting the values back, poll again"
rm -f "$FLOG.state"; touch "$FLOG.gone"
hcmd check
r 'd["rc"] == 1 and d["returned"] == 0 and "unknown" in d["msg"] and "check the CO values" in d["msg"]' "no session and no last_return (the service restarted): unknown - check the CO values, never success"
printf '%s' "$(python3 -I -c 'import json; print(json.load(open("'"$TMP"'/r.json"))["pub"])')" >"$FLOG.prev"
hcmd check
r 'd["rc"] == 1 and d["returned"] == 0 and "earlier" in d["msg"]' "the service holds this session's record from an earlier start: it follows the service (the next begin checks the cores), never success"
rm -f "$FLOG.gone" "$FLOG.prev" "$FLOG.oldlast"
hcmd end; hend; fstop

echo "== a heartbeat that gave up keeps the session id: end still reaches it, begin does not wipe it"
fstart cpu17
hstart "SRS_BURNERD_SOCKET=$FSOCK" "SRS_TEST_CO_GIVEUP_MS=1500"
hcmd begin
printf 'something-new' >"$FLOG.hb"
sleep 1.6
hcmd hb
r 'd["rc"] == 10 and d["open"] == 0 and d["code"] == "lost"' "the heartbeat gave up (the stand-in still holds the session)"
hcmd begin
r 'd["rc"] == 1 and d["code"] == "session-held" and "end the previous session first" in d["msg"] and len(d["pub"]) == 16' "begin: refused 'end the previous session first' (the service still shows it open); the id is kept"
rm -f "$FLOG.hb"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1' "end reaches the orphan and puts it back"
hcmd begin
r 'd["rc"] == 0 and d["open"] == 1' "now a new begin goes through"
printf 'something-new' >"$FLOG.hb"
sleep 1.6
hcmd hb
r 'd["rc"] == 10 and d["open"] == 0' "(the heartbeat gives up again)"
rm -f "$FLOG.hb"
hcmd check
r 'd["rc"] == 2 and d["open"] == 1 and "still holds" in d["msg"]' "ctune_return_check on the given-up session: the service still holds it, so it is open again here (CHECK_HELD)"
hcmd end; hend; fstop

echo "== an earlier session that cannot be checked is never wiped by a begin"
fstart cpu17
hstart "SRS_BURNERD_SOCKET=$FSOCK" "SRS_TEST_CO_GIVEUP_MS=1500"
hcmd begin
printf 'something-new' >"$FLOG.hb"
sleep 1.6
hcmd hb
r 'd["rc"] == 10 and d["open"] == 0' "(the heartbeat gave up)"
fstop
hcmd begin
r 'd["rc"] == 1 and d["code"] == "session-held" and "could not check" in d["msg"] and len(d["pub"]) == 16 and d["open"] == 0' "begin with the service not answering: refused 'session-held (could not check the service)', the earlier session's id is kept, nothing begun over it"
fstart cpu17
hcmd end
r 'd["rc"] == 1 and d["returned"] == 0 and len(d["pub"]) == 16' "the id still reaches the (restarted) service: end is answered, never 'back' without the service saying so"
hend; fstop

echo "== agreement-ini"
rm -rf "$XDG_CONFIG_HOME"; mkdir -p "$XDG_CONFIG_HOME/srs"
INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini
printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-01-02\nOther = keep me\n' >"$INI"
hstart
hcmd agree-get
r 'd["rc"] == 0 and d["date"] == ""' "no CPU agreement yet: 0 (the GPU one does not count)"
hcmd agree-set
r 'd["rc"] == 0' "set: written"
hcmd agree-get
r 'd["rc"] == '"$(grep -o 'define CPU_AGREEMENT_VERSION [0-9]*' "$HERE/../cpu_agree.h" | grep -o '[0-9]*$')"' and len(d["date"]) == 10' "get: the version, with today's date"
grep -qx 'CPU Tuning Agreement='"$V"', '"$(date +%Y-%m-%d)" "$INI" && grep -qx 'GPU Tuning Agreement=1, 2026-01-02' "$INI" && grep -qx 'Other = keep me' "$INI" \
    && ok "SRSDEF.ini: the CPU line is there, the GPU line and every other line are untouched" || { bad "the ini"; cat "$INI"; }
hcmd agree-withdraw
hcmd agree-get
r 'd["rc"] == 0' "withdraw: back to none"
grep -qx 'GPU Tuning Agreement=1, 2026-01-02' "$INI" && ! grep -q 'CPU Tuning' "$INI" && ok "... the GPU agreement is still there" || { bad "ini after withdraw"; cat "$INI"; }
printf '[SRSDEF]\nCPU Tuning Agreement = 99, 2020-01-01\n' >"$INI"
hcmd agree-get
r 'd["rc"] == 0' "another (newer or older) text's version counts as not accepted"
printf '[SRSDEF]\nCPU Tuning Agreement = 1x, z\n' >"$INI"
hcmd agree-get
r 'd["rc"] == 0' "a line that is no version: not accepted"
hcmd "par 0"
r 'len(d["text"]) > 40' "the agreement's first paragraph is there"
hcmd "par 99"
r 'd["text"] == ""' "after the last paragraph: none"
hend

[ "$fail" = 0 ] && echo "cpu-tune-test: ALL OK" || echo "cpu-tune-test: FAILED"
srs_rt_check || fail=1
exit $fail
