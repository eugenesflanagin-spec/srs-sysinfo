#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/cpu-cli-test.sh - sysreport-search cpu status | monitor | checks | mce (SRS 4.0 "see everything", chain C, task 12).
#
#   tests/cpu-cli-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST FAKE-SYSFS.SO        (make cpu-cli runs it)
#
# SAFETY: made-up hardware only. A scratch root (2 cores x 2 threads, a made-up ryzen_smu folder, a made-up kernel log) with
# SRS_TESTING=1, a scratch HOME / XDG_* / XDG_RUNTIME_DIR, and every run of the program under FAKE-SYSFS.SO, whose log must hold
# no BLOCKED / FORBIDDEN word (the real driver, MSR, EC and SMN are refused and logged there). The only GPU service ever asked
# is srs-burnerd's TEST build or tests/fake-srs-burnerd.py on a socket in the scratch folder. No load runs longer than 0.9 s a
# step (SRS_TEST_CPUSEE_SECS); the real-length checks are the owner's hands-on step. No stress, no benchmark, no SMU, no CO.
# Background helpers (a lock holder, the services) are ended by their own recorded PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
export ASAN_OPTIONS=${ASAN_OPTIONS:-verify_asan_link_order=0:abort_on_error=1:detect_leaks=0}   # (the test build of the service is sanitized)
BIN=${1:-}; BDT=${2:-}; SHIM=${3:-}
[ -x "$BIN" ] && [ -x "$BDT" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); BDT=$(abs "$BDT"); SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsc.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsc.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= HPID= K=
cleanup() { for p in $DPID $HPID $K; do kill "$p" 2>/dev/null; done; chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$HERE/private-runtime.sh" "$TMP"
mkdir -p "$HOME" "$XDG_STATE_HOME/srs" "$XDG_CACHE_HOME/srs"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has()   { grep -qF -- "$2" <<<"$1" && ok "$3" || { bad "$3"; printf '        wanted: %s\n        got:    %s\n' "$2" "$(head -c 600 <<<"$1")"; }; }
hasnt() { grep -qF -- "$2" <<<"$1" && { bad "$3"; printf '        did not want: %s\n' "$2"; } || ok "$3"; }
# hasx / hasntx TEXT LINE WHY: the same for a whole line (a check's title line; a terminal's \r is dropped first)
hasx()   { tr -d '\r' <<<"$1" | grep -qxF -- "$2" && ok "$3" || { bad "$3"; printf '        wanted the line: %s\n        got:    %s\n' "$2" "$(head -c 600 <<<"$1")"; }; }
hasntx() { tr -d '\r' <<<"$1" | grep -qxF -- "$2" && { bad "$3"; printf '        did not want the line: %s\n' "$2"; } || ok "$3"; }
# js TEXT EXPR: a strict-JSON parse (NaN / Infinity refused) and a Python test over d (the expressions are this test's own text, never input)
js() { python3 -I -c '
import json, sys
def no(c): raise ValueError("not JSON: " + c)
d = json.loads(sys.argv[1], parse_constant=no)
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 800 <<<"$1"; echo; }; }

# ---- the made-up machine -------------------------------------------------------------------------------------------------
R=$TMP/root; SMU=$R/sys/kernel/ryzen_smu_drv; PM=$TMP/pm
mkdir -p "$R/proc" "$R/run" "$SMU" "$TMP/run" "$TMP/etc/srs-burner"; chmod 755 "$TMP/etc/srs-burner"
printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\ncpu family\t: 25\nmodel\t\t: 97\nmodel name\t: Made-up CPU\n\n' >"$R/proc/cpuinfo"
# 2 cores x 2 threads: core 0 = CPUs 0,2 (rank 166), core 1 = CPUs 1,3 (rank 231: CPPC order is core 1, then core 0)
for i in 0 1 2 3; do
    d=$R/sys/devices/system/cpu/cpu$i; mkdir -p "$d/topology" "$d/cpufreq" "$d/cache/index3"
    echo $((i % 2)) >"$d/topology/core_id"; echo 0 >"$d/topology/physical_package_id"; echo 0 >"$d/topology/die_id"
    echo "$((i % 2)),$((i % 2 + 2))" >"$d/topology/thread_siblings_list"; echo 0 >"$d/cache/index3/id"
    echo $((i % 2 ? 5100000 : 4900000)) >"$d/cpufreq/scaling_cur_freq"
done
echo 166 >"$R/sys/devices/system/cpu/cpu0/cpufreq/amd_pstate_prefcore_ranking"; echo 231 >"$R/sys/devices/system/cpu/cpu1/cpufreq/amd_pstate_prefcore_ranking"
mkdir -p "$R/sys/class/hwmon/hwmon3"; echo k10temp >"$R/sys/class/hwmon/hwmon3/name"; echo Tctl >"$R/sys/class/hwmon/hwmon3/temp1_label"; echo 63000 >"$R/sys/class/hwmon/hwmon3/temp1_input"
echo 20 >"$SMU/codename"; head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; : >"$SMU/smn"; : >"$R/run/srs-smn.lock"
python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$PM" || bad "the sentinel fixture"
: >"$TMP/kmsg"
SOCK=$TMP/run/srs-burnerd.sock; CONF=$TMP/etc/srs-burner/srs-burnerd.conf; LOG=$TMP/hw.log
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
: >"$LOG"

# every run of the program is a test run on the made-up machine; the real service is never named
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_RSMU_DIR=$PM SRS_TEST_CPUSEE_KMSG=$TMP/kmsg SRS_TEST_CPUSEE_SECS=0.8 SRS_TEST_CPUSEE_PM_MIN_MS=100
export SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
export SRS_BASE_CLOCK_MHZ=100   # a made-up 100 MHz base: the result must not depend on this PC's real eCLK (the 104 cases below set their own)
cli() { timeout 120 env LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" "$@"; }
# run ARGS...: no terminal; output (stdout + stderr) in $out, status in $rc
run() { out=$(cli "$@" </dev/null 2>&1); rc=$?; }
want() {   # want RC "text" -- args
    local wrc=$1 txt=$2; shift 3
    run "$@"
    [ "$rc" = "$wrc" ] && grep -qiF -- "$txt" <<<"$out" && ok "$* -> $wrc, \"$txt\"" || { bad "$* -> $rc (want $wrc, \"$txt\")"; head -c 700 <<<"$out"; echo; }
}
REC=$XDG_STATE_HOME/srs/cpu-check-run.json
nosaved() { [ -z "$(ls "$XDG_CACHE_HOME/srs"/cpu-check-*.txt 2>/dev/null)" ]; }

echo "== the command and its usage errors (nothing starts)"
want 2 "usage" -- cpu
want 2 "unknown subcommand" -- cpu bogus
want 2 "unknown option" -- cpu monitor --bogus
want 2 "unknown option" -- cpu status --bogus
want 2 "which check" -- cpu checks
want 2 "unknown check" -- cpu checks bogus --yes
want 2 "--secs" -- cpu checks boost --yes --secs 0
want 2 "--secs" -- cpu checks boost --yes --secs abc
want 2 "--secs" -- cpu checks boost --yes --secs 601
want 2 "does not exist" -- cpu checks boost --yes --cores 9
want 2 "--cores" -- cpu checks boost --yes --cores 0,x
want 2 "--interval" -- cpu monitor --once --interval 0
want 2 "--interval" -- cpu monitor --once --interval x
want 2 "--count" -- cpu monitor --count 0
want 2 "do not go together" -- cpu monitor --json --csv
want 2 "--pm-index" -- cpu monitor --once --pm-index 9999
want 2 "--pm-index" -- cpu monitor --once --pm-index 5-3
want 2 "--pm-index" -- cpu monitor --once --pm-index abc
want 2 "--pm-index" -- cpu monitor --once --pm-index -1
run cpu monitor --help; [ $rc = 0 ] && has "$out" "cpu checks" "cpu monitor --help: usage, exit 0 (names every subcommand)" || bad "cpu monitor --help: $rc"
[ ! -e "$REC" ] && nosaved && ok "no check was started by any of them (no record, no saved table)" || bad "a check was started by a usage error"

echo "== status: no service, no terminal (one line per ability, and why)"
run cpu status
[ $rc = 0 ] && ok "status exits 0 (it only reports what can be read)" || bad "status exit $rc: $out"
has "$out" "ryzen_smu driver" "the driver"
has "$out" "0x540104" "the PM table version"
grep -E "^ *TDC limit +read$" <<<"$out" >/dev/null && ! grep -F "waits for a check on a real CPU" <<<"$out" >/dev/null && ok "the TDC limit row says read (checked); nothing waits for a check any more (C-1 commit, 2026-12-07)" || { bad "the TDC limit row"; head -40 <<<"$out"; }
grep -E "^ *SoC voltage \(VDDCR_SOC\).*read" <<<"$out" >/dev/null && ok "a mapped field is listed" || bad "the VDDCR_SOC row"
has "$out" "GPU service" "the service"
has "$out" "not set up" "no service: \"not set up\""
has "$out" "MSR CPUs passed" "MSR CPUs"
has "$out" "ec_sys" "ec_sys"
has "$out" "Machine checks" "the machine-check log"
has "$out" "Curve Optimizer" "the CO read"
hasnt "$out" "Unload it now" "no marker: no unload line"
run cpu status --json
jsok "$out" 'isinstance(d["driver"], dict) and isinstance(d["service"], dict) and "ec_sys" in d and "machine_checks" in d and "co" in d' "status --json parses and names its parts"
jsok "$out" 'd["service"]["state"] == "not-set-up"' "status --json: the service state word"
echo "== status never reads pm_table (a FIFO there would hang a read) or the real hardware"
mkdir -p "$TMP/pmfifo"; cp "$PM"/pm_table_version "$PM"/codename "$PM"/pm_table_size "$TMP/pmfifo/"; mkfifo "$TMP/pmfifo/pm_table"
out=$(SRS_RSMU_DIR=$TMP/pmfifo cli cpu status </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "$out" "0x540104" "status on a FIFO pm_table: answered without opening it" || bad "status opened pm_table (exit $rc)"
echo "== status with no driver, and in test mode without a made-up folder"
out=$(SRS_RSMU_DIR=$TMP/nodir cli cpu status </dev/null 2>&1); rc=$?
has "$out" "needs the ryzen_smu driver" "no driver: says so"
[ $rc = 3 ] && ok "  ... and exits 3, not 0 (not everything asked was read; the report is still printed)" || bad "status without the driver: exit $rc (want 3)"
out=$(SRS_RSMU_DIR=$TMP/nodir cli cpu status --json </dev/null 2>&1); rc=$?
[ $rc = 3 ] && jsok "$out" 'd["driver"]["state"] == "missing"' "status --json without the driver: exit 3, the JSON still printed" || bad "status --json without the driver: exit $rc (want 3)"
out=$(SRS_TEST_CPUSEE_KMSG_EPERM=1 cli cpu status </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "not checked" "an unreadable kernel log: exit 3 and \"not checked\"" || { bad "status with an unreadable kernel log: exit $rc (want 3)"; echo "$out" | tail -4; }
out=$(env -u SRS_RSMU_DIR "$BIN" cpu status </dev/null 2>&1); has "$out" "test mode: the real CPU is never read" "test mode, no folder: nothing real is read"

echo "== status: an older service (1.6), the test build service, the ec_sys marker"
python3 -I "$HERE/fake-srs-burnerd.py" "$TMP/run/old.sock" "$TMP/old.log" v16 >"$TMP/old.out" 2>&1 & HPID=$!
for i in $(seq 1 100); do [ -S "$TMP/run/old.sock" ] && break; sleep 0.05; done
out=$(SRS_BURNERD_SOCKET=$TMP/run/old.sock cli cpu status </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "$out" "older" "a 1.6 service: \"older\"" || bad "status with the 1.6 service: exit $rc"
for w in cpu-pm-read-v1 msr-read-v1 umc-read-v1 ec-read-v1; do has "$out" "$w" "  ... names $w"; done
kill "$HPID" 2>/dev/null; wait "$HPID" 2>/dev/null; HPID=
for c in 0 1; do mkdir -p "$R/dev/cpu/$c"; : >"$R/dev/cpu/$c/msr"; echo "0xC0010015 0x0000000009000011" >"$R/dev/cpu/$c/msr.fake"; done
python3 -I "$HERE/fdpass-launch.py" --socket "$SOCK" --file "$R/dev/cpu/0/msr:msr0" --file "$R/dev/cpu/1/msr:msr1" -- \
    env SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log \
    FAKE_SYSTEMCTL_DIR=$TMP/nonexistent LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BDT" >"$TMP/daemon.log" 2>&1 &
DPID=$!
for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
EC_SYS=$R/sys/module/ec_sys; MARK=$R/run/srs-ec-sys.loaded
SVC() { SRS_BURNERD_SOCKET=$SOCK cli "$@" </dev/null 2>&1; }
out=$(CPUDBG=1 SVC cpu status); rc=$?
[ $rc = 0 ] && ok "status with the test service: exit 0" || bad "status with the service: exit $rc"
has "$out" "running" "the service runs"
for w in cpu-pm-read-v1 msr-read-v1 umc-read-v1 ec-read-v1; do grep -E "$w.*yes" <<<"$out" >/dev/null && ok "  ... $w: yes" || { bad "  ... $w: yes"; grep -F "$w" <<<"$out"; }; done
hasnt "$out" "older" "a current service is not called older"
grep -E "MSR CPUs passed.*2" <<<"$out" >/dev/null && ok "MSR CPUs passed: 2 (what systemd handed the service)" || { bad "MSR CPUs passed"; grep -F "MSR CPUs" <<<"$out"; }
jsok "$(SVC cpu status --json)" 'd["service"]["state"] == "running" and d["service"]["msr_cpus"] == 2 and all(d["service"]["capabilities"][w] for w in ("cpu-pm-read-v1","msr-read-v1","umc-read-v1","ec-read-v1"))' "status --json: running, 2 MSR CPUs, the four words"
echo "-- ec_sys: loaded or not, and whose"
has "$out" "not loaded" "no ec_sys: not loaded"
mkdir -p "$EC_SYS/parameters"; echo N >"$EC_SYS/parameters/write_support"
out=$(SVC cpu status); hasnt "$out" "Unload it now" "ec_sys loaded, no marker: no unload line"
echo $(( $(stat -c %i "$R/sys/module") + 7 )) >"$MARK"
out=$(SVC cpu status); hasnt "$out" "Unload it now" "a marker naming another ec_sys instance: no unload line"
: >"$MARK"
out=$(SVC cpu status); hasnt "$out" "Unload it now" "an empty marker: no unload line"
stat -c %i "$EC_SYS" >"$MARK"
out=$(SVC cpu status)
last=$(grep -v '^[[:space:]]*$' <<<"$out" | tail -1)
[ "$last" = "SRS loaded the EC reader for this view. Unload it now: pkexec srs-root --ec-sys unload" ] && ok "SRS's own marker: the last line is the unload line" || { bad "the unload line (last line: $last)"; tail -5 <<<"$out"; }
jsok "$(SVC cpu status --json)" 'd["ec_sys"]["loaded_by_srs"] is True and d["ec_sys"]["unload"] == "pkexec srs-root --ec-sys unload"' "status --json: loaded_by_srs and the unload command"
rm -rf "$EC_SYS"
out=$(SVC cpu status); hasnt "$out" "Unload it now" "a marker left with no module: no unload line"
rm -f "$MARK"
kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=

echo "== monitor: one sample"
run cpu monitor --once --json
[ $rc = 0 ] && ok "monitor --once --json: exit 0" || bad "monitor --once --json: exit $rc: $out"
jsok "$out" 'd["pm_ok"] == 1 and len(d["cores"]) == 2 and d["limiter"] == "none" and "pm_age_s" in d' "the line parses (strict JSON): pm_ok, 2 cores"
jsok "$out" 'all(f["state"] in ("ok","not_read","not_mapped","out_of_range") for f in d["fields"]) and [f for f in d["fields"] if f["key"] == "ppt"][0]["state"] == "ok"' "PPT reads \"ok\" (confirmed at C-1, no hook needed)"
run cpu monitor --once
[ $rc = 0 ] && has "$out" "CPU Monitor" "text: the CPU Monitor page" || bad "monitor --once text: $rc"
run cpu monitor --once --csv
[ $rc = 0 ] && [ "$(wc -l <<<"$out")" = 3 ] && head -1 <<<"$out" | grep -q "^t_s,.*core,cpu" && ok "csv: a header and one row per core" || { bad "csv: $rc"; echo "$out"; }
out=$(cli cpu monitor --once --json </dev/null 2>&1); rc=$?
[ $rc = 0 ] && jsok "$out" 'd["limiter"] == "none"' "json: all four limits read (C-1), none near: \"none\"" || bad "limiter json: $rc"
out=$(cli cpu monitor --once --csv </dev/null 2>&1); rc=$?
[ $rc = 0 ] && [ "$(sed -n 2p <<<"$out" | cut -d, -f3)" = "none" ] && ok "csv: the limiter column says none" || { bad "limiter csv"; echo "$out" | head -3; }
run cpu monitor --once --csv --pm-index 3
has "$out" "raw" "csv with --pm-index: the raw values are labelled (a comment line)"
echo "== monitor: --interval below 1 s is clamped, never more PM table reads (PLATYPUS)"
out=$(timeout 60 env -u SRS_TEST_CPUSEE_PM_MIN_MS LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" cpu monitor --count 2 --interval 0.2 --json 2>"$TMP/err" </dev/null); rc=$?
[ $rc = 0 ] && [ "$(wc -l <<<"$out")" = 2 ] && ok "--count 2 --interval 0.2: two samples, exit 0" || { bad "--count 2: exit $rc, lines $(wc -l <<<"$out")"; echo "$out"; }
grep -q "1 s" "$TMP/err" && grep -q "PM table" "$TMP/err" && ok "the clamp is said on stderr (the reason: the PM table is read at most once a second)" || { bad "the clamp note"; cat "$TMP/err"; }
python3 -I - "$out" <<'PY' && ok "the two samples are at least 1 s apart and both read the table fresh (pm_age_s 0)" || bad "the samples' spacing or age"
import json, sys
a, b = (json.loads(l) for l in sys.argv[1].splitlines())
assert b["t_s"] - a["t_s"] >= 0.95, b["t_s"] - a["t_s"]
assert a["pm_age_s"] == 0 and b["pm_age_s"] == 0, (a["pm_age_s"], b["pm_age_s"])
PY
echo "== monitor --pm-index: raw floats, labelled, not interpreted"
run cpu monitor --once --pm-index 3,7,62-63
[ $rc = 0 ] && ok "--pm-index 3,7,62-63: exit 0" || bad "--pm-index: exit $rc"
has "$out" "raw, not interpreted" "labelled \"raw, not interpreted\""
for k in "3" "7" "62" "63"; do grep -E "^ *\[$k\] +" <<<"$out" >/dev/null && ok "  ... index $k is listed" || bad "  ... index $k is not listed"; done
grep -E "^ *\[3\] +53\b" <<<"$out" >/dev/null && grep -E "^ *\[63\] +73\b" <<<"$out" >/dev/null && ok "  ... the table's own values (53, 73)" || { bad "the raw values"; grep -E '^ *\[' <<<"$out"; }
[ "$(grep -cE '^ *\[[0-9]+\] ' <<<"$out")" = 4 ] && ok "  ... exactly those four" || bad "the number of raw rows"
run cpu monitor --once --json --pm-index 3,7,62-63
jsok "$out" '[r["index"] for r in d["raw"]["values"]] == [3,7,62,63] and d["raw"]["values"][0]["value"] == 53.0 and d["raw"]["label"] == "raw, not interpreted"' "--json: raw.values for those indices, label \"raw, not interpreted\""
jsok "$out" 'all(r["bits"].startswith("0x") for r in d["raw"]["values"]) and [f for f in d["fields"] if f["key"] == "ppt"][0]["state"] == "ok"' "  ... the bits are given, and PPT (index 3) reads \"ok\" in the same output"
python3 -I - "$PM" "$TMP/pmnan" <<'PY'
import shutil, struct, sys
shutil.copytree(sys.argv[1], sys.argv[2])
f = open(sys.argv[2] + "/pm_table", "r+b")
f.seek(5 * 4); f.write(struct.pack("<I", 0x7FC00000)); f.write(struct.pack("<I", 0x7F800000)); f.close()
PY
out=$(SRS_RSMU_DIR=$TMP/pmnan cli cpu monitor --once --json --pm-index 5,6 </dev/null 2>&1); rc=$?
[ $rc = 0 ] && jsok "$out" 'd["raw"]["values"][0]["value"] is None and d["raw"]["values"][1]["value"] is None and d["raw"]["values"][0]["bits"] == "0x7FC00000"' "a NaN / infinity in the table: null in --json (still strict JSON), the bits kept" || bad "NaN: exit $rc: $out"
out=$(SRS_RSMU_DIR=$TMP/pmnan cli cpu monitor --once --pm-index 5 </dev/null 2>&1); has "$out" "not a number" "  ... and in text, said"
echo "== (release fix) BIOS \"Motherboard\" limits: PPT / TDC / EDC at the raw word 0x447A0001 (1000.00006), Tctl 89 C"
python3 -I - "$PM" "$TMP/pmmb" <<'PY'
import shutil, struct, sys
shutil.copytree(sys.argv[1], sys.argv[2])
f = open(sys.argv[2] + "/pm_table", "r+b")
for i in (2, 8, 61):
    f.seek(i * 4); f.write(struct.pack("<I", 0x447A0001))
f.seek(10 * 4); f.write(struct.pack("<f", 89.0)); f.close()
PY
out=$(SRS_RSMU_DIR=$TMP/pmmb cli cpu monitor --once </dev/null 2>&1); rc=$?
[ $rc = 0 ] && ok "monitor --once: exit 0" || bad "monitor --once: exit $rc"
hasnt "$out" "out of range" "  ... no \"out of range\" (the limits read as numbers)"
for r in "Package power (PPT)" "Current (TDC)" "Peak current (EDC)"; do
    l=$(grep -F -- "$r " <<<"$out" | head -1)
    [[ "$l" == *"of 1000 "* && "$l" != *"not read"* && "$l" != *"not known"* ]] && ok "  ... \"$l\"" || bad "  ... the $r row: '$l'"
done
has "$out" "of 1000 W" "  ... PPT: of 1000 W"; has "$out" "of 1000 A" "  ... TDC / EDC: of 1000 A"
hasnt "$out" "1 of 4 read" "  ... Held back by is not \"1 of 4 read\""
out=$(SRS_RSMU_DIR=$TMP/pmmb cli cpu monitor --once --json </dev/null 2>&1); rc=$?
[ $rc = 0 ] && jsok "$out" 'all([f for f in d["fields"] if f["key"] == k][0]["state"] == "ok" for k in ("ppt_limit", "tdc_limit", "edc_limit", "thm_limit")) and all(d["use"][k] is not None for k in ("ppt", "tdc", "edc", "thm"))' \
    "  ... --json: the four limit fields \"ok\" and use.ppt / tdc / edc / thm all numbers (4 of 4)" || bad "--json: exit $rc: $(head -c 400 <<<"$out")"
echo "== monitor --pm-index sends no SMU message beyond the PM table read (the CO is read only by a plain monitor)"
for i in 0 1 2 3; do printf '0x00%d00000 -25\n' "$i"; done >"$SMU/fake_co"
python3 -I "$HERE/fdpass-launch.py" --socket "$SOCK" --file "$R/dev/cpu/0/msr:msr0" -- \
    env SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log \
    FAKE_SYSTEMCTL_DIR=$TMP/nonexistent LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$TMP/co.log "$BDT" >"$TMP/daemon-co.log" 2>&1 &
DPID=$!
for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon-co.log" 2>/dev/null && [ -S "$SOCK" ] && break; sleep 0.05; done
: >"$TMP/co.log"
out=$(SRS_BURNERD_SOCKET=$SOCK cli cpu monitor --once --pm-index 3 </dev/null 2>&1); rc=$?
[ $rc = 0 ] && ok "--pm-index with the service running: exit 0" || bad "--pm-index with the service: exit $rc"
grep -q "0xD5" "$TMP/co.log" && bad "--pm-index sent an SMU CO message (0xD5)" || ok "--pm-index: no 0xD5 message in the fake's log"
out=$(SRS_BURNERD_SOCKET=$SOCK cli cpu monitor --once </dev/null 2>&1)
grep -q "0xD5" "$TMP/co.log" && ok "a plain monitor still reads the CO (0xD5 seen: the test can tell)" || bad "a plain monitor read no CO (the check above proves nothing)"
kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
echo "== monitor: nothing to read is never a clean sample"
out=$(SRS_RSMU_DIR=$TMP/nodir cli cpu monitor --once --pm-index 3 </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "needs the ryzen_smu driver" "no driver, --pm-index: exit 3 with the reason" || bad "no driver --pm-index: exit $rc: $out"
out=$(SRS_RSMU_DIR=$TMP/nodir cli cpu monitor --once --json </dev/null 2>&1); rc=$?
[ $rc = 3 ] && jsok "$out" 'd["pm_ok"] == 0 and "ryzen_smu" in d["pm_why"]' "no driver, plain sample: exit 3, pm_ok false with the reason (partial is not clean)" || bad "no driver sample: exit $rc: $out"
if [ "$(id -u)" != 0 ]; then
    cp -r "$PM" "$TMP/pm000"; chmod 000 "$TMP/pm000/pm_table"
    out=$(SRS_RSMU_DIR=$TMP/pm000 cli cpu monitor --once --pm-index 3 </dev/null 2>&1); rc=$?
    [ $rc = 3 ] && has "$out" "not readable as this user" "pm_table unreadable, no service (test mode, no socket): exit 3, the reason" || bad "unreadable pm_table: exit $rc: $out"
    chmod 644 "$TMP/pm000/pm_table"
fi
echo "== monitor: Ctrl+C ends it (exit 0), SIGTERM too"
SRS_TEST_CPUSEE_PM_MIN_MS=100 "$DFLSIG" INT,TERM env LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" cpu monitor --json >"$TMP/mon.out" 2>&1 </dev/null & K=$!
for i in $(seq 1 60); do [ "$(wc -l <"$TMP/mon.out")" -ge 2 ] && break; sleep 0.1; done
kill -INT $K; wait $K; rc=$?; K=
[ $rc = 0 ] && [ "$(wc -l <"$TMP/mon.out")" -ge 2 ] && ok "default interval, until Ctrl+C: two or more samples, SIGINT -> exit 0" || { bad "monitor until Ctrl+C: exit $rc"; cat "$TMP/mon.out"; }

echo "== mce: counts, restricted log, lost lines"
mkrec() {
python3 -I - "$1" "$2" <<'PY2'
import sys
seq = int(sys.argv[2])
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY2
}
mkrec "$HERE/fixtures/mce-zen4-mixed.txt" 0 >|"$TMP/kmsg-mixed"
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 1 ] && has "$out" "Corrected errors  5" "the fixture has errors: exit 1, with the counts" || { bad "mce on the fixture: exit $rc"; head -20 <<<"$out"; }
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mixed SRS_TEST_CPUSEE_KMSG_EPERM=1 cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 3 ] && grep -qiF "not checked: " <<<"$out" && ok "a restricted log: exit 3, \"not checked: ...\"" || { bad "mce restricted: exit $rc"; head -20 <<<"$out"; }
out=$(cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "$out" "no machine-check errors in the kernel log since boot" "a fully read, empty log: exit 0" || bad "mce on an empty log: exit $rc: $out"
out=$(SRS_TEST_CPUSEE_KMSG_OVERRUN=1 cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "errors may have been missed" "lost lines and no error seen: exit 3, never clean" || bad "mce with lost lines: exit $rc: $out"
mkrec "$HERE/fixtures/mce-zen4-mixed.txt" 1234 >|"$TMP/kmsg-wrapped"
: >"$TMP/kmsg-wrapped-empty"; printf '6,1234,1,-;nothing to see\n' >"$TMP/kmsg-wrapped-empty"
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-empty cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "since the oldest kernel line still kept" "a wrapped log and no error seen: exit 3, not \"since boot\"" || bad "mce, wrapped: exit $rc: $out"
# 4.0.1 (owner note n4): a wrapped log completed from the systemd journal - through a stand-in journalctl only (never the real one)
# (the stand-ins' shell runs without fake-sysfs.so: bash itself opens /dev/tty at its start, which the fake logs as BLOCKED)
printf '#!/usr/bin/env -S -u LD_PRELOAD /bin/sh\ncat "%s"\n' "$TMP/journal.json" >|"$TMP/journalctl-standin"; chmod 755 "$TMP/journalctl-standin"
printf '#!/usr/bin/env -S -u LD_PRELOAD /bin/sh\nexit 0\n' >|"$TMP/journalctl-none"; chmod 755 "$TMP/journalctl-none"
printf '6,1234,5000000,-;nothing to see\n' >|"$TMP/kmsg-wrapped-late"
{ echo '{"MESSAGE":"Linux version 0.0 (made up)","PRIORITY":"5","_SOURCE_MONOTONIC_TIMESTAMP":"0"}'
  echo '{"MESSAGE":"a later line","PRIORITY":"6","_SOURCE_MONOTONIC_TIMESTAMP":"9000000"}'; } >|"$TMP/journal.json"
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-late SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-standin cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 0 ] && has "$out" "since boot (the kernel log has wrapped, so its earlier lines were read from the systemd journal)" "n4: a wrapped log, the journal from the boot's first line: exit 0, since boot, and which source" || bad "mce, wrapped + journal: exit $rc: $out"
has "$out" "no machine-check errors since boot (in the kernel log and the systemd journal)" "  ... the clean line names both sources"
python3 -I - "$HERE/fixtures/mce-zen4-mixed.txt" >>"$TMP/journal.json" <<'PY2'
import json, sys
i = 0
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print(json.dumps({"MESSAGE": l, "PRIORITY": "4", "_SOURCE_MONOTONIC_TIMESTAMP": str(100000 + i * 1000)})); i += 1
PY2
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-late SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-standin cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 1 ] && has "$out" "Corrected errors  5" "n4: machine checks only in the journal's older lines: counted (exit 1, the fixture's 5 corrected)" || { bad "mce, journal's older lines: exit $rc"; head -20 <<<"$out"; }
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-late SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-none cli cpu mce </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "since the oldest kernel line still kept" "n4: a journal this user cannot read: still exit 3, since the oldest kept line" || bad "mce, no journal: exit $rc: $out"
has "$out" "systemd-journal" "  ... and it says why (the systemd-journal group)"
out=$(SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-late SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-standin cli cpu status --json </dev/null 2>&1); rc=$?
jsok "$out" 'd["machine_checks"]["journal"] is True and d["machine_checks"]["wrapped"] is False and d["machine_checks"]["errors_since_boot"] >= 5' "n4: cpu status --json: journal true, wrapped false, the journal's errors counted"
cp "$TMP/kmsg-mixed" "$TMP/kmsg-follow"
SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-follow SRS_TEST_CPUSEE_QUIET_MS=200 timeout 12 env LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" cpu mce --follow >"$TMP/follow.out" 2>&1 </dev/null & K=$!
for i in $(seq 1 40); do grep -q "Following the kernel log" "$TMP/follow.out" 2>/dev/null && break; sleep 0.25; done
kill -TERM $K; wait $K; rc=$?; K=
[ $rc = 1 ] && ok "--follow ended by SIGTERM with errors seen: exit 1" || bad "--follow: exit $rc"

echo "== checks: nothing starts without a yes"
want 2 "needs --yes when not run in a terminal" -- cpu checks stretch
[ ! -e "$REC" ] && nosaved && ok "  ... and nothing ran" || bad "stretch without --yes ran"
want 2 "needs --yes when not run in a terminal" -- cpu checks boost
want 2 "needs --yes when not run in a terminal" -- cpu checks vf
want 2 "needs --yes when not run in a terminal" -- cpu checks efficiency
[ ! -e "$REC" ] && nosaved && ok "  ... none of them ran" || bad "a check ran without --yes"

echo "== checks boost --yes --secs 1: the table, saved"
run cpu checks boost --yes --secs 1
[ $rc = 0 ] && ok "boost on the 2 x 2 made-up CPU: exit 0" || bad "boost: exit $rc"
hasx "$out" "Boost by core count" "the table's title"
[ "$(grep -cE '^[12] +[0-9]' <<<"$out")" = 2 ] && ok "a 2-row table (1 and 2 busy cores)" || { bad "the boost rows"; echo "$out"; }
sv=$(ls "$XDG_CACHE_HOME/srs"/cpu-check-*.txt 2>/dev/null | head -1)
[ -n "$sv" ] && grep -q "Busy cores" "$sv" && has "$out" "$sv" "saved to ~/.cache/srs/cpu-check-*.txt, and the path is printed" || bad "the saved table"
grep -q '"boost"' "$REC" 2>/dev/null && ok "the run record keeps the result" || bad "the run record"
hasnt "$out" "Core Cycler" "no other load named"
echo "== exit codes follow the result (never cleaner)"
out=$(SRS_TEST_CYCLER_FAULT=int cli cpu checks boost --yes </dev/null 2>&1); rc=$?
[ $rc = 1 ] && has "$out" "WRONG RESULT" "a wrong result: exit 1" || { bad "a wrong result: exit $rc"; echo "$out" | tail -8; }
out=$(SRS_TEST_CPUSEE_KMSG_EPERM=1 cli cpu checks boost --yes </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "not watched" "machine checks not watched (restricted log): exit 3, never clean" || { bad "unwatched machine checks: exit $rc"; echo "$out" | tail -8; }
has "$out" "Machine checks: not watched for all of the run, so SRS cannot say there were none." "  ... (4.0.1, n5) the run's line says not watched"
# (4.3 review M5) a joined warning longer than 200 characters is printed ONCE while the check runs: the command keeps the
# last warning it printed in a buffer as long as the warning itself. Kept in 200 bytes it never compared equal again, and
# the same line came out ten times a second for the whole check. Made up here from two parts: machine checks not watched (a
# restricted log) and another program's use, with a made-up figure 61 digits long (1e60 %) to make the line long enough.
# The line comes out twice in all: once as it happens and once more with the result at the end
out=$(timeout 120 nice -n 19 env SRS_TEST_CPUSEE_KMSG_EPERM=1 SRS_TEST_CPUSEE_OTHER_PCT=1e60 \
          LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" cpu checks boost --yes </dev/null 2>&1); rc=$?
longw=$(grep '^Warning: ' <<<"$out" | awk '{ if (length($0) > length(l)) l = $0 } END { print l }')
[ "${#longw}" -gt 209 ] && grep -q 'machine checks are not watched' <<<"$longw" && grep -q 'another program is using [0-9]\{55,\} % CPU' <<<"$longw" \
    && ok "a joined warning of $((${#longw} - 9)) characters (not watched; another program's use) is made" || bad "the joined warning is not longer than 200 characters: '$longw'"
nlive=$(sed '/^$/,$d' <<<"$out" | grep -cxF -- "$longw")   # (the steps and warnings as they happen end at the first empty line)
[ "$nlive" = 1 ] && ok "  ... and it is printed once while the check runs" || bad "the joined warning was printed $nlive times while the check ran, want 1"
[ "$(grep -cxF -- "$longw" <<<"$out")" = 2 ] && ok "  ... and once more with the result (2 in all)" || bad "the joined warning is in the output $(grep -cxF -- "$longw" <<<"$out") times, want 2 (once live, once with the result)"
hasnt "$out" "none during the run" "  ... and never \"none\""
out=$(cli cpu checks stretch --yes </dev/null 2>&1); rc=$?
[ $rc != 2 ] && hasx "$out" "Clock stretch & frequency" "stretch: the table is printed (clk_req = 317+i is mapped at C-1, so the request is read)" && hasnt "$out" "not available in 4.0" "  ... and it no longer says \"not available in 4.0\"" \
    || { bad "stretch: exit $rc"; echo "$out" | tail -12; }
has "$out" "One core at a time, best-ranked core first (the CPPC order" "  ... (4.0.1, n6) it says the cores come best-ranked first"
has "$out" "Machine checks: none during the run." "  ... (4.0.1, n5) and that there were no machine checks (an empty made-up log)"
out=$(SRS_TEST_CPUSEE_EFF_LAX=1 cli cpu checks efficiency --yes </dev/null 2>&1); rc=$?
[ $rc = 0 ] && hasx "$out" "Efficiency" "efficiency with no hook: PPT is confirmed at C-1, so it runs, exit 0 with a score" || { bad "efficiency without the hook: exit $rc"; echo "$out" | tail -12; }
has "$out" "Machine checks: none during the run." "  ... (4.0.1, n5) the Efficiency result says \"Machine checks: none during the run.\""
hasnt "$out" "confirmed at the owner's check (C-1)" "  ... and no C-1 refusal words"
out=$(cli cpu checks vf --yes </dev/null 2>&1); rc=$?
[ $rc = 0 ] && hasx "$out" "V/F picture" "vf: runs, exit 0" || { bad "vf: exit $rc"; echo "$out" | tail -12; }
has "$out" "Machine checks: none during the run." "  ... (4.0.1, owner note n5) the V/F result says \"Machine checks: none during the run.\""
echo "== eCLK 104: the PM clock is 100 MHz based (C-1), so it is scaled and the result is firm (exit 0)"
out=$(SRS_BASE_CLOCK_MHZ=104 cli cpu checks vf --yes </dev/null 2>&1); rc=$?
[ $rc = 0 ] && hasx "$out" "V/F picture" "vf at eCLK 104: exit 0, a table" || { bad "vf at eCLK 104: exit $rc (want 0)"; echo "$out" | tail -6; }
hasnt "$out" "unconfirmed" "  ... no \"unconfirmed\" basis words (the basis is decided)"
out=$(SRS_BASE_CLOCK_MHZ=104 SRS_TEST_CPUSEE_EFF_LAX=1 cli cpu checks efficiency --yes </dev/null 2>&1); rc=$?
[ $rc = 0 ] && ok "efficiency at eCLK 104: exit 0" || { bad "efficiency at eCLK 104: exit $rc (want 0)"; echo "$out" | tail -6; }

echo "== boost where no core clock could be read is not a clean run"
cp -r "$R" "$TMP/root-noclk" 2>/dev/null; rm -f "$TMP"/root-noclk/sys/devices/system/cpu/cpu*/cpufreq/scaling_cur_freq
out=$(SRS_TEST_SYSFS_ROOT=$TMP/root-noclk SRS_RSMU_DIR=$TMP/nodir cli cpu checks boost --yes </dev/null 2>&1); rc=$?
[ $rc = 3 ] && has "$out" "no core clock could be read" "boost with no clock readable: exit 3 with the reason" || { bad "boost with no clock: exit $rc"; echo "$out" | tail -8; }
hasnt "$out" "done, nothing found" "  ... never \"done, nothing found\""
rm -rf "$TMP/root-noclk"
echo "== the load gate: a refusal exits 3 with its words"
holdflock() {   # holdflock NAME: a child takes flock on the run lock NAME (as run_record.c does) until killed
    rm -f "$TMP/ready"
    python3 -I -c 'import fcntl, sys, time
f = open(sys.argv[1], "w"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/$1" "$TMP/ready" & K=$!
    for i in $(seq 1 60); do [ -e "$TMP/ready" ] && return 0; sleep 0.1; done
    bad "the holder of $1 did not start"
}
release() { [ -n "$K" ] && { kill "$K" 2>/dev/null; wait "$K" 2>/dev/null; }; K=; }
holdflock core-cycler.lock
snap() { ls "$XDG_CACHE_HOME/srs"/cpu-check-*.txt 2>/dev/null; cksum <"$REC" 2>/dev/null; }   # the saved tables and the run record
before=$(snap)
run cpu checks boost --yes
[ $rc = 3 ] && has "$out" "Core Cycler" "core-cycler.lock held by another process: exit 3, names the Core Cycler" || { bad "core-cycler.lock: exit $rc"; echo "$out"; }
hasntx "$out" "Boost by core count" "  ... no table, nothing ran"
# 4.2.1 (Fable 4.1.0 M-5b): the whole-line match above cannot see a status line that names the check (one that started and
# died before its table); the refusal never names it, so no line may, and no table is saved and the run record is unchanged
hasnt "$out" "Boost by core count" "  ... no line names the check (nothing started)"
[ "$(snap)" = "$before" ] && ok "  ... no table saved, the run record unchanged" || bad "a refused check saved a table or changed the run record"
release
holdflock cpu-check.lock
run cpu checks boost --yes
[ $rc = 3 ] && has "$out" "CPU check" "a second CPU check (cpu-check.lock held): exit 3" || { bad "cpu-check.lock: exit $rc"; echo "$out"; }
release
rm -f "$XDG_STATE_HOME/srs"/cpu-check.lock
sleep 600 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
run cpu checks boost
[ $rc = 3 ] && has "$out" "another SRS benchmark (Crypto Benchmark" "bench.lock held, no terminal, no --yes: exit 3 with the Ask words (not 2: the gate is looked at first)" || { bad "bench.lock, no --yes: exit $rc"; echo "$out"; }
hasnt "$out" "needs --yes" "  ... not the \"needs --yes\" words"
run cpu checks boost --yes --secs 1
[ $rc = 0 ] && hasx "$out" "Boost by core count" "bench.lock held and --yes: it starts (asked = 1), exit 0" || { bad "bench.lock with --yes: exit $rc"; echo "$out" | head; }
has "$out" "another SRS benchmark" "  ... and the other load is named first"
release; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== at a terminal: the question, and a No starts nothing"
rm -f "$REC" "$XDG_CACHE_HOME/srs"/cpu-check-*.txt
pty() {   # pty ANSWERS ENV PROGRAM ARGS...: the program on a pseudo-terminal; each "[y/N]" it prints is answered with the next of ANSWERS
          # (comma separated, e.g. y,n); prints its output, exits with its status
    python3 -I -c '
import os, pty, select, sys, time
answers, env, args = sys.argv[1].split(","), sys.argv[2], sys.argv[3:]
pid, fd = pty.fork()
if pid == 0:
    for kv in env.split():
        k, v = kv.split("=", 1); os.environ[k] = v
    os.execv(args[0], args)
buf = b""; sent = 0; t0 = time.time()
while time.time() - t0 < 60:
    r, _, _ = select.select([fd], [], [], 0.2)
    if r:
        try: d = os.read(fd, 4096)
        except OSError: break
        if not d: break
        buf += d
    if sent < len(answers) and buf.count(b"[y/N]") > sent:
        os.write(fd, (answers[sent] + "\n").encode()); sent += 1
sys.stdout.write(buf.decode("utf-8", "replace"))
_, st = os.waitpid(pid, 0)
sys.exit(os.waitstatus_to_exitcode(st))' "$@"
}
PYENV="LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG"
out=$(pty n "$PYENV" "$BIN" cpu checks boost 2>&1); rc=$?
[ $rc = 2 ] && has "$out" "Save your work first. Start? [y/N]" "the question names the load and asks [y/N]; No: exit 2" || { bad "answering No: exit $rc"; echo "$out"; }
has "$out" "about" "  ... with its length (\"about N minutes\")"
[ ! -e "$REC" ] && nosaved && ok "  ... and nothing ran" || bad "answering No ran a check"
out=$(pty y "$PYENV" "$BIN" cpu checks boost --secs 1 2>&1); rc=$?
[ $rc = 0 ] && hasx "$out" "Boost by core count" "answering y: it runs, exit 0" || { bad "answering y: exit $rc"; echo "$out" | tail -8; }
sleep 600 & K=$!
echo "$K Crypto Benchmark" >|"$SRS_TEST_BENCH_LOCK"
rm -f "$REC"
out=$(pty y,n "$PYENV" "$BIN" cpu checks boost 2>&1); rc=$?
[ $rc = 2 ] && ok "  ... No to the second question: exit 2" || bad "Start anyway? answered No: exit $rc"
has "$out" "another SRS benchmark (Crypto Benchmark" "bench.lock held at a terminal: the other load is named"
has "$out" "Start anyway? [y/N]" "  ... and it asks \"Start anyway? [y/N]\""
[ ! -e "$REC" ] && ok "  ... No to either question starts nothing" || bad "a No still ran the check"
release; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== Ctrl+C stops a check: exit 130, \"stopped\", the rows so far"
rm -f "$XDG_CACHE_HOME/srs"/cpu-check-*.txt
SRS_TEST_CPUSEE_SECS=0.9 "$DFLSIG" INT,HUP,TERM env LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" cpu checks boost --yes --secs 1 </dev/null >"$TMP/c1.out" 2>&1 & K=$!
for i in $(seq 1 80); do grep -q "step 1 of 2" "$TMP/c1.out" 2>/dev/null && break; sleep 0.05; done
kill -INT $K; wait $K; rc=$?; K=
[ $rc = 130 ] && ok "SIGINT: exit 130" || { bad "SIGINT: exit $rc"; cat "$TMP/c1.out"; }
grep -qi "stopped" "$TMP/c1.out" && ok "  ... and it says stopped" || bad "no \"stopped\""
echo "== a SIGTERM stops it the same way"
SRS_TEST_CPUSEE_SECS=0.9 "$DFLSIG" INT,HUP,TERM env LD_PRELOAD=$SHIM FAKE_SYSFS_ROOT=$R FAKE_SYSFS_LOG=$LOG "$BIN" cpu checks boost --yes --secs 1 </dev/null >"$TMP/c2.out" 2>&1 & K=$!
for i in $(seq 1 80); do grep -q "step 1 of 2" "$TMP/c2.out" 2>/dev/null && break; sleep 0.05; done
kill -TERM $K; wait $K; rc=$?; K=
[ $rc = 130 ] && ok "SIGTERM: exit 130" || { bad "SIGTERM: exit $rc"; cat "$TMP/c2.out"; }

echo "== the made-up hardware only"
if grep -q -e BLOCKED -e FORBIDDEN -e DENIED "$LOG"; then bad "the fake's log holds BLOCKED / FORBIDDEN / DENIED"; grep -n -B3 -e BLOCKED -e FORBIDDEN -e DENIED "$LOG" | head -20; else ok "no BLOCKED / FORBIDDEN / DENIED in the fake's log"; fi
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "cpu-cli-test: FAILED"
exit $fail
