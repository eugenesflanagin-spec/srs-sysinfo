#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/msr-decimal-test.sh - the MSRs item's second table, "Values in decimal (and units)" (SRS 3.1, the owner's request),
# from a MADE-UP srs-root cache (msrs.txt in a throw-away HOME; no value of a real PC): every raw value in decimal with
# thousands separators, the APERF / MPERF ratio (and the average clock only where the nominal clock is known), the energy
# counters in joules from RAPL_PWR_UNIT's energy-status unit (bits 12:8) with the 32-bit wrap note, the P-state numbers,
# the CPPC_CAP1 / CPPC_REQUEST byte fields, "n/a" kept, the bit-field note; the hex table unchanged above it; a saved
# report's redaction unchanged (the item has no identifier to mask); the redaction rules on made-up values: placeholder
# serials, the 12-digit floor, the 0x prefix, filler monitor serials from made-up EDID files, all on a made-up PC (SRS_TEST_REDACT_ROOT, 4.2.1: none of this
# PC's identifiers is read, so the result does not depend on the PC).
#
#   tests/msr-decimal-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; a throw-away HOME; SRS_TESTING=1; no MSR is read (the cache file is made up), none is written.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d)
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1
unset SRS_TEST_MSR_NOMINAL_MHZ
. "$(dirname "$0")/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
R=$HOME/.cache/srs/root
mkdir -p "$R"
row() { printf '%-12s %-34s %-18s %-18s\n' "$@"; }
{
    row MSR Name CPU-0 CPU-1
    row 0x0000001B APIC_BASE 00000000fee00900 00000000fee00800
    row 0x000000E7 MPERF 0000123456789abc 0000100000000000
    row 0x000000E8 APERF 00001a2b3c4d5e6f 0000080000000000
    row 0xC0000080 EFER 0000000000001d01 0000000000001d01
    row 0xC0010015 HWCR 0000000009000011 0000000009000011
    row 0xC0010061 PSTATE_CURRENT_LIMIT 0000000000000021 0000000000000020
    row 0xC0010062 PSTATE_CONTROL 0000000000000000 0000000000000002
    row 0xC0010063 PSTATE_STATUS 0000000000000001 0000000000000002
    row 0xC0010064 PSTATE_DEF_0 80000000400a4880 80000000400a4880
    row 0xC00102B0 CPPC_CAP1 00000000c4782e12 00000000a6782e12
    row 0xC00102B1 CPPC_ENABLE 0000000000000001 0000000000000001
    row 0xC00102B3 CPPC_REQUEST 00000000800012c4 00000000ff1e12a6
    row 0xC0010299 RAPL_PWR_UNIT 00000000000a1003 00000000000a1003
    row 0xC001029A CORE_ENERGY_STAT 0000000012345678 0000000000010000
    row 0xC001029B PKG_ENERGY_STAT 00000000fffffff0 n/a
} >"$R/msrs.txt"
date >"$R/collected.txt"
page() { "$BIN" "-save=[msrs]=STDOUT" "$@" >"$TMP/out" 2>"$TMP/err"; }
has() { grep -Eq -- "$1" "$TMP/out"; }
line() { grep -E -- "$1" "$TMP/out" | head -1; }

echo "== the decimal table from a made-up msrs.txt"
page --no-redact
has '^Values in decimal \(and units\)' && ok "the second table's title" || bad "no title: $(grep -n -i decimal "$TMP/out" | head -3)"
has '^0xC0010015 +HWCR +0000000009000011' && ok "the hex table is still there, unchanged" || bad "hex table changed"
has 'easier to read' && ok "the line above the table says why" || bad "no explanation line"
has '^Register +CPU-0 +CPU-1$' && ok "header: Register, CPU-0, CPU-1" || bad "header: $(line '^Register')"
! has '^APIC_BASE' && ! has '4,276,095,232' && ok "APIC_BASE (an address) is left out of both tables, from an old cache too" || bad "APIC_BASE shown: $(line 'APIC_BASE')"
has '^MPERF +20,015,998,343,868 +17,592,186,044,416$' && ok "MPERF counts" || bad "MPERF: $(line '^MPERF')"
has '^APERF +28,772,997,619,311 +8,796,093,022,208$' && ok "APERF counts" || bad "APERF: $(line '^APERF')"
has '^  APERF / MPERF +1\.438 +0\.500$' && ok "APERF / MPERF ratio per CPU" || bad "ratio: $(line 'APERF / MPERF')"
! has '^  average clock' && ok "no clock without a known nominal clock (none is made up)" || bad "a clock was shown"
# 4.0 (owner rule PLATYPUS): an old srs-root cache with RAPL rows shows none of them, in either table, and says so
! has 'ENERGY_STAT' && ! has 'RAPL_PWR_UNIT' && ! has 'energy unit' && ! has '4,660\.34 J' && ok "no RAPL row, energy unit or joule figure from an old cache" || bad "RAPL shown: $(grep -E 'ENERGY|RAPL' "$TMP/out" | head -3)"
has 'RAPL energy counters are not shown' && has 'Registers SRS does not show' && ok "the page says the RAPL rows and addresses were left out" || bad "no note about the left-out rows"
has '^PSTATE_STATUS +1 +2$' && has '^  current P-state +P1 +P2$' && ok "PSTATE_STATUS: the P-state number" || bad "pstate status: $(line 'current P-state')"
has '^  highest P-state number allowed +P2 +P2$' && has '^  current limit +P1 +P0$' && ok "PSTATE_CURRENT_LIMIT: max value (bits 6:4) and the current limit (bits 2:0)" || bad "limit: $(line 'allowed')"
has '^  P-state asked for +P0 +P2$' && ok "PSTATE_CONTROL: the P-state asked for" || bad "control: $(line 'asked for')"
has '^  highest perf +196 +166$' && has '^  nominal perf +120 +120$' && has '^  lowest non-linear perf +46 +46$' && has '^  lowest perf +18 +18$' && ok "CPPC_CAP1's four byte fields" || bad "cap1: $(grep -E '  (highest|nominal|lowest)' "$TMP/out" | tr '\n' '|')"
has '^  max perf +196 +166$' && has '^  min perf +18 +18$' && has '^  desired perf +0 +30$' && has '^  energy preference \(EPP\) +128 +255$' && ok "CPPC_REQUEST's four byte fields" || bad "request: $(grep -E '  (max|min|desired|energy pref)' "$TMP/out" | tr '\n' '|')"
has '^HWCR +150,994,961 +150,994,961$' && has 'bit fields.*MSR Setup' && ok "bit-field registers in decimal, with the note where they are decoded" || bad "bit-field: $(line '^HWCR +[0-9]')"
echo "== the average clock where the nominal clock is known"
SRS_TEST_MSR_NOMINAL_MHZ=4200 page --no-redact
has '^  average clock +6,038 MHz +2,100 MHz$' && has 'nominal clock 4,200 MHz' && ok "ratio x the nominal clock (4200 MHz): 6,038 / 2,100 MHz" || bad "clock: $(line 'average clock')"
echo "== a saved report's redaction"
page
cp "$TMP/out" "$TMP/red"
page --no-redact
body() { sed -n '/Model Specific Registers on/,$p' "$1" | sed 1d; }   # the item below its title line (which names the masked host)
diff <(body "$TMP/red") <(body "$TMP/out") >/dev/null && [ -n "$(body "$TMP/red")" ] && ok "redacted and plain reports are the same below the title line: nothing in the item is masked" || bad "redaction changed the item: $(diff <(body "$TMP/red") <(body "$TMP/out") | head -4)"
echo "== placeholder serials are not masked; a real identifier still is (a made-up PC: none of this PC's identifiers is read)"
export SRS_TEST_REDACT_ROOT=$TMP/pc   # 4.2.1: only SRS_TEST_REDACT_IDS and the EDID files under it are listed
mkdir -p "$SRS_TEST_REDACT_ROOT/sys/class/drm"
SRS_TEST_REDACT_IDS=0000000000000001,000000001537 page
grep -q 'PSTATE_STATUS  *0000000000000001 ' "$TMP/out" && ok "a long zero-padded placeholder serial (0000000000000001) is not masked" \
    || bad "placeholder serial masked: $(grep PSTATE_STATUS "$TMP/out" | head -1)"
SRS_TEST_REDACT_IDS=80000000400a4880 page
! grep -q '80000000400a4880' "$TMP/out" && grep -q 'PSTATE_DEF_0  *XXXXXXXXXXXXXXXX' "$TMP/out" && ok "a real-looking identifier is still masked everywhere" \
    || bad "identifier not masked: $(grep PSTATE_DEF_0 "$TMP/out" | head -1)"
SRS_TEST_REDACT_IDS=C0010063 page
grep -q '^0xXXXXXXXX  *PSTATE_STATUS' "$TMP/out" && ! grep -q 'C0010063' "$TMP/out" && ok "an identifier right after a 0x prefix is masked too (as the monitor's numeric EDID serial)" \
    || bad "identifier after 0x not masked: $(grep PSTATE_STATUS "$TMP/out" | head -1)"
# 4.2.1: the 12-digit floor of the placeholder rule, and filler monitor serials, on short made-up values that stand alone
cp "$R/msrs.txt" "$TMP/msrs.keep"
{
    row MSR Name CPU-0 CPU-1
    row 0x00000010 TSC 00001234 01010101
    row 0xC0010063 PSTATE_STATUS 00000001 0000000000000001
} >"$R/msrs.txt"
SRS_TEST_REDACT_IDS=00001234 page
grep -q '^0x00000010  *TSC  *XXXXXXXX  *01010101 *$' "$TMP/out" && ! grep -q '00001234' "$TMP/out" \
    && ok "an 8-digit zero-padded all-digit identifier (00001234, a monitor-sized number) is masked: the placeholder rule needs 12 digits" \
    || bad "8-digit zero-padded identifier not masked: $(grep '^0x00000010' "$TMP/out" | head -1)"
mkedid() {   # mkedid NAME B12 B13 B14 B15: a made-up 128-byte EDID whose numeric serial (bytes 12..15, little-endian) is given
    mkdir -p "$TMP/pc2/sys/class/drm/$1"
    { printf '\x00\xff\xff\xff\xff\xff\xff\x00'; head -c 4 /dev/zero; printf "\\x$2\\x$3\\x$4\\x$5"; head -c 112 /dev/zero; } >"$TMP/pc2/sys/class/drm/$1/edid"
}
mkedid card0-DP-1 01 01 01 01      # 0x01010101: the same byte four times, a filler
mkedid card0-DP-2 01 00 00 00      # 0x00000001: a filler
mkedid card0-HDMI-A-1 34 12 00 00  # 0x00001234: small, but a real serial can look like this
[ "$(stat -c %s "$TMP/pc2/sys/class/drm/card0-DP-1/edid")" = 128 ] && ok "made-up EDID files are 128 bytes" || bad "made-up EDID size"
SRS_TEST_REDACT_ROOT=$TMP/pc2 page   # a made-up PC with three monitors
grep -q '^0x00000010  *TSC  *XXXXXXXX  *01010101 *$' "$TMP/out" && ! grep -q '00001234' "$TMP/out" \
    && ok "a monitor's small numeric serial (0x00001234) is masked; the filler 0x01010101 is not" \
    || bad "monitor serials: $(grep '^0x00000010' "$TMP/out" | head -1)"
grep -q '^0xC0010063  *PSTATE_STATUS  *00000001  *0000000000000001 *$' "$TMP/out" \
    && ok "the filler monitor serial 0x00000001 does not blank a lone 00000001 elsewhere in the report" \
    || bad "filler 00000001 masked: $(grep '^0xC0010063' "$TMP/out" | head -1)"
# the made-up PC is sealed: this PC's machine ID (an identifier SRS lists) is not masked with it, and is without it
# (kept in the throw-away folder; a failure prints no value)
mid=$(cat /etc/machine-id 2>/dev/null)
if [ ${#mid} -ge 16 ]; then
    { row MSR Name CPU-0 CPU-1; row 0x00000010 TSC "$mid" 0000000000000001; } >"$R/msrs.txt"
    page
    grep -qF -- "$mid" "$TMP/out" && ok "made-up PC: nothing of this PC is read (its machine ID is not in the list)" \
        || bad "made-up PC: this PC's machine ID was masked, so this PC's identifiers were read (value not shown)"
    env -u SRS_TEST_REDACT_ROOT "$BIN" "-save=[msrs]=STDOUT" >"$TMP/out" 2>"$TMP/err"
    ! grep -qF -- "$mid" "$TMP/out" && ok "  ... and without SRS_TEST_REDACT_ROOT the same value is masked (the check can tell)" \
        || bad "  ... without SRS_TEST_REDACT_ROOT the machine ID was not masked (value not shown)"
else
    printf '  skip  no /etc/machine-id: the made-up PC seal is not checked\n'
fi
cp "$TMP/msrs.keep" "$R/msrs.txt"
unset SRS_TEST_REDACT_ROOT
echo "== no cache: no table"
rm -f "$R/msrs.txt"
page --no-redact
! has 'Values in decimal' && has 'Needs root' && ok "without msrs.txt: Needs root, no table" || bad "no-cache page"

[ $fail = 0 ] && echo "msr-decimal-test: all ok" || echo "msr-decimal-test: FAILED"
exit $fail
