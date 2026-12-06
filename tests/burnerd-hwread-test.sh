#!/usr/bin/env bash
# tests/burnerd-hwread-test.sh - srs-burnerd's CPU hardware reads (SRS 4.0 "see everything", chain C, task 9): cpu_pm_read (the
# PM table, at most one fresh read per user a second) and umc_read (one memory channel's NAMED registers, every word read
# twice through the made-up ryzen_smu smn file, one SMN user at a time with srs-root), on a made-up /sys, /proc and /run.
# Task 10: msr_read through the made-up ROOT/dev/cpu/N/msr descriptors handed over as systemd does (tests/fdpass-launch.py; the fake
# reports them as char 202:N and answers pread from ROOT/dev/cpu/N/msr.fake): the allow-list, the descriptor checks, the socket on 3,
# the size limit on 256 CPUs, no write. Task 11: ec_read on a made-up ROOT/sys/kernel/debug/ec/ec0/io and ROOT/sys/module/ec_sys
# (the 256 bytes exactly, write_support false / true with its warning, never a write-open of io, one fresh read a second for the
# whole PC, one waiting request per user, no field accepted). The status lists all four C words, protocol 1.8 or later.
# With SYSREPORT-SEARCH also the client's refusal map (cpu_hwread_client.c) through the [umc-regs] item: an older service, no
# service, a word that changed while being read, and the [cpu-monitor] fallback when pm_table cannot be read as this user.
#
#   tests/burnerd-hwread-test.sh SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH]   (tests/burnerd-write-test.sh runs it)
#
# SAFETY: as tests/burnerd-co-test.sh. The service is its TEST build on a made-up root in a scratch folder, with FAKE-SYSFS.SO
# preloaded: tests/fake_hw_c.c plays the driver's smn file there (a 4-byte write selects, a read returns the value of
# ROOT/fake_smn; any other write size is logged FORBIDDEN) and refuses (BLOCKED) the REAL /sys/kernel/ryzen_smu_drv and the
# real /run/srs-smn.lock - the test fails on either word. Never the installed service, never the real socket, never root.
# Helper processes (the lock holder, the stand-in old service) are ended by their own recorded PID only. No load.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}; CLI=${3:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO [SYSREPORT-SEARCH]"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM"); [ -n "$CLI" ] && CLI=$(abs "$CLI")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsh.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsh.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= HPID= FPID=
cleanup() { for p in $DPID $HPID $FPID; do kill "$p" 2>/dev/null; done; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text (as tests/burnerd-co-test.sh)
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

R=$TMP/root
LOG=$TMP/writes.log
SMU=$R/sys/kernel/ryzen_smu_drv
# the named offsets, as cpu_hwread.c lists them (the test reads the list from the source, so a change shows here)
OFFS=$(grep -oE '^    \{ 0x5[0-9A-F]{4},' "$HERE/../cpu_hwread.c" | grep -oE '0x5[0-9A-F]{4}' | paste -sd' ')
NOFF=$(wc -w <<<"$OFFS")
machine() {   # machine FAMILY MODEL   a made-up AMD CPU (8 cores, one L3), its ryzen_smu folder and the made-up SMN values
    rm -rf "$R"; mkdir -p "$R/proc" "$R/run" "$SMU"
    local i t cpu
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\ncpu family\t: %d\nmodel\t\t: %d\nmodel name\t: Made-up CPU\n\n' "$1" "$2" >"$R/proc/cpuinfo"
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
    python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$SMU" || bad "the sentinel table"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"; : >"$SMU/smn"
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 -25\n' "$i"; done >"$SMU/fake_co"
    python3 -I - "$OFFS" >"$R/fake_smn" <<'PY'
import sys
for ch in (0, 1):
    for o in sys.argv[1].split():
        a = (ch << 20) | int(o, 16)
        print("0x%08X 0x%08X" % (a, (a * 2654435761 + 0x2626601E) & 0xFFFFFFFF))
PY
    printf '0x%08X 0x2626601E\n' $((0x50204)) >>"$R/fake_smn"   # (the brief's example word; the first listing wins)
    : >"$R/run/srs-smn.lock"; chmod 600 "$R/run/srs-smn.lock"
}

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$TMP/home"; chmod 755 "$TMP/etc/srs-burner"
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
nsel() { grep -c 'ryzen_smu_drv/smn	select 0x' "$LOG"; }
npm() { grep -c 'ryzen_smu_drv/pm_table	(read)	ok' "$LOG"; }
# umc_ok FILE CH: every named register of channel CH, in the list's order, exactly as fake_smn holds it
umc_ok() { python3 -I - "$1" "$2" "$OFFS" "$R/fake_smn" <<'PY'
import json, sys
d = json.loads(open(sys.argv[1]).read().split("\n")[0]); ch = int(sys.argv[2]); offs = sys.argv[3].split()
want = {}
for line in open(sys.argv[4]):
    a, v = line.split(); want.setdefault(int(a, 16), int(v, 16))
r = d["result"]
assert d["ok"] is True and r["channel"] == ch and r["channels"] == 2, r
assert [x["off"] for x in r["regs"]] == ["0x%05X" % int(o, 16) for o in offs], "order"
for x, o in zip(r["regs"], offs):
    assert "unstable" not in x and int(x["v"], 16) == want[(ch << 20) | int(o, 16)], (x, o)
PY
}

echo "== status: the two new abilities, protocol 1.8 or later"
machine 25 97
start || exit 1
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'all(w in d["result"]["capabilities"] for w in ("cpu-pm-read-v1", "msr-read-v1", "umc-read-v1", "ec-read-v1")) and d["result"]["protocol_minor"] >= 8' \
    "caps: all four C words (cpu-pm-read-v1, msr-read-v1, umc-read-v1, ec-read-v1; task 11), protocol_minor >= 8"
jsok "$TMP/s.json" 'd["result"]["hw_read"] == {"msr_cpus": 0}' "status (task 10): \"hw_read\":{\"msr_cpus\":0} when systemd passed no MSR descriptor"

echo "== pm-ok / pm-rate: the made-up pm_table comes back exactly; once a second per user"
ask '{"method":"cpu_pm_read"}' >"$TMP/p1.json"
python3 -I - "$TMP/p1.json" "$SMU/pm_table" <<'PY' && ok "pm-ok: version 0x00540104, codename 20, n 426, every byte of pm_table exactly, age_ms 0" || { bad "pm-ok"; head -c 400 "$TMP/p1.json"; echo; }
import json, sys
d = json.loads(open(sys.argv[1]).read().split("\n")[0]); r = d["result"]; raw = open(sys.argv[2], "rb").read()
assert d["ok"] is True and r["version"] == "0x00540104" and r["codename"] == 20 and r["n"] == len(raw) // 4 == 426, r.get("n")
assert bytes.fromhex(r["floats"]) == raw[:426 * 4] and r["age_ms"] == 0
PY
[ "$(npm)" = 1 ] && ok "pm-ok: one read of pm_table" || { bad "pm_table reads: $(npm)"; cat "$LOG"; }
sleep 0.1
ask '{"method":"cpu_pm_read"}' >"$TMP/p2.json"
python3 -I - "$TMP/p1.json" "$TMP/p2.json" <<'PY' && ok "pm-rate: a second ask by the same user within the second: the cached answer, age_ms > 0" || { bad "pm-rate"; head -c 300 "$TMP/p2.json"; echo; }
import json, sys
a, b = (json.loads(open(f).read().split("\n")[0]) for f in sys.argv[1:3])
assert b["ok"] is True and 0 < b["result"]["age_ms"] < 1000 and b["result"]["floats"] == a["result"]["floats"]
PY
[ "$(npm)" = 1 ] && ok "pm-rate: ... and no second read of pm_table" || { bad "pm_table reads after the second ask: $(npm)"; cat "$LOG"; }
sleep 1.1
ask '{"method":"cpu_pm_read"}' >"$TMP/p3.json"
jsok "$TMP/p3.json" 'd["ok"] is True and d["result"]["age_ms"] == 0' "pm-rate: after a second: read again (age_ms 0)"
[ "$(npm)" = 2 ] && ok "pm-rate: ... the second real read" || bad "pm_table reads: $(npm)"
echo "  (another user within the same second is cached separately: tests/cpu_hwread_unit.c t_pm_cache, through bd_answer with two user ids)"
f0=$fail; fail=0
for q in '{"method":"cpu_pm_read","dir":"/sys/kernel/ryzen_smu_drv"}' '{"method":"cpu_pm_read","index":3}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request" and d["error"].startswith("unknown request field")' || { bad "$q accepted"; cat "$TMP/r.json"; }
done
[ $fail = 0 ] && ok "cpu_pm_read takes no folder and no index"; [ $f0 = 1 ] && fail=1

echo "== umc-ok: channel 0, every named register, two selects each"
ask '{"method":"umc_read","channel":0}' >"$TMP/u0.json"
umc_ok "$TMP/u0.json" 0 && ok "umc-ok: all $NOFF named registers of channel 0, in order, exactly as fake_smn holds them" || { bad "umc-ok"; head -c 600 "$TMP/u0.json"; echo; }
jsok "$TMP/u0.json" 'd["result"]["age_ms"] == 0' "umc-ok: age_ms 0"
python3 -I - "$LOG" "$OFFS" 0 <<'PY' && ok "umc-ok: exactly 2 x $NOFF selects, each a named (0 << 20) | off, two in a row per word, in the list's order" || { bad "umc-ok selects"; grep smn "$LOG" | head -20; }
import sys
sel = [int(l.split("\t")[1].split()[1], 16) for l in open(sys.argv[1]) if "ryzen_smu_drv/smn\tselect 0x" in l]
offs = [int(o, 16) for o in sys.argv[2].split()]; ch = int(sys.argv[3])
assert sel == [(ch << 20) | o for o in offs for _ in (0, 1)], (len(sel), len(offs))
PY
grep -q FORBIDDEN "$LOG" && bad "a FORBIDDEN write (not 4 bytes) to smn" || ok "umc-ok: no FORBIDDEN write (only 4-byte selects)"

echo "== umc-cache: a second ask within the second makes no select; channel 1 is its own"
n0=$(nsel)
ask '{"method":"umc_read","channel":0}' >"$TMP/u0b.json"
jsok "$TMP/u0b.json" 'd["ok"] is True and 0 < d["result"]["age_ms"] < 1000' "umc-cache: the cached answer, age_ms > 0"
[ "$(nsel)" = "$n0" ] && ok "umc-cache: ... and not one more select" || bad "umc-cache: selects $n0 -> $(nsel)"
: >"$LOG"
ask '{"method":"umc_read","channel":1}' >"$TMP/u1.json"
umc_ok "$TMP/u1.json" 1 && ok "channel 1: every named register at (1 << 20) | off" || { bad "channel 1"; head -c 600 "$TMP/u1.json"; echo; }
python3 -I - "$LOG" "$OFFS" 1 <<'PY' && ok "channel 1: 2 x $NOFF selects, each at (1 << 20) | a named offset" || bad "channel 1 selects"
import sys
sel = [int(l.split("\t")[1].split()[1], 16) for l in open(sys.argv[1]) if "ryzen_smu_drv/smn\tselect 0x" in l]
offs = [int(o, 16) for o in sys.argv[2].split()]
assert sel == [(1 << 20) | o for o in offs for _ in (0, 1)], len(sel)
PY

echo "== umc-bad-requests: a channel outside the CPU's, a string, an address or a value: bad-request, no select"
: >"$LOG"; f0=$fail; fail=0
for q in '{"method":"umc_read","channel":9}' '{"method":"umc_read","channel":2}' '{"method":"umc_read","channel":-1}' '{"method":"umc_read","channel":"0"}' \
         '{"method":"umc_read","channel":0,"addr":"0x50004"}' '{"method":"umc_read","channel":0,"value":1}' '{"method":"umc_read"}' \
         '{"method":"umc_read","channel":0,"off":"0x50002"}' '{"method":"smn_read","addr":"0x50004"}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request"' || { bad "$q: not bad-request"; cat "$TMP/r.json"; }
done
[ "$(nsel)" = 0 ] && [ $fail = 0 ] && ok "umc-bad-requests: channel 9, 2 (this CPU has 2), -1, \"0\", an extra addr / value / off, none, a raw SMN read: bad-request, no select" \
    || { bad "a refused request selected"; cat "$LOG"; }
[ $f0 = 1 ] && fail=1

echo "== msr-not-passed: msr_read with no descriptor from systemd"
for q in '{"method":"msr_read"}' '{"method":"msr_read","msr":"0xC0010015"}'; do
    ask "$q" >"$TMP/r.json"
    jsok "$TMP/r.json" 'd["ok"] is False and d["code"] == "not-here" and d["error"] == "MSR reads are not set up in SRS'"'"'s GPU service (it needs systemd 253 or newer): load the msr driver (Run as root does it, or sudo modprobe msr), then restart SRS'"'"'s GPU service"' \
        "msr-not-passed: $q: not-here, the cure (F27)"
done

echo "== smn-lock-busy: srs-root holds /run/srs-smn.lock (made up under the root) for 5 s; a CO read and a cached answer are not held up meanwhile"
sleep 1.1   # (past the 1 s cache of channel 0)
ask '{"method":"umc_read","channel":1}' >"$TMP/c1.json"   # channel 1 read now: cached for the next second
python3 -I -c 'import fcntl, sys, time
f = open(sys.argv[1]); fcntl.flock(f, fcntl.LOCK_EX); print("held", flush=True); time.sleep(5)' "$R/run/srs-smn.lock" >"$TMP/hold.out" 2>&1 &
HPID=$!
for i in $(seq 1 50); do grep -q held "$TMP/hold.out" && break; sleep 0.05; done
: >"$LOG"
t0=$(date +%s.%N)
( ask '{"method":"umc_read","channel":0}' >"$TMP/busy.json"; date +%s.%N >"$TMP/busy.t" ) &
BPID=$!
sleep 0.3
c0=$(date +%s.%N); ask '{"method":"cpu_co_read"}' >"$TMP/co.json"; c1=$(date +%s.%N)
k0=$(date +%s.%N); ask '{"method":"umc_read","channel":1}' >"$TMP/cached.json"; k1=$(date +%s.%N)
q0=$(date +%s.%N); ask '{"method":"umc_read","channel":0}' >"$TMP/second.json"; q1=$(date +%s.%N)
wait "$BPID"
if [ -n "$CLI" ]; then   # the [umc-regs] item while srs-root still holds the lock: a short wait, then "try again" (never a frozen window)
    i0=$(date +%s.%N); IO=$(timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1); i1=$(date +%s.%N)
fi
nheld=$(nsel)   # (the item's own request, given up by the client, still waits in the service and reads once srs-root lets go)
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
jsok "$TMP/cached.json" 'd["ok"] is True and d["result"]["channel"] == 1 and d["result"]["age_ms"] > 0' "a cached channel during the wait: its answer (fix round 1, I1)"
awk -v a="$k0" -v b="$k1" 'BEGIN { exit !(b - a < 0.5) }' && ok "... at once (nothing queues behind the wait for srs-root)" \
    || bad "the cached answer waited $(awk -v a="$k0" -v b="$k1" 'BEGIN { print b - a }') s"
jsok "$TMP/second.json" 'd["ok"] is False and d["code"] == "busy" and "another memory-controller read of this user is already waiting" in d["error"]' \
    "the same user's second fresh request during its wait: busy (one waiting slot per user), saying its own other request waits"
awk -v a="$q0" -v b="$q1" 'BEGIN { exit !(b - a < 0.5) }' && ok "... at once, inside the client's deadline" \
    || bad "the second request took $(awk -v a="$q0" -v b="$q1" 'BEGIN { print b - a }') s"
if [ -n "$CLI" ]; then
    grep -qF "try again in a few seconds" <<<"$IO" && ! grep -qE "^Channel 0" <<<"$IO" && ok "the [umc-regs] item while srs-root holds the lock: says try again, no register" \
        || { bad "the item while srs-root holds the lock"; head -20 <<<"$IO"; }
    awk -v a="$i0" -v b="$i1" 'BEGIN { exit !(b - a < 1.5) }' && ok "... within about half a second per channel (the window is never frozen for seconds)" \
        || bad "the item took $(awk -v a="$i0" -v b="$i1" 'BEGIN { print b - a }') s"
fi
jsok "$TMP/busy.json" 'd["ok"] is False and d["code"] == "busy" and d["error"] == "srs-root is reading the memory controller; try again in a few seconds"' \
    "smn-lock-busy: busy, with the srs-root sentence"
awk -v a="$t0" -v b="$(cat "$TMP/busy.t")" 'BEGIN { exit !(b - a >= 1.9 && b - a < 3.0) }' && ok "smn-lock-busy: ... after about 2 s (the lock's limit)" \
    || bad "smn-lock-busy took $(awk -v a="$t0" -v b="$(cat "$TMP/busy.t")" 'BEGIN { print b - a }') s"
jsok "$TMP/co.json" 'd["ok"] is True and d["result"]["state"] == "ok"' "a CO read during the wait: read"
awk -v a="$c0" -v b="$c1" 'BEGIN { exit !(b - a < 1.0) }' && ok "... at once (smu_mu is not taken while the service waits for srs-root)" \
    || bad "the CO read waited $(awk -v a="$c0" -v b="$c1" 'BEGIN { print b - a }') s"
[ "$nheld" = 0 ] && ok "smn-lock-busy: no select while srs-root held the lock" || bad "selected while srs-root held the lock"
ask '{"method":"umc_read","channel":0}' >"$TMP/after.json"
umc_ok "$TMP/after.json" 0 && ok "once srs-root let go: read" || { bad "after the lock"; head -c 300 "$TMP/after.json"; echo; }
stop

echo "== no lock file: read anyway (two agreeing reads guard each word), said once in the log"
rm -f "$R/run/srs-smn.lock"
start || exit 1
ask '{"method":"umc_read","channel":0}' >"$TMP/nl.json"
umc_ok "$TMP/nl.json" 0 && ok "no /run/srs-smn.lock: every word read" || bad "no lock file"
sleep 1.1; ask '{"method":"umc_read","channel":0}' >/dev/null
[ "$(grep -c 'srs-smn.lock is missing' "$TMP/daemon.log")" = 1 ] && ok "... and the log says so once" || { bad "the missing lock file in the log"; cat "$TMP/daemon.log"; }
stop
: >"$R/run/srs-smn.lock"; chmod 600 "$R/run/srs-smn.lock"

echo "== umc-foreign-select: another program's select between this select and its read"
start FAKE_SYSFS_FAULT=smn-foreign-after-5 || exit 1
ask '{"method":"umc_read","channel":0}' >"$TMP/f5.json"
umc_ok "$TMP/f5.json" 0 && ok "smn-foreign-after-5: every word still exact (the third word was read again)" || { bad "smn-foreign-after-5"; head -c 600 "$TMP/f5.json"; echo; }
[ "$(nsel)" = $((2 * NOFF + 2)) ] && ok "... one more pair of selects ($((2 * NOFF + 2)))" || bad "selects: $(nsel), wanted $((2 * NOFF + 2))"
stop
start FAKE_SYSFS_FAULT=smn-foreign-always || exit 1
ask '{"method":"umc_read","channel":0}' >"$TMP/fa.json"
jsok "$TMP/fa.json" 'd["ok"] is True and len(d["result"]["regs"]) > 0 and all(x.get("unstable") is True and "v" not in x for x in d["result"]["regs"])' \
    "smn-foreign-always: every word marked unstable, no value shown"
[ "$(nsel)" = $((6 * NOFF)) ] && ok "... after 3 tries of two reads each" || bad "selects: $(nsel), wanted $((6 * NOFF))"
if [ -n "$CLI" ]; then
    sleep 1.1
    O=$(timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "changed while being read" <<<"$O" && ok "the [umc-regs] item: \"changed while being read\"" || { bad "the item for an unstable word"; head -30 <<<"$O"; }
fi
stop

echo "== smn-readonly: the driver loaded after the service started"
start FAKE_SYSFS_FAULT=smn-erofs || exit 1
ask '{"method":"umc_read","channel":0}' >"$TMP/ro.json"
jsok "$TMP/ro.json" 'd["ok"] is False and d["code"] == "read-only" and d["error"].startswith("read-only here: the ryzen_smu driver was loaded after SRS'"'"'s GPU service started - restart it once")' \
    "smn-readonly: read-only here, the 3.2 words"
if [ -n "$CLI" ]; then
    O=$(timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "read-only here: the ryzen_smu driver was loaded after SRS's GPU service started" <<<"$O" && ok "the item says it" || { bad "the item, read-only"; head -20 <<<"$O"; }
fi
stop

echo "== umc-not-here: a family the UMC map was not checked on"
machine 23 113
start || exit 1
: >"$LOG"
ask '{"method":"umc_read","channel":0}' >"$TMP/nh.json"
jsok "$TMP/nh.json" 'd["ok"] is False and d["code"] == "not-here" and d["error"] == "UMC registers are read only on Ryzen 7000 / 9000 desktop so far"' \
    "umc-not-here: family 17h: not-here"
[ "$(nsel)" = 0 ] && ok "... and no select" || bad "a select on family 17h"
stop
machine 26 68
start || exit 1
ask '{"method":"umc_read","channel":1}' >"$TMP/gr.json"
umc_ok "$TMP/gr.json" 1 && ok "family 1Ah model 44h (Ryzen 9000): read" || bad "family 1Ah"
stop

if [ -n "$CLI" ]; then
    echo "== the client's refusal map, through the [umc-regs] item"
    machine 25 97
    start || exit 1
    O=$(timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "UMC Registers" <<<"$O" && grep -qE "^Channel 0" <<<"$O" && grep -qE "^Channel 1" <<<"$O" && grep -qF "Timings: CL, RAS, RCD" <<<"$O" \
        && grep -qF "0x50204" <<<"$O" && grep -qF "RCDWR RCDRD RAS CL" <<<"$O" && ok "the item through the test service: both channels, labelled rows (name, offset, value, field names)" \
        || { bad "the item through the service"; head -40 <<<"$O"; }
    stop
    python3 -I "$HERE/fake-srs-burnerd.py" "$TMP/run/old.sock" "$TMP/old.log" v16 >"$TMP/old.out" 2>&1 &
    FPID=$!
    for i in $(seq 1 100); do grep -q ready "$TMP/old.out" && break; sleep 0.05; done
    O=$(SRS_BURNERD_SOCKET=$TMP/run/old.sock timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "the SRS GPU service running is an older one that cannot read the memory controller's registers; it is replaced at its next start" <<<"$O" \
        && ok "old-service: a 1.6 service (unknown method): CHR_OLD_SERVICE and its sentence" || { bad "old-service"; head -20 <<<"$O"; }
    grep -q '"method": *"umc_read"' "$TMP/old.log" && ! grep -q '"addr"' "$TMP/old.log" && ok "... the request named a channel, never an address" || { bad "the request sent"; cat "$TMP/old.log"; }
    kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=
    O=$(SRS_BURNERD_SOCKET=$TMP/run/none.sock timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "SRS's GPU service is not set up or not running" <<<"$O" && ok "not-set-up: no service: CHR_NO_SERVICE and its sentence" || { bad "not-set-up"; head -20 <<<"$O"; }
    O=$(env -u SRS_TESTING SRS_BURNERD_SOCKET=$SOCK timeout 60 "$CLI" '-save=[umc-regs]=STDOUT' --no-redact 2>&1)
    grep -qF "test mode" <<<"$O" && ok "a test marker without SRS_TESTING=1: nothing asked (test mode)" || { bad "test marker"; head -20 <<<"$O"; }

    echo "== [cpu-monitor]: pm_table not readable as this user -> through SRS's GPU service"
    NC=$(lscpu -p=CORE,SOCKET 2>/dev/null | grep -v '^#' | awk -F, '$2==0' | sort -u | wc -l)
    if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ] && [ "$(id -u)" != 0 ]; then
        mkdir -p "$TMP/user"; cp -p "$SMU/pm_table_version" "$SMU/codename" "$SMU/pm_table" "$TMP/user/"; chmod 000 "$TMP/user/pm_table"
        start || exit 1
        O=$(SRS_RSMU_DIR=$TMP/user timeout 60 "$CLI" '-save=[cpu-monitor]=STDOUT' --no-redact 2>&1)
        grep -qF "read through the SRS service" <<<"$O" && grep -qF "1.052" <<<"$O" && ok "the PM table through the service: VDDCR_SOC 1.052 shown, the page says so" \
            || { bad "the PM fallback"; head -30 <<<"$O"; }
        stop
        O=$(SRS_RSMU_DIR=$TMP/user SRS_BURNERD_SOCKET=$TMP/run/none.sock timeout 60 "$CLI" '-save=[cpu-monitor]=STDOUT' --no-redact 2>&1)
        grep -qF "not readable as this user; SRS's GPU service is not set up or not running" <<<"$O" && ! grep -qF "1.052" <<<"$O" \
            && ok "no service: says why, no SMU number" || { bad "the PM fallback without a service"; head -30 <<<"$O"; }
        chmod 600 "$TMP/user/pm_table"
    else
        echo "  skip  this PC has $NC cores (the core decode needs 1 .. 8), or runs as root"
    fi
fi

echo "== msr_read (task 10): MSRs through read-only descriptors systemd opens (OpenFile=), handed over as tests/fdpass-launch.py does"
# the brief's named list (cpu_hwread.c; t_chr_list_sane pins the same 35); the made-up CPU lacks DE_CFG 0xC0011029
NAMED="0x10 0x8B 0xE7 0xE8 0x179 0x17A 0xC0000080 0xC0010010 0xC0010015 0xC0010061 0xC0010062 0xC0010063 0xC0010064 0xC0010065 0xC0010066 0xC0010067 0xC0010068 0xC0010069 0xC001006A 0xC001006B 0xC0010293 0xC00102B0 0xC00102B1 0xC00102B2 0xC00102B3 0xC0011020 0xC0011021 0xC0011022 0xC0011023 0xC0011027 0xC0011028 0xC0011029 0xC001102A 0xC001102C 0xC001102E"
msr_machine() {   # msr_machine N: ROOT/dev/cpu/0..N-1/msr (plain files; the fake reports char 202:N) and their msr.fake values
    rm -rf "${R:?}/dev"
    python3 -I - "$R" "$1" "$NAMED" <<'PY'
import os, sys
r, n, named = sys.argv[1], int(sys.argv[2]), sys.argv[3].split()
for c in range(n):
    d = "%s/dev/cpu/%d" % (r, c)
    os.makedirs(d)
    open(d + "/msr", "w").close()
    with open(d + "/msr.fake", "w") as f:
        for m in named:
            v = int(m, 16)
            if v == 0xC0011029:
                continue                                    # DE_CFG: this made-up CPU lacks it (EIO)
            if v == 0xC0010015:
                f.write("0xC0010015 0x0000000009000011\n")  # HWCR, the brief's value: CpbDis (bit 25) 0, boost on
            elif v == 0x10:
                f.write("0x00000010 0x%016X\n" % (0x100000000 + c))
            else:
                f.write("0x%08X 0x%016X\n" % (v, (v * 2654435761 + c) & 0xFFFFFFFFFFFFFFFF))
        f.write("0xC0002031 0x9C00000000010150\n")          # MCA3_STATUS (one bank register, asked alone)
        f.write("0xC0000082 0xFFFFFFFF81000000\n")          # LSTAR: listed only to prove it is never read
        f.write("0xC001029B 0x0000000012345678\n")          # PKG_ENERGY_STATUS (RAPL): the same
PY
}
msrfiles() { local i; for i in $(seq 0 $(($1 - 1))); do printf -- '--file\n%s/dev/cpu/%d/msr:msr%d\n' "$R" "$i" "$i"; done; }
start_fd() {   # start_fd [LAUNCHER-ARGS...] -- [ENV=VALUE...]: the test service with the descriptors a launcher hands over
    stop
    : >"$LOG"
    local la=()
    while [ $# -gt 0 ] && [ "$1" != "--" ]; do la+=("$1"); shift; done
    [ "${1:-}" = "--" ] && shift
    python3 -I "$HERE/fdpass-launch.py" --socket "$SOCK" "${la[@]}" -- env "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 200); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start (fd passing)"; cat "$TMP/daemon.log"; return 1
}
npread() { grep -c 'dev/cpu/[0-9]*/msr	pread' "$LOG"; }
machine 25 97
msr_machine 4
mapfile -t FILES4 < <(msrfiles 4)

echo "-- msr-ok: msr0 .. msr3, the socket first"
start_fd --probe-write "${FILES4[@]}" -- || exit 1
[ "$(grep -c 'pwrite on msr[0-3] refused: EBADF' "$TMP/daemon.log")" = 4 ] && ok "msr-no-write: pwrite on each of the four descriptors as handed over: EBADF (read-only)" \
    || { bad "the launcher's pwrite probe"; grep fdpass "$TMP/daemon.log"; }
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["hw_read"] == {"msr_cpus": 4} and "msr-read-v1" in d["result"]["capabilities"]' "status: hw_read msr_cpus 4, msr-read-v1"
: >"$LOG"
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and d["result"]["msr"] == "0xC0010015" and d["result"]["name"] == "HWCR" and d["result"]["cpus"] == [{"cpu": c, "value": "0x0000000009000011"} for c in range(4)]' \
    "msr-ok: HWCR on 4 CPUs, the made-up value"
[ "$(npread)" = 4 ] && [ "$(grep -c 'pread 0xC0010015	ok' "$LOG")" = 4 ] && ok "msr-ok: exactly 4 preads, each of HWCR" || { bad "msr-ok preads: $(npread)"; cat "$LOG"; }
ask '{"method":"msr_read","msr":"0x10"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and d["result"]["msr"] == "0x00000010" and d["result"]["name"] == "TSC" and [x["value"] for x in d["result"]["cpus"]] == ["0x%016X" % (0x100000000 + c) for c in range(4)]' \
    "msr-ok: TSC, each CPU its own value (each CPU read through its own descriptor)"
ask '{"method":"msr_read","msr":"0xC0002031"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and d["result"]["name"] == "MCA3_STATUS" and all(x["value"] == "0x9C00000000010150" for x in d["result"]["cpus"])' \
    "msr-ok: one SMCA bank register asked alone (MCA3_STATUS)"

echo "-- msr-cache (fix round 1, I1): one fresh read of each MSR per second per user; a bank ask once a second per user"
sleep 1.1
: >"$LOG"
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/c1.json"
jsok "$TMP/c1.json" 'd["ok"] is True and d["result"]["age_ms"] == 0' "after a second: HWCR read again (age_ms 0)"
[ "$(npread)" = 4 ] && ok "... 4 preads (fresh)" || bad "fresh HWCR preads: $(npread)"
: >"$LOG"
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/c2.json"
jsok "$TMP/c2.json" 'd["ok"] is True and 1 <= d["result"]["age_ms"] < 1000 and d["result"]["cpus"] == [{"cpu": c, "value": "0x0000000009000011"} for c in range(4)]' \
    "the same MSR twice within the second: the cached values, age_ms >= 1"
[ "$(npread)" = 0 ] && ok "... and not one pread" || bad "the second HWCR ask read $(npread) times"
ask '{"method":"msr_read","msr":"0x8B"}' >"$TMP/c3.json"
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/c4.json"
[ "$(npread)" = 4 ] && js "$TMP/c3.json" 'd["result"]["age_ms"] == 0' && js "$TMP/c4.json" 'd["result"]["age_ms"] >= 1' \
    && ok "A, B, A within the second: B (PATCH_LEVEL) read, A (HWCR) not read again (alternating MSRs does not get past the limit)" || bad "A, B, A: $(npread) preads"
: >"$LOG"
ask '{"method":"msr_read","msr":"0xC0002031"}' >"$TMP/b1.json"
ask '{"method":"msr_read","msr":"0xC0002021"}' >"$TMP/b2.json"
jsok "$TMP/b1.json" 'd["ok"] is True and d["result"]["age_ms"] == 0' "a bank register (MCA3_STATUS): read"
jsok "$TMP/b2.json" 'd["ok"] is False and d["code"] == "busy" and "try again in a second" in d["error"]' "a second bank ask within the second (MCA2_STATUS): busy"
[ "$(npread)" = 4 ] && ok "... with no pread of its own" || bad "bank asks: $(npread) preads"
echo "  (a second user reads its own, and a same-user second ask waits instead of busy: tests/cpu_hwread_unit.c t_msr_cache, one uid here)"

echo "-- msr-named-list: no msr gives every named row; right after a single HWCR ask only the other 34 rows are read"
: >"$LOG"
ask '{"method":"msr_read"}' >"$TMP/nl.json"
python3 -I - "$TMP/nl.json" "$R" "$NAMED" <<'PY' && ok "msr-named-list: {\"msrs\":[...]}: all 35 named rows in order, 4 CPUs each, every value as msr.fake holds it, DE_CFG not readable" || { bad "msr-named-list"; head -c 800 "$TMP/nl.json"; echo; }
import json, sys
d = json.loads(open(sys.argv[1]).read().split("\n")[0]); r = sys.argv[2]; named = [int(m, 16) for m in sys.argv[3].split()]
fake = []
for c in range(4):
    fake.append({int(a, 16): v for a, v in (l.split() for l in open("%s/dev/cpu/%d/msr.fake" % (r, c)))})
rows = d["result"]["msrs"]
assert d["ok"] is True and [int(x["msr"], 16) for x in rows] == named, [x["msr"] for x in rows]
for x in rows:
    m = int(x["msr"], 16)
    assert x["name"] and [c["cpu"] for c in x["cpus"]] == [0, 1, 2, 3], x
    for c in x["cpus"]:
        if m == 0xC0011029:
            assert c == {"cpu": c["cpu"], "error": "not readable"}, c
        else:
            assert int(c["value"], 16) == int(fake[c["cpu"]][m], 16), (x["msr"], c)
PY
np=$(npread); [ $((np % 4)) = 0 ] && [ "$np" -ge $((33 * 4)) ] && [ "$np" -le $((35 * 4)) ] && ok "msr-named-list: $np preads (rows read within the last second come from the cache)" || bad "msr-named-list preads: $np"
jsok "$TMP/nl.json" 'd["result"]["age_ms"] >= 1' "msr-named-list: age_ms is the oldest row's (>= 1)"
sleep 1.1
ask '{"method":"msr_read","msr":"0xC0010015"}' >/dev/null
: >"$LOG"
ask '{"method":"msr_read"}' >"$TMP/nl2.json"
[ "$(npread)" = $((34 * 4)) ] && ok "the named list right after a single HWCR ask: only the other 34 rows read (34 x 4 preads)" || bad "list after HWCR: $(npread) preads"

echo "-- msr-lacking: an MSR the CPU lacks: not readable per CPU, never 0"
ask '{"method":"msr_read","msr":"0xC0011029"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and d["result"]["name"] == "DE_CFG" and d["result"]["cpus"] == [{"cpu": c, "error": "not readable"} for c in range(4)]' \
    "msr-lacking: DE_CFG: every CPU \"not readable\", no value"

echo "-- msr-denied / msr-bad-shape: refused before any descriptor is touched"
: >"$LOG"; f0=$fail; fail=0
for q in '{"method":"msr_read","msr":"0xC0000082"}' '{"method":"msr_read","msr":"0xC001029B"}' '{"method":"msr_read","msr":"0xC0010299"}' \
         '{"method":"msr_read","msr":"0x1B"}' '{"method":"msr_read","msr":"0xC0002002"}' '{"method":"msr_read","msr":"0xC0011032"}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request" and "not an MSR SRS reads" in d["error"]' || { bad "$q: not refused as not an MSR SRS reads"; cat "$TMP/r.json"; }
done
for q in '{"method":"msr_read","msr":49173}' '{"method":"msr_read","msr":"C0010015"}' '{"method":"msr_read","msr":"0x1C0010015"}' \
         '{"method":"msr_read","msr":"0xC0010015","value":"0x0"}' '{"method":"msr_read","msr":"0xC0010015","cpu":0}' '{"method":"msr_write","msr":"0xC0010015","value":"0x0"}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request"' || { bad "$q: not bad-request"; cat "$TMP/r.json"; }
done
[ "$(npread)" = 0 ] && [ $fail = 0 ] && ok "msr-denied: LSTAR, RAPL 0xC001029B / 0xC0010299 (AM-5), APIC_BASE, MCA_ADDR, IBS: \"not an MSR SRS reads\"; msr-bad-shape: a number, no 0x, 9 digits, an extra value or cpu, an msr_write: bad-request; not one pread" \
    || { bad "a refused request read an MSR"; cat "$LOG"; }
[ $f0 = 1 ] && fail=1
stop
grep -q -e 'pread 0xC0000082' -e 'pread 0xC001029B' -e 'pread 0xC0010299' "$TMP/all.log" && bad "LSTAR or a RAPL MSR was read" || ok "never a pread of LSTAR or RAPL"

echo "-- msr-socket-last: the socket after the four descriptors (msr0 sat on 3)"
start_fd --socket-last "${FILES4[@]}" -- || exit 1
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and [x["cpu"] for x in d["result"]["cpus"]] == [0, 1, 2, 3] and all("value" in x for x in d["result"]["cpus"])' \
    "msr-socket-last: the socket answers, CPU 0 is there and read (its descriptor was moved off 3, not clobbered)"
stop

echo "-- msr-foreign-fd: descriptors that are not a CPU's msr device, or not read-only, are closed and logged, never used"
: >"$TMP/plain"
start_fd --file "$TMP/plain:msr0" --file "$R/dev/cpu/1/msr:msr1" --file "/dev/null:msr2" --file "$R/dev/cpu/3/msr:msr3:rw" \
         --file "$R/dev/cpu/2/msr:msr02" --file "$R/dev/cpu/2/msr:msr1" --file "$R/dev/cpu/0/msr:msr4" --file "$R/dev/cpu/2/msr:other" -- || exit 1
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["hw_read"] == {"msr_cpus": 1}' "msr-foreign-fd: only msr1 (cpu 1's device, read-only) kept: msr_cpus 1"
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and d["result"]["cpus"] == [{"cpu": 1, "value": "0x0000000009000011"}]' "msr-foreign-fd: HWCR from CPU 1 only"
for w in '"msr0"' '"msr2"' '"msr3"' '"msr02"' '"msr1"' '"msr4"' '"other"'; do
    grep -F "closed the descriptor systemd passed as $w" "$TMP/daemon.log" >/dev/null || { bad "no log line for $w"; cat "$TMP/daemon.log"; }
done
[ "$(grep -c 'closed the descriptor systemd passed as' "$TMP/daemon.log")" = 7 ] && ok "msr-foreign-fd: a regular file named msr0, /dev/null, a read-write one, msr02, a second msr1, cpu 0's device named msr4, a foreign name: 7 closed, each logged" \
    || { bad "the closed descriptors"; grep 'closed the descriptor' "$TMP/daemon.log"; }
stop

echo "-- msr-named-list-256: 256 made-up CPUs"
msr_machine 256
mapfile -t FILES256 < <(msrfiles 256)
start_fd "${FILES256[@]}" -- || exit 1
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["hw_read"] == {"msr_cpus": 256}' "msr_cpus 256"
: >"$LOG"
ask '{"method":"msr_read"}' >"$TMP/big.json"
sz=$(wc -c <"$TMP/big.json")
python3 -I - "$TMP/big.json" <<'PY' && ok "msr-named-list-256: the named list either fits (under 256 KiB, every row and CPU) or answers too-long \"ask one MSR at a time\" ($sz bytes)" || { bad "msr-named-list-256"; head -c 400 "$TMP/big.json"; echo; }
import json, sys
raw = open(sys.argv[1], "rb").read(); d = json.loads(raw.split(b"\n")[0])
assert len(raw) <= 256 * 1024
if d["ok"]:
    assert len(d["result"]["msrs"]) == 35 and all(len(x["cpus"]) == 256 for x in d["result"]["msrs"])
else:
    assert d["code"] == "too-long" and "ask one MSR at a time" in d["error"], d
PY
if js "$TMP/big.json" 'd["ok"] is False'; then
    [ "$(npread)" = 0 ] && ok "... too-long is decided before any pread (no CPU is woken for an answer that is not sent)" || bad "too-long after $(npread) preads"
fi
ask '{"method":"msr_read","msr":"0xC0010015"}' >"$TMP/m.json"
jsok "$TMP/m.json" 'd["ok"] is True and len(d["result"]["cpus"]) == 256 and d["result"]["cpus"][255] == {"cpu": 255, "value": "0x0000000009000011"}' "one MSR on 256 CPUs: answered"
if [ -n "$CLI" ]; then
    O=$(HOME=$TMP/home timeout 120 "$CLI" '-save=[msr-view]=STDOUT' --no-redact 2>&1)
    n=0; for nm in TSC PATCH_LEVEL MPERF APERF MCG_CAP MCG_STATUS EFER SYSCFG HWCR PSTATE_CURRENT_LIMIT PSTATE_CONTROL PSTATE_STATUS PSTATE_DEF_0 PSTATE_DEF_7 \
                   HW_PSTATE_STATUS CPPC_CAP1 CPPC_ENABLE CPPC_CAP2 CPPC_REQUEST LS_CFG IC_CFG DC_CFG TW_CFG DR0_ADDR_MASK FP_CFG DE_CFG BU_CFG2 EX_CFG BP_CFG; do
        grep -qE "^0x[0-9A-F]{8} $nm\b" <<<"$O" && n=$((n + 1)) || printf '        missing: %s\n' "$nm"
    done
    [ "$n" = 29 ] && ok "chr_msr_read(0) on 256 CPUs: every named row through single asks (the [msr-view] item shows them all)" || { bad "the item on 256 CPUs ($n of 29 names)"; head -30 <<<"$O"; }
fi
stop
msr_machine 4

if [ -n "$CLI" ]; then
    echo "-- the [msr-view] item through the test service: values per CPU, HWCR decoded"
    start_fd "${FILES4[@]}" -- || exit 1
    O=$(HOME=$TMP/home timeout 60 "$CLI" '-save=[msr-view]=STDOUT' --no-redact 2>&1)
    grep -qF "MSR Viewer" <<<"$O" && grep -qE "^0xC0010015 HWCR +0x0000000009000011 \(all 4 CPUs\)" <<<"$O" && grep -qF "Core Performance Boost" <<<"$O" \
        && grep -qF "on (HWCR CpbDis bit 25 = 0)" <<<"$O" && ok "[msr-view]: HWCR 0x0000000009000011 on all 4 CPUs, decoded (Core Performance Boost on)" \
        || { bad "[msr-view] through the service"; head -40 <<<"$O"; }
    grep -qE "^0xC0011029 DE_CFG +not readable" <<<"$O" && ok "[msr-view]: DE_CFG not readable (never 0)" || bad "[msr-view]: DE_CFG"
    stop
fi

echo "== ec_read (task 11): the EC's 256 registers through a made-up ROOT/sys/kernel/debug/ec/ec0/io, read only"
EC=$R/sys/kernel/debug/ec/ec0
ec_machine() {   # ec_machine [Y|N|-]: the made-up io (byte i = i XOR 0x5A, 0xFF = the bank register) and ec_sys's write_support ("-": no module)
    rm -rf "$R/sys/kernel/debug/ec" "$R/sys/module/ec_sys"
    [ "${1:-N}" = - ] && return 0
    mkdir -p "$EC" "$R/sys/module/ec_sys/parameters"
    python3 -I -c 'import sys; open(sys.argv[1], "wb").write(bytes(i ^ 0x5A for i in range(256)))' "$EC/io"
    chmod 400 "$EC/io"
    printf '%s\n' "${1:-N}" >"$R/sys/module/ec_sys/parameters/write_support"
}
nec() { grep -c 'sys/kernel/debug/ec/ec0/io	(read)	ok' "$LOG"; }
ECHEX=$(python3 -I -c 'print(bytes(i ^ 0x5A for i in range(256)).hex().upper())')
machine 25 97
ec_machine -
start || exit 1
ask '{"method":"ec_read"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'd["ok"] is False and d["code"] == "not-here" and d["error"] == "the EC reader (ec_sys) is not loaded"' "ec-not-loaded: no ec_sys, no ec0: not-here, the sentence"
mkdir -p "$R/sys/module/ec_sys/parameters"; echo N >"$R/sys/module/ec_sys/parameters/write_support"
ask '{"method":"ec_read"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'd["ok"] is False and d["code"] == "not-here" and d["error"].startswith("the EC cannot be read from SRS'"'"'s GPU service on this system")' \
    "ec-no-io: ec_sys loaded but no ec0/io visible to the service: not-here, the fallback sentence"
ec_machine N
ask '{"method":"ec_read"}' >"$TMP/e1.json"
jsok "$TMP/e1.json" 'd["ok"] is True and d["result"]["bytes"] == "'"$ECHEX"'" and d["result"]["write_support"] is False and d["result"]["age_ms"] == 0 and "warning" not in d["result"]' \
    "ec-ok: the 256 bytes exactly (512 hex digits), write_support false, age_ms 0, no warning (a not-loaded answer was not cached)"
[ "$(nec)" = 1 ] && ok "ec-ok: one read-open of io" || { bad "ec-ok: io opened $(nec) times"; cat "$LOG"; }
sleep 0.1
ask '{"method":"ec_read"}' >"$TMP/e2.json"
jsok "$TMP/e2.json" 'd["ok"] is True and d["result"]["bytes"] == "'"$ECHEX"'" and 1 <= d["result"]["age_ms"] < 1000' "ec-cache: a second ask within the second: the cached bytes, age_ms >= 1"
[ "$(nec)" = 1 ] && ok "ec-cache: ... two asks within 1 s, one open" || bad "ec-cache: io opened $(nec) times"
sleep 1.1
ask '{"method":"ec_read"}' >"$TMP/e3.json"
jsok "$TMP/e3.json" 'd["ok"] is True and d["result"]["age_ms"] == 0' "ec-cache: after a second: read again (age_ms 0)"
[ "$(nec)" = 2 ] && ok "ec-cache: ... the second open" || bad "ec-cache: io opened $(nec) times"
: >"$LOG"; f0=$fail; fail=0
for q in '{"method":"ec_read","reg":"0xFF"}' '{"method":"ec_read","value":"0x01"}' '{"method":"ec_read","off":255}' '{"method":"ec_read","channel":0}' \
         '{"method":"ec_read","msr":"0xC0010015"}' '{"method":"ec_write","reg":"0xFF","value":"0x01"}' '{"method":"ec_read","bank":1}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request"' || { bad "$q: not bad-request"; cat "$TMP/r.json"; }
done
[ "$(nec)" = 0 ] && [ $fail = 0 ] && ok "ec-extra-field: a reg, a value, an offset, a channel, an msr, a bank, an ec_write: bad-request, io never opened" || bad "ec-extra-field"
[ $f0 = 1 ] && fail=1
stop
ec_machine Y
start || exit 1
ask '{"method":"ec_read"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'd["ok"] is True and d["result"]["bytes"] == "'"$ECHEX"'" and d["result"]["write_support"] is True and d["result"]["warning"] == "ec_sys was loaded with writing allowed by another program or setting; SRS still only reads"' \
    "ec-write-support-on: Y: the bytes, write_support true, the warning (a warning, not a refusal)"
grep -q 'sys/kernel/debug/ec/ec0/io	(write)' "$LOG" && bad "ec-write-support-on: a write-open of io" || ok "ec-write-support-on: no write-open of io in the fake log"
stop
ec_machine N
python3 -I -c 'import sys; open(sys.argv[1], "wb").write(bytes(100))' "$EC/io.short"; chmod 600 "$EC/io"; mv "$EC/io.short" "$EC/io"
start || exit 1
ask '{"method":"ec_read"}' >"$TMP/e.json"
jsok "$TMP/e.json" 'd["ok"] is False and d["code"] == "read-failed" and "bytes" not in d.get("result", {})' "ec-short: io gives 100 bytes: read-failed (never padded with zeros)"
stop
if [ "$(id -u)" != 0 ]; then
    ec_machine N; chmod 000 "$EC/io"
    start || exit 1
    ask '{"method":"ec_read"}' >"$TMP/e.json"
    jsok "$TMP/e.json" 'd["ok"] is False and d["code"] == "not-here" and "Permission denied" in d["error"] and "lockdown" in d["error"]' "ec-unreadable: io not readable: not-here with the reason"
    stop
fi
ec_machine N
start FAKE_SYSFS_FAULT=ec-slow || exit 1
: >"$LOG"
( ask '{"method":"ec_read"}' >"$TMP/w1.json" ) & W1=$!
sleep 0.15
( ask '{"method":"ec_read"}' >"$TMP/w2.json" ) & W2=$!
sleep 0.15
w0=$(date +%s.%N); ask '{"method":"ec_read"}' >"$TMP/w3.json"; w1=$(date +%s.%N)
wait "$W1" "$W2"
jsok "$TMP/w1.json" 'd["ok"] is True and d["result"]["age_ms"] == 0' "ec-wait: the first ask reads (slow EC)"
jsok "$TMP/w2.json" 'd["ok"] is True and d["result"]["bytes"] == "'"$ECHEX"'"' "ec-wait: the same user's second ask waits for that read and gets its bytes"
jsok "$TMP/w3.json" 'd["ok"] is False and d["code"] == "busy" and "already waiting" in d["error"]' "ec-wait: a third ask while the second waits: busy (one waiting request per user)"
awk -v a="$w0" -v b="$w1" 'BEGIN { exit !(b - a < 0.4) }' && ok "... at once (the lock is never held across the read)" || bad "the busy answer took $(awk -v a="$w0" -v b="$w1" 'BEGIN { print b - a }') s"
[ "$(nec)" = 1 ] && ok "ec-wait: one open for the three asks" || bad "ec-wait: io opened $(nec) times"
stop
echo "-- ec-deadline (fix round 1, M3): an EC that answers each read slowly (400 ms per call): stopped after about 5 s, marked partial"
ec_machine N
start FAKE_SYSFS_FAULT=ec-crawl || exit 1
: >"$LOG"
d0=$(date +%s.%N); ask '{"method":"ec_read"}' >"$TMP/p.json"; d1=$(date +%s.%N)
python3 -I - "$TMP/p.json" "$ECHEX" <<'PY2' && ok "ec-deadline: partial: not ok, code partial, the why counts the registers, the bytes read so far exactly (a whole number of chunks, fewer than 256), never a full reading" || { bad "ec-deadline"; head -c 600 "$TMP/p.json"; echo; }
import json, sys
d = json.loads(open(sys.argv[1]).read().split("\n")[0]); full = sys.argv[2]
assert d["ok"] is False and d["code"] == "partial" and "of its 256 registers" in d["error"] and "result" not in d, d
p = d["partial"]; n = p["n"]
assert 0 < n < 256 and n % 4 == 0 and len(p["bytes"]) == 2 * n and p["bytes"] == full[:2 * n], p
PY2
awk -v a="$d0" -v b="$d1" 'BEGIN { exit !(b - a >= 4.5 && b - a < 7.0) }' && ok "... after about 5 s (the deadline), not 256 slow transactions" \
    || bad "ec-deadline took $(awk -v a="$d0" -v b="$d1" 'BEGIN { print b - a }') s"
[ "$(nec)" = 1 ] && ok "... one open" || bad "ec-deadline: io opened $(nec) times"
if [ -n "$CLI" ]; then
    O=$(SRS_BURNERD_SOCKET=$SOCK HOME=$TMP/home timeout 60 "$CLI" '-save=[ec-live]=STDOUT' --no-redact 2>&1)
    grep -qF "of its 256 registers" <<<"$O" && ! grep -qE "^0x00  5A  5B" <<<"$O" && ok "[ec-live] on a partial reading: says why, shows no live grid" \
        || { bad "[ec-live] on a partial reading"; head -20 <<<"$O"; }
fi
stop
ec_machine -

echo "== safety net"
grep -h 'sys/kernel/debug/ec' "$TMP/all.log" 2>/dev/null | grep -q -v -E '^sys/kernel/debug/ec/ec0/io	\(read\)	(ok|ENOENT|EACCES)$' \
    && bad "ec: an open of io that is not a read (or the real debugfs): $(grep -h 'debug/ec' "$TMP/all.log" | grep -v -E '\(read\)	(ok|ENOENT|EACCES)$' | head -3)" \
    || ok "ec-no-write: every open of io was a read-open of the made-up one"
grep -h FORBIDDEN "$TMP/all.log" 2>/dev/null | grep -q msr && bad "msr-no-write: a write or pwrite reached a made-up msr descriptor (FORBIDDEN)" || ok "msr-no-write: no write or pwrite on any msr descriptor of the service"
grep -q . "$TMP/all.log" && ! grep -q -e BLOCKED -e DENIED -e FORBIDDEN "$TMP/all.log" \
    && ok "never the real /sys/kernel/ryzen_smu_drv or /run/srs-smn.lock, no other file written, no SMN write (only 4-byte selects)" \
    || { bad "a BLOCKED / DENIED / FORBIDDEN line"; grep -h -e BLOCKED -e DENIED -e FORBIDDEN "$TMP/all.log"; }
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
