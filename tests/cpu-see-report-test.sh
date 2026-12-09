#!/usr/bin/env bash
# tests/cpu-see-report-test.sh - SRS 4.0 chain C task 3, the report side of cpu_pm.c (make test-cpu-see runs it):
#   t_cpm_provisional_hidden (report): the PROVISIONAL rows change nothing in the 3.2 report: [cpu-volts] still shows
#     "55.5 W of 140 W limit" from indexes 3 / 2, also with the test hook naming ppt=7, and shows no TDC / EDC / THM limit;
#   M1: the version / core / layout gates run before pm_table is read: an unknown layout with an unreadable pm_table says
#     "not known ..." / "PM table layout not known ...", never "pm_table not readable";
#   M4: [amd-smu], [amd-pmt] and [amd-pmt-0] read through cpu_pm.c: in test mode, under the fake-sysfs shim, without
#     SRS_RSMU_DIR they say "test mode: the real CPU is never read", show no SMU value and the shim logs no BLOCKED open;
#     with SRS_RSMU_DIR they show the made-up folder (sentinel table 0x540104) and their old words for a missing folder
#     and an unreadable pm_table.
#   M5 (task 4, carried from task 3's review): [fak-pmts], [mem-tweak] and the Cache & Memory benchmark's Infinity Fabric line
#     (bench_cachemem.c) read the PM table through cpu_pm.c too: in test mode, under the shim, without SRS_RSMU_DIR they say
#     "test mode: the real CPU is never read" and the shim logs no open of the real driver; with SRS_RSMU_DIR they show the
#     made-up folder (the benchmark runs 0.2 s on one cache level, in a private home).
#   tests/cpu-see-report-test.sh SYSREPORT-SEARCH FAKE-SYSFS-SO
# SAFETY: made-up folders only (SRS_RSMU_DIR); the M4 runs have the shim preloaded, which refuses and logs any open of the
# real /sys/kernel/ryzen_smu_drv. No root, no SMU command, no MSR.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; SHIM=${2:-}
[ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH FAKE-SYSFS-SO"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
SHIM=$(cd "$(dirname "$SHIM")" && pwd)/$(basename "$SHIM")
TMP=$(mktemp -d); trap 'chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"' EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" <<<"$1" && ok "$3" || { bad "$3"; printf '        wanted: %s\n' "$2"; }; }
hasnt() { grep -qF -- "$2" <<<"$1" && { bad "$3"; printf '        did not want: %s\n' "$2"; } || ok "$3"; }
mk() {   # $1 dir, $2 version (hex), $3 python expression filling t (a list of 1024 floats), $4 codename (optional)
    mkdir -p "$1"
    python3 -I -c "import struct,sys
t=[0.0]*1024
$3
open(sys.argv[1]+'/pm_table','wb').write(struct.pack('<1024f',*t))
open(sys.argv[1]+'/pm_table_version','wb').write(struct.pack('<I',$2))" "$1"
    [ -n "${4:-}" ] && printf '%s\n' "$4" >"$1/codename"
    return 0
}
run() { timeout 60 "$BIN" "-save=$1=STDOUT" --no-redact 2>&1; }
# 4.0 task 9: an unreadable pm_table (and [umc-regs]) ask SRS's GPU service; also when run by hand, never the real one
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
NC=$(lscpu -p=CORE,SOCKET 2>/dev/null | grep -v '^#' | awk -F, '$2==0' | sort -u | wc -l)

echo "== t_cpm_provisional_hidden (report): the 3.2 report is unchanged ($NC cores here)"
mk "$TMP/a" 0x540104 't[2]=140;t[3]=55.5;t[11]=61.2;t[271]=1.25;t[275]=1.2
t[7]=77.7;t[8]=111;t[9]=44.4;t[10]=95;t[61]=166;t[62]=66.6;t[63]=63.3;t[52]=1.234;t[57]=1.092;t[268]=0.95
for i in range(8): t[301+i]=1.0+i/100; t[309+i]=40+i; t[317+i]=4.9+i/10; t[325+i]=4.5+i/10'
if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then
    O=$(SRS_RSMU_DIR=$TMP/a run '[cpu-volts]')
    has "$O" "55.5 W of 140 W limit" "[cpu-volts]: PPT 3 and its limit 2, as in 3.2"
    hasnt "$O" "77.7 W" "[cpu-volts]: index 7 (PPT's second candidate) is not shown"
    hasnt "$O" "TDC" "[cpu-volts]: no TDC row"
    hasnt "$O" "EDC" "[cpu-volts]: no EDC row"
    O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_CONFIRMED=ppt=7,ppt_limit SRS_RSMU_DIR=$TMP/a run '[cpu-volts]')
    has "$O" "55.5 W of 140 W limit" "[cpu-volts] with the test hook ppt=7: still index 3 (the hook is for 4.0 views only)"
else
    echo "  skip  this PC has $NC cores (the core decode needs 1 .. 8)"
fi

echo "== M1: the gates run before pm_table is read"
if [ "$(id -u)" = 0 ]; then
    echo "  skip  running as root: a mode-0000 pm_table is still readable"
else
    mk "$TMP/b" 0x540108 't[271]=1.25'
    chmod 000 "$TMP/b/pm_table"
    O=$(SRS_RSMU_DIR=$TMP/b run '[cpu-volts]')
    has "$O" "not known for PM table version 0x540108" "[cpu-volts]: unknown version, unreadable pm_table: \"not known\""
    hasnt "$O" "pm_table not readable" "[cpu-volts]: ... and not \"pm_table not readable\" (pm_table never opened)"
    mk "$TMP/c" 0x530001 't[70]=2000' 99
    chmod 000 "$TMP/c/pm_table"
    O=$(SRS_RSMU_DIR=$TMP/c run '[cpu-speeds]')
    has "$O" "PM table layout not known (codename 99, version 0x530001)" "[cpu-speeds]: unknown layout, unreadable pm_table: \"layout not known\""
    hasnt "$O" "pm_table not readable" "[cpu-speeds]: ... and not \"pm_table not readable\""
    mk "$TMP/d" 0x540104 't[271]=1.25' 20
    chmod 000 "$TMP/d/pm_table"
    O=$(SRS_RSMU_DIR=$TMP/d run '[cpu-speeds]')
    has "$O" "pm_table not readable" "[cpu-speeds]: a known layout and an unreadable pm_table: \"pm_table not readable\""
fi

echo "== M4: [amd-smu] / [amd-pmt] / [amd-pmt-0] in test mode under the shim: the real driver is never opened"
mkdir -p "$TMP/root"
O=$(env -u SRS_RSMU_DIR SRS_TESTING=1 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 timeout 60 "$BIN" '-save=[amd-smu][amd-pmt][amd-pmt-0]=STDOUT' --no-redact 2>&1)
n=$(grep -cF "test mode: the real CPU is never read" <<<"$O")
[ "$n" = 3 ] && ok "all three items say \"test mode: the real CPU is never read\"" || { bad "the test-mode words $n times, wanted 3"; printf '%s\n' "$O" | sed 's/^/        /' | head -40; }
hasnt "$O" "Driver version" "[amd-smu]: no driver attribute shown"
hasnt "$O" "PM table version" "[amd-smu] / [amd-pmt]: no PM table version shown"
hasnt "$O" "32-bit values" "[amd-pmt]: no size shown"
hasnt "$O" "values; layout depends" "[amd-pmt-0]: no table shown"
if [ -s "$TMP/shim.log" ] && grep -q -e BLOCKED -e ryzen_smu_drv "$TMP/shim.log"; then
    bad "the shim logged an open of the real driver"; sed 's/^/        /' "$TMP/shim.log" | head
else
    ok "the shim logged no open of the real /sys/kernel/ryzen_smu_drv"
fi

echo "== M4: the same items honour SRS_RSMU_DIR (a made-up folder, still under the shim)"
python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$TMP/s" || bad "the sentinel fixture"
printf '0.1.7\n' >"$TMP/s/drv_version"; printf '84.79.0\n' >"$TMP/s/version"; printf '4\n' >"$TMP/s/mp1_if_version"
: >| "$TMP/shim.log"
O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/s LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 timeout 60 "$BIN" '-save=[amd-smu][amd-pmt][amd-pmt-0]=STDOUT' --no-redact 2>&1)
has "$O" "0.1.7" "[amd-smu]: the made-up driver version"
has "$O" "20 (Raphael: Ryzen 7000, Zen 4)" "[amd-smu] / [amd-pmt]: the codename as a name (cpm_codename_text)"
has "$O" "84.79.0" "[amd-smu]: the made-up SMU firmware version"
has "$O" "0x00540104 (5505284)" "[amd-smu]: the PM table version"
has "$O" "1704 bytes" "[amd-smu]: the PM table size"
has "$O" "1704 bytes (426 32-bit values)" "[amd-pmt]: size and value count"
has "$O" "0x540104" "[amd-pmt]: the version"
has "$O" "1704 bytes, 426 values; layout depends" "[amd-pmt-0]: the whole table"
has "$O" "[3]" "[amd-pmt-0]: index 3 listed"
has "$O" "1.052" "[amd-pmt-0]: the sentinel at 52"
hasnt "$O" "test mode" "no test-mode words with SRS_RSMU_DIR"
grep -q -e BLOCKED -e 'ryzen_smu_drv' "$TMP/shim.log" 2>/dev/null && bad "the shim logged an open of the real driver" || ok "the shim logged no open of the real driver"

echo "== M4: the old words for a missing folder and an unreadable pm_table"
O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/none run '[amd-smu][amd-pmt][amd-pmt-0]')
has "$O" "ryzen_smu driver not loaded ($TMP/none absent)" "[amd-smu]: no folder: driver not loaded"
n=$(grep -cF "ryzen_smu pm_table not available" <<<"$O")
[ "$n" = 2 ] && ok "[amd-pmt] / [amd-pmt-0]: no folder: pm_table not available" || bad "\"pm_table not available\" $n times, wanted 2"
if [ "$(id -u)" != 0 ]; then
    chmod 000 "$TMP/s/pm_table"
    O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/s run '[amd-pmt-0]')
    has "$O" "pm_table not readable as this user" "[amd-pmt-0]: an unreadable pm_table"
    O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/s run '[amd-pmt]')
    has "$O" "1704 bytes (426 32-bit values)" "[amd-pmt]: the layout needs no pm_table read"
fi

echo "== a pm_table that opens but cannot be read (a folder): 3.2's words, a short table"
mk "$TMP/e" 0x540104 't[271]=1.25' 20
rm -f "$TMP/e/pm_table"; mkdir "$TMP/e/pm_table"
O=$(SRS_RSMU_DIR=$TMP/e run '[cpu-volts]')
[ "$NC" -ge 1 ] && [ "$NC" -le 8 ] && has "$O" "pm_table too short" "[cpu-volts]: a read error: \"pm_table too short\""
hasnt "$O" "pm_table not readable" "[cpu-volts]: ... not \"pm_table not readable\""
O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/e run '[amd-pmt-0]')
has "$O" "0 bytes, 0 values; layout depends" "[amd-pmt-0]: a read error: 0 bytes, as fread gave"

chmod 644 "$TMP/s/pm_table" 2>/dev/null   # (the unreadable-pm_table runs above left it mode 000)
echo "== M5: [fak-pmts], [mem-tweak] and the cachemem FCLK line: test mode under the shim, the real driver is never opened"
: >| "$TMP/shim.log"
O=$(env -u SRS_RSMU_DIR SRS_TESTING=1 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 timeout 60 "$BIN" '-save=[fak-pmts][mem-tweak]=STDOUT' --no-redact 2>&1)
has "$O" "test mode: the real CPU is never read" "[fak-pmts]: test mode words, no real folder"
hasnt "$O" "pm_table_version" "[fak-pmts]: no PM table version shown"
hasnt "$O" "VSOC " "[mem-tweak]: no SMU voltage shown"
O=$(env -u SRS_RSMU_DIR SRS_TESTING=1 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    HOME="$TMP/home" XDG_CACHE_HOME="$TMP/home/.cache" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 \
    timeout 60 "$BIN" cachemem --only l1 --tests read --seconds 0.2 --yes 2>&1)
has "$O" "Infinity Fabric clock" "cachemem: ran"
has "$O" "not shown (test mode: the real CPU is never read)" "cachemem: the FCLK line says test mode"
if [ -s "$TMP/shim.log" ] && grep -q -e BLOCKED -e ryzen_smu_drv "$TMP/shim.log"; then
    bad "the shim logged an open of the real driver (M5)"; sed 's/^/        /' "$TMP/shim.log" | head
else
    ok "the shim logged no open of the real /sys/kernel/ryzen_smu_drv (M5)"
fi
: >| "$TMP/shim.log"
O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/s LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 timeout 60 "$BIN" '-save=[fak-pmts][mem-tweak]=STDOUT' --no-redact 2>&1)
has "$O" "0x540104" "[fak-pmts]: the made-up folder's table version"
has "$O" "84.79.0" "[fak-pmts]: the made-up SMU firmware"
has "$O" "1704 bytes" "[fak-pmts]: the made-up table size"
has "$O" "FCLK                           2000 MHz" "[mem-tweak]: FCLK from the made-up table"
O=$(SRS_TESTING=1 SRS_RSMU_DIR=$TMP/s LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$TMP/root" FAKE_SYSFS_LOG="$TMP/shim.log" \
    HOME="$TMP/home" XDG_CACHE_HOME="$TMP/home/.cache" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 \
    timeout 60 "$BIN" cachemem --only l1 --tests read --seconds 0.2 --yes 2>&1)
has "$O" "Infinity Fabric clock           2000 MHz" "cachemem: the FCLK line from the made-up table"
grep -q -e BLOCKED -e 'ryzen_smu_drv' "$TMP/shim.log" 2>/dev/null && bad "the shim logged an open of the real driver (M5, made-up folder)" || ok "the shim logged no open of the real driver (M5, made-up folder)"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "cpu-see-report-test: FAILED"
exit $fail
