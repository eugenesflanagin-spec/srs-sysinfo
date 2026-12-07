#!/bin/sh
# tests/never-list-test.sh - chain D (4.0 CPU writes), M11: the NEVER-list guard.
#   usage: tests/never-list-test.sh DIST/test/cpw-limits-unit DIST/test/fake-sysfs.so
# RUNTIME: runs t_lim_set_logged of the limit unit and greps its made-up SMU log for FORBIDDEN / BLOCKED (there must be none;
#   the log must also hold the set lines, so an empty log cannot pass). Later D tasks add their suites' logs here.
# STATIC: (1) no never-list ID as a hex literal in D's RSMU table rows (cpu_smu.c's chain D block, the chain D rows of
#   cpu_smu_msgs.c's central list); (2) no open / openat / fopen of a path containing /msr with a write mode in any *.c;
#   (3) no mp1_smu_cmd / hsmp_smu_cmd in any D file; (4) srs-burnerd.service.in keeps PrivateDevices=yes and grants no /dev
#   path and no device.
# No SMU, no MSR, no load: the unit uses the made-up SMU only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
unit=${1:?usage: never-list-test.sh UNIT FAKE_SYSFS_SO}
shim=${2:?usage: never-list-test.sh UNIT FAKE_SYSFS_SO}
cd "$(dirname "$0")/.." || exit 2
fails=0
ok()   { echo "ok    $1"; }
fail() { echo "FAIL  $1"; fails=$((fails + 1)); }

tmp=$(mktemp -d "${TMPDIR:-/tmp}/srs-nl.XXXXXX") || exit 2
trap 'rm -rf "$tmp"' EXIT

# ---- runtime
unset VK_LOADER_DRIVERS_DISABLE
if ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD="$shim" TMPDIR="$tmp" "$unit" --only t_lim_set_logged --copy-log "$tmp/limset.log" >"$tmp/run.out" 2>&1; then
    ok "t_lim_set_logged passes"
else
    fail "t_lim_set_logged failed"; sed -n 1,40p "$tmp/run.out"
fi
if [ -s "$tmp/limset.log" ] && grep -q 'set ppt 120' "$tmp/limset.log" && grep -q 'set tctl 90' "$tmp/limset.log"; then
    ok "its made-up SMU log holds the limit set lines"
else
    fail "its made-up SMU log is empty or lacks the set lines"
fi
if grep -E 'FORBIDDEN|BLOCKED' "$tmp/limset.log" >/dev/null 2>&1; then
    fail "the made-up SMU log has a FORBIDDEN or BLOCKED line:"; grep -E 'FORBIDDEN|BLOCKED' "$tmp/limset.log"
else
    ok "no FORBIDDEN or BLOCKED line in the made-up SMU log"
fi

# ---- static (1): the never-list IDs, read from the never-list itself (RSMU rows), against D's RSMU table rows
ids=$(sed -n '/^const cs_never_row cs_never\[\]/,/^};/p' cpu_smu_msgs.c | grep 'CS_MB_RSMU' | grep -o '0x[0-9A-Fa-f][0-9A-Fa-f]*' | tr 'a-f' 'A-F' | sort -u)
nids=$(printf '%s\n' "$ids" | grep -c .)
[ "$nids" -ge 10 ] && ok "read $nids RSMU never-list IDs" || fail "could not read the never-list IDs ($nids)"
sed -n '/==== chain D: PBO limit messages/,$p' cpu_smu.c >"$tmp/d_c.txt"
grep 'CS_G_LIM' cpu_smu_msgs.c >"$tmp/d_rows.txt"
sed -n '/==== chain D: PBO limit messages/,/^#endif/p' cpu_smu_msgs.h >"$tmp/d_h.txt"   # the opcode #defines live here
[ -s "$tmp/d_c.txt" ] && [ -s "$tmp/d_rows.txt" ] && [ -s "$tmp/d_h.txt" ] && ok "found D's block in cpu_smu.c and cpu_smu_msgs.h and D's rows in cpu_smu_msgs.c" || fail "D's block or rows not found (marker comment missing)"
# hits: prints the never-list IDs that appear as hex literals in the files given (a hex literal with exactly this value: 0x5B, 0x5Bu, 0x005B)
never_hits() {
    for id in $ids; do
        for f in "$@"; do
            if tr 'a-f' 'A-F' <"$f" | grep -E "(^|[^0-9A-Fx])0[xX]0*${id#0x}([uUlL]*)([^0-9A-F]|\$)" >/dev/null; then echo "$id in $f"; fi
        done
    done
}
hits=$(never_hits "$tmp/d_c.txt" "$tmp/d_rows.txt" "$tmp/d_h.txt")
if [ -z "$hits" ]; then ok "no never-list ID as a hex literal in D's RSMU table rows, opcode #defines or calls"; else fail "a never-list ID is in D's RSMU table rows, defines or calls:"; echo "$hits"; fi
# the check must be able to fire: plant a never-list opcode in a scratch copy of D's #define block
sed 's/0x56u/0x5Bu/' "$tmp/d_h.txt" >"$tmp/planted.txt"
if [ -n "$(never_hits "$tmp/planted.txt")" ]; then ok "self-test: the check fires on a planted \"#define CS_MSG_SET_PPT 0x5Bu\" (scratch copy)"; else fail "self-test: the check did NOT fire on a planted never-list define"; fi
sed 's/0x57u/0xCBu/' "$tmp/d_h.txt" >"$tmp/planted2.txt"
if [ -n "$(never_hits "$tmp/planted2.txt")" ]; then ok "self-test: ... and on a planted 0xCBu"; else fail "self-test: no hit on a planted 0xCBu"; fi

# ---- static (2): no write-open of an MSR path in any *.c
bad=$(grep -nE '(open|openat|fopen|open64)[[:space:]]*\(' ./*.c tests/*.c 2>/dev/null | grep '/msr' | grep -E 'O_WRONLY|O_RDWR|"[wa]b?"|"r\+b?"' || true)
if [ -n "$bad" ]; then fail "a write-open of an /msr path:"; echo "$bad"; else ok "no open / openat / fopen of /msr with a write mode in any *.c"; fi

# ---- static (3): no MP1 / HSMP mailbox in D's files
dfiles="tests/fake_hw_d.c tests/cpw_limits_unit.c $(ls cpw_*.c cpw_*.h 2>/dev/null | tr '\n' ' ')"
bad=""
for f in $dfiles; do [ -f "$f" ] && grep -nE 'mp1_smu_cmd|hsmp_smu_cmd' "$f" && bad="$bad $f"; done
grep -nE 'mp1_smu_cmd|hsmp_smu_cmd' "$tmp/d_c.txt" "$tmp/d_rows.txt" && bad="$bad cpu_smu.c(chain D block)"
if [ -n "$bad" ]; then fail "mp1_smu_cmd / hsmp_smu_cmd in a D file:$bad"; else ok "no mp1_smu_cmd / hsmp_smu_cmd in any D file"; fi

# ---- static (5): no D source opens a hwmon pwm (fan) file for writing
bad=$(grep -nE '(open|openat|fopen|open64)[[:space:]]*\(' tests/fake_hw_d.c cpu_smu.c cpw_*.c 2>/dev/null | grep -E 'pwm' | grep -E 'O_WRONLY|O_RDWR|"[wa]b?"|"r\+b?"' || true)
if [ -n "$bad" ]; then fail "a D source opens a pwm file for writing:"; echo "$bad"; else ok "no D source opens a hwmon pwm file for writing"; fi

# ---- static (4): the service unit
svc=srs-burnerd.service.in
if grep -q '^PrivateDevices=yes' "$svc"; then ok "$svc keeps PrivateDevices=yes"; else fail "$svc lost PrivateDevices=yes"; fi
if grep -v '^[[:space:]]*#' "$svc" | grep -E 'DeviceAllow|/dev/|^DevicePolicy' >/dev/null; then
    fail "$svc grants a /dev path or a device (an active DeviceAllow, DevicePolicy or /dev/ line):"; grep -v '^[[:space:]]*#' "$svc" | grep -E 'DeviceAllow|/dev/|^DevicePolicy'
else
    ok "$svc grants no /dev path and no device"
fi
if grep -v '^[[:space:]]*#' "$svc" | grep -E '^(ReadWritePaths|BindPaths|InaccessiblePaths)=' | grep -E 'cpufreq|/msr|hwmon/[^ ]*/pwm|(^|[= ])-?/dev(/| |$)' >/dev/null; then
    fail "$svc's folder grants name cpufreq, msr, a fan file or /dev"
else
    ok "$svc's folder grants name no cpufreq, msr, fan or /dev path (D's limits go through the RSMU files A already grants)"
fi

[ "$fails" -eq 0 ] && { echo "never-list test: ALL OK"; exit 0; }
echo "never-list test: $fails FAILED"; exit 1
