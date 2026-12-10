#!/usr/bin/env bash
# tests/live-note-search-test.sh - 4.0 chain D Task 16: an SRS Burner search report (gpu_tune_run.c) ends with the one "live CPU settings in
# effect" line when a CPU Tuning session is live, and is as before when none is. One made-up root holds BOTH a made-up graphics card (as
# tests/burner-search-test.sh) and a made-up 8-core CPU with the made-up SMU (as tests/cpu-tune-cli-test.sh); srs-burnerd's D TEST build serves
# both. The search's step test is the scripted one (tests/fake-step.sh): no GPU load of any kind. The CPU session is held by a profile apply of
# core 3 CO -28 and PPT 120 W (two seconds a "minute").
#
#   tests/live-note-search-test.sh SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ
#
# SAFETY: a scratch ROOT, HOME, XDG_* and runtime folders; the real service, SMU, /sys and /dev/kmsg are never touched; no sudo, no pkexec;
# helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}; SBIN=${2:-}; SHIM=${3:-}; FCF=${4:-}
[ -x "$SRS" ] && [ -x "$SBIN" ] && [ -f "$SHIM" ] && [ -x "$FCF" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-DTEST FAKE-SYSFS.SO FAKE-CPUFREQ"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); SBIN=$(abs "$SBIN"); SHIM=$(abs "$SHIM"); FCF=$(abs "$FCF")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsln.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsln.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=; P=
cleanup() {
    [ -n "$P" ] && kill -9 "$P" 2>/dev/null
    [ -f "$TMP/step.pids" ] && while read -r p; do grep -qa fake-step "/proc/$p/cmdline" 2>/dev/null && kill -9 "$p" 2>/dev/null; done <"$TMP/step.pids"
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"
}
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME/srs"
printf '[SRSDEF]\nGPU Tuning Agreement=1, 2026-11-25\nCPU Tuning Agreement=%s, 2026-12-09\n' "$("$SBIN" --cpu-agreement-version)" >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
R=$TMP/root; LOG=$TMP/writes.log; SMU=$R/sys/kernel/ryzen_smu_drv; ST=$TMP/state; PMT=$SMU/pm_table
D0=$R/sys/class/drm/card0/device; H0=$D0/hwmon/hwmon4
SOCK=$TMP/run/srs-burnerd.sock; KM=$TMP/kmsg; KK=$TMP/kmsg-kept
CONF=$TMP/etc/srs-burner/srs-burnerd.conf; CPUC=$TMP/etc/srs-burner/cpu.conf
PROFDIR=$XDG_CONFIG_HOME/srs/cpu-profiles
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$ST"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$ST"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$ST SRS_BURNERD_TEST_UEVENTS=$TMP/uevents
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export SRS_TEST_BENCH_LOCK=$TMP/bench.lock SRS_TEST_CPUTUNE_MINUTE_S=2 SRS_TEST_CPUTUNE_HB_MS=500
export SRS_TEST_CPUTUNE_KMSG=$KM SRS_TEST_CPUTUNE_KMSG_KEPT=$KK SRS_TEST_CPUTUNE_QUIET_MS=1500 SRS_TEST_CPUSEE_PM_MIN_MS=0
export SRS_TEST_STEP_CMD=$HERE/fake-step.sh FAKE_STEP_PLAN=$TMP/plan FAKE_STEP_LOG=$TMP/step.log FAKE_STEP_PIDS=$TMP/step.pids
export FAKE_SYSFS_ROOT=$R FAKE_UEVENTS=$TMP/uevents SRS_TEST_KMSG=$TMP/kmsg-gpu SRS_TEST_SEARCH_QUIET_MS=1200 SRS_TEST_SEARCH_GRACE_S=3
unset DBUS_SESSION_BUS_ADDRESS
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
printf 'cpu_agreement = %s\n' "$("$SBIN" --cpu-agreement-version)" >| "$CPUC"; chmod 644 "$CPUC"

world() {   # the made-up card (as tests/burner-search-test.sh) and the made-up 8-core CPU with the made-up SMU (as tests/cpu-tune-cli-test.sh)
    rm -rf "$R"; rm -f "$XDG_STATE_HOME"/srs/*.lock "$SRS_TEST_BENCH_LOCK"; rm -rf "$ST"; mkdir -p "$ST"; chmod 700 "$ST"
    mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/run" "$R/var/run" "$R/run/lock" "$R/etc/systemd/system"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1eae\n' >"$D0/subsystem_vendor"; printf '0x8811\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage"
    printf '290000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$R/proc/sys/kernel/random/boot_id"
    printf '1000.00 900.00\n' >"$R/proc/uptime"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: AMD Ryzen 7 7800X3D 8-Core Processor\n\n' >"$R/proc/cpuinfo"
    local i t cpu
    for i in 0 1 2 3 4 5 6 7; do for t in 0 1; do
        cpu=$((i + t * 8))
        mkdir -p "$R/sys/devices/system/cpu/cpu$cpu/topology" "$R/sys/devices/system/cpu/cpu$cpu/cache/index3"
        echo "$i" >"$R/sys/devices/system/cpu/cpu$cpu/topology/core_id"; echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/physical_package_id"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/topology/die_id"; echo "$i,$((i + 8))" >"$R/sys/devices/system/cpu/cpu$cpu/topology/thread_siblings_list"
        echo 0 >"$R/sys/devices/system/cpu/cpu$cpu/cache/index3/id"
    done; done
    mkdir -p "$SMU"; echo 20 >"$SMU/codename"
    head -c 24 /dev/zero >"$SMU/smu_args"; head -c 4 /dev/zero >"$SMU/rsmu_cmd"; head -c 4 /dev/zero >"$SMU/mp1_smu_cmd"
    : >"$SMU/fake_co"
    for i in 0 1 2 3 4 5 6 7; do printf '0x00%d00000 -10\n' "$i" >>"$SMU/fake_co"; done
    for i in 0 1 2 3 4 5 6 7; do printf '0x10%d00000 -15\n' "$i" >>"$SMU/fake_co"; done
    "$FCF" "$R" governor=powersave epp=balance_performance || { bad "the made-up cpufreq tree could not be built"; exit 1; }
    python3 -I - "$PMT" "$SMU/pm_table_version" <<'PY'
import struct, sys
t = [0.0] * 426
t[3], t[11], t[271], t[275] = 45.0, 52.0, 1.10, 1.10
t[2], t[8], t[61], t[10] = 88.0, 75.0, 150.0, 89.0
open(sys.argv[1], "wb").write(struct.pack("<426f", *t))
open(sys.argv[2], "wb").write(struct.pack("<I", 0x540104))
PY
    : >"$KM"; : >"$KK"; : >"$TMP/kmsg-gpu"; : >"$TMP/uevents"; : >"$LOG"
}
svc() {
    [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }
    env SRS_BURNERD_TEST_EXT=d SRS_BURNERD_TEST_HEARTBEAT_MS=8000 SRS_BURNERD_TEST_QUIET_MS=1200 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$SBIN" >"$TMP/daemon.log" 2>&1 8>&- 9>&- &
    DPID=$!
    local i
    for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; exit 1
}
N=0
search() {   # one made-up search to its end; OUT = its output file
    N=$((N + 1)); OUT=$TMP/out.$N
    printf '' >| "$TMP/plan"; : >| "$TMP/step.log"
    nice -n 19 "$SRS" burner search undervolt --yes --run-id "ln$N" --start -30 --to -50 --seconds 1 --final-check 2 --final-load 1 --final-pause 1 >"$OUT" 2>"$TMP/err.$N" </dev/null
    RC=$?
}

world; svc
echo "== a search report with no live CPU session: no note"
search
[ "$RC" = 0 ] && grep -q '^Result: ' "$OUT" && ok "the made-up search ran to its end and printed its report" || { bad "search rc $RC"; tail -5 "$OUT" "$TMP/err.$N"; }
! grep -q 'live CPU settings' "$OUT" && ok "  ... with no live CPU settings line" || bad "  ... a note without a session: $(grep 'live CPU' "$OUT")"
LINES0=$(wc -l <"$OUT")

echo "== a search report beside a live CPU session (core 3 CO -28, PPT 120 W)"
"$SRS" cpu-tune profile save pln --from now </dev/null >/dev/null 2>&1
sed -i -e 's/^ppt_w = .*/ppt_w = 120/' -e 's/^core3 = .*/core3 = -28/' "$PROFDIR/pln.srscpu"
grep -q '^core3 = -28' "$PROFDIR/pln.srscpu" && grep -q '^ppt_w = 120' "$PROFDIR/pln.srscpu" && ok "a profile with core 3 CO -28 and PPT 120 W" || bad "the profile: $(cat "$PROFDIR/pln.srscpu" 2>&1)"
"$DFLSIG" INT,HUP,TERM "$SRS" cpu-tune profile apply pln --for 60 --yes --allow-raise </dev/null >"$TMP/hold" 2>&1 &
P=$!
for i in $(seq 1 75); do grep -q "Holding these values" "$TMP/hold" 2>/dev/null && break; sleep 0.2; done
grep -q "Holding these values" "$TMP/hold" && ok "the CPU session is held" || { bad "no hold: $(cat "$TMP/hold")"; }
search
[ "$RC" = 0 ] && ok "the search runs beside it" || { bad "search rc $RC"; tail -5 "$OUT" "$TMP/err.$N"; }
[ "$(tail -n 1 "$OUT")" = "live CPU settings in effect: core 3 CO -28, PPT 120 W" ] && ok "  ... its report ends with the note, as its last line" || bad "  ... last line: $(tail -n 2 "$OUT")"
[ "$(wc -l <"$OUT")" = "$((LINES0 + 1))" ] && ok "  ... and the note is the only line added" || bad "  ... $(wc -l <"$OUT") lines, was $LINES0"
kill -TERM $P; wait $P 2>/dev/null; P=
search
! grep -q 'live CPU settings' "$OUT" && [ "$(wc -l <"$OUT")" = "$LINES0" ] && ok "the session ended: the next report is as before" || bad "after the session: $(tail -n 2 "$OUT")"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "live-note-search: ALL OK" || echo "live-note-search: FAILED"
exit $fail
