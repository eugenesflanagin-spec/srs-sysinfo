#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/cpu-tuning-gui-test.sh - the CPU Tuning window (SRS 4.0, chain C, task 13) under Xvfb on a private bus, on made-up hardware only:
# 2 cores x 2 threads (core 0 = CPUs 0,2; core 1 = CPUs 1,3), cpufreq and CPPC rank files, a k10temp, a made-up ryzen_smu folder
# (SRS_RSMU_DIR: the sentinel table 0x540104 with PPT 55.5 W of 140 W), an empty made-up kernel log (SRS_TEST_CPUSEE_KMSG).
#   - ctw-build-hook (IR-15): a GUI built with tests/ctw_hook_probe.c (which defines ctw_install_pages) opens the window and the probe's
#     label is in the Limits tab exactly once, also after closing and opening the window again; the normal srs-gui opens without it
#   - --gui-open=cputune opens the window; the tab titles in order; the bottom row; the window at most 1600 pixels wide at its smallest
#   - the Monitor: the limits read their numbers with no hook (PPT / TDC / EDC / THM were confirmed at the C-1 commit, 2026-12-07:
#     "55.5 W of 140 W" ...), "Held back by" is the green line when all four are read and none is near, VDDP-like fields keep their
#     "not checked" mark; the chart holds readings and draws the PPT; the machine-check strip says "0 corrected, 0 uncorrected or
#     deferred" from an empty log, green only then
#   - t_ctw_reasons: no driver: the cure sentence and no number; a restricted kernel log: "not checked", never green; test mode
#     without SRS_RSMU_DIR: "test mode: the real CPU is never read" and no BLOCKED line in the fake log (fake-sysfs.so)
#   - Per core: 2 rows; the CO column "needs the ryzen_smu driver"; the star on the best CPPC rank; (4.0.1, owner note n2) Power and C0 %
#     left out (no core has a value; the caption says so); the Requested clock column shown when one core has a value, left out when none has
#   - no sampling while the window is hidden or paused; closing the window stops the sampler
#   - Copy report and Guide; closing SRS: the ec_sys question only with the made-up marker (No runs nothing, Yes runs the stand-in
#     fake-pkexec.sh with srs-root --ec-sys unload); without the marker no question
# Every window's standard error is checked for GLib / GTK CRITICAL and WARNING lines (srs_glib_check).
#
#   tests/cpu-tuning-gui-test.sh SRS-GUI [SRS-GUI-HOOKPROBE [FAKE-SYSFS.SO]]
#
# SAFETY: made-up folders only, throw-away HOME, XDG and runtime folders, Xvfb on its own display, a private bus, no real hardware read
# (SRS_TESTING=1 and a made-up root; the real pkexec is never run: only tests/fake-pkexec.sh).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}; PROBE=${2:-}; SHIM=${3:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI [SRS-GUI-HOOKPROBE [FAKE-SYSFS.SO]]"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
GUI=$(abs "$GUI")
[ -n "$PROBE" ] && PROBE=$(abs "$PROBE")
[ -n "$SHIM" ] && SHIM=$(abs "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
DFLSIG=$HERE/dflsig
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsctw.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID= CPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$CPID" ] && kill "$CPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_CACHE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"

# ---- the made-up PC: 4 threads in 2 cores, cpufreq, CPPC ranks (core 1 is the best), k10temp, no ryzen_smu driver of its own
R=$TMP/sysfs
for i in 0 1 2 3; do
    c=$R/sys/devices/system/cpu/cpu$i
    mkdir -p "$c/topology" "$c/cpufreq"
    echo $((i % 2)) >|"$c/topology/core_id"; echo 0 >|"$c/topology/physical_package_id"; echo 0 >|"$c/topology/die_id"
    echo "$((i % 2)),$((i % 2 + 2))" >|"$c/topology/thread_siblings_list"
    mkdir -p "$c/cache/index3"; echo 0 >|"$c/cache/index3/id"
    echo $((4400000 + i * 10000)) >|"$c/cpufreq/scaling_cur_freq"
    echo amd-pstate-epp >|"$c/cpufreq/scaling_driver"; echo balance_performance >|"$c/cpufreq/energy_performance_preference"
done
mkdir -p "$R/sys/devices/system/cpu/cpufreq"; echo 1 >|"$R/sys/devices/system/cpu/cpufreq/boost"
for i in 0 1 2 3; do echo $((i % 2 == 0 ? 5700000 : 5500000)) >|"$R/sys/devices/system/cpu/cpu$i/cpufreq/scaling_max_freq"; done
echo 196 >|"$R/sys/devices/system/cpu/cpu0/cpufreq/amd_pstate_prefcore_ranking"; echo 196 >|"$R/sys/devices/system/cpu/cpu2/cpufreq/amd_pstate_prefcore_ranking"
echo 236 >|"$R/sys/devices/system/cpu/cpu1/cpufreq/amd_pstate_prefcore_ranking"; echo 236 >|"$R/sys/devices/system/cpu/cpu3/cpufreq/amd_pstate_prefcore_ranking"
mkdir -p "$R/sys/class/hwmon/hwmon0"
echo k10temp >|"$R/sys/class/hwmon/hwmon0/name"; echo Tctl >|"$R/sys/class/hwmon/hwmon0/temp1_label"; echo 51000 >|"$R/sys/class/hwmon/hwmon0/temp1_input"
: >|"$TMP/kmsg"
python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$TMP/pm" || { bad "the sentinel fixture"; exit 1; }
python3 -I - "$TMP/pm" <<'PY'
import struct, sys
f = open(sys.argv[1] + "/pm_table", "r+b")
f.seek(2 * 4); f.write(struct.pack("<f", 140.0))   # PPT limit
f.seek(3 * 4); f.write(struct.pack("<f", 55.5))    # PPT
f.close()
PY
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_TEST_CPUSEE_KMSG=$TMP/kmsg SRS_RSMU_DIR=$TMP/pm

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1800x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"

# gui TAG BIN SCRIPT [VAR=VALUE ...]: the window with the script; it must end by itself (the script's close / quit), not by a signal
gui() {
    local tag=$1 bin=$2 script=$3 a; shift 3
    local uns=() rest=()
    for a in "$@"; do case "$a" in -u:*) uns+=(-u "${a#-u:}");; *) rest+=("$a");; esac; done   # -u:NAME = unset NAME for this window
    printf '%s\n' "$script" >|"$TMP/script-$tag"
    rm -f "$TMP/gui-$tag.log"
    "$DFLSIG" INT,HUP,TERM env -u WAYLAND_DISPLAY -u GTK_THEME "${uns[@]}" GDK_BACKEND=x11 DISPLAY=$d "${rest[@]}" "SRS_TEST_CTW_SCRIPT=$TMP/script-$tag" "SRS_TEST_CTW_LOG=$TMP/gui-$tag.log" \
        timeout 60 "$bin" --gui-new --gui-open=cputune >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    wait "$GPID" 2>/dev/null; GRC=$?; GPID=
    [ $GRC -lt 128 ] && [ $GRC != 124 ] && ok "$tag: SRS ended by itself (exit $GRC)" || { bad "$tag: SRS ended by a signal or the time limit (exit $GRC)"; tail -5 "$TMP/gui-$tag.out" | sed 's/^/        /'; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -50; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -50; } || ok "$3"; }
hasx() { grep -qxF -- "$2" "$1" && ok "$3" || { bad "$3 (no line '$2')"; sed 's/^/        /' "$1" | head -50; }; }   # a whole line
val() { sed -n "s/^$2: //p" "$1" | head -1; }

NOTREAD="not read (waits for a check on a real CPU)"

echo "== --gui-open=cputune: the window, the tabs, the bottom row, the Monitor with no confirmed rows, Per core"
gui open "$GUI" "wait 2600
dump
tab 1
wait 700
dump
close
wait 600
quit"
L=$TMP/gui-open.log
sect "$L" 1 >"$TMP/o1"; sect "$L" 2 >"$TMP/o2"
hasx "$TMP/o1" "window: SRS - CPU Tuning" "--gui-open=cputune opens the window"
has "$TMP/o1" "tabs: Monitor | Per core | Checks | Limits | Curve Optimizer | Profiles" "the tabs, in order"
has "$TMP/o1" "buttons: _Guide | _Copy report" "the bottom row: Guide and Copy report"
w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$TMP/o1" | tail -1)
[ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "the window is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "window width '$w'"
for kv in "PPT|55.5 W of 140 W (40 %)" "TDC|49.0 A of 108 A (45 %)" "EDC|72.0 A of 161 A (45 %)" "THM|51.0 °C of 90 °C (57 %)"; do
    k=${kv%%|*}; want=${kv#*|}
    t=$(val "$TMP/o1" "tile $k")
    [ "$t" = "$want" ] && ok "Monitor: $k limit reads '$want' with no hook (confirmed at C-1)" || bad "Monitor: $k is '$t' (want '$want')"
done
t=$(val "$TMP/o1" held-back)
case "$t" in "Not held by a power, current or temperature limit"*) ok "Held back by: all four limits are read and checked, none is near: the green line";; *) bad "Held back by: '$t'";; esac
has "$TMP/o1" "tile VCORE: 1.271 V" "VCORE (checked) from the made-up table"
has "$TMP/o1" "tile SoC: 1.052 V (not checked on a real CPU yet)" "SoC voltage (mapped, not checked on a real CPU yet): shown with its mark"
has "$TMP/o1" "tile FCLK/UCLK/MCLK: 2000 / 1500 / 3000 MHz" "FCLK / UCLK / MCLK"
has "$TMP/o1" "mce: Machine checks since boot: 0 corrected, 0 uncorrected or deferred" "the strip: 0 corrected, 0 uncorrected or deferred from an empty log"
has "$TMP/o1" "mce-color: green" "  ... green, and only because the whole log was read"
has "$TMP/o1" "mce-events-text: No machine-check reports in the kernel log lines that were read." "  ... (fix round 1, I-1) the text under the strip: no reports (not an empty \"Newest first:\")"
n=$(sed -n 's/^chart: n=\([0-9]*\) .*/\1/p' "$TMP/o1"); [ -n "$n" ] && [ "$n" -ge 1 ] && ok "the chart holds $n reading(s)" || bad "the chart: $(grep '^chart' "$TMP/o1")"
has "$TMP/o1" "chart: n=$n ppt=55.5 " "  ... the PPT (confirmed at C-1) is on the chart"
s1=$(val "$TMP/o1" samples); [ -n "$s1" ] && [ "$s1" -ge 2 ] && ok "the window sampled $s1 times in 2.6 s (once a second)" || bad "samples: '$s1'"
has "$TMP/o2" "current tab: 1" "the Per core tab"
has "$TMP/o2" "rows: 2" "Per core: 2 rows on the 2 x 2 made-up topology"
has "$TMP/o2" "columns: [Core] [Effective clock] [Requested clock] [Voltage] [Temperature] [CO] [CPPC rank] [Threads]" "Per core: the columns (4.0.1, n2: Power and C0 % are left out, no core has a value for them)"
grep -qE '^row [01]: Core 0 \| 4[34][0-9][0-9] MHz \| 4[34][0-9][0-9] MHz \| 1\.301 V \| 40\.5 ' "$TMP/o2" && ok "  ... core 0: the SMU effective clock (index 325: 4.325 GHz x this PC's eCLK ratio, about 4.4 GHz) and the requested clock (317, clk_req, 4.317 GHz x the ratio), voltage 1.301 V, temperature 40.5" || { bad "core 0's row"; grep '^row' "$TMP/o2"; }
grep -E '^row [01]: Core 0 ' "$TMP/o2" | grep -q "needs the ryzen_smu driver" && ok "  ... the CO column: needs the ryzen_smu driver (the made-up root has none)" || { bad "the CO column"; grep '^row' "$TMP/o2"; }
grep -E '^row [01]: Core 1 ' "$TMP/o2" | grep -qF "★ 236" && ok "  ... the star on the best CPPC rank (core 1, 236)" || { bad "the star"; grep '^row' "$TMP/o2"; }
grep -E '^row [01]: Core 0 ' "$TMP/o2" | grep -qF "★" && bad "  ... core 0 is starred" || ok "  ... core 0 (rank 196) is not starred"
grep -E '^row [01]: Core 0 ' "$TMP/o2" | grep -q "| 0,2$" && ok "  ... the threads of core 0: 0,2" || bad "the threads"
has "$TMP/o2" "caption: Per-core power and C0 are not shown: no core has a value for them (no PM table SRS knows has a checked place for them yet)." "Per core says which columns are left out and why (n2)"
hasnt "$TMP/o2" "The requested clock is not shown" "  ... the requested clock is shown (both cores have one), so the caption does not say it is left out"
has "$L" "script: quit" "the script closed the window and SRS"
grep -q "SRS-TEST: cpu tuning sampler stopped" "$TMP/gui-open.out" && ok "closing the window stopped the sampler (the SRS-TEST line)" || bad "no 'sampler stopped' line"

echo "== (4.0, owner 2026-12-10) the Processor page's CPU Tuning... button opens the same window (and brings an open one to the front)"
gui proc "$GUI" "wait 1500
close
wait 600
dump
procbtn
wait 1500
dump
procbtn
wait 600
dump
quit"
L=$TMP/gui-proc.log
sect "$L" 1 >"$TMP/pb1"; sect "$L" 2 >"$TMP/pb2"; sect "$L" 3 >"$TMP/pb3"
has "$TMP/pb1" "window: (none)" "(the CPU Tuning window was closed first)"
is_n=$(grep -c '^procbtn: clicked' "$L"); [ "$is_n" = 2 ] && ok "the Processor page shows a CPU Tuning... button (mapped, sensitive) and it was clicked twice" || { bad "procbtn: $(grep '^procbtn' "$L")"; }
hasx "$TMP/pb2" "window: SRS - CPU Tuning" "  ... the click opened the CPU Tuning window"
hasx "$TMP/pb3" "window: SRS - CPU Tuning" "  ... a second click with the window open keeps the one window (ctw_open brings it to the front)"

echo "== the numbers, the limiter line and Copy report (the test hook has nothing left to unlock, so none is set)"
gui conf "$GUI" "wait 1800
dump
copy
dump
quit"
sect "$TMP/gui-conf.log" 1 >"$TMP/c1"
has "$TMP/c1" "tile PPT: 55.5 W of 140 W" "PPT with its limit: 55.5 W of 140 W"
t=$(val "$TMP/c1" held-back)
case "$t" in "Not held by a power, current or temperature limit"*) ok "Held back by: the green line, all four limits read and checked ($t)";; *) bad "Held back by: '$t'";; esac
t=$(val "$TMP/c1" "tile TDC"); [ "$t" = "49.0 A of 108 A (45 %)" ] && ok "the TDC limit is read too" || bad "TDC: $t"
has "$TMP/c1" "chart: n=" "the chart is there"
sect "$TMP/gui-conf.log" 2 >"$TMP/c2"
t=$(val "$TMP/c2" "copied-held")
case "$t" in "Held back by"*"Not held by a power, current or temperature limit"*) ok "Copy report: the same rule (I-4): $t";; *) bad "Copy report's Held back by line: '$t'";; esac
grep -qE '^chart: n=[0-9]+ ppt=55\.5 ' "$TMP/c1" && ok "  ... with the confirmed PPT (55.5 W) on it" || bad "the chart's PPT: $(grep '^chart' "$TMP/c1")"

echo "== (4.0.1, owner note n2) the Requested clock column: shown when one core has a value, left out when none has"
for v in one none; do
    rm -rf "$TMP/pm-$v"; cp -r "$TMP/pm" "$TMP/pm-$v"
    python3 -I - "$TMP/pm-$v/pm_table" "$v" <<'PY'
import struct, sys
f = open(sys.argv[1], "r+b")
f.seek(317 * 4); f.write(struct.pack("<f", 99.0))                          # core 0's requested clock: out of range (no value)
if sys.argv[2] == "none": f.seek(318 * 4); f.write(struct.pack("<f", 99.0))  # ... and core 1's
f.close()
PY
    gui "req$v" "$GUI" "wait 1800
tab 1
wait 700
dump
quit" SRS_RSMU_DIR=$TMP/pm-$v
    sect "$TMP/gui-req$v.log" 1 >"$TMP/q-$v"
done
has "$TMP/q-one" "columns: [Core] [Effective clock] [Requested clock] [Voltage]" "one core with a requested clock: the Requested clock column is shown"
grep -E '^row [01]: Core 0 ' "$TMP/q-one" | grep -qE '^row [01]: Core 0 \| [^|]+ \| -~ \| ' && ok "  ... core 0 (no value) shows \"-\" in it" || { bad "core 0's Requested cell"; grep '^row' "$TMP/q-one"; }
grep -E '^row [01]: Core 1 ' "$TMP/q-one" | grep -qE '^row [01]: Core 1 \| [^|]+ \| [0-9]+ MHz \| ' && ok "  ... core 1 shows its requested clock" || { bad "core 1's Requested cell"; grep '^row' "$TMP/q-one"; }
hasnt "$TMP/q-one" "The requested clock is not shown" "  ... and the caption does not say it is left out"
hasnt "$TMP/q-none" "[Requested clock]" "no core with a requested clock: the column is left out"
has "$TMP/q-none" "columns: [Core] [Effective clock] [Voltage] [Temperature] [CO] [CPPC rank] [Threads]" "  ... the columns shown"
has "$TMP/q-none" "The requested clock is not shown: no core has a value for it in this reading." "  ... and the caption says so"

echo "== t_ctw_reasons: no driver, a restricted kernel log, test mode without SRS_RSMU_DIR"
gui nodrv "$GUI" "wait 1800
dump
quit" SRS_RSMU_DIR=$TMP/none
sect "$TMP/gui-nodrv.log" 1 >"$TMP/n1"
has "$TMP/n1" "need the ryzen_smu driver. Install it" "no driver: the cure sentence"
hasnt "$TMP/n1" "1.271" "  ... and no number"
hasnt "$TMP/n1" " W of " "  ... no limit number either"
t=$(val "$TMP/n1" "tile PPT"); [ "$t" = "not read" ] && ok "  ... the limit tile says 'not read'" || bad "PPT tile: '$t'"
has "$TMP/n1" "held-back: not known" "  ... Held back by: not known"
hasnt "$TMP/n1" "[Requested clock]" "  ... Per core: no PM table, so no Requested clock column (n2)"
has "$TMP/n1" "The requested clock is not shown: no core has a value for it in this reading (the PM table was not read)." "  ... and the caption says why"
gui eperm "$GUI" "wait 1800
dump
quit" SRS_TEST_CPUSEE_KMSG_EPERM=1
sect "$TMP/gui-eperm.log" 1 >"$TMP/e1"
has "$TMP/e1" "mce: Machine checks: not checked - " "a restricted kernel log: not checked"
hasnt "$TMP/e1" "0 corrected" "  ... never 0 corrected"
has "$TMP/e1" "mce-color: orange" "  ... and not green"
has "$TMP/e1" "mce-events-text: The kernel log was not read, so SRS cannot say whether there were machine-check errors." "  ... (I-1) the text under the strip says the log was not read"
# 4.0.1 (owner note n4): a wrapped kernel log is completed from the systemd journal (a stand-in journalctl only, never the real one)
printf '6,1234,5000000,-;nothing to see\n' >|"$TMP/kmsg-wrapped"
printf '%s\n' '{"MESSAGE":"Linux version 0.0 (made up)","PRIORITY":"5","_SOURCE_MONOTONIC_TIMESTAMP":"0"}' \
    '{"MESSAGE":"a later line","PRIORITY":"6","_SOURCE_MONOTONIC_TIMESTAMP":"9000000"}' >|"$TMP/journal.json"
printf '#!/bin/sh\ncat "%s"\n' "$TMP/journal.json" >|"$TMP/journalctl-standin"; chmod 755 "$TMP/journalctl-standin"
printf '#!/bin/sh\nexit 0\n' >|"$TMP/journalctl-none"; chmod 755 "$TMP/journalctl-none"
gui jrnl "$GUI" "wait 1800
dump
quit" SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-standin
sect "$TMP/gui-jrnl.log" 1 >"$TMP/j1"
has "$TMP/j1" "mce: Machine checks since boot (kernel log and journal): 0 corrected, 0 uncorrected or deferred" "n4: a wrapped kernel log and a journal from the boot: since boot, and which source"
has "$TMP/j1" "mce-color: green" "  ... green (the whole boot was read)"
has "$TMP/j1" "mce-events-text: No machine-check reports in the kernel log lines that were read (and the systemd journal's older ones)." "  ... (I-1) the text under the strip names the journal's older lines"
has "$TMP/j1" "tile PPT: 55.5 W of 140 W (40 %)" "  ... the tiles are read as well"
gui jrnlno "$GUI" "wait 1800
dump
quit" SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-none
sect "$TMP/gui-jrnlno.log" 1 >"$TMP/j2"
has "$TMP/j2" "mce: Machine checks since the oldest kept line: 0 corrected" "n4: a journal this user cannot read: since the oldest kept line"
has "$TMP/j2" "mce-color: orange" "  ... and not green"
has "$TMP/j2" "mce-events-text: The kernel log has wrapped and the systemd journal gave no kernel lines of this boot" "  ... (I-1) the text under the strip says why the journal could not fill the gap"
has "$TMP/j2" " / No machine-check reports in the kernel log lines that were read." "  ... and, after it, that there were none in the lines read"
# events in a wrapped log the journal cannot fill: the reason AND the list (I-1: the list was lost)
python3 -I - "$HERE/fixtures/mce-zen4-mixed.txt" >|"$TMP/kmsg-wrapped-ev" <<'PY'
import sys
seq = 1234
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY
gui jrnlev "$GUI" "wait 1800
dump
quit" SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-ev SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-none
sect "$TMP/gui-jrnlev.log" 1 >"$TMP/j3"
grep -qE "^mce-events-text: The kernel log has wrapped and the systemd journal gave no kernel lines of this boot.* / Newest first: / .* / Core [0-9]+: " "$TMP/j3" \
    && ok "(I-1) a wrapped log with machine checks the journal cannot fill: the reason first, then the newest reports" || bad "the strip's text: $(grep '^mce-events-text' "$TMP/j3")"
# events in a whole log: the list
sed 's/^6,\([0-9]*\),/6,0,/' "$TMP/kmsg-wrapped-ev" >|"$TMP/kmsg-wrapped-ev-0"
gui mcev "$GUI" "wait 1800
dump
quit" SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped-ev-0
sect "$TMP/gui-mcev.log" 1 >"$TMP/j4"
grep -qE "^mce-events-text: Newest first: / .* / Core [0-9]+: " "$TMP/j4" && ! grep -q "^mce-events-text: .*wrapped" "$TMP/j4" \
    && ok "(I-1) machine checks in a log read from its start: the newest reports, no wrap line" || bad "the strip's text: $(grep '^mce-events-text' "$TMP/j4")"
# (fix round 1, I-2) a slow journal never holds back the window: the first readings come at once, the strip says it is still reading
printf '#!/bin/sh\nsleep 4\ncat "%s"\n' "$TMP/journal.json" >|"$TMP/journalctl-slow"; chmod 755 "$TMP/journalctl-slow"
gui jrnlslow "$GUI" "wait 1500
dump
wait 4500
dump
quit" SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-slow
sect "$TMP/gui-jrnlslow.log" 1 >"$TMP/j5"; sect "$TMP/gui-jrnlslow.log" 2 >"$TMP/j6"
has "$TMP/j5" "tile PPT: 55.5 W of 140 W (40 %)" "(I-2) a journal that takes 4 s: the tiles are read at once"
has "$TMP/j5" "mce: Machine checks since the oldest kept line, for now (reading the journal...)" "  ... the strip says the journal is still being read"
has "$TMP/j5" "mce-events-text: The kernel log has wrapped; this boot's older lines are being read from the systemd journal." "  ... and so does the text under it"
has "$TMP/j6" "mce: Machine checks since boot (kernel log and journal): 0 corrected" "  ... when the journal is in: since boot"
# (I-2) the Machine Checks item in the main window reads the journal in a worker thread, never on the main loop; SRS_TEST_MCE_REPORT
# writes the item's text once that reading is in, then SRS ends. strace (when there): the stand-in was started by another thread
mcitem() {   # mcitem TAG WINDOW-ARG [strace]
    local t=$TMP/strace-mc-$1
    rm -f "$TMP/mc-$1"
    if [ "${3:-}" = strace ]; then
        env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-slow \
            SRS_TEST_MCE_REPORT="$TMP/mc-$1" timeout 60 strace -f -qq -o "$t" -e trace=%process "$GUI" "$2" --gui-open=machine-checks >"$TMP/gui-mc-$1.out" 2>&1
    else
        env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-wrapped SRS_TEST_CPUSEE_JOURNALCTL=$TMP/journalctl-slow \
            SRS_TEST_MCE_REPORT="$TMP/mc-$1" timeout 60 "$GUI" "$2" --gui-open=machine-checks >"$TMP/gui-mc-$1.out" 2>&1
    fi
    srs_glib_check "$TMP/gui-mc-$1.out" "machine-checks $1" || fail=1
    grep -q "^---report " "$TMP/mc-$1" 2>/dev/null && grep -q "since boot (the kernel log has wrapped, so its earlier lines were read from the systemd journal)" "$TMP/mc-$1" \
        && ! grep -q "being read from the systemd journal" "$TMP/mc-$1" \
        && ok "(I-2) Machine Checks item ($1): drawn again with the journal's part when the worker's reading ended" || bad "machine-checks $1: $(head -c 400 "$TMP/mc-$1" 2>/dev/null)"
    if [ "${3:-}" = strace ]; then
        local main child forker
        main=$(awk 'NR == 1 { print $1; exit }' "$t")
        child=$(grep -F "execve(\"$TMP/journalctl-slow\"" "$t" | awk '{ print $1; exit }')
        forker=
        [ -n "$child" ] && forker=$(grep -E '(clone3?|v?fork)\(|resumed>' "$t" | grep -E "= $child( |\$)" | awk '{ print $1; exit }')
        [ -n "$forker" ] && [ "$forker" != "$main" ] && ok "  ... journalctl (the stand-in) was started by thread $forker, not the main thread $main" || bad "  ... journalctl started by '$forker' (child '$child', main $main)"
    fi
}
if command -v strace >/dev/null; then mcitem tab --gui-new strace; else mcitem tab --gui-new; echo "  skip  strace (not installed)"; fi
mcitem panel --gui-classic
if [ -n "$SHIM" ]; then
    : >|"$TMP/fake.log"
    gui testmode "$GUI" "wait 1800
dump
quit" -u:SRS_RSMU_DIR LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$TMP/fake.log"
    sect "$TMP/gui-testmode.log" 1 >"$TMP/t1"
    has "$TMP/t1" "test mode: the real CPU is never read" "test mode without SRS_RSMU_DIR: the real CPU is never read"
    hasnt "$TMP/t1" "1.271" "  ... no SMU number"
    # (the toolkit, not SRS, opens /dev/udmabuf for writing under Xvfb; every other BLOCKED path - the real driver, /dev/cpu, debugfs, the kernel log - fails)
    grep BLOCKED "$TMP/fake.log" | grep -v '^/dev/udmabuf	' >|"$TMP/blocked.txt"
    [ -s "$TMP/blocked.txt" ] && { bad "the fake log has a BLOCKED line"; head -3 "$TMP/blocked.txt"; } || ok "  ... no BLOCKED line in the fake log (the real driver, MSRs, debugfs and kernel log were not touched)"
else echo "  skip  test mode without SRS_RSMU_DIR under fake-sysfs.so (no shim given)"; fi

echo "== no sampling while hidden; the sampler stops with the window"
gui hide "$GUI" "wait 1800
dump
hide
wait 600
dump
wait 2600
dump
show
wait 1800
dump
pause
wait 600
dump
wait 2400
dump
resume
wait 1800
dump
close
wait 1200
quit"
b=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 2p | cut -d' ' -f2); c=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 3p | cut -d' ' -f2); e=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 4p | cut -d' ' -f2)
[ "$b" = "$c" ] && ok "hidden for 2.6 s: no new sample ($b = $c)" || bad "samples while hidden: $b then $c"
[ -n "$e" ] && [ "$e" -gt "$c" ] && ok "shown again: sampling goes on ($c -> $e)" || bad "samples after show: $c then $e"
p1=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 5p | cut -d' ' -f2); p2=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 6p | cut -d' ' -f2); p3=$(grep '^samples:' "$TMP/gui-hide.log" | sed -n 7p | cut -d' ' -f2)
[ -n "$p1" ] && [ "$p1" = "$p2" ] && ok "paused for 2.4 s: no new sample ($p1 = $p2)" || bad "samples while paused: $p1 then $p2"
[ -n "$p3" ] && [ "$p3" -gt "$p2" ] && ok "resumed: sampling goes on ($p2 -> $p3)" || bad "samples after resume: $p2 then $p3"
grep -q "SRS-TEST: cpu tuning sampler stopped" "$TMP/gui-hide.out" && ok "closing the window stopped the sampler" || bad "no 'sampler stopped' line after close"

echo "== Pa_use and a stalled sampler: the numbers are not shown as live (I-3)"
gui pause "$GUI" "wait 1800
dump
pause
wait 300
dump
resume
wait 1800
dump
quit"
sect "$TMP/gui-pause.log" 1 >"$TMP/z1"; sect "$TMP/gui-pause.log" 2 >"$TMP/z2"; sect "$TMP/gui-pause.log" 3 >"$TMP/z3"
has "$TMP/z1" "mce-color: green" "running: the strip is green (the log is being read)"
has "$TMP/z1" "dim: 0" "  ... nothing is greyed"
t=$(val "$TMP/z2" status); case "$t" in "Paused at "[0-9][0-9]:[0-9][0-9]:[0-9][0-9]*"not updating"*) ok "paused: the status line says when ($t)";; *) bad "paused: status '$t'";; esac
has "$TMP/z2" "mce-color: grey" "  ... the strip is grey, not green"
has "$TMP/z2" "(paused: not watching)" "  ... and says it is not watching"
has "$TMP/z2" "dim: 1" "  ... the tiles and Held back by are greyed"
has "$TMP/z2" "tiles-grey: 8" "  ... all 8 tiles grey"
has "$TMP/z3" "mce-color: green" "resumed: the strip is green again after the next reading"
has "$TMP/z3" "dim: 0" "  ... and the numbers are live"
gui stall "$GUI" "wait 5600
dump
quit" SRS_TEST_CTW_STALL=1
sect "$TMP/gui-stall.log" 1 >"$TMP/y1"
t=$(val "$TMP/y1" status); case "$t" in "No new reading for "[0-9]*" s"*) ok "a stalled sampler: the status line shows the age ($t)";; *) bad "stalled: status '$t'";; esac
has "$TMP/y1" "mce-color: grey" "  ... the strip is grey"
has "$TMP/y1" "(no new reading: not watching)" "  ... and says it is not watching"
has "$TMP/y1" "dim: 1" "  ... everything is greyed"

echo "== Copy report goes through Options > Redact (I-2)"
# The made-up frequency driver holds the host name between "zq-" and "-zq": a probe that cannot be in the report by chance, with the
# host name in it as a whole word, which is what the redaction masks. C-2: the probe used to be the bare host name, matched as a
# substring of the whole copied text, so a short host name that is also part of another word in the report's
# own wording read as "not masked" although the redaction had masked the host name itself. clipboard-host-words counts the host name
# as a whole word anywhere in the copied text (the redaction's own rule), so the test still covers more than the driver line.
HOST=$(hostname 2>/dev/null)
HPROBE="zq-$HOST-zq"   # (not PROBE: that is the hook-probe build, argument 2)
if [ -n "$HOST" ] && [ "${#HPROBE}" -le 23 ]; then   # cpu_mon.h keeps 23 characters of the driver name
    d0=$R/sys/devices/system/cpu/cpu0/cpufreq/scaling_driver
    echo "$HPROBE" >|"$d0"
    gui redon "$GUI" "wait 1800
copy
dump
quit" SRS_TEST_CTW_PROBE="$HPROBE"
    has "$TMP/gui-redon.log" "clipboard-probe: 0" "Redact on (the default): the host name in the driver line is masked"
    has "$TMP/gui-redon.log" "clipboard-host-words: 0" "  ... and the copied text holds the host name nowhere as a word"
    printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\nRedact Reports=0\nRedact Reports Default=3\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    gui redoff "$GUI" "wait 1800
copy
dump
quit" SRS_TEST_CTW_PROBE="$HPROBE"
    has "$TMP/gui-redoff.log" "clipboard-probe: 1" "Redact off: the copied text is as it is (proof that the first run was masked by the option)"
    grep -qE "^clipboard-host-words: [1-9]" "$TMP/gui-redoff.log" && ok "  ... and the host name is in it as a word (so the count can see it)" || bad "Redact off: no host-name word counted: $(grep clipboard-host "$TMP/gui-redoff.log")"
    # fail closed (fix round 2): with NO copy hook (SRS_TEST_CTW_NO_HOOK=1) the window masks the text itself, even with Redact off in the settings
    gui redno "$GUI" "wait 1800
copy
dump
quit" SRS_TEST_CTW_PROBE="$HPROBE" SRS_TEST_CTW_NO_HOOK=1
    has "$TMP/gui-redno.log" "clipboard-probe: 0" "no copy hook (Redact off in the settings): the window still masks the copied text, never copies it as it is"
    has "$TMP/gui-redno.log" "clipboard-host-words: 0" "  ... the host name nowhere as a word"
    printf '[SRSDEF]\nTheme=Light\nAccepted Load Test Terms=1\n[Tabs]\nLineup=Expert\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    gui redopen "$GUI" "wait 1800
copy
dump
quit" SRS_TEST_CTW_PROBE="$HPROBE" SRS_TEST_CTW_NO_HOOK=1
    has "$TMP/gui-redopen.log" "clipboard-probe: 0" "opened first with --gui-open=cputune, no hook yet, Redact on: masked"
    has "$TMP/gui-redopen.log" "clipboard-host-words: 0" "  ... the host name nowhere as a word"
    # review M-7: redaction out of memory (test injection): nothing is copied and the window says "Copy failed"
    gui redoom "$GUI" "wait 1800
copy
dump
quit" SRS_TEST_CTW_PROBE="$HPROBE" SRS_TEST_REDACT_OOM=1
    has "$TMP/gui-redoom.log" "copy-failed: 1" "redaction out of memory: the Copy was counted as failed"
    has "$TMP/gui-redoom.log" "copied: 0 bytes" "  ... nothing is recorded as copied"
    grep -q "^clipboard" "$TMP/gui-redoom.log" && bad "a clipboard text was read after the failed Copy" || ok "  ... and nothing went to the clipboard"
    grep -q "SRS-TEST: Copy failed" "$TMP/gui-redoom.out" && ok "  ... \"Copy failed\" was said" || bad "no Copy failed notice: $(tail -3 "$TMP/gui-redoom.out")"
    echo amd-pstate-epp >|"$d0"
else echo "  skip  the Redact test (no host name, or one longer than 17 characters: the probe would not fit the driver name)"; fi

echo "== (release fix) BIOS \"Motherboard\" limits: PPT / TDC / EDC at the raw word 0x447A0001 (1000.00006), Tctl 89 C - numbers, never \"out of range\""
cp -r "$TMP/pm" "$TMP/pm-mb"
python3 -I - "$TMP/pm-mb" <<'PY'
import struct, sys
f = open(sys.argv[1] + "/pm_table", "r+b")
for i in (2, 8, 61):
    f.seek(i * 4); f.write(struct.pack("<I", 0x447A0001))   # the SMU's own "1000" under "Motherboard": one float step above 1000.0
f.seek(10 * 4); f.write(struct.pack("<f", 89.0))
f.close()
PY
gui mb "$GUI" "wait 2600
dump
quit" SRS_RSMU_DIR=$TMP/pm-mb
sect "$TMP/gui-mb.log" 1 >"$TMP/mb1"
for kv in "PPT|55.5 W of 1000 W" "TDC|49.0 A of 1000 A" "EDC|72.0 A of 1000 A" "THM|51.0 °C of 89 °C"; do
    k=${kv%%|*}; want=${kv#*|}
    t=$(val "$TMP/mb1" "tile $k"); case "$t" in "$want"*) ok "Monitor: $k reads '$t'";; *) bad "Monitor: $k is '$t' (want '$want ...')";; esac
    grep -q "^ro limits $k: $want" "$TMP/mb1" && ok "  ... the Limits page: $k reads '$want ...'" || bad "  ... the Limits page's $k row: $(grep "^ro limits $k:" "$TMP/mb1")"
done
grep -qi "out of range" "$TMP/mb1" && bad "an \"out of range\" in the window: $(grep -i 'out of range' "$TMP/mb1" | head -3)" || ok "no \"out of range\" anywhere in the window"
t=$(val "$TMP/mb1" held-back)
case "$t" in "Not held by a power, current or temperature limit"*) ok "Held back by: all four limits read and checked (4 of 4), none near: the green line";; *) bad "Held back by: '$t'";; esac

echo "== task 14: Limits, Curve Optimizer and Profiles (read only)"
gui ro "$GUI" "wait 1800
dump
quit"
sect "$TMP/gui-ro.log" 1 >"$TMP/r1"
for kv in "PPT|55.5 W of 140 W (40 %)" "TDC|49.0 A of 108 A (45 %)" "EDC|72.0 A of 161 A (45 %)" "THM|51.0 °C of 90 °C (57 %)"; do
    has "$TMP/r1" "ro limits ${kv%%|*}: ${kv#*|} | shown" "Limits: the ${kv%%|*} limit row reads '${kv#*|}' by default (C-1)"
done
has "$TMP/r1" "ro limits boost: on | shown" "Limits: boost from sysfs (on)"
has "$TMP/r1" "ro limits epp: balance_performance | shown" "Limits: EPP from sysfs"
has "$TMP/r1" "ro limits max-clock: 5500 to 5700 MHz | shown" "Limits: scaling_max_freq from sysfs (the lowest to the highest CPU)"
has "$TMP/r1" "ro limits fmax: Fmax and the PBO scalar are shown with CPU writes | shown" "Limits: the Fmax / PBO scalar line"
has "$TMP/r1" "ro limits bios: Your BIOS keeps the permanent values. | shown" "Limits: 'Your BIOS keeps the permanent values.'"
has "$TMP/r1" "ro profiles heading: Values in effect now | shown" "Profiles: 'Values in effect now'"
has "$TMP/r1" "ro profiles saved: Saved profiles arrive with CPU writes. | shown" "Profiles: the one 'Saved profiles arrive ...' line"
for kv in "PPT|140 W" "TDC|108 A" "EDC|161 A" "THM|90 °C"; do
    has "$TMP/r1" "ro profiles ${kv%%|*}: ${kv#*|} | shown" "Profiles: the ${kv%%|*} limit in effect reads '${kv#*|}' by default (C-1)"
done
has "$TMP/r1" "ro profiles boost: on | shown" "Profiles: boost in effect"
has "$TMP/r1" "ro profiles epp: balance_performance | shown" "Profiles: EPP in effect"
has "$TMP/r1" "ro co open-search: present" "Curve Optimizer: 'Open CO Search' shows by default (the co-search item exists since chain A was merged)"
has "$TMP/r1" "ro co line: CO: needs the ryzen_smu driver" "Curve Optimizer: the 3.2 line (no driver in the made-up root)"
has "$TMP/r1" "ro profiles co: CO: needs the ryzen_smu driver" "Profiles: the CO in effect says why it is not read"
grep -q "^ro buttons: 1" "$TMP/r1" && has "$TMP/r1" "ro co open-search-label: Open CO Search" "  ... the plain 'Open CO Search' label" && ok "Limits, Curve Optimizer and Profiles hold one button, Open CO Search (it only switches tabs; nothing looks like a change control)" || bad "buttons on the read-only tabs: $(grep '^ro buttons' "$TMP/r1")"
grep -q "^ro mnemonics: 0" "$TMP/r1" && ok "no Alt+letter label on the three tabs' bodies" || bad "mnemonics: $(grep '^ro mnemonics' "$TMP/r1")"
gui rono "$GUI" "wait 1800
dump
quit" SRS_RSMU_DIR=$TMP/none
sect "$TMP/gui-rono.log" 1 >"$TMP/r3"
has "$TMP/r3" "ro limits PPT: not read | shown" "Limits with no PM table: 'not read'"
hasnt "$TMP/r3" " W of " "  ... no number"

echo "== Curve Optimizer: the test service's cpu_co_read answer, read in a thread (never on the GTK thread)"
SMU=$R/sys/kernel/ryzen_smu_drv
mkdir -p "$SMU"; echo 20 >|"$SMU/codename"; : >|"$SMU/rsmu_cmd"   # a made-up Raphael
mkdir -p "$TMP/run"
COSOCK=$TMP/run/co.sock; COLOG=$TMP/co.log; : >|"$COLOG"
FAKE_CO_DELAY_S=2 python3 -I "$HERE/fake-srs-burnerd.py" "$COSOCK" "$COLOG" co >"$TMP/co.out" 2>&1 & CPID=$!
for i in $(seq 1 60); do [ -S "$COSOCK" ] && break; sleep 0.1; done
gui co "$GUI" "wait 500
tab 4
wait 300
dump
wait 3200
dump
tab 5
dump
tab 3
dump
quit" SRS_BURNERD_SOCKET="$COSOCK" SRS_TEST_CPUSEE_FAKE_COSEARCH=1
sect "$TMP/gui-co.log" 1 >"$TMP/q1"; sect "$TMP/gui-co.log" 2 >"$TMP/q2"
has "$TMP/q1" "ro co line: CO: reading..." "the service takes 2 s: the window answers meanwhile (script, redraw) and the CO line says 'reading...'"
has "$TMP/q2" "ro co line: CO (read from the CPU): per core, -25 to -20" "the CO line (cs_line) shows the service's answer"
has "$TMP/q2" "ro co row Core 0: -25" "the per-core table: core 0 -25"
has "$TMP/q2" "ro co row Core 1: -20" "the per-core table: core 1 -20"
has "$TMP/q2" "ro profiles co: Core 0: -25, Core 1: -20" "Profiles: the CO in effect, per core"
has "$TMP/q2" "ro co open-search: present" "'Open CO Search' shows with SRS_TEST_CPUSEE_FAKE_COSEARCH=1"
has "$TMP/q2" "ro co open-search-label: Open CO Search" "  ... a plain label, no Alt+letter"
kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
: >|"$COLOG"; rm -f "$COSOCK"
FAKE_CO_DELAY_S=0 python3 -I "$HERE/fake-srs-burnerd.py" "$COSOCK" "$COLOG" co >"$TMP/co.out" 2>&1 & CPID=$!
for i in $(seq 1 60); do [ -S "$COSOCK" ] && break; sleep 0.1; done
gui coopen "$GUI" "wait 1500
tab 4
coopen
dump
tab 3
tab 5
wait 400
quit" SRS_BURNERD_SOCKET="$COSOCK" SRS_TEST_CPUSEE_FAKE_COSEARCH=1
grep -q "SRS-TEST: open co-search" "$TMP/gui-coopen.out" && ok "pressing 'Open CO Search' prints 'SRS-TEST: open co-search' (and switches nothing)" || bad "no 'open co-search' line"
[ "$(grep -c 'SRS-TEST: open co-search' "$TMP/gui-coopen.out")" = 1 ] && ok "  ... once" || bad "  ... printed $(grep -c 'SRS-TEST: open co-search' "$TMP/gui-coopen.out") times"
gui conos "$GUI" "wait 1500
tab 4
dump
quit" SRS_BURNERD_SOCKET="$COSOCK"
sect "$TMP/gui-conos.log" 1 >"$TMP/q3"
has "$TMP/q3" "ro co open-search: present" "without the test hook: 'Open CO Search' shows because the co-search item exists (chain A merged)"
grep -q '"cpu_co_read"' "$COLOG" && ok "the service was asked cpu_co_read" || bad "no cpu_co_read in the service's log"
badm=$(python3 -I - "$COLOG" <<'PY'
import json, sys
ok = {"status", "gpu_capabilities", "gpu_telemetry", "gpu_reset_events", "gpu_vf_snapshot", "cpu_co_read", "cpu_pm_read", "msr_read", "umc_read", "ec_read"}
bad = []
for l in open(sys.argv[1], encoding="utf-8", errors="replace"):
    l = l.strip()
    if not l: continue
    try: m = json.loads(l).get("method")
    except ValueError: m = "(not json)"
    if m not in ok: bad.append(str(m))
print(" ".join(bad))
PY
)
[ -z "$badm" ] && ok "the service's method log shows read methods only while the three tabs were visited" || bad "non-read methods asked: $badm"
kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
rm -rf "$SMU"


echo "== fix round 1: a CO read still running when the window closes; the once-a-minute limit across close and open; a hide made before the window exists"
SMU=$R/sys/kernel/ryzen_smu_drv
mkdir -p "$SMU" "$TMP/run"; echo 20 >|"$SMU/codename"; : >|"$SMU/rsmu_cmd"
COSOCK=$TMP/run/co2.sock; COLOG=$TMP/co2.log
for delay in 1 4; do
    : >|"$COLOG"; rm -f "$COSOCK"
    FAKE_CO_DELAY_S=$delay python3 -I "$HERE/fake-srs-burnerd.py" "$COSOCK" "$COLOG" co >"$TMP/co2.out" 2>&1 & CPID=$!
    for i in $(seq 1 60); do [ -S "$COSOCK" ] && break; sleep 0.1; done
    t0=$(date +%s)
    for run in 1 2 3; do
        gui coinflight$delay$run "$GUI" "wait 400
close
wait 100
quit" SRS_BURNERD_SOCKET="$COSOCK"
    done
    t1=$(date +%s)
    if [ $delay = 1 ]; then
        n=$(grep -c "SRS-TEST: cpu tuning CO worker stopped" "$TMP/gui-coinflight${delay}3.out")
        [ "$n" = 1 ] && ok "a 1 s CO read in flight when the window closed: SRS waited for the worker and joined it (3 runs, clean exits)" || bad "CO worker stop lines: $n"
    else
        [ $((t1 - t0)) -lt 40 ] && ok "a CO read that outlasts the 1.5 s bound (4 s): SRS still ends, cleanly, 3 times ($((t1 - t0)) s in all)" || bad "slow CO read: $((t1 - t0)) s"
    fi
    kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
done
: >|"$COLOG"; rm -f "$COSOCK"
FAKE_CO_DELAY_S=0 python3 -I "$HERE/fake-srs-burnerd.py" "$COSOCK" "$COLOG" co >"$TMP/co2.out" 2>&1 & CPID=$!
for i in $(seq 1 60); do [ -S "$COSOCK" ] && break; sleep 0.1; done
gui colimit "$GUI" "wait 1200
close
wait 300
open
wait 900
tab 4
dump
quit" SRS_BURNERD_SOCKET="$COSOCK"
n=$(grep -c '"cpu_co_read"' "$COLOG")
[ "$n" = 1 ] && ok "close and open again within a minute: the CPU is asked for the CO once, not twice" || bad "cpu_co_read asked $n times"
sect "$TMP/gui-colimit.log" 1 >"$TMP/w1"
has "$TMP/w1" "ro co row Core 0: -25" "  ... and the reopened window shows the answer from before"
kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
# fix round 2: the worker runs BEFORE ctw_worker_start returns (SRS_TEST_CTW_WORKER_DELAY_MS holds the starter 400 ms): it must find its own record
: >|"$COLOG"; rm -f "$COSOCK"
FAKE_CO_DELAY_S=0 python3 -I "$HERE/fake-srs-burnerd.py" "$COSOCK" "$COLOG" co >"$TMP/co2.out" 2>&1 & CPID=$!
for i in $(seq 1 60); do [ -S "$COSOCK" ] && break; sleep 0.1; done
for run in 1 2 3; do
    gui coearly$run "$GUI" "wait 1500
tab 4
dump
quit" SRS_BURNERD_SOCKET="$COSOCK" SRS_TEST_CTW_WORKER_DELAY_MS=400
    grep -q "WITHOUT a thread record" "$TMP/gui-coearly$run.out" && bad "coearly$run: the CO worker had no thread record" || ok "coearly$run: the CO worker that runs before its starter returns has its record and is joined"
done
grep -q "CO worker stopped" "$TMP/gui-coearly3.out" && ok "  ... and it stopped through ctw_worker_done" || bad "no 'CO worker stopped' line"
kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; CPID=
rm -rf "$SMU"

echo "== Copy report and Guide"
gui copy "$GUI" "wait 1800
copy
guide
dump
quit"
sect "$TMP/gui-copy.log" 1 >"$TMP/p1"
grep -qE '^clipboard: [1-9][0-9]* bytes \(cpu-monitor and machine-checks\)' "$TMP/p1" && ok "Copy report: [cpu-monitor] and [machine-checks] are on the clipboard ($(grep '^clipboard:' "$TMP/p1"))" || bad "Copy report: $(grep -E '^(copied|clipboard)' "$TMP/p1" | tr '\n' ' ')"
has "$TMP/p1" "copied-has-host: 0" "  ... with no host name"
grep -q "SRS-TEST: guide #user-guide--927-cpu-tuning" "$TMP/gui-copy.out" && ok "Guide opens #927-cpu-tuning" || bad "Guide: $(grep 'SRS-TEST: guide' "$TMP/gui-copy.out")"

echo "== the build hook (IR-15)"
if [ -n "$PROBE" ] && [ -x "$PROBE" ]; then
    gui hook "$PROBE" "wait 1200
dump
close
wait 600
open
wait 900
dump
close
wait 400
open
wait 900
dump
quit"
    for k in 1 2 3; do
        sect "$TMP/gui-hook.log" $k >"$TMP/h$k"
        n=$(grep -c "^tab 3 label: ctw-hook-probe: installed by ctw_install_pages" "$TMP/h$k")
        [ "$n" = 1 ] && ok "the probe's label is in the Limits tab exactly once (window build $k)" || bad "window build $k: the probe's label $n times"
    done
else echo "  skip  the hook probe build (none given)"; fi
echo "== ctw-ro-hide (IR-15 (a)): the probe hides and shows C's read-only parts"
if [ -n "$PROBE" ] && [ -x "$PROBE" ]; then
    # the probe hides Limits and Profiles while the window is built (before it is shown), asks the Monitor tab (-1), and shows both again 1.5 s later
    gui rohide "$PROBE" "wait 700
dump
wait 1800
dump
rohide 3 1
rohide 0 1
wait 300
dump
rohide 3 0
dump
quit" SRS_TEST_CPUSEE_CONFIRMED=ppt_limit,ppt SRS_TEST_PROBE_RO_HIDE=1
    sect "$TMP/gui-rohide.log" 1 >"$TMP/x1"; sect "$TMP/gui-rohide.log" 2 >"$TMP/x2"; sect "$TMP/gui-rohide.log" 3 >"$TMP/x3"; sect "$TMP/gui-rohide.log" 4 >"$TMP/x4"
    grep -q "SRS-TEST: probe ctw_ro_hide(Monitor, 1) = -1" "$TMP/gui-rohide.out" && ok "ctw_ro_hide on the Monitor tab returns -1" || bad "Monitor tab return: $(grep 'probe ctw_ro_hide' "$TMP/gui-rohide.out")"
    { grep -q "SRS-TEST: probe ctw_ro_hide(Limits, 1) = 0" "$TMP/gui-rohide.out" && grep -q "SRS-TEST: probe ctw_ro_hide(Profiles, 1) = 0" "$TMP/gui-rohide.out"; } && ok "ctw_ro_hide on Limits and Profiles returns 0" || bad "returns: $(grep 'probe ctw_ro_hide' "$TMP/gui-rohide.out")"
    for k in PPT TDC EDC THM boost epp max-clock fmax; do grep -q "^ro limits $k: .* | hidden$" "$TMP/x1" && ok "hidden: Limits $k" || bad "Limits $k not hidden: $(grep "^ro limits $k" "$TMP/x1")"; done
    has "$TMP/x1" "ro limits bios: Your BIOS keeps the permanent values. | shown" "Limits: 'Your BIOS keeps the permanent values.' stays visible"
    grep -q "^ro profiles saved: .* | hidden$" "$TMP/x1" && ok "hidden: Profiles 'Saved profiles arrive ...'" || bad "Profiles line not hidden"
    has "$TMP/x1" "ro profiles heading: Values in effect now | shown" "Profiles: 'Values in effect now' stays"
    grep -q "^ro profiles PPT: .* | shown$" "$TMP/x1" && ok "Profiles: the values in effect stay visible" || bad "Profiles PPT row: $(grep '^ro profiles PPT' "$TMP/x1")"
    has "$TMP/x1" "tab 3 label: ctw-hook-probe: installed by ctw_install_pages" "D's own label (the probe's) is untouched and there"
    for k in PPT TDC EDC THM boost epp max-clock fmax; do grep -q "^ro limits $k: .* | shown$" "$TMP/x2" && ok "the second call (0): Limits $k is shown again" || bad "Limits $k not shown again: $(grep "^ro limits $k" "$TMP/x2")"; done
    has "$TMP/x2" "ro limits PPT: 55.5 W of 140 W (40 %) | shown" "  ... with the current value (hidden rows were still updated)"
    has "$TMP/x2" "ro limits boost: on | shown" "  ... boost current"
    grep -q "^ro profiles saved: .* | shown$" "$TMP/x2" && ok "  ... and the Profiles line is back" || bad "Profiles line not shown again"
    grep -q "^ro limits PPT: .* | hidden$" "$TMP/x3" && ok "hidden again while the window is shown (script call)" || bad "hide while shown: $(grep '^ro limits PPT' "$TMP/x3")"
    grep -q "^rohide 0 1 -> -1" "$TMP/gui-rohide.log" && ok "the call on tab 0 returned -1" || bad "tab 0 return"
    grep -q "^tile PPT: " "$TMP/x3" && ok "  ... the Monitor still shows its limit tiles (nothing changed)" || bad "the Monitor changed"
    grep -q "^ro limits PPT: .* | shown$" "$TMP/x4" && ok "ctw_ro_hide(Limits, 0) shows the Limits rows again" || bad "show again"
    grep -q "^ro profiles saved: .* | shown$" "$TMP/x4" && ok "  ... Profiles was not touched by it (shown, as it was)" || bad "profiles after limits show"
    gui rohideearly "$PROBE" "wait 800
dump
quit" SRS_TEST_PROBE_RO_HIDE=early
    grep -q "SRS-TEST: probe ctw_ro_hide(Limits, 1) before the window = 0" "$TMP/gui-rohideearly.out" && ok "ctw_ro_hide before the window exists returns 0" || bad "early return: $(grep 'probe ctw_ro_hide' "$TMP/gui-rohideearly.out")"
    sect "$TMP/gui-rohideearly.log" 1 >"$TMP/v1"
    for k in PPT TDC EDC THM boost epp max-clock fmax; do grep -q "^ro limits $k: .* | hidden$" "$TMP/v1" && ok "remembered and applied when the tab was built: Limits $k hidden" || bad "Limits $k: $(grep "^ro limits $k" "$TMP/v1")"; done
    has "$TMP/v1" "ro limits bios: Your BIOS keeps the permanent values. | shown" "  ... the BIOS line is shown"
    grep -q "^ro profiles saved: .* | shown$" "$TMP/v1" && ok "  ... Profiles was not asked, so its line is shown" || bad "Profiles line"
else echo "  skip  ctw-ro-hide (no hook probe build given)"; fi


gui nohook "$GUI" "wait 900
dump
quit"
sect "$TMP/gui-nohook.log" 1 >"$TMP/k1"
hasnt "$TMP/k1" "ctw-hook-probe" "the normal srs-gui has no hook and opens without an error"
hasx "$TMP/k1" "window: SRS - CPU Tuning" "  ... the window is there"

echo "== closing SRS: the ec_sys question"
mkdir -p "$R/sys/module/ec_sys" "$R/run"
ino=$(stat -c %i "$R/sys/module/ec_sys")
printf '%s\n' "$ino" >|"$R/run/srs-ec-sys.loaded"
FP=$TMP/pkexec.log
: >|"$FP"
gui ecno "$GUI" "wait 1200
quit" SRS_TEST_CTW_UNLOAD_ANSWER=no SRS_TEST_PKEXEC="$HERE/fake-pkexec.sh" FAKE_PKEXEC_LOG="$FP"
grep -q "SRS-TEST: ec_sys unload question shown, answered no, CPU Tuning window closed" "$TMP/gui-ecno.out" && ok "SRS's marker: the question is shown, answered No, and the CPU Tuning window is closed first" || bad "No: $(grep 'ec_sys unload' "$TMP/gui-ecno.out")"
[ ! -s "$FP" ] && ok "  ... No runs nothing (the stand-in was not called)" || bad "  ... No ran: $(cat "$FP")"
gui ecyes "$GUI" "wait 1200
quit" SRS_TEST_CTW_UNLOAD_ANSWER=yes SRS_TEST_PKEXEC="$HERE/fake-pkexec.sh" FAKE_PKEXEC_LOG="$FP"
grep -q "SRS-TEST: ec_sys unload question shown, answered yes" "$TMP/gui-ecyes.out" && ok "the question is shown, answered Yes" || bad "Yes: no question line"
grep -qx "srs-root --ec-sys unload" "$FP" && ok "  ... Yes runs the stand-in with srs-root --ec-sys unload" || bad "  ... the stand-in's log: $(cat "$FP")"
printf '#!/bin/sh\necho $$ >"%s"\nexec sleep 30\n' "$TMP/slow.pid" >|"$TMP/slow-pkexec.sh"; chmod +x "$TMP/slow-pkexec.sh"
t0=$(date +%s)
gui ectmo "$GUI" "wait 1200
quit" SRS_TEST_CTW_UNLOAD_ANSWER=yes SRS_TEST_PKEXEC="$TMP/slow-pkexec.sh" SRS_TEST_CTW_UNLOAD_TIMEOUT_S=1
t1=$(date +%s)
[ $((t1 - t0)) -lt 15 ] && ok "a password prompt nobody answers: SRS ended after the timeout ($((t1 - t0)) s)" || bad "the unload wait took $((t1 - t0)) s"
grep -q "ec_sys unload: The EC reader (ec_sys) was not unloaded: no answer from the password prompt within 1 s" "$TMP/gui-ectmo.out" && ok "  ... and said so" || bad "  ... no timeout message: $(grep 'ec_sys unload' "$TMP/gui-ectmo.out")"
sp=$(cat "$TMP/slow.pid" 2>/dev/null); [ -n "$sp" ] && ! kill -0 "$sp" 2>/dev/null && ok "  ... the stand-in it started (pid $sp) is gone" || bad "  ... the stand-in is still running (pid '$sp')"
echo 999999999 >|"$R/run/srs-ec-sys.loaded"   # a marker of an older instance: ec_sys was loaded again by someone else
: >|"$FP"
gui ecold "$GUI" "wait 1200
quit" SRS_TEST_CTW_UNLOAD_ANSWER=yes SRS_TEST_PKEXEC="$HERE/fake-pkexec.sh" FAKE_PKEXEC_LOG="$FP"
grep -q "ec_sys unload question" "$TMP/gui-ecold.out" && bad "a stale marker was offered" || ok "a marker that names another ec_sys instance: no question"
rm -f "$R/run/srs-ec-sys.loaded"
gui ecnone "$GUI" "wait 1200
quit" SRS_TEST_CTW_UNLOAD_ANSWER=yes SRS_TEST_PKEXEC="$HERE/fake-pkexec.sh" FAKE_PKEXEC_LOG="$FP"
grep -q "ec_sys unload question" "$TMP/gui-ecnone.out" && bad "no marker, but a question" || ok "without the marker there is no question"
[ ! -s "$FP" ] && ok "  ... and nothing runs" || bad "  ... the stand-in ran: $(cat "$FP")"

echo "== Checks tab (task 15): the four checks on the made-up 2 x 2 CPU, one-second steps"
export SRS_TEST_CPUSEE_PM_MIN_MS=100
CK="SRS_TEST_CPUSEE_SECS=1"
REC=$XDG_STATE_HOME/srs/cpu-check-run.json
rm -f "$REC" "$XDG_CACHE_HOME/srs"/cpu-check-*.txt
gui ckboost "$GUI" "tab 2
wait 600
dump
ck 0
startans yes
ckstart
wait 500
dump
ckwait 40
wait 700
dump
ckcopy
cksave
dump
quit" $CK
sect "$TMP/gui-ckboost.log" 1 >"$TMP/b1"; sect "$TMP/gui-ckboost.log" 2 >"$TMP/b2"; sect "$TMP/gui-ckboost.log" 3 >"$TMP/b3"; sect "$TMP/gui-ckboost.log" 4 >"$TMP/b4"
has "$TMP/b1" "checks kinds: Boost by core count | Clock stretch & frequency | V/F picture | Efficiency" "Checks: the four checks are a choice"
for k in 0 1 2 3; do
    grep -qE "^checks desc $k: .*about [0-9]+ minute" "$TMP/b1" && ok "  ... check $k has its line with how long it takes (about N minutes)" || bad "check $k's line: $(grep "^checks desc $k" "$TMP/b1")"
done
grep -qE "^checks desc 1: Loads one core at a time, best-ranked core first, " "$TMP/b1" && ok "  ... (4.0.1, owner note n6) Clock stretch's line says best-ranked core first" || bad "check 1's line: $(grep "^checks desc 1" "$TMP/b1")"
has "$TMP/b1" "checks start: sensitive" "Start is available when nothing else runs"
has "$TMP/b1" "checks stop: greyed" "Stop is greyed when nothing runs"
grep -qF "SRS-TEST: question: This runs a CPU load for about 1 minute. Save your work first." "$TMP/gui-ckboost.out" && ok "Start asks first: \"This runs a CPU load for about 1 minute. Save your work first.\"" || bad "the ask-first words: $(grep 'SRS-TEST: question' "$TMP/gui-ckboost.out")"
has "$TMP/b2" "checks running: 1" "while the check runs: running"
has "$TMP/b2" "checks start: greyed" "  ... Start is greyed"
has "$TMP/b2" "checks stop: sensitive" "  ... Stop is available"
n=$(grep -cE '^checks row [0-9]+: [12] \|' "$TMP/b3")
[ "$n" = 2 ] && ok "Boost with 1-second steps fills 2 rows (1 and 2 busy cores)" || { bad "Boost rows: $n"; grep '^checks' "$TMP/b3"; }
has "$TMP/b3" "checks running: 0" "the check ended"
grep -qE "^checks result: (The clock falls from [0-9]+ MHz with 1 busy core to [0-9]+ MHz with 2\.|[0-9]+ MHz with 1 busy core\.) / 1 busy core: average [0-9]+ MHz, lowest [0-9]+ MHz; held back by " "$TMP/b3" \
    && ok "(release, item 12) Boost's result in plain words first: the headline, then one line per step" || bad "Boost's plain result: $(grep '^checks result' "$TMP/b3")"
grep -qE "^checks result: .* / Machine checks: none during the run\." "$TMP/b3" && ok "  ... (4.0.1, owner note n5) and \"Machine checks: none during the run.\" (an empty made-up log)" || bad "the machine-check line: $(grep '^checks result' "$TMP/b3")"
grep -qE "^checks status: .*finished" "$TMP/b3" && ok "the status line says finished" || bad "status: $(grep '^checks status' "$TMP/b3")"
grep -qE "^checks plot: boost [2-9][0-9]* points drawn" "$TMP/b3" && ok "the Boost plot (cairo) drew its points" || bad "plot: $(grep '^checks plot' "$TMP/b3")"
grep -E '^checks row [0-9]+: ' "$TMP/b3" | grep -q "color=green" && bad "a Boost row is green" || ok "no Boost row is green (a clean-looking row is plain)"
hasx "$TMP/b4" "checks copied: Boost by core count" "Copy result: the report text is on the clipboard"
ls "$XDG_CACHE_HOME/srs"/cpu-check-*.txt >/dev/null 2>&1 && ok "Save wrote ~/.cache/srs/cpu-check-*.txt" || bad "no saved file"
grep -q '"boost"' "$REC" 2>/dev/null && ok "the run record has the result" || bad "the run record"

echo "== Clock stretch: a verdict per core; the made-up 4 % gap core is red \"stretching\""
rm -f "$REC"
gui ckstretch "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_FAKE_GAP=0:4.0
sect "$TMP/gui-ckstretch.log" 1 >"$TMP/s1"
grep -E '^checks row [0-9]+: Core 0 ' "$TMP/s1" | grep -q "stretching.*color=red" && ok "Core 0 (made-up gap 4 %): \"stretching\", red" || { bad "Core 0's row"; grep '^checks' "$TMP/s1"; }
grep -E '^checks row [0-9]+: Core 1 ' "$TMP/s1" | grep -qE "(stretching).*color=" && ! grep -E '^checks row [0-9]+: Core 1 ' "$TMP/s1" | grep -q "not measured" && ok "Core 1 (the request is read from the PM table, clk_req 317+i, confirmed at C-1): a verdict, not \"not measured\"" || { bad "Core 1's row"; grep '^checks row' "$TMP/s1"; }
grep -q "^checks result: .*color=red" "$TMP/s1" && ok "the result line is red (stretching found)" || bad "result: $(grep '^checks result' "$TMP/s1")"
grep -qE "^checks result: Core 0: stretching \(4\.0 % under\)[.;][^/]* / Core [01]: [0-9]+ MHz asked" "$TMP/s1" && ok "(release, item 12) verdict first: \"Core 0: stretching (4.0 % under).\", then one line per core with its numbers" \
    || bad "the plain stretch result: $(grep '^checks result' "$TMP/s1")"
rm -f "$REC"
gui ckstretch2 "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK
sect "$TMP/gui-ckstretch2.log" 1 >"$TMP/s2"
grep -E '^checks row ' "$TMP/s2" | grep -q "not measured" && bad "a row says not measured although the PM table has the requested clock (clk_req, C-1)" || ok "the requested clock is read from the PM table (clk_req 317+i, confirmed at C-1): no row says \"not measured\""
[ "$(grep -cE '^checks row ' "$TMP/s2")" = 2 ] && ok "  ... both cores have a row with a verdict" || bad "the stretch rows: $(grep '^checks row' "$TMP/s2")"
grep -qE "^checks result: (No clock stretching on any core\.|Core [01]: (possible )?stretching \([0-9.]+ % under[^)]*\)[^/]*) / Core [01]: [0-9]+ MHz asked, [0-9]+ MHz worked \(timed chain\), [0-9]+ MHz effective - " "$TMP/s2" \
    && ok "(release, item 12) a headline first (no stretching, or the worst core), then asked / worked / effective per core (the made-up chain runs on this busy test PC)" || bad "the plain result: $(grep '^checks result' "$TMP/s2")"
rm -f "$REC"
gui ckother "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_OTHER_PCT=35
sect "$TMP/gui-ckother.log" 1 >"$TMP/s3"
grep -qF "Another program used 35 % of the CPU during this check, so these numbers are lower than they should be. Run it again when the PC is idle." "$TMP/s3" \
    && ok "(release, item 12) another program's CPU use in plain words: 35 %, numbers lower, run it again when idle" || bad "the background-load sentence: $(grep '^checks \(result\|warn\)' "$TMP/s3")"
rm -f "$REC"
gui ckbusy "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_OTHER_PCT=3 SRS_TEST_BUSY_PROC="$HERE/busy_fixtures/run"
sect "$TMP/gui-ckbusy.log" 1 >"$TMP/s4"
grep -qF "amiberry kept one core 58 % busy during this check, so these numbers are lower than they should be. Run it again when the PC is idle." "$TMP/s4" \
    && ok "(4.3) one program kept a core busy, in plain words: amiberry, 58 %, numbers lower, run it again when idle" || bad "the one-program sentence: $(grep '^checks \(result\|warn\)' "$TMP/s4")"
grep -qF "another program was busy during this run: amiberry used 58 % of one core (4 % of the whole CPU): results will be lower" "$TMP/s4" \
    && ok "  ... and the warning line has busy_warning's words" || bad "the warning line: $(grep '^checks warn' "$TMP/s4")"
grep -q "Another program used" "$TMP/s4" && bad "  ... the total's sentence too (3 % is under 10 %)" || ok "  ... and no total sentence (3 % is under 10 %)"
rm -f "$REC"
gui ckmulti "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_OTHER_PCT=3 SRS_TEST_BUSY_PROC="$HERE/busy_fixtures/multi"
sect "$TMP/gui-ckmulti.log" 1 >"$TMP/s5"
grep -qF "amiberry kept 1.8 cores busy during this check, so these numbers are lower than they should be. Run it again when the PC is idle." "$TMP/s5" \
    && ok "(4.3) a program with several busy threads reads in cores: amiberry kept 1.8 cores busy (181 % of one core)" || bad "the several-cores sentence: $(grep '^checks \(result\|warn\)' "$TMP/s5")"
grep -q "kept one core" "$TMP/s5" && bad "  ... 'one core 181 %' is shown too" || ok "  ... and never 'kept one core 181 % busy'"
# the edge between the two sentences (review M9): a single-threaded program can read a little over 100 % of one core (the
# two reads are not at the same instant). Up to 105 % it is "one core", and never more than "100 % busy"; from 106 % on it
# is "1.1 cores" or more. core103 = 580 ticks in 5.63 s (103.02 %), core107 = 580 ticks in 5.42 s (107.01 %)
for edge in "core103|amiberry kept one core 100 % busy during this check|kept 1\.[0-9] cores\|kept one core 10[1-9] %" \
            "core107|amiberry kept 1.1 cores busy during this check|kept one core"; do
    fx=${edge%%|*}; rest=${edge#*|}; want=${rest%%|*}; never=${rest#*|}
    rm -f "$REC"
    gui "ck$fx" "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_OTHER_PCT=3 SRS_TEST_BUSY_PROC="$HERE/busy_fixtures/$fx"
    sect "$TMP/gui-ck$fx.log" 1 >"$TMP/s5e"
    grep -qF "$want, so these numbers are lower than they should be. Run it again when the PC is idle." "$TMP/s5e" \
        && ok "(review M9) $fx: '$want'" || bad "$fx, want '$want': $(grep '^checks \(result\|warn\)' "$TMP/s5e")"
    grep -q "$never" "$TMP/s5e" && bad "  ... $fx: the other sentence (or more than 100 % of one core) is shown too" || ok "  ... and not the other sentence, never more than 100 % of one core"
done

echo "== (release, owner 2026-12-10) Checks on a made-up 8-core CPU: all 8 result rows show; a taller window gives a taller table"
R8=$TMP/sysfs8
cp -r "$R" "$R8"; rm -rf "$R8"/sys/devices/system/cpu/cpu[0-9]*
for i in $(seq 0 15); do
    c=$R8/sys/devices/system/cpu/cpu$i
    mkdir -p "$c/topology" "$c/cpufreq" "$c/cache/index3"
    echo $((i % 8)) >|"$c/topology/core_id"; echo 0 >|"$c/topology/physical_package_id"; echo 0 >|"$c/topology/die_id"
    echo "$((i % 8)),$((i % 8 + 8))" >|"$c/topology/thread_siblings_list"; echo 0 >|"$c/cache/index3/id"
    echo 4400000 >|"$c/cpufreq/scaling_cur_freq"; echo amd-pstate-epp >|"$c/cpufreq/scaling_driver"
    echo balance_performance >|"$c/cpufreq/energy_performance_preference"; echo 5700000 >|"$c/cpufreq/scaling_max_freq"
    echo $((200 + i % 8)) >|"$c/cpufreq/amd_pstate_prefcore_ranking"
done
tbl() { sed -n 's/^checks table: rows \([0-9]*\), fully visible \([0-9]*\), height \([0-9]*\), tooltip column \(-*[0-9]*\)$/\1 \2 \3 \4/p' "$1"; }
for kind in 1 2; do
    name=$([ $kind = 1 ] && echo stretch || echo vf)
    rm -f "$REC"
    gui ck8$name "$GUI" "tab 2
wait 400
ck $kind
startans yes
ckstart
ckwait 50
wait 700
dump
winheight 1700
wait 1500
dump
quit" $CK SRS_TEST_SYSFS_ROOT=$R8
    sect "$TMP/gui-ck8$name.log" 1 >"$TMP/k8a"; sect "$TMP/gui-ck8$name.log" 2 >"$TMP/k8b"
    read -r n1 f1 h1 tc1 <<<"$(tbl "$TMP/k8a")"; read -r n2 f2 h2 tc2 <<<"$(tbl "$TMP/k8b")"
    [ "${n1:-0}" = 8 ] && [ "${f1:-0}" = 8 ] && ok "$name, 8 cores, default window size: all 8 result rows inside the table (height ${h1} px)" || { bad "$name: table '$(grep '^checks table' "$TMP/k8a")'"; grep -E '^checks (row|status|result)' "$TMP/k8a" | head -12; }
    [ -n "$h2" ] && [ -n "$h1" ] && [ "$h2" -gt "$h1" ] && [ "${f2:-0}" = 8 ] && ok "  ... a taller window: a taller table (${h1} -> ${h2} px), all 8 rows still shown" || bad "  ... after the window grew: '$(grep '^checks table' "$TMP/k8b")' (before: height ${h1:-?})"
    [ "${tc1:--1}" -ge 0 ] && ok "  ... the Details column's whole text is the row's tooltip" || bad "  ... no tooltip column (${tc1:-none})"
    if [ $kind = 2 ]; then
        p1=$(sed -n 's/^checks plot height: //p' "$TMP/k8a"); p2=$(sed -n 's/^checks plot height: //p' "$TMP/k8b")
        [ "$p1" = 220 ] && [ "$p2" = 220 ] && ok "  ... the V/F plot keeps its 220 px (the table takes the spare height)" || bad "  ... the V/F plot: ${p1:-not shown} -> ${p2:-not shown} px"
        grep -qE "^checks plot: vf [1-9][0-9]* points drawn" "$TMP/k8a" && ok "  ... and it is drawn at the default window size (above the table)" || bad "  ... the V/F plot was not drawn: $(grep '^checks plot' "$TMP/k8a")"
    fi
done

echo "== a wrong result is red and never green"
rm -f "$REC"
gui ckwrong "$GUI" "tab 2
wait 400
ck 0
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CYCLER_FAULT=int
sect "$TMP/gui-ckwrong.log" 1 >"$TMP/w1"
grep -qE "^checks result: .*(wrong result|WRONG RESULT).*color=red" "$TMP/w1" && ok "a wrong result: the result line is red" || { bad "wrong result line"; grep '^checks' "$TMP/w1"; }
grep -E '^checks row ' "$TMP/w1" | grep -q "color=green" && bad "a wrong result with a green row" || ok "  ... no row is green"
grep -qE "^checks result: FAILED: with [0-9]+ busy cores? the load gave a wrong result" "$TMP/w1" && ok "(review I-1) the wrong result is the headline: \"FAILED: with N busy cores the load gave a wrong result\"" \
    || bad "the wrong-result headline: $(grep '^checks result' "$TMP/w1")"

echo "== (review I-1) machine-check errors during a stretch run are the headline; a stopped stretch run never blames the CPU"
rm -f "$REC" "$TMP/ckmce.done"; : >|"$TMP/kmsg-mce"
# the machine checks are appended again and again (new sequence numbers each time) while the window runs, so some land inside a
# step whatever the window's start-up time; the loop ends when the window has ended
( seq0=0; while [ ! -e "$TMP/ckmce.done" ] && [ $seq0 -lt 4000 ]; do
    python3 -I - "$HERE/fixtures/mce-zen4-mixed.txt" "$seq0" >>"$TMP/kmsg-mce" <<'PY2'
import sys
seq = int(sys.argv[2])
for l in open(sys.argv[1]).read().splitlines():
    if not l or l.startswith("#"): continue
    print("6,%d,%d,-;%s" % (seq, 1000000 + seq * 1000, l)); seq += 1
PY2
    seq0=$((seq0 + 100)); sleep 0.4; done ) & MPID=$!
gui ckmce "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_SECS=3 SRS_TEST_CPUSEE_KMSG=$TMP/kmsg-mce
: >"$TMP/ckmce.done"; wait "$MPID" 2>/dev/null
sect "$TMP/gui-ckmce.log" 1 >"$TMP/m1"
grep -qE "^checks result: FAILED: (core [01] logged [0-9]+ machine-check errors?|machine-check errors were logged during the check)" "$TMP/m1" && ok "machine checks: \"FAILED: core N logged N machine-check errors\" comes first" \
    || bad "the machine-check headline: $(grep '^checks result' "$TMP/m1")"
grep -E '^checks result: ' "$TMP/m1" | grep -q "No clock stretching on any core" && grep -E '^checks result: ' "$TMP/m1" | grep -qv "^checks result: FAILED" && bad "  ... it opens with \"No clock stretching\"" || ok "  ... it never opens with \"No clock stretching on any core\""
rm -f "$REC"
gui ckstopst "$GUI" "tab 2
wait 400
ck 1
startans yes
ckstart
wait 2000
ckstop
ckwait 10
wait 500
dump
quit" SRS_TEST_CPUSEE_SECS=30
sect "$TMP/gui-ckstopst.log" 1 >"$TMP/t2"
grep -qE "^checks result: (Stopped|No result)" "$TMP/t2" && ! grep -q "could not be measured on this CPU" "$TMP/t2" && ok "a stopped stretch run: \"Stopped ...\" / \"No result ...\", never \"could not be measured on this CPU\"" \
    || bad "the stopped stretch result: $(grep '^checks result' "$TMP/t2")"

echo "== the gate: Start is greyed with the reason while another load holds a lock; polled every 2 s"
holdflock() {   # holdflock NAME: a child takes flock on the run lock NAME (as run_record.c does) until killed
    rm -f "$TMP/ready"
    mkdir -p "$XDG_STATE_HOME/srs"
    python3 -I -c 'import fcntl, sys, time
f = open(sys.argv[1], "w"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2], "w").close(); time.sleep(60)' "$XDG_STATE_HOME/srs/$1" "$TMP/ready" & CPID=$!
    for i in $(seq 1 60); do [ -e "$TMP/ready" ] && return 0; sleep 0.1; done
    bad "the holder of $1 did not start"
}
release() { [ -n "$CPID" ] && { kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null; }; CPID=; }
rm -f "$REC"
holdflock core-cycler.lock
( sleep 5; kill "$CPID" 2>/dev/null ) & KPID=$!
gui ckgate "$GUI" "tab 2
wait 1200
dump
startans yes
ckstart
wait 500
dump
wait 6000
dump
quit" $CK
wait "$KPID" 2>/dev/null; release
sect "$TMP/gui-ckgate.log" 1 >"$TMP/g1"; sect "$TMP/gui-ckgate.log" 2 >"$TMP/g2"; sect "$TMP/gui-ckgate.log" 3 >"$TMP/g3"
has "$TMP/g1" "checks start: greyed" "core-cycler.lock held by another process: Start is greyed"
grep -E "^checks reason: .*Core Cycler" "$TMP/g1" >/dev/null && ok "  ... with the reason naming the Core Cycler" || bad "the reason: $(grep '^checks reason' "$TMP/g1")"
[ ! -e "$REC" ] && ok "  ... and pressing Start started nothing" || bad "a check ran while the Core Cycler held its lock"
grep -q "SRS-TEST: question" "$TMP/gui-ckgate.out" && bad "a question was asked although Start was greyed" || ok "  ... no question asked either"
has "$TMP/g3" "checks start: sensitive" "the lock let go: Start is back within the 2 s poll"
grep -E "^checks reason: .*Core Cycler" "$TMP/g3" >/dev/null && bad "the reason is still shown" || ok "  ... and the reason is gone"

echo "== bench.lock held by another process: the question; No starts nothing, Yes starts the check (Ask is never a refusal)"
rm -f "$REC"
sleep 300 & BPID=$!
echo "$BPID Crypto Benchmark" >|"$TMP/bench.lock"
gui ckask "$GUI" "tab 2
wait 1200
dump
startans yes
askans no
ckstart
wait 800
dump
askans yes
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_BENCH_LOCK="$TMP/bench.lock"
kill "$BPID" 2>/dev/null; wait "$BPID" 2>/dev/null; rm -f "$TMP/bench.lock"
sect "$TMP/gui-ckask.log" 1 >"$TMP/a1"; sect "$TMP/gui-ckask.log" 2 >"$TMP/a2"; sect "$TMP/gui-ckask.log" 3 >"$TMP/a3"
has "$TMP/a1" "checks start: sensitive" "bench.lock of another process: Start stays available (it asks, it does not refuse)"
grep -qE "SRS-TEST: question: [Aa]nother SRS benchmark \(Crypto Benchmark, PID [0-9]+\) is running.* Start the check anyway\?" "$TMP/gui-ckask.out" && ok "Start asks \"<the other load> ... Start the check anyway?\"" || bad "the ask: $(grep 'SRS-TEST: question' "$TMP/gui-ckask.out")"
has "$TMP/a2" "checks running: 0" "No: nothing started"
[ "$(grep -c 'is running.* Start the check anyway' "$TMP/gui-ckask.out")" = 2 ] && ok "  ... the question was asked again for the second Start" || bad "ask count: $(grep -c 'Start the check anyway' "$TMP/gui-ckask.out")"
n=$(grep -cE '^checks row [0-9]+: [12] \|' "$TMP/a3")
[ "$n" = 2 ] && ok "Yes: the check ran (2 rows)" || { bad "Yes did not start the check (rows $n)"; grep '^checks' "$TMP/a3"; }

echo "== Stop ends within 2 s; the record says stopped"
rm -f "$REC"
gui ckstop "$GUI" "tab 2
wait 400
ck 0
startans yes
ckstart
wait 2500
ckstop
ckwait 10
wait 500
dump
quit" SRS_TEST_CPUSEE_SECS=30
sect "$TMP/gui-ckstop.log" 1 >"$TMP/t1"
has "$TMP/t1" "checks running: 0" "Stop ended the 30-second step"
ms=$(sed -n 's/^checks stop-took-ms: //p' "$TMP/t1"); [ -n "$ms" ] && [ "$ms" -le 2000 ] && ok "  ... within 2 s ($ms ms)" || bad "Stop took '$ms' ms"
grep -qiE "^checks status: .*stopped" "$TMP/t1" && ok "  ... the status says stopped" || bad "status: $(grep '^checks status' "$TMP/t1")"
grep -q '"stopped": true' "$REC" 2>/dev/null && ok "  ... and cpu-check-run.json says stopped" || bad "record: $(head -c 300 "$REC" 2>/dev/null)"
grep -qE "^checks result: .*color=orange" "$TMP/t1" && ok "  ... the result is orange, not green" || bad "result: $(grep '^checks result' "$TMP/t1")"

echo "== closing the window during a check: Stop it / Keep running"
rm -f "$REC"
gui ckclose "$GUI" "tab 2
wait 400
ck 0
startans yes
ckstart
wait 1500
closeans keep
closewin
wait 600
dump
closeans stop
closewin
wait 600
dump
quit" SRS_TEST_CPUSEE_SECS=30
sect "$TMP/gui-ckclose.log" 1 >"$TMP/k1c"; sect "$TMP/gui-ckclose.log" 2 >"$TMP/k2c"
grep -qF "SRS-TEST: question: A CPU check is still running" "$TMP/gui-ckclose.out" && grep -q "Stop it" "$TMP/gui-ckclose.out" && ok "closing asks: Stop it or Keep running" || bad "close question: $(grep 'SRS-TEST: question' "$TMP/gui-ckclose.out")"
hasx "$TMP/k1c" "window: SRS - CPU Tuning" "Keep running: the window stays"
has "$TMP/k1c" "checks running: 1" "  ... and the check goes on"
has "$TMP/k2c" "window: (none)" "Stop it: the window closes"
grep -q '"stopped": true' "$REC" 2>/dev/null && ok "  ... and the check was stopped (the record says so)" || bad "record after Stop it: $(head -c 300 "$REC" 2>/dev/null)"

echo "== closing SRS's main window during a check: Stop it / Keep running (SRS_TEST_LEAVE_ANSWER)"
rm -f "$REC"
gui ckmkeep "$GUI" "tab 2
wait 400
ck 0
startans yes
ckstart
wait 1500
closemain
wait 800
dump
wait 300
quit" SRS_TEST_CPUSEE_SECS=30 SRS_TEST_LEAVE_ANSWER=keep
sect "$TMP/gui-ckmkeep.log" 1 >"$TMP/m1"
grep -q "SRS-TEST: leave guard: A CPU check is still running -> keep" "$TMP/gui-ckmkeep.out" && ok "closing the main window asks (Keep running answered)" || bad "no leave guard line: $(grep 'leave guard' "$TMP/gui-ckmkeep.out")"
hasx "$TMP/m1" "window: SRS - CPU Tuning" "Keep running: the CPU Tuning window is still there"
has "$TMP/m1" "checks running: 1" "  ... and the check goes on"
rm -f "$REC"
gui ckmstop "$GUI" "tab 2
wait 400
ck 0
startans yes
ckstart
wait 1500
closemain
wait 3000
quit" SRS_TEST_CPUSEE_SECS=30 SRS_TEST_LEAVE_ANSWER=stop
grep -q "SRS-TEST: leave guard: A CPU check is still running -> stop" "$TMP/gui-ckmstop.out" && ok "closing the main window asks (Stop it answered)" || bad "no stop line: $(grep 'leave guard' "$TMP/gui-ckmstop.out")"
grep -q '"stopped": true' "$REC" 2>/dev/null && ok "  ... the check was stopped (cpu-check-run.json says stopped)" || bad "record after Stop it: $(head -c 300 "$REC" 2>/dev/null)"
for k in 1 2; do :; done

echo "== SIGTERM during a check stops it (the signal hook)"
rm -f "$REC"
printf '%s\n' "tab 2
wait 400
ck 0
startans yes
ckstart
wait 60000" >|"$TMP/script-cksig"
"$DFLSIG" INT,HUP,TERM env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_CPUSEE_SECS=30 "SRS_TEST_CTW_SCRIPT=$TMP/script-cksig" "SRS_TEST_CTW_LOG=$TMP/gui-cksig.log" \
    "$GUI" --gui-new --gui-open=cputune >"$TMP/gui-cksig.out" 2>&1 & GPID=$!
for i in $(seq 1 60); do [ -f "$XDG_STATE_HOME/srs/cpu-check.lock" ] && grep -q "SRS-TEST: question" "$TMP/gui-cksig.out" && break; sleep 0.25; done
sleep 2
kill -TERM "$GPID" 2>/dev/null
for i in $(seq 1 60); do kill -0 "$GPID" 2>/dev/null || break; sleep 0.25; done
if kill -0 "$GPID" 2>/dev/null; then bad "SRS did not end after SIGTERM"; kill -9 "$GPID" 2>/dev/null; fi
wait "$GPID" 2>/dev/null; GRC=$?; GPID=
[ $GRC = 143 ] && ok "SRS ended by the signal itself (143)" || bad "exit $GRC after SIGTERM"
grep -q '"stopped": true' "$REC" 2>/dev/null && ok "  ... and cpu-check-run.json says stopped (not left as running)" || bad "record after SIGTERM: $(head -c 300 "$REC" 2>/dev/null)"
grep -q "SRS-TEST: signal 15: stopping a CPU check" "$TMP/gui-cksig.out" && ok "  ... the hook said it stopped a CPU check" || bad "hook line: $(grep 'SRS-TEST: signal' "$TMP/gui-cksig.out")"

echo "== V/F picture: a plot and a row per core; Efficiency: a score, and the second run shows a % against the first"
rm -f "$REC"
gui ckvf "$GUI" "tab 2
wait 400
ck 2
startans yes
ckstart
ckwait 90
wait 800
dump
quit" $CK
sect "$TMP/gui-ckvf.log" 1 >"$TMP/v1c"
n=$(grep -cE '^checks row [0-9]+: Core [01] ' "$TMP/v1c")
[ "$n" = 2 ] && ok "V/F: one row per core (2)" || { bad "V/F rows: $n"; grep '^checks' "$TMP/v1c"; }
grep -qE "^checks plot: vf [1-9][0-9]* points drawn" "$TMP/v1c" && ok "  ... and the V/F plot drew its points" || bad "V/F plot: $(grep '^checks plot' "$TMP/v1c")"
grep -E '^checks row ' "$TMP/v1c" | grep -q "color=green" && bad "a V/F row is green" || ok "  ... no V/F row is green"
echo "== eCLK 104: the PM clock is confirmed 100 MHz based (C-1), so V/F is a firm result, like the CLI's exit 0"
rm -f "$REC"
gui ckvf104 "$GUI" "tab 2
wait 400
ck 2
startans yes
ckstart
ckwait 90
wait 800
dump
quit" $CK SRS_BASE_CLOCK_MHZ=104
sect "$TMP/gui-ckvf104.log" 1 >"$TMP/v4"
grep -qE "^checks result: [0-9]+ cores? observed; the highest clock was [0-9]+ MHz at [0-9.]+ V \(core [0-9]+\)\. / Core [0-9]+: highest " "$TMP/v4" && ! grep -q "unconfirmed" "$TMP/v4" && ok "V/F at eCLK 104: a firm result, no unconfirmed-basis words (the basis was decided at C-1)" || { bad "V/F at eCLK 104 result: $(grep '^checks result' "$TMP/v4")"; }
grep -qE "^checks result: .* / Machine checks: none during the run\." "$TMP/v4" && ok "  ... (4.0.1, owner note n5) the V/F result says \"Machine checks: none during the run.\"" || bad "V/F's machine-check line: $(grep '^checks result' "$TMP/v4")"
rm -f "$REC"
gui ckeff "$GUI" "tab 2
wait 400
ck 3
startans yes
ckstart
ckwait 40
wait 700
dump
ckstart
ckwait 40
wait 700
dump
quit" $CK SRS_TEST_CPUSEE_EFF_LAX=1   # no confirmation hook: PPT is confirmed at C-1, so Efficiency starts by itself
sect "$TMP/gui-ckeff.log" 1 >"$TMP/e1"; sect "$TMP/gui-ckeff.log" 2 >"$TMP/e2"
grep -qE "^checks row 0: [0-9.e+-]+ \|" "$TMP/e1" && ok "Efficiency: a score row (passes per joule)" || { bad "Efficiency row"; grep '^checks' "$TMP/e1"; }
grep -qE "^checks result: [0-9.e+-]+ passes per joule\. / [0-9]+ passes in [0-9]+ s, [0-9]+ J, [0-9.]+ W on average" "$TMP/e1" && ok "(release, item 12) Efficiency's result in plain words first" || bad "Efficiency's plain result: $(grep '^checks result' "$TMP/e1")"
chg=$(grep -E '^checks row 0: ' "$TMP/e1" | awk -F' [|] ' '{print $6}')
case "$chg" in *%*) bad "the first run's Change cell shows a % with nothing to compare: '$chg' ($(grep '^checks row 0' "$TMP/e1"))";; *) ok "  ... the first run's Change cell has no % ('$chg': nothing earlier to compare with)";; esac
grep -E '^checks row 0: ' "$TMP/e2" | grep -qE "[+-][0-9.]+ %" && ok "the second run shows a % against the first" || { bad "second run's %"; grep '^checks' "$TMP/e2"; }
has "$TMP/e2" "checks hist rows: 2" "the history list holds both runs"
grep -qE "^checks compare: " "$TMP/e2" && ok "\"Compare with\" names the earlier run" || bad "compare: $(grep '^checks compare' "$TMP/e2")"

echo "== the ready-made window still opens without a check (Checks idle)"
gui ckidle "$GUI" "wait 900
dump
quit"
sect "$TMP/gui-ckidle.log" 1 >"$TMP/i1"
hasnt "$TMP/i1" "tab 2 label: Checks: timed CPU checks" "the placeholder note is gone from the Checks tab"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
