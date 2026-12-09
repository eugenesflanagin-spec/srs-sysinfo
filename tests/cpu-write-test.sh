#!/usr/bin/env bash
# tests/cpu-write-test.sh - chain D (4.0 CPU writes) Task 8: the client's side of the CPU writes (cpu_tune.c's chain D functions) through
# tests/cpu_tune_harness.c built with -DCTUNE_D_HARNESS, against srs-burnerd's D TEST build (srs-burnerd-dtest) on the made-up cpufreq tree
# (tests/fake_hw_d.c) and the made-up SMU, and against tests/fake-srs-burnerd.py (mode cpu17 = a service older than 1.9).
# Covered: boost round trip, the begin answer's boost block (and its question cpu-boost-not-reset), the older service, program scans, drift
# (shown, never fought), the machine-check quiet gate (watch, kept log before open, unreadable = unknown), the live note, the live-session lock,
# the load gate (refuse / ask), real MHz, the agreement version in SRSDEF.ini, and test mode sending nothing.
#
#   tests/cpu-write-test.sh HARNESS SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ
#
# SAFETY: the service is its TEST build on a made-up /sys and /proc in a scratch folder with FAKE-SYSFS.SO preloaded; scratch ROOT, HOME,
# XDG_* and runtime folders; the real service, SMU, /sys and /dev/kmsg are never touched; no sudo, no pkexec; helpers are ended by their own PID.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HARN=${1:-}; BIN=${2:-}; SHIM=${3:-}; FCF=${4:-}
[ -x "$HARN" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] && [ -x "$FCF" ] || { echo "usage: $0 HARNESS SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
HARN=$(abs "$HARN"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM"); FCF=$(abs "$FCF")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srscw.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srscw.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=; FPID=; LPID=; BPID=
cleanup() { for p in $DPID $FPID $LPID $BPID; do kill "$p" 2>/dev/null; done; exec 9>&- 2>/dev/null; exec 8>&- 2>/dev/null; chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
js() { python3 -I -c 'import json,sys
L = open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")
d = json.loads(L[int(sys.argv[2]) - 1])
sys.exit(0 if eval(sys.argv[3]) else 1)' "$1" "$2" "$3" 2>/dev/null; }
jsok() { js "$1" "$2" "$3" && ok "$4" || { bad "$4 ($3)"; head -c 2500 "$1"; echo; }; }
export HOME=$TMP/home; mkdir -p "$HOME"
export XDG_CONFIG_HOME=$TMP/config XDG_STATE_HOME=$TMP/xstate
mkdir -p "$XDG_STATE_HOME/srs"; chmod 700 "$XDG_STATE_HOME/srs"
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; CF=$R/sys/devices/system/cpu/cpufreq
MODEL="AMD Ryzen 7 7800X3D 8-Core Processor"
machine() {
    rm -rf "$R"; mkdir -p "$R/proc/sys/kernel/random" "$R/run/lock" "$R/var/run" "$R/etc/systemd/system"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf '1000.00 900.00\n' >"$R/proc/uptime"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: %s\n\n' "$MODEL" >"$R/proc/cpuinfo"
    local i t cpu
    for i in 0 1 2 3 4 5 6 7; do for t in 0 1; do
        cpu=$((i + t * 8))
        mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
        echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
    done; done
}
driver() {
    mkdir -p "$SMU"; echo 20 >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    local i
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 -10\n' "$i" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
}
cpufreq() { "$FCF" "$R" governor=powersave epp=balance_performance "$@" || { bad "the made-up cpufreq tree could not be built"; exit 1; }; }
rd() { cat "$CF/$1" 2>/dev/null; }
allmax() { local p o=""; for p in $(seq 0 15); do o="$o $(rd policy$p/scaling_max_freq)"; done; echo $o; }
rep() { local i o=""; for i in $(seq 1 16); do o="$o $1"; done; echo $o; }
cos() { awk '$1 ~ /^0x00[0-7]00000$/ { printf "%s ", $2 }' "$SMU/fake_co"; }
SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u); V=$("$BIN" --cpu-agreement-version)
printf 'allowed_uids = %s\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"; chmod 644 "$CPUC"
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
start() {
    stop; : >"$LOG"
    env SRS_BURNERD_TEST_EXT=d "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
HPID=
hstart() {
    hend
    rm -f "$TMP/hin" "$TMP/hout"; mkfifo "$TMP/hin" "$TMP/hout"
    exec 8<>"$TMP/hout" 9<>"$TMP/hin"
    env "$@" "$HARN" <"$TMP/hin" >"$TMP/hout" 2>"$TMP/herr" 8>&- 9>&- &
    HPID=$!
}
hcmd() { printf '%s\n' "$1" >&9; IFS= read -r -t 90 -u 8 REPLY || REPLY='{"cmd":"timeout"}'; printf '%s\n' "$REPLY" >"$TMP/r.json"; }
hend() { exec 9>&- 2>/dev/null; exec 8>&- 2>/dev/null; [ -n "$HPID" ] && { wait "$HPID" 2>/dev/null; HPID=; }; }
r() { jsok "$TMP/r.json" 1 "$1" "$2"; }
h1() { printf '%s\n' "$@" | env "${H1ENV[@]}" "$HARN" 2>&1 | head -1 >"$TMP/r1.json"; }   # a one-shot second process
FSOCK=$TMP/run/fake.sock; FLOG=$TMP/fake.log
fstart() {
    [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; rm -f "$FSOCK"; : >"$FLOG"
    FAKE_ROOT=$TMP/fakeroot python3 -I "$HERE/fake-srs-burnerd.py" "$FSOCK" "$FLOG" "$1" >"$TMP/fake.out" 2>&1 8>&- 9>&- &
    FPID=$!
    for i in $(seq 1 100); do [ -S "$FSOCK" ] && return 0; sleep 0.05; done
    bad "the fake service did not start"
}
H1ENV=(SRS_BURNERD_SOCKET="$SOCK")

machine; driver; cpufreq
start || exit 1
S5053=$(rep 5053000); S4201=$(rep 4201000)

echo "== boost-roundtrip"
hstart
hcmd dbegin
r 'd["rc"] == 0 and d["open"] == 1 and d["boost_ok"] == 1 and d["boost_code"] == "" and d["boost_ask"] == 0 and d["ask"] == 0 and d["vstart_boost"] == 1 and d["vstart_epp"] == "balance_performance" and d["vstart_max"] == [5053]*8 and d["epp_locked"] == 0 and d["vcur_boost"] == -1 and all(x == -1 for x in d["vcur_max"]) and all(x == -999 for x in d["vcur_co"])' \
    "begin: the boost block is read (boost 1, EPP balance_performance, 8 highest clocks 5053); nothing is 'set' yet (cur = not known); no question"
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 0 and d["rb_boost"] == 0 and d["rb_max"] == [4201]*8 and d["vcur_boost"] == 0 and d["vcur_max"] == [-1]*8 and d["ask"] == 0 and d["open"] == 1' "boost off: ok, the whole state read back (every highest clock 4201), cur holds boost 0 only (the clocks SRS did not set stay not-set)"
[ "$(rd boost)" = 0 ] && [ "$(allmax)" = "$S4201" ] && ok "(the made-up kernel: boost 0, every policy 4201000)" || bad "kernel after boost off: $(rd boost) $(allmax)"
hcmd "bset -1 - 4000 1"
r 'd["rc"] == 0 and d["rb_max"][1] == 4000 and d["vcur_max"][1] == 4000 and d["vcur_max"][0] == -1' "Core 1's highest clock 4000 MHz: ok and kept"
[ "$(rd policy1/scaling_max_freq)" = 4000000 ] && [ "$(rd policy9/scaling_max_freq)" = 4000000 ] && ok "(both threads of Core 1 show 4000000)" || bad "core 1 clocks"
hcmd "bset -1 power -1 -1"
r 'd["rc"] == 0 and d["rb_epp"] == "power" and d["vcur_epp"] == "power"' "EPP power: ok and kept"
hcmd "bset -1 - 99999 0"
r 'd["rc"] == 1 and d["code"] == "bad-request" and d["open"] == 1' "a highest clock out of range: refused on the client, nothing sent, the session stays"
hcmd "bset 1 - 9000 2"
r 'd["rc"] == 1 and d["code"] == "outside-limits" and "Nothing was written" in d["msg"] and d["open"] == 1 and d["ask"] == 0' "a clock above the top: the service's outside-limits sentence, session stays, no question"
hcmd end
r 'd["rc"] == 0 and d["returned"] == 1 and d["open"] == 0' "end: returned"
[ "$(rd boost)" = 1 ] && [ "$(allmax)" = "$S5053" ] && [ "$(rd policy3/energy_performance_preference)" = balance_performance ] && ok "(everything is back: boost 1, 5053000, EPP balance_performance)" || bad "after end: $(rd boost) $(allmax)"
hcmd statusd
r 'd["rc"] == 0 and d["agreement_needed"] == '"$V"' and d["boost_write_ok"] == 1 and d["prev_kinds"] == "co,boost" and d["live_have"] == 0' "status (D's second request): agreement_needed, boost write ok, the last return's kinds co,boost, no live session"
hend

echo "== names-covered (Task 10 fix round 2: whole names, never a part; unknown is never covered)"
hstart
hcmd 'namescov tuned tuned;_power-profiles-daemon'
r 'd["rc"] == 1' "tuned is covered by an answered list that holds tuned"
hcmd 'namescov tuned-ppd tuned'
r 'd["rc"] == 0' "tuned-ppd is not covered by tuned (separate names)"
hcmd 'namescov tuned tuned-ppd'
r 'd["rc"] == 0' "tuned is not covered by tuned-ppd"
hcmd 'namescov unknown_-_could_not_check_(x) unknown_-_could_not_check_(x)'
r 'd["rc"] == 0' "an unknown scan answer is never covered, even by the same text"
hcmd 'namescov tuned;_unknown_-_could_not_check tuned'
r 'd["rc"] == 0' "a list with an unknown part is never covered"
hcmd 'namescov tuned;_tlp tuned;_tlp'
r 'd["rc"] == 1' "every name answered: covered"
hend

echo "== begin-take (the begin answer's boost block, on its own)"
hstart
hcmd 'taketest {"boost":null,"boost_why":"the_state_says_so","boost_code":"cpu-boost-not-reset"}'
r 'd["boost_ok"] == 0 and d["boost_ask"] == 1 and d["boost_code"] == "cpu-boost-not-reset" and d["boost_why"] == "the_state_says_so" and d["ask"] == 0' "cpu-boost-not-reset: boost_ask = 1 (its own field; s->ask stays 0), boost not ok"
hcmd 'taketest {"boost":null,"boost_why":"x","boost_code":"cpu-boost-not-reset-ish"}'
r 'd["boost_ok"] == 0 and d["boost_ask"] == 0 and d["boost_code"] == "unknown"' "an unknown word never asks"
hcmd 'taketest {"boost":null,"boost_why":"ro","boost_code":"boost-read-only"}'
r 'd["boost_ok"] == 0 and d["boost_ask"] == 0 and d["boost_code"] == "boost-read-only"' "boost-read-only: no ask"
hcmd 'taketest {"boost":null}'
r 'd["boost_ok"] == 0 and d["boost_ask"] == 0 and d["boost_code"] == "unknown" and d["boost_why"] != ""' "no code at all: unknown, with words"
hcmd 'taketest {"boost":{"boost":7,"cores":[]},"boost_code":null}'
r 'd["boost_ok"] == 0 and d["boost_ask"] == 0 and d["boost_code"] == "unreadable"' "a block that cannot be read: not ok, never a question"
hcmd 'taketest {"boost":{"boost":0,"epp":"power","epp_locked":true,"epp_why":"locked_here","cores":[{"core":0,"max_mhz":4201},{"core":1,"max_mhz":4201}]},"boost_code":null}'
r 'd["boost_ok"] == 1 and d["vstart_boost"] == 0 and d["vstart_epp"] == "power" and d["vstart_max"] == [4201, 4201] and d["epp_locked"] == 1 and d["boost_code"] == ""' "a good block with boost 0 (a real value) is ok, EPP locked is kept"
hend

echo "== old-service-d"
fstart cpu17
hstart SRS_BURNERD_SOCKET="$FSOCK"
hcmd dbegin
r 'd["rc"] == 0 and d["open"] == 1 and d["boost_ok"] == 0 and d["boost_ask"] == 0 and d["boost_code"] == "unknown"' "begin on the old service: open (CO), no boost part, no question"
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 1 and d["code"] == "old-service" and d["msg"] == "the SRS service running is an older one that cannot change these settings; it is replaced at its next start" and d["open"] == 1' "boost on the older service: refused, code old-service, the brief's words, session stays"
hcmd end
hend
kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=

echo "== programs"
mkdir -p "$R/proc/101" "$R/proc/102"
printf 'power-profiles-\n' >"$R/proc/101/comm"; printf '/usr/lib/power-profiles-daemon\0' >"$R/proc/101/cmdline"
printf 'coolercontrold\n' >"$R/proc/102/comm"; printf '/usr/bin/coolercontrold\0' >"$R/proc/102/cmdline"
hstart
hcmd programs
r 'd["rc"] == 1 and "power-profiles-daemon" in d["pstate"] and "coolercontrold" in d["cooler"]' "both are named: power-profiles-daemon (kernel power) and coolercontrold (CoolerControl)"
rm -rf "$R/proc/101" "$R/proc/102"
hcmd programs
r 'd["rc"] == 0 and d["pstate"] == "" and d["cooler"] == ""' "none running, none enabled: 0 and empty"
mkdir -p "$R/etc/systemd/system/multi-user.target.wants" "$R/etc/systemd/system/other.wants"
ln -s /usr/lib/systemd/system/tuned.service "$R/etc/systemd/system/multi-user.target.wants/tuned.service"
ln -s /usr/lib/systemd/system/ksmtuned.service "$R/etc/systemd/system/multi-user.target.wants/ksmtuned.service"
ln -s /usr/lib/systemd/system/coolercontrold.service "$R/etc/systemd/system/multi-user.target.wants/coolercontrold.service"
hcmd programs
r 'd["rc"] == 1 and d["pstate"] == "tuned (enabled at boot)" and d["cooler"] == "coolercontrold (enabled at boot)"' "enabled-at-boot links: 'tuned (enabled at boot)' (ksmtuned is not a kernel-power program), CoolerControl enabled"
chmod 000 "$R/etc/systemd/system/other.wants"; chmod 000 "$R/etc/systemd/system"
hcmd programs
chmod 755 "$R/etc/systemd/system"; chmod 755 "$R/etc/systemd/system/other.wants"
r 'd["rc"] == -1 and d["pstate"].startswith("unknown")' "the units folder cannot be read: -1 and 'unknown...', never 'none found'"
rm -rf "$R/etc/systemd/system/multi-user.target.wants"
hend

echo "== drift-shown"
start || exit 1
hstart
hcmd dbegin
hcmd "bset 0 - -1 -1"
hcmd "setco 3 -28"
r 'd["rc"] == 0 and d["vcur_co"][3] == -28' "a CO set is kept for the drift"
hcmd drift
r 'd["rc"] == 0 and d["text"] == ""' "nothing changed since SRS set it: 0, no text"
nw() { grep -c -E 'rsmu_cmd	0x06|cpufreq/' "$LOG"; }   # writes only (the CO read of the drift is a read through the service)
n0=$(nw)
echo 1 >"$CF/boost"
hcmd drift
r 'd["rc"] == 1 and "boost" in d["text"]' "boost set to 1 by hand: drift returns 1 and names boost"
[ "$(nw)" = "$n0" ] && ok "(the made-up log has no new write: drift only reads)" || bad "drift wrote"
echo 0 >"$CF/boost"
awk '{ if ($1 == "0x00300000") $2 = -5; print }' "$SMU/fake_co" >"$TMP/fc" && cat "$TMP/fc" >"$SMU/fake_co"
hcmd drift
r 'd["rc"] == 1 and "Core 3" in d["text"] and "CO" in d["text"]' "Core 3's CO changed by another program: named"
hcmd end
hend

echo "== live-note"
hstart
hcmd live
r 'd["note"] == ""' "no session: the note is empty"
hcmd dbegin
hcmd "bset 0 - -1 -1"
hcmd "setco 3 -28"
hcmd live
r 'd["note"] == "live CPU settings in effect: core 3 CO -28, boost off"' "CO core 3 -28 and boost off set: the note says so"
hcmd end
hcmd live
r 'd["note"] == ""' "after end: empty"
hend

echo "== quiet-gate (the watch; a made-up kernel log)"
KM=$TMP/kmsg; KK=$TMP/kmsg-kept
: >"$KM"; : >"$KK"
Q=(SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK" SRS_TEST_CPUTUNE_QUIET_MS=3000)
hstart "${Q[@]}"
hcmd qopen
r 'd["rc"] == 0' "open: the made-up log is watched"
hcmd qleft
r 'd["rc"] == 0' "no machine check: quiet (0)"
grep -v '^#' "$HERE/fixtures/mce-amd-zen4-decode.txt" | head -8 >>"$KM"
hcmd qleft
r '1 <= d["rc"] <= 3 and "machine-check" in d["why"]' "a machine-check line after open: seconds left in 1..3 (wait shortened for the test), with the words"
sleep 3.4
hcmd qleft
r 'd["rc"] == 0' "after the shortened wait: 0"
hcmd qclose
hcmd qleft
r 'd["rc"] == -1 and d["why"].startswith("unknown")' "a closed watch is never quiet: -1, unknown"
hend

echo "== quiet-before-open (M15: the kept log is read once at open)"
mkkept() {   # mkkept AGE-SECONDS: a machine check in the kept log, stamped AGE s before the made-up uptime (1000 s)
    python3 -I - "$1" "$HERE/fixtures/mce-amd-zen4-decode.txt" >"$KK" <<'PY'
import sys
age = float(sys.argv[1]); t = int((1000 - age) * 1e6)
lines = [l.rstrip("\n") for l in open(sys.argv[2]) if not l.startswith("#")][:8]
for i, l in enumerate(lines):
    print("6,%d,%d,-;%s" % (i + 1, t, l))
PY
}
mkkept 5; : >"$KM"
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK"
hcmd qopen
hcmd qleft
r '1 <= d["rc"] <= 10' "a machine check 5 s before the open: 1..10 s left right after open (the FIRST write is gated too)"
hend
mkkept 60
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK"
hcmd qopen
hcmd qleft
r 'd["rc"] == 0' "one 60 s before: 0"
hend
sed 's/^/x /;s/^x //' "$HERE/fixtures/mce-amd-zen4-decode.txt" | head -8 >"$KK"   # plain text: no time, its age cannot be computed
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK"
hcmd qopen
hcmd qleft
r '14 <= d["rc"] <= 15' "a kept line whose age cannot be computed waits the full 15 s"
hend

echo "== quiet-after-suspend (I-1: the kernel log's stamps are CLOCK_MONOTONIC, which does not count the time suspended; /proc/uptime does)"
mkkept_at() {   # mkkept_at STAMP-SECONDS: the fixture's machine check, every record stamped STAMP s on the log's clock
    python3 -I - "$1" "$HERE/fixtures/mce-amd-zen4-decode.txt" >"$KK" <<'PY'
import sys
t = int(float(sys.argv[1]) * 1e6)
lines = [l.rstrip("\n") for l in open(sys.argv[2]) if not l.startswith("#")][:8]
for i, l in enumerate(lines):
    print("6,%d,%d,-;%s" % (i + 1, t, l))
PY
}
printf '5000.00 4000.00\n' >"$R/proc/uptime"   # boottime: 4000 s of it were spent suspended; the monotonic clock says 1000 s
mkkept_at 998
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK" SRS_TEST_CPUTUNE_MONO_S=1000
hcmd qopen
hcmd qleft
r '10 <= d["rc"] <= 15' "a machine check 2 s before the open on the log's own clock, after 4000 s of suspend: still gated (the age is monotonic, not uptime)"
hend
printf '1000.00 900.00\n' >"$R/proc/uptime"

echo "== quiet-overrun (I-2: only a NEW overrun restarts the wait, and it says what it is)"
: >"$KM"
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_QUIET_MS=2000 SRS_TEST_CYCLER_KMSG_OVERRUN=1
hcmd qopen
hcmd qleft
r '1 <= d["rc"] <= 2 and "overran" in d["why"] and "machine-check error was reported" not in d["why"]' "one overrun: the wait runs, with its own words (the kernel log overran), not 'a machine check was reported'"
sleep 2.4
hcmd qleft
r 'd["rc"] == 0' "after the wait: 0"
hcmd qleft
r 'd["rc"] == 0' "and it stays 0: the old overrun count never restarts the wait"
hend

echo "== quiet-big-log (I-1: the NEWEST lines of a big kept log are the ones that count)"
python3 -I - "$HERE/fixtures/mce-amd-zen4-decode.txt" "$KK" <<'PY'
import sys
lines = [l.rstrip("\n") for l in open(sys.argv[1]) if not l.startswith("#")][:8]
out = []
n = 0
def block(t):
    global n
    for l in lines:
        n += 1
        out.append("6,%d,%d,-;%s" % (n, t, l))
for i in range(600): block(100000000 + i * 1000)   # 600 old blocks (~480 KB, older than the 256 KB the client keeps)
block(998000000)                                    # ... and one 2 s before the made-up 1000 s
open(sys.argv[2], "w").write("\n".join(out) + "\n")
PY
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK"
hcmd qopen
hcmd qleft
r '10 <= d["rc"] <= 15 and "machine-check error was reported" in d["why"]' "600 old blocks and one 2 s old: the recent one is seen (not only the first 512 / 4 MB)"
hend
python3 -I - "$KK" <<'PY'
import sys
out = ["6,%d,%d,-;mce: [Hardware Error]: Machine check events logged" % (i + 1, 100000000 + i * 1000) for i in range(700)]
open(sys.argv[1], "w").write("\n".join(out) + "\n")
PY
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$KK"
hcmd qopen
hcmd qleft
r '14 <= d["rc"] <= 15 and "more machine-check reports than SRS can read" in d["why"]' "700 machine-check blocks (over the 512 the parser keeps): SRS cannot tell the age, waits the full 15 s and says why"
hend

echo "== quiet-unreadable (unknown, never quiet)"
hstart
hcmd qopen
r 'd["rc"] == -1 and d["why"].startswith("unknown") and "cannot be watched" in d["why"]' "test mode without a made-up kernel log: open fails with 'unknown: ... cannot be watched', the real /dev/kmsg is never opened"
hcmd qleft
r 'd["rc"] == -1 and d["why"].startswith("unknown")' "...and ctune_quiet_left is -1 (unknown), never 0 = quiet"
hend
hstart SRS_TEST_CPUTUNE_KMSG="$TMP/no-such-dir/kmsg"
hcmd qopen
r 'd["rc"] == -1 and "kernel log not readable" in d["why"] and d["why"].startswith("unknown")' "a log that cannot be opened: -1, 'unknown: machine-check errors cannot be watched here (kernel log not readable...)'"
hcmd qleft
r 'd["rc"] == -1' "...left = -1"
hend
: >"$KM"
hstart SRS_TEST_CPUTUNE_KMSG="$KM" SRS_TEST_CPUTUNE_KMSG_KEPT="$TMP/no-such-dir/kept"
hcmd qopen
r 'd["rc"] == -1 and d["why"].startswith("unknown") and "before now" in d["why"]' "the kept log cannot be read: unknown (an earlier machine check cannot be ruled out)"
hend

echo "== write-blocked"
hold() {   # hold NAME: another process holds the run lock
    rm -f "$TMP/held"
    python3 -I -c 'import fcntl,sys,time
f = open(sys.argv[1], "a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").write("held"); time.sleep(60)' "$XDG_STATE_HOME/srs/$1" "$TMP/held" 8>&- 9>&- &
    LPID=$!
    for i in $(seq 1 100); do [ -f "$TMP/held" ] && return 0; sleep 0.02; done
    bad "the lock holder did not start"
}
unhold() { [ -n "$LPID" ] && { kill "$LPID" 2>/dev/null; wait "$LPID" 2>/dev/null; }; LPID=; }
hstart
hcmd wblocked
r 'd["rc"] == 0' "nothing held: 0"
hold core-cycler.lock; hcmd wblocked
r 'd["rc"] == 1 and "Core Cycler" in d["why"]' "core-cycler.lock held: 1, names the Core Cycler"
unhold
hold co-search.lock; hcmd wblocked
r 'd["rc"] == 1 and "CO search" in d["why"]' "co-search.lock held: 1, names the CO search"
unhold
hold cpu-check.lock; hcmd wblocked
r 'd["rc"] == 1' "cpu-check.lock held: 1"
unhold
hcmd wblocked
r 'd["rc"] == 0' "released: 0"
echo "== write-ask (M4)"
sleep 60 & BPID=$!
echo "$BPID cachemem" >"$SRS_TEST_BENCH_LOCK"
hcmd wblocked
r 'd["rc"] == 0' "a bench.lock held by another process: ctune_write_blocked is 0 (asked, not refused)"
hcmd wask
r 'd["rc"] == 1 and "another SRS benchmark (cachemem, PID '"$BPID"')" in d["why"]' "ctune_write_ask is 1 and names the benchmark"
kill "$BPID" 2>/dev/null; wait "$BPID" 2>/dev/null; BPID=; rm -f "$SRS_TEST_BENCH_LOCK"
hend

echo "== write-lock"
hstart
hcmd wlock
r 'd["rc"] == 0' "the lock is taken"
hcmd wlock
r 'd["rc"] == -1 and d["why"] == "another SRS window or command holds a live CPU session"' "a second take in the same process fails like another process's (one live session per process: the first unlock must not free it for two)"
h1 wlock
js "$TMP/r1.json" 1 'd["rc"] == -1 and d["why"] == "another SRS window or command holds a live CPU session"' && ok "a second process fails: another SRS window or command holds a live CPU session" || { bad "second take"; cat "$TMP/r1.json"; }
h1 "lgb 5"
js "$TMP/r1.json" 1 'd["rc"] == 1 and "a live CPU setting session" in d["why"]' && ok "while held: lg_blocked(LG_CO_SEARCH) = 1 naming 'a live CPU setting session' (A's row)" || { bad "co-search row"; cat "$TMP/r1.json"; }
h1 "lgb 4"
js "$TMP/r1.json" 1 'd["rc"] == 0' && ok "...and lg_blocked(LG_CYCLER) = 0" || { bad "cycler row"; cat "$TMP/r1.json"; }
hcmd wunlock
h1 "lgb 5"
js "$TMP/r1.json" 1 'd["rc"] == 0' && ok "after ctune_write_unlock the CO search row is 0" || { bad "after unlock"; cat "$TMP/r1.json"; }
hcmd wlock
r 'd["rc"] == 0' "and the lock can be taken again"
hend
h1 wlock
js "$TMP/r1.json" 1 'd["rc"] == 0' && ok "(the process that held it ended: the lock is free)" || bad "lock after exit"

echo "== agreement-v2-ini"
INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini; mkdir -p "$(dirname "$INI")"
printf '[SRSDEF]\nOther = keep\n' >"$INI"
hstart
hcmd agree-set
hcmd agree-get
r 'd["rc"] == '"$V"'' "set, then get: the version this build needs ($V)"
grep -qx 'CPU Tuning Agreement=2, '"$(date +%Y-%m-%d)" "$INI" && ok "SRSDEF.ini holds '= 2, DATE'" || { bad "the ini"; cat "$INI"; }
hcmd agree-withdraw
hcmd agree-get
r 'd["rc"] == 0' "withdraw: none"
printf '[SRSDEF]\nCPU Tuning Agreement = 1, 2026-01-01\n' >"$INI"
hcmd agree-get
r 'd["rc"] == 0' "a stored '= 1' reads as not accepted (older text)"
hend

echo "== real-mhz"
hstart SRS_BASE_CLOCK_MHZ=104
hcmd "realmhz 5053"
r 'abs(d["mhz"] - 5255) <= 1' "a 104 MHz base clock (ratio 1.04) makes the kernel's 5053 into 5255 +- 1"
hend
hstart SRS_BASE_CLOCK_MHZ=100
hcmd "realmhz 5053"
r 'abs(d["mhz"] - 5053) <= 1' "a 100 MHz base clock: 5053 stays"
hend

echo "== failure paths (the fake service cpu19 scripts D's answers; every request is logged)"
scen() {   # scen: a fresh fake service, a fresh client with a begun session
    [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }
    hend; rm -f "$FLOG".*; fstart cpu19
    hstart SRS_BURNERD_SOCKET="$FSOCK"
    hcmd dbegin
}
script() { printf '%s\n' "$@" >"$FLOG.bset"; }
nbs() { grep -c '"method":"cpu_boost_set"' "$FLOG"; }
echo 0 >"$CF/boost"; cpufreq boost=0 2>/dev/null
STOP='{"ok":false,"error":"after boost off the power files do not read as the kernel should show them. The CPU session has ended and its start values are put back","code":"readback-mismatch","returned":true}'
scen; script "$STOP"
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 3 and d["open"] == 0 and d["returned"] == 1 and d["code"] == "readback-mismatch"' "a safety stop: 3, the session is over, the start values are back"
scen; script '{"ok":true,"result":{"boost":{"boost":1,"epp":"balance_performance","epp_locked":false,"epp_why":"","cores":[{"core":0,"max_mhz":5053}]}}}'
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 4 and d["open"] == 1 and d["vcur_boost"] == -1 and d["code"] == "bad-answer"' "an OK whose read-back says boost 1 after boost 0 was asked: 4 (unknown), the session is held, cur is NOT updated"
scen; script '{"ok":true,"result":{"boost":{"boost":0,"epp":"balance_performance","epp_locked":false,"epp_why":"","cores":[{"core":0,"max_mhz":4201}]}}}'
hcmd "bset -1 - 4000 3"
r 'd["rc"] == 4 and d["vcur_max"] == []' "a one-core request whose read-back lacks that core: 4 (nothing is confirmed)"
scen; touch "$FLOG.gone"; script '{"ok":false,"code":"no-session","error":"no CPU CO session of that name is open"}'
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 5 and d["open"] == 0' "the service has no such session: 5 (lost)"
scen; script '{"ok":false,"code":"cpu-session-returning","error":"the service is putting the start values back"}'
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 1 and d["returning"] == 1 and d["code"] == "cpu-session-returning"' "cpu-session-returning: refused, returning = 1"
scen; script '{"ok":false,"code":"pstate-tool-running","error":"another program that changes the kernel power settings is running: tuned"}'
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 1 and d["ask"] == 4 and d["code"] == "pstate-tool-running" and d["applied"] == ""' "pstate-tool-running: refused, the question (ask 4)"
hcmd "bset 0 - -1 -1 ignore"
hcmd "bset 0 - -1 -1"
[ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 1p | grep -c ignore_pstate_tool)" = 0 ] && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 2p | grep -c ignore_pstate_tool)" = 1 ] \
    && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 3p | grep -c ignore_pstate_tool)" = 0 ] \
    && ok "ignore_pstate_tool goes only with the call the user answered: asked (absent), answered (present), the next call asks again (absent) - never carried" || { bad "ignore_pstate_tool in the log"; cat "$FLOG"; }
echo "== one item per request, in the service's order; a partial apply is said (I-4)"
scen
hcmd "bset 0 power 4000 2"
[ "$(nbs)" = 3 ] && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 1p | grep -c '"boost":false')" = 1 ] && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 2p | grep -c '"epp":"power"')" = 1 ] \
    && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | sed -n 3p | grep -c '"max_mhz":4000,"core":2')" = 1 ] \
    && [ "$(grep '"method":"cpu_boost_set"' "$FLOG" | grep -c ',"boost":.*,"epp"')" = 0 ] && ok "boost + EPP + a clock: three requests of ONE item each, in the order boost, EPP, highest clock" || { bad "the requests"; cat "$FLOG"; }
scen
hcmd "bset -1 - 4000 -1"
[ "$(nbs)" = 8 ] && [ "$(grep -c '"max_mhz":4000,"core":7' "$FLOG")" = 1 ] && ok "every core's highest clock: one request per core (8)" || { bad "per-core requests"; cat "$FLOG"; }
scen
script '{"ok":true,"result":{"boost":{"boost":0,"epp":"balance_performance","epp_locked":false,"epp_why":"","cores":[{"core":0,"max_mhz":4201},{"core":1,"max_mhz":4201},{"core":2,"max_mhz":4201},{"core":3,"max_mhz":4201},{"core":4,"max_mhz":4201},{"core":5,"max_mhz":4201},{"core":6,"max_mhz":4201},{"core":7,"max_mhz":4201}]}}}' \
       '{"ok":false,"code":"sysfs-refused","error":"the kernel refused EPP power: Device or resource busy. The CPU session stays open"}'
hcmd "bset 0 power -1 -1"
r 'd["rc"] == 1 and d["code"] == "sysfs-refused" and d["applied"] == "boost off" and "applied before this stopped: boost off" in d["msg"] and "Not applied: EPP power" in d["msg"] and d["vcur_boost"] == 0 and d["open"] == 1' \
    "boost off applied, then EPP refused: the answer names what WAS applied and what was not, and cur tracks boost 0 (re-read after the stop)"
[ "$(grep -c accept_current "$FLOG")" = 0 ] && ok "(the service never saw accept_current in any of these sessions)" || { bad "accept_current was sent"; cat "$FLOG"; }

echo "== cpu-boost-not-reset: a question for the user, never answered by the client"
scen2() { [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; hend; rm -f "$FLOG".*; fstart cpu19; hstart SRS_BURNERD_SOCKET="$FSOCK"; }
scen2
echo '{"boost":null,"boost_why":"cpu-boost-not-reset: the CPUs power settings still read the last sessions test values","boost_code":"cpu-boost-not-reset"}' >"$FLOG.bbegin"
hcmd dbegin
r 'd["rc"] == 0 and d["open"] == 1 and d["boost_ok"] == 0 and d["boost_ask"] == 1 and d["boost_code"] == "cpu-boost-not-reset" and d["ask"] == 0' "begin: open (CO only), boost_ask = 1"
[ "$(grep -c '"method":"cpu_co_session_begin"' "$FLOG")" = 1 ] && [ "$(grep -c accept_current "$FLOG")" = 0 ] && ok "the client sent ONE begin and no accept_current: the question is the user's" || { bad "the client answered"; cat "$FLOG"; }
rm -f "$FLOG.bbegin"
hcmd end
hcmd "dbegin accept"
[ "$(grep -c accept_current "$FLOG")" = 1 ] && ok "only when the test answers the question (dbegin accept) does a begin carry accept_current" || { bad "accept_current count"; cat "$FLOG"; }

echo "== live note: unknown when SRS cannot tell (I-3)"
scen2
hcmd live
r 'd["note"] == ""' "service read, no session, nothing to say: empty"
hcmd dbegin
touch "$FLOG.st2"
hcmd live
r 'd["note"].startswith("CPU settings: unknown (SRS could not read the service:")' "a session is open and D's own status request fails: unknown, not empty"
rm -f "$FLOG.st2"
touch "$FLOG.sbad"
hcmd live
r 'd["note"].startswith("CPU settings: unknown (SRS could not read the service:") and "could not be read" in d["note"]' "the open session's block cannot be parsed: unknown"
rm -f "$FLOG.sbad"
hcmd end
touch "$FLOG.lastbad"
hcmd live
r 'd["note"].startswith("CPU settings: unknown (the last CPU session") and "not confirmed back" in d["note"] and "restart the PC" in d["note"]' "the last return is not confirmed back: unknown (restart the PC)"
rm -f "$FLOG.lastbad"
hend
python3 -I -c 'import socket,sys; s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.close()' "$TMP/run/dead.sock"
hstart SRS_BURNERD_SOCKET="$TMP/run/dead.sock"
hcmd live
r 'd["note"].startswith("CPU settings: unknown (SRS could not read the service:")' "the service is down (a socket nobody answers on): unknown"
hend
hstart SRS_BURNERD_SOCKET="$TMP/run/nothing-here.sock"
hcmd live
r 'd["note"] == ""' "no service set up at all: empty (nothing can be live)"
hend

echo "== drift cannot look (-1, never 'no change')"
start || exit 1
hstart
hcmd dbegin
hcmd "bset 0 - -1 -1"
cpufreq boost=0 mode=passive
hcmd drift
r 'd["rc"] == -1 and "could not check" in d["text"]' "the power files cannot be read (passive mode): -1 with words"
cpufreq boost=0
hcmd "setco 3 -28"
mv "$SMU" "$TMP/smu-away"
hcmd drift
r 'd["rc"] == -1 and "could not check" in d["text"] and "CO" in d["text"]' "the CO values cannot be read (no driver): -1 with words"
mv "$TMP/smu-away" "$SMU"
hcmd end
hcmd drift
r 'd["rc"] == 0' "after the session ended: 0 (SRS's own return is not drift)"
hend
stop

# ======================================================================================================== chain D Task 12: the PBO limits (client)
# The made-up PM table (C's indexes: PPT 2, TDC 8, EDC 61, Tctl 10), rewritten by tests/fake_hw_d.c when the made-up SMU stores a limit.
# The service and the client both run with the limiter's second shortened (SRS_TEST_CPUSEE_PM_MIN_MS=0, test mode only).
PMT=$SMU/pm_table
pmtab() {   # pmtab PPT TDC EDC TCTL [VERSION]
    python3 -I - "$PMT" "$SMU/pm_table_version" "$1" "$2" "$3" "$4" "${5:-0x540104}" <<'EOF'
import struct, sys
t = [0.0] * 426
t[3], t[11], t[271], t[275] = 45.0, 52.0, 1.10, 1.10
t[2], t[8], t[61], t[10] = (float(x) for x in sys.argv[3:7])
open(sys.argv[1], "wb").write(struct.pack("<426f", *t))
open(sys.argv[2], "wb").write(struct.pack("<I", int(sys.argv[7], 0)))
EOF
}
pmv() { python3 -I -c 'import struct, sys
t = struct.unpack("<426f", open(sys.argv[1], "rb").read()[:1704])
v = t[{"ppt": 2, "tdc": 8, "edc": 61, "tctl": 10}[sys.argv[2]]]
print(int(v) if v == int(v) else v)' "$PMT" "$1" 2>/dev/null; }
alllim() { echo "$(pmv ppt) $(pmv tdc) $(pmv edc) $(pmv tctl)"; }
lsets() { grep -cE '	status 0x[0-9A-F]+ (set|ignored|busy) (ppt|tdc|edc|tctl) ' "$LOG"; }
LENV=(SRS_TEST_CPUSEE_PM_MIN_MS=0)

echo "== (Task 12) limits-roundtrip: the begin's limits block, PPT 120, the read-back, the end puts PPT back"
machine; driver; cpufreq; pmtab 88 75 150 89
start "${LENV[@]}" || exit 1
hstart "${LENV[@]}"
hcmd dbegin
r 'd["rc"] == 0 and d["lim_ok"] == 1 and d["lim_code"] == "" and d["lim_ask"] == 0 and d["vstart_lim"] == [88, 75, 150, 89] and d["vcur_lim"] == [-1, -1, -1, -1] and d["tjmax"] == -1 and d["tjmax_source"] == "none" and d["lim_max"] == [1000, 500, 500, 89] and d["lim_floor"] == [40, 30, 40, 60] and d["lim_ro"] == 0 and d["lim_touched"] == 0' \
    "begin: the limits block (start 88 W, 75 A, 150 A, 89 C; tjmax not read: -1 / none; Tctl's highest = its start value; the floors), nothing set yet"
hcmd "waits 1"
r 'd["set"] == 119000 and d["ret"] == 30000 and d["touched"] == 0' "the waits: one limit 119 s (30 s for the request + 89 s for the return a safety stop runs before it answers, I-1); no limit sent yet, so the end waits as A's (30 s)"
hcmd "waits 4"
r 'd["set"] == 164000' "four limits in one request: 164 s (15 s + 4 x (5 s of lock waits + 10 s for one read of the four limits) + 30 s + 59 s for a safety stop's return)"
hcmd "lset 120 -1 -1 -1"
r 'd["rc"] == 0 and d["rb_lim"] == [120, 75, 150, 89] and d["vcur_lim"] == [120, -1, -1, -1] and d["lim_cap"] == 1 and d["lim_touched"] == 1 and d["open"] == 1 and "120" in d["lim_raw"]' \
    "PPT 120: ok; all four read back (120, 75, 150, 89); cur holds PPT only; the service's word cpu-limits-tune-v1 was checked; the raw answer is kept"
[ "$(alllim)" = "120 75 150 89" ] && [ "$(lsets)" = 1 ] && ok "(the made-up PM table: 120 75 150 89; one limit set line)" || bad "after the set: $(alllim), $(lsets) set lines"
hcmd "waits 1"
r 'd["ret"] == 89000 and d["touched"] == 1' "a limit was sent: the end waits 89 s (30 s of A's return + 6 s + 3 s + (1 + 4) x 10 s for the limits' return)"
hcmd lread
r 'd["rc"] == 0 and d["lim"] == [120, 75, 150, 89]' "the user's own read of the PM table (chain C's cpm_sample_read): 120 75 150 89"
hcmd "lset -1 -1 -1 90"
r 'd["rc"] == 1 and d["code"] == "outside-limits" and "only lower than the start value" in d["msg"] and d["open"] == 1' "Tctl 90 (above its start value 89): the service's outside-limits words, the session stays"
hcmd dend
r 'd["rc"] == 0 and d["returned"] == 1 and d["open"] == 0' "end (ctune_end_wait with the scaled wait): returned"
[ "$(alllim)" = "88 75 150 89" ] && grep -q 'set ppt 88' "$LOG" && ok "(the end put PPT back to 88)" || bad "after the end: $(alllim)"
hend

echo "== (Task 12 fix round 1, I-1) the test hook SRS_TEST_CPUTUNE_WAIT_PCT scales D's waits only in test mode"
printf '%s\n' "waits 1" | env SRS_TEST_CPUTUNE_WAIT_PCT=10 "$HARN" >"$TMP/w.json" 2>/dev/null
js "$TMP/w.json" 1 'd["set"] == 11900 and d["ret"] == 30000' && ok "WAIT_PCT=10: one limit 11.9 s; A's end wait untouched (30 s)" || { bad "the scaled waits"; cat "$TMP/w.json"; }

echo "== (Task 12) drift-limits: a limit changed by hand is named; nothing is written"
hstart "${LENV[@]}"
hcmd dbegin
hcmd "lset 120 -1 -1 -1"
hcmd drift
r 'd["rc"] == 0 and d["text"] == ""' "PPT reads what SRS set: no drift"
n0=$(lsets); pmtab 110 75 150 89
hcmd drift
r 'd["rc"] == 1 and "PPT" in d["text"] and "110" in d["text"] and "120" in d["text"]' "PPT 110 written into the PM table by hand: drift returns 1 and names PPT (110, SRS set 120)"
[ "$(lsets)" = "$n0" ] && ok "(no limit write: drift only reads)" || bad "drift wrote a limit"
hcmd dend
r 'd["rc"] == 0 and d["returned"] == 1' "end: returned"
[ "$(alllim)" = "88 75 150 89" ] && ok "(the return wrote PPT back to 88 from 110)" || bad "after the end: $(alllim)"
hend

echo "== (Task 12) limits not available: an unknown PM table version"
pmtab 88 75 150 89 0x540105
hstart "${LENV[@]}"
hcmd dbegin
r 'd["rc"] == 0 and d["lim_ok"] == 0 and d["lim_code"] == "limits-unreadable" and "0x540105" in d["lim_why"] and d["vstart_lim"] == [-1, -1, -1, -1]' "begin: no limits part (limits-unreadable, naming the version); CO and boost go on"
n0=$(lsets)
hcmd "lset 80 -1 -1 -1"
r 'd["rc"] == 1 and d["code"] == "limits-unreadable" and d["msg"].startswith("limits are not available in this session: ") and "Nothing was sent" in d["msg"] and d["open"] == 1 and d["lim_touched"] == 0' \
    "a limit request: refused on the client (limits are not available in this session: why), nothing sent, the session stays"
[ "$(lsets)" = "$n0" ] && ok "(no limit set line)" || bad "a limit was written"
hcmd "bset 0 - -1 -1"
r 'd["rc"] == 0' "boost still works without the limits part"
hcmd dend
hend
pmtab 88 75 150 89
stop

echo "== (Task 12) an older 1.9 build (fake cpu19: no cpu-limits-tune-v1): never sent"
fstart cpu19
hstart SRS_BURNERD_SOCKET="$FSOCK"
hcmd dbegin
r 'd["rc"] == 0 and d["lim_ok"] == 0 and d["lim_code"] == "old-service" and "update SRS" in d["lim_why"]' "begin: no limits key in the answer: old-service, \"update SRS ...\""
hcmd "lset 80 -1 -1 -1"
r 'd["rc"] == 1 and d["code"] == "old-service" and "update SRS" in d["msg"]' "a limit request: refused on the client in plain words"
hcmd end
hend
rm -f "$FLOG".*
echo '{"limits":{"ppt":88,"tdc":75,"edc":150,"tctl":89,"tjmax":null,"tjmax_source":"none","max":{"ppt":1000,"tdc":500,"edc":500,"tctl":89},"floor":{"ppt":40,"tdc":30,"edc":40,"tctl":60},"read_only":[]},"limits_why":"","limits_code":null}' >"$FLOG.bbegin"
hstart SRS_BURNERD_SOCKET="$FSOCK"
hcmd dbegin
r 'd["rc"] == 0 and d["lim_ok"] == 1' "(a begin answer that carries a limits block although the service lacks the word)"
hcmd "lset 80 -1 -1 -1"
r 'd["rc"] == 1 and d["code"] == "old-service" and "update SRS and restart its GPU service" in d["msg"] and d["lim_cap"] == -1' "gated on the capability word, not the minor: refused, \"update SRS and restart its GPU service\""
hcmd end
hend
[ "$(grep -c '"method":"cpu_limits_set"' "$FLOG")" = 0 ] && ok "the cpu19 service's log has NO cpu_limits_set request" || { bad "cpu_limits_set was sent to a service without the word"; grep cpu_limits_set "$FLOG"; }
rm -f "$FLOG".*
kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=

echo "== (Task 12) the service's other answers (fake cpu19l scripts cpu_limits_set)"
lscen() { [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; }; hend; rm -f "$FLOG".*; fstart cpu19l; hstart SRS_BURNERD_SOCKET="$FSOCK"; hcmd dbegin; }
lscript() { printf '%s\n' "$@" >"$FLOG.lset"; }
lscen
r 'd["rc"] == 0 and d["lim_ok"] == 1 and d["vstart_lim"] == [88, 75, 150, 89]' "cpu19l begin: the limits block"
lscript '{"ok":false,"code":"state-unwritable","error":"the CPU session record could not be written. Nothing more was sent; the limit written before it in this request is applied and read back (\"applied\")","applied":{"ppt":120,"tdc":75,"edc":150,"tctl":89}}'
hcmd "lset 120 80 -1 -1"
r 'd["rc"] == 1 and d["lim_applied_have"] == 1 and d["lim_applied"] == [120, 75, 150, 89] and "Nothing more was sent" in d["msg"] and "PPT 120 W" in d["applied"] and d["vcur_lim"][0] == 120 and d["open"] == 1 and d["lim_touched"] == 1' \
    "a refusal after PPT was written: applied (120, 75, 150, 89) is kept and named, \"Nothing more was sent\", cur holds PPT 120"
grep '"method":"cpu_limits_set"' "$FLOG" | grep -q '"ppt_w":120,"tdc_a":80' && ok "(one request with both limits, in the service's order)" || { bad "the request"; grep cpu_limits_set "$FLOG"; }
lscen; hcmd "lset 100 -1 -1 -1"
lscript '{"ok":false,"code":"state-unwritable","error":"x. Nothing more was sent; the limit written before it in this request is applied and read back (\"applied\")","applied":{"ppt":100,"tdc":80,"edc":150,"tctl":89}}'
hcmd "lset -1 80 140 -1"
r 'd["rc"] == 1 and d["applied"] == "TDC 80 A" and d["vcur_lim"][0] == 100 and d["vcur_lim"][1] == 80' "(M5) applied names only THIS request's limits (TDC 80 A), not PPT 100 W from an earlier request"
lscen; lscript '{"ok":false,"code":"readback-mismatch","error":"after PPT 120 W the four limits do not read as expected: TDC reads 120.0 A (want 75); the CPU session has ended and its start values are put back","returned":true,"differs":[{"what":"tdc","want":75,"got":120},{"what":"edc","want":150,"got":null}]}'
hcmd "lset 120 -1 -1 -1"
r 'd["rc"] == 3 and d["open"] == 0 and d["returned"] == 1 and d["lim_differs"] == [["tdc", 75, 120], ["edc", 150, -1]]' "a safety stop: 3, the session is over, the start values are back, differs (TDC want 75 got 120, EDC got null = -1)"
lscen; lscript '{"ok":false,"code":"smu-tool-running","error":"another program that sends SMU commands is still running: ZenTune (the user chose to carry on with it when the session began). A limit change while it runs can restart the PC at once."}'
hcmd "lset 80 -1 -1 -1"
r 'd["rc"] == 1 and d["ask"] == 1 and d["code"] == "smu-tool-running" and "can restart the PC at once" in d["msg"] and d["open"] == 1' "smu-tool-running: refused, the SMU question (ask 1), the service's words"
lscript '{"ok":true,"result":{"limits":{"ppt":80,"tdc":75,"edc":150,"tctl":89}}}'
hcmd "lset 80 -1 -1 -1 ignore"
hcmd "lset 80 -1 -1 -1"
[ "$(grep '"method":"cpu_limits_set"' "$FLOG" | sed -n 1p | grep -c ignore_smu_tool)" = 0 ] && [ "$(grep '"method":"cpu_limits_set"' "$FLOG" | sed -n 2p | grep -c ignore_smu_tool)" = 1 ] \
    && [ "$(grep '"method":"cpu_limits_set"' "$FLOG" | sed -n 3p | grep -c ignore_smu_tool)" = 0 ] && ok "ignore_smu_tool goes only with the change the user answered for (never carried)" || { bad "ignore_smu_tool in the log"; grep cpu_limits_set "$FLOG"; }
lscen; lscript '{"ok":true,"result":{"limits":{"ppt":88,"tdc":75,"edc":150,"tctl":89}}}'
hcmd "lset 120 -1 -1 -1"
r 'd["rc"] == 4 and d["open"] == 1 and d["vcur_lim"] == [-1, -1, -1, -1] and d["code"] == "bad-answer"' "an OK whose read-back does not say what was asked: 4 (unknown), cur NOT updated"
lscen; echo '{"limits":null,"limits_why":"an earlier boot session had changed the limits and the PC did not reset them: PPT reads 120","limits_code":"cpu-limits-not-reset"}' >"$FLOG.bbegin"
hcmd end; hcmd dbegin
r 'd["rc"] == 0 and d["lim_ok"] == 0 and d["lim_ask"] == 1 and d["lim_code"] == "cpu-limits-not-reset" and "PPT reads 120" in d["lim_why"]' "cpu-limits-not-reset: no limits part, the question (lim_ask), never answered by the client"
[ "$(grep -c accept_current "$FLOG")" = 0 ] && ok "(no accept_current was sent)" || bad "accept_current was sent"
hcmd end; hcmd "dbegin accept"
[ "$(grep -c '"accept_current":true' "$FLOG")" = 1 ] && [ "$(grep -c accept_current_limits "$FLOG")" = 0 ] && ok "(I-3) the CO / boost answer sends accept_current only, never accept_current_limits" || { bad "accept fields"; grep begin "$FLOG"; }
hcmd end; hcmd "dbegin acceptlim"
[ "$(grep -c '"accept_current_limits":true' "$FLOG")" = 1 ] && [ "$(grep -c '"accept_current":true' "$FLOG")" = 1 ] && ok "(I-3) the limits' own answer sends accept_current_limits (and no extra accept_current)" || { bad "accept_current_limits"; grep begin "$FLOG"; }
hcmd statuslim
r 'd["rc"] == 0 and d["have_lim"] == 1 and d["lim_write_ok"] == 1 and d["lim_max"] == [1000, 500, 500, -1] and d["tjmax_source"] == "none" and d["lim_start"] == [88, 75, 150, 89]' "status: the word, limits write ok, max (Tctl null = -1), tjmax_source, the session's start"
hcmd end
hend
kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=; rm -f "$FLOG".*

echo "== test-mode-safe"
fstart cpu19
printf '%s\n' dbegin "bset 0 - -1 -1" statusd | env -u SRS_TEST_SYSFS_ROOT SRS_BURNERD_SOCKET="$FSOCK" "$HARN" >"$TMP/tm.json" 2>/dev/null
js "$TMP/tm.json" 1 'd["rc"] == 2 and d["code"] == "test-mode"' && js "$TMP/tm.json" 3 'd["rc"] == -1' && ok "SRS_TESTING=1 without a made-up root: begin and status send nothing (not sent, test-mode)" || { bad "test mode"; cat "$TMP/tm.json"; }
[ ! -s "$FLOG" ] && ok "(a listening scratch socket saw NO request at all)" || { bad "the socket saw a request"; cat "$FLOG"; }
printf '%s\n' live "programs" | env -u SRS_TEST_SYSFS_ROOT SRS_BURNERD_SOCKET="$FSOCK" "$HARN" >"$TMP/tm2.json" 2>/dev/null
js "$TMP/tm2.json" 1 'd["note"] == ""' && [ ! -s "$FLOG" ] && ok "(the live note in test mode sends nothing either)" || bad "live note in test mode"
kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=
[ ! -s "$TMP/herr" ] && ok "(nothing on standard error)" || { bad "stderr"; cat "$TMP/herr"; }

stop
[ "$fail" = 0 ] && echo "cpu-write-test: ALL OK" || echo "cpu-write-test: FAILED"
srs_rt_check || fail=1
exit $fail
