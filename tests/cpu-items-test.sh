#!/usr/bin/env bash
# tests/cpu-items-test.sh - SRS 4.0 chain C, the CPU items that come with "see everything" (this one: [cpu-monitor], task 4;
# tasks 5 and 9-11 add their own sections). make test-cpu-see runs it. Through sysreport-search -save on a made-up ryzen_smu
# folder (SRS_RSMU_DIR, the sentinel table 0x540104):
#   - the item exists (--list), the page shows each core row of this PC and its cpufreq clock;
#   - the researched limit rows read "not read (waits for a check on a real CPU)" and "Held back by" reads "not known";
#   - with the test hook SRS_TEST_CPUSEE_CONFIRMED the limits and "Held back by" appear;
#   - a missing driver folder, an unreadable pm_table and test mode without SRS_RSMU_DIR say why and show no SMU number.
#   tests/cpu-items-test.sh SYSREPORT-SEARCH
# SAFETY: made-up folders only; reads this PC's cpufreq / k10temp like every report (world-readable sysfs). No root, no SMU
# command, no MSR, no write.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d); trap 'chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"' EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" <<<"$1" && ok "$3" || { bad "$3"; printf '        wanted: %s\n' "$2"; }; }
hasnt() { grep -qF -- "$2" <<<"$1" && { bad "$3"; printf '        did not want: %s\n' "$2"; } || ok "$3"; }
run() { timeout 60 "$BIN" "-save=$1=STDOUT" --no-redact 2>&1; }
NC=$(lscpu -p=CORE,SOCKET 2>/dev/null | grep -v '^#' | awk -F, '$2==0' | sort -u | wc -l)
NOTREAD="not read (waits for a check on a real CPU)"
CONF=ppt_limit,ppt,tdc_limit,tdc,edc_limit,edc,thm_limit

echo "== the item is listed"
n=$("$BIN" --list | grep -c '^cpu-monitor\b'); [ "$n" = 1 ] && ok "--list names cpu-monitor once" || bad "cpu-monitor listed $n times"

python3 -I "$HERE/fixtures/pm-540104-sentinel.py" "$TMP/s" || bad "the sentinel fixture"

if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then
    echo "== [cpu-monitor] on the made-up table ($NC cores here), no confirmation: limits not read"
    O=$(SRS_RSMU_DIR=$TMP/s run '[cpu-monitor]')
    has "$O" "CPU Monitor" "the page has its title"
    has "$O" "Held back by" "the Held back by line"
    grep -F "Held back by" <<<"$O" | grep -qF "not known" && ok "Held back by: not known" || bad "Held back by: not known"
    for k in "PPT limit" "Package power (PPT)" "TDC limit" "Current (TDC)" "Thermal limit (THM)" "EDC limit" "Peak current (EDC)"; do
        grep -F -- "$k" <<<"$O" | grep -qF -- "$NOTREAD" && ok "$k: $NOTREAD" || bad "$k: $NOTREAD"
    done
    hasnt "$O" "142 W" "no limit number is shown"
    c=0; for i in $(seq 0 $((NC - 1))); do grep -qE "^Core $i \(CPU [0-9]+\)" <<<"$O" && c=$((c + 1)); done
    [ "$c" = "$NC" ] && ok "a row for each of the $NC cores" || bad "core rows: $c of $NC"
    has "$O" "1.052" "VDDCR_SOC (MAPPED, shown): the sentinel 1.052"
    has "$O" "(not checked on a real CPU yet)" "an unchecked field carries its mark"
    has "$O" "Base clock (eCLK)" "the base clock line"
    has "$O" "Frequency driver" "the driver line"
    echo "== with the test hook: the limits and Held back by appear"
    O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_CONFIRMED=$CONF SRS_RSMU_DIR=$TMP/s run '[cpu-monitor]')
    hasnt "$O" "$NOTREAD" "no \"not read\" left"
    has "$O" "Held back by" "the Held back by line"
    has "$O" "Not held by a power, current or temperature limit" "53 of 142 W, 49 of 108 A ...: none holds it (Tctl of this PC permitting)"
else
    echo "  skip  this PC has $NC cores (the core decode needs 1 .. 8)"
fi

echo "== a table with PPT at its limit: Held back by names PPT"
python3 -I - "$TMP/s" "$TMP/p" <<'PY'
import shutil, struct, sys
shutil.copytree(sys.argv[1], sys.argv[2])
f = open(sys.argv[2] + "/pm_table", "r+b")
f.seek(3 * 4); f.write(struct.pack("<f", 142.0)); f.close()
PY
if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then
    O=$(SRS_TESTING=1 SRS_TEST_CPUSEE_CONFIRMED=$CONF SRS_RSMU_DIR=$TMP/p run '[cpu-monitor]')
    has "$O" "PPT (142 of 142 W)" "Held back by: PPT (142 of 142 W)"
fi

echo "== no driver folder, an unreadable pm_table, test mode without a folder"
O=$(SRS_RSMU_DIR=$TMP/none run '[cpu-monitor]')
has "$O" "needs the ryzen_smu driver" "a missing folder: needs the ryzen_smu driver"
hasnt "$O" "1.052" "... and no SMU number"
if [ "$(id -u)" != 0 ]; then
    chmod 000 "$TMP/s/pm_table"
    O=$(SRS_RSMU_DIR=$TMP/s run '[cpu-monitor]')
    if [ "$NC" -ge 1 ] && [ "$NC" -le 8 ]; then has "$O" "pm_table not readable as this user" "an unreadable pm_table says so"; fi
    chmod 644 "$TMP/s/pm_table"
fi
O=$(unset SRS_RSMU_DIR; export SRS_TESTING=1; run '[cpu-monitor]')
has "$O" "test mode: the real CPU is never read" "test mode without SRS_RSMU_DIR: nothing real is read"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "cpu-items-test: FAILED"
exit $fail
