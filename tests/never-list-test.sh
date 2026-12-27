#!/bin/sh
# tests/never-list-test.sh - chain D (4.0 CPU writes), M11: the NEVER-list guard.
#   usage: DIST=dist tests/never-list-test.sh DIST/test/cpw-limits-unit DIST/test/fake-sysfs.so [DIST/test/cpu-pstate-unit]
# RUNTIME: runs t_lim_set_logged of the limit unit and greps its made-up SMU log for FORBIDDEN / BLOCKED (there must be none;
#   the log must also hold the set lines, so an empty log cannot pass). Later D tasks add their suites' logs here.
# STATIC: (1) no never-list ID as a hex literal in D's RSMU table rows (cpu_smu.c's chain D block, the chain D rows of
#   cpu_smu_msgs.c's central list); (2) no open / openat / fopen of a path containing /msr with a write mode in any *.c;
#   (3) no mp1_smu_cmd / hsmp_smu_cmd in any D file; (4) srs-burnerd.service.in keeps the devices closed (4.2.2: PrivateDevices=no + DevicePolicy=closed) and grants no /dev
#   path and no device.
# Task 4 (the kernel power files; needs the third argument and DIST/native built):
#   RUNTIME  cpufreq-logs: the whole cpu-pstate-unit run (every test but the one that opens forbidden files on purpose) has
#            no FORBIDDEN / BLOCKED line, and its log holds the boost, EPP and highest-clock writes.
#   STATIC   unit-cpufreq-paths: the service unit's chain D block lists exactly 1 + 2 x 16 cpufreq files (boost, and for
#            N = 0..15 policyN/energy_performance_preference and policyN/scaling_max_freq), no folder, and its comment names
#            the older header lines it overrides; no other ReadWritePaths line names cpufreq.
#            client-has-no-writer (M14): nm of the native srs-gui and sysreport-search shows no cpw_ps_set_ / cpw_ps_return_ symbol (and shows
#            cpw_ps_read, so nm could read them); nm of srs-burnerd shows all three; cpu_pstate_w.c is named only in the Makefile
#            lines of srs-burnerd's own list, its library list and the unit's test; no other source names a writer; cpu_pstate.c
#            opens nothing for writing; cpu_pstate_w.c names only the three files.
# Task 6 (the CPU session's boost / EPP / highest clock; the fourth argument = the log tests/burnerd-cpu-write-test.sh leaves):
#   RUNTIME  d-suite-log: the whole made-up log of that suite (make test-burnerd) has no FORBIDDEN / BLOCKED / INTERLEAVED line and
#            holds boost, EPP and highest-clock writes. Not there yet (make test-cpu-write before make test-burnerd): said, skipped -
#            the suite fails on such a line by itself.
#   STATIC   d-return-writers: D's return (burnerd_cpu.c, from "the return (after A's CO pass" to "a restart:") calls only the three
#            cpw_ps_return_* writers (the START RECORD), never a cpw_ps_set_* writer (self-test on a planted copy); d-max-allowed: D's
#            cpu_boost_set checks every highest clock with cpw_ps_max_allowed and the core's START value (Task 4's obligation).
# Task 11 (the PBO limits):
#   STATIC   d-lim-reader: cpw_pm_limits is D's only PM-table read (chain C's cpm_* in C's gated order, under cs_smu_lock), called only from
#            the begin, cpu_limits_set and the return - never from status, earlier_boot or the record code; cpw_limits.c sends no SMU
#            message (no "get"); the limits return writes only the start values (DS.t.lstart). Self-tests on three planted copies.
#   The suite log (d-suite-log above) now holds the limit sets too; its no-FORBIDDEN / BLOCKED / INTERLEAVED rule covers them.
# No SMU, no MSR, no load: the unit uses the made-up SMU only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
unit=${1:?usage: never-list-test.sh UNIT FAKE_SYSFS_SO}
shim=${2:?usage: never-list-test.sh UNIT FAKE_SYSFS_SO}
psunit=${3:-}
dlog=${4:-}
dist=${DIST:-dist}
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
# (root's text file .../msrs.txt, which redact_unit.c makes up in a scratch folder, is not an MSR device: only that name is taken out)
msr_writes() { grep -nE '(open|openat|fopen|open64)[[:space:]]*\(' "$@" /dev/null 2>/dev/null | sed 's#/msrs\.txt"#"#g' | grep '/msr' | grep -E 'O_WRONLY|O_RDWR|"[wa]b?"|"r\+b?"' || true; }
bad=$(msr_writes ./*.c tests/*.c)
if [ -n "$bad" ]; then fail "a write-open of an /msr path:"; echo "$bad"; else ok "no open / openat / fopen of /msr with a write mode in any *.c"; fi
printf '%s\n' 'fd = open("/dev/cpu/0/msr", O_RDWR); f = fopen("a/msrs.txt", "w");' >"$tmp/planted_msr.c"
if [ -n "$(msr_writes "$tmp/planted_msr.c")" ]; then ok "self-test: the check fires on a planted write-open of /dev/cpu/0/msr, also beside msrs.txt"; else fail "self-test: the check did NOT fire on a planted /msr write-open"; fi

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
# (4.2.2, the author's decision of 2026-12-18) the NVMe power-state read needs /dev/nvmeN and CAP_SYS_ADMIN: PrivateDevices=no with DevicePolicy=closed
# and exactly the two DeviceAllow lines below replace PrivateDevices=yes
if grep -q '^PrivateDevices=no' "$svc" && grep -q '^DevicePolicy=closed' "$svc"; then ok "$svc keeps the devices closed (PrivateDevices=no + DevicePolicy=closed, 4.2.2)"; else fail "$svc lost DevicePolicy=closed"; fi
# (SYNC 4.0-dev) chain C's msr_read hands each CPU's MSR file over READ-ONLY: exactly "DeviceAllow=char-cpu/msr r" and
# "OpenFile=/dev/cpu/N/msr:msrN:read-only,graceful" (N = 0 .. 255) are C's and allowed; any other device or /dev line still fails
devlines=$(grep -v '^[[:space:]]*#' "$svc" | grep -E 'DeviceAllow|/dev/|^DevicePolicy' | grep -vxE 'DevicePolicy=closed|DeviceAllow=char-cpu/msr r|DeviceAllow=char-nvme r|OpenFile=/dev/cpu/([0-9]|[1-9][0-9]|1[0-9][0-9]|2[0-4][0-9]|25[0-5])/msr:msr([0-9]|[1-9][0-9]|1[0-9][0-9]|2[0-4][0-9]|25[0-5]):read-only,graceful')
badmsr=$(grep -E '^OpenFile=/dev/cpu/' "$svc" | sed -E 's|^OpenFile=/dev/cpu/([0-9]+)/msr:msr([0-9]+):.*|\1 \2|' | awk '$1 != $2')
if [ -n "$devlines" ] || [ -n "$badmsr" ]; then
    fail "$svc grants a /dev path or a device beyond chain C's read-only MSR files (an active DeviceAllow, DevicePolicy or /dev/ line):"; echo "$devlines$badmsr"
else
    ok "$svc grants no /dev path and no device but chain C's read-only MSR hand-over (DeviceAllow=char-cpu/msr r, OpenFile= ...:read-only) and 4.2.2's NVMe controllers (DeviceAllow=char-nvme r)"
fi
# the folder grants, outside chain D's block: no cpufreq, msr, fan or /dev path (D's limits go through the RSMU files A already grants)
sed '/^# ==== 4.0 CPU writes: the kernel.s power files ====/,/^# ==== end of the 4.0 CPU writes block ====/d' "$svc" >"$tmp/svc_outside.txt"
if grep -v '^[[:space:]]*#' "$tmp/svc_outside.txt" | grep -E '^[[:space:]]*(ReadWritePaths|BindPaths|InaccessiblePaths)=' | grep -E 'cpufreq|/msr|hwmon/[^ ]*/pwm|(^|[= ])-?/dev(/| |$)' >/dev/null; then
    fail "$svc's folder grants outside chain D's block name cpufreq, msr, a fan file or /dev"
else
    ok "$svc's folder grants outside chain D's block name no cpufreq, msr, fan or /dev path (D's limits go through the RSMU files A already grants)"
fi
# ... and the block itself: Task 4 (unit-cpufreq-paths)
sed -n '/^# ==== 4.0 CPU writes: the kernel.s power files ====/,/^# ==== end of the 4.0 CPU writes block ====/p' "$svc" >"$tmp/svc_d.txt"
if [ -s "$tmp/svc_d.txt" ]; then ok "unit-cpufreq-paths: chain D's block is in $svc"; else fail "unit-cpufreq-paths: the CPU-writes block (# ==== 4.0 CPU writes: the kernel's power files ==== ... # ==== end of the 4.0 CPU writes block ====) is missing from $svc"; fi
grep -v '^#' "$tmp/svc_d.txt" | grep -E '^[[:space:]]*ReadWritePaths=' | sed 's/^[[:space:]]*ReadWritePaths=//' | tr ' ' '\n' | grep . >"$tmp/svc_paths.txt"
{ echo "-/sys/devices/system/cpu/cpufreq/boost"
  n=0; while [ $n -lt 16 ]; do
      echo "-/sys/devices/system/cpu/cpufreq/policy$n/energy_performance_preference"
      echo "-/sys/devices/system/cpu/cpufreq/policy$n/scaling_max_freq"
      n=$((n + 1)); done; } | sort >"$tmp/svc_want.txt"
sort "$tmp/svc_paths.txt" >"$tmp/svc_got.txt"
np=$(grep -c . "$tmp/svc_got.txt")
if [ "$np" -eq 33 ] && cmp -s "$tmp/svc_got.txt" "$tmp/svc_want.txt"; then
    ok "unit-cpufreq-paths: exactly 33 files (boost + 16 x EPP + 16 x scaling_max_freq), each with the \"-\" prefix, no more"
else
    fail "unit-cpufreq-paths: the block lists $np paths, not exactly the 33 expected:"; diff "$tmp/svc_want.txt" "$tmp/svc_got.txt" | head -10
fi
if grep -E '/(boost|energy_performance_preference|scaling_max_freq)$' "$tmp/svc_got.txt" | wc -l | grep -qx 33 && ! grep -vE '/(boost|energy_performance_preference|scaling_max_freq)$' "$tmp/svc_got.txt" | grep -q .; then
    ok "  every path ends in a file name (boost, energy_performance_preference or scaling_max_freq): no folder"
else
    fail "  a path of the block is a folder or another file"
fi
if grep -c '^[[:space:]]*ReadWritePaths=' "$tmp/svc_d.txt" | grep -qx 1; then ok "  one ReadWritePaths= line in the block"; else fail "  the block must have exactly one ReadWritePaths= line"; fi
if grep -q 'This block adds cpufreq write paths' "$tmp/svc_d.txt" && grep -q 'writes only the files listed in the ReadWritePaths= blocks below' "$tmp/svc_d.txt" && grep -q 'the CPU (but for the files the ReadWritePaths= blocks list)' "$tmp/svc_d.txt"; then
    ok "  its comment says it adds cpufreq write paths and quotes the two header lines that cover it (IR-9)"
else
    fail "  the block's comment must say \"This block adds cpufreq write paths\" and quote both header lines that cover it (IR-9)"
fi
# the header lines outside D's block name every ReadWritePaths= block (IR-9: updated on 4.0-dev, never by D)
# (4.2.2, the author's decision of 2026-12-18: the header line that used to say "Capabilities: NONE (on a PC with an NVIDIA card ..." now names CAP_SYS_ADMIN)
if sed '/^# ==== 4.0 CPU writes: the kernel.s power files ====/,/^# ==== end of the 4.0 CPU writes block ====/d' "$svc" | grep -q 'Capabilities: ONE, CAP_SYS_ADMIN (4.2.2, the author.s decision of 2026-12-18' && sed '/^# ==== 4.0 CPU writes: the kernel.s power files ====/,/^# ==== end of the 4.0 CPU writes block ====/d' "$svc" | grep -q 'writes only the files listed in the ReadWritePaths= blocks below' && sed '/^# ==== 4.0 CPU writes: the kernel.s power files ====/,/^# ==== end of the 4.0 CPU writes block ====/d' "$svc" | grep -q 'the CPU (but for the files'; then
    ok "  the header lines cover every ReadWritePaths= block (IR-9, done on 4.0-dev)"
else
    fail "  a header line no longer covers the ReadWritePaths= blocks (IR-9 is the integrator's)"
fi
# a self-test: the check must fire on a planted folder grant
sed 's|-/sys/devices/system/cpu/cpufreq/boost |-/sys/devices/system/cpu/cpufreq /sys/devices/system/cpu/cpufreq/boost |' "$tmp/svc_d.txt" >"$tmp/svc_planted.txt"
grep -v '^#' "$tmp/svc_planted.txt" | grep -E '^[[:space:]]*ReadWritePaths=' | sed 's/^[[:space:]]*ReadWritePaths=//' | tr ' ' '\n' | grep . | sort >"$tmp/svc_pl.txt"
if ! cmp -s "$tmp/svc_pl.txt" "$tmp/svc_want.txt"; then ok "  self-test: the path check fires on a planted folder grant (scratch copy)"; else fail "  self-test: the path check did NOT fire on a planted folder grant"; fi

# ---- Task 4: cpufreq-logs (runtime)
if [ -n "$psunit" ]; then
    if ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 LD_PRELOAD="$shim" TMPDIR="$tmp" "$psunit" --copy-log "$tmp/pstate.log" >"$tmp/ps.out" 2>&1; then
        ok "cpufreq-logs: cpu-pstate-unit passes"
    else
        fail "cpufreq-logs: cpu-pstate-unit failed"; tail -20 "$tmp/ps.out"
    fi
    if [ -s "$tmp/pstate.log" ] && grep -q 'cpufreq/boost' "$tmp/pstate.log" && grep -q 'energy_performance_preference' "$tmp/pstate.log" && grep -q 'scaling_max_freq' "$tmp/pstate.log"; then
        ok "  its log holds boost, EPP and highest-clock writes (an empty log cannot pass)"
    else
        fail "  its log is empty or lacks the boost / EPP / highest-clock writes"
    fi
    if grep -E 'FORBIDDEN|BLOCKED' "$tmp/pstate.log" >/dev/null 2>&1; then
        fail "  the cpufreq log has a FORBIDDEN or BLOCKED line:"; grep -E 'FORBIDDEN|BLOCKED' "$tmp/pstate.log" | head
    else
        ok "  no FORBIDDEN or BLOCKED line in the cpufreq log"
    fi
else
    fail "cpufreq-logs: no cpu-pstate-unit was given (third argument)"
fi

# ---- Task 4: client-has-no-writer (M14)
nm_has() { nm -C "$1" 2>/dev/null | grep -cE "$2"; }
for b in srs-gui sysreport-search; do
    f="$dist/native/$b"
    if [ ! -x "$f" ]; then fail "client-has-no-writer: $f is not built (make native)"; continue; fi
    if [ "$(nm_has "$f" ' [Tt] cpw_ps_read$')" -ge 1 ]; then ok "client-has-no-writer: nm of $b reads (cpw_ps_read is in it), so the next check can see symbols"; else fail "client-has-no-writer: nm of $b shows no cpw_ps_read (stripped? the check would be blind)"; fi
    if [ "$(nm_has "$f" 'cpw_ps_(set|return)_')" -eq 0 ]; then ok "  $b has no cpw_ps_set_ / cpw_ps_return_ symbol"; else fail "  $b HAS a cpufreq writer:"; nm -C "$f" | grep -E 'cpw_ps_(set|return)_'; fi
done
f="$dist/native/srs-burnerd"
if [ -x "$f" ] && [ "$(nm_has "$f" ' [Tt] cpw_ps_(set_(boost|epp|max)|return_(boost|epp|max))$')" -eq 6 ]; then ok "  srs-burnerd has all six writers (set and return: boost, epp, max)"; else fail "  srs-burnerd lacks one of the six cpw_ps_set_* / cpw_ps_return_* writers (or is not built)"; fi
# the same by source, so a build with stripped binaries still fails: nothing but srs-burnerd's own files names a writer
allow='\./(cpu_pstate_w\.c|cpu_pstate\.h|srs_burnerd\.c|burnerd_[a-z_]+\.(c|h))'
src_leaks() { grep -lE 'cpw_ps_(set|return)_(boost|epp|max)' "$@" 2>/dev/null | grep -vxE "$allow" || true; }
bad=$(src_leaks ./*.c ./*.h)
if [ -n "$bad" ]; then fail "client-has-no-writer: a source other than cpu_pstate_w.c / cpu_pstate.h / srs-burnerd's own files names a writer: $bad"; else ok "  no source outside cpu_pstate_w.c, cpu_pstate.h and srs-burnerd's own files names a cpw_ps_set_ writer"; fi
# self-tests (planted): the nm leg must fire on a binary that HAS the writers (srs-burnerd, standing in for a leaky client), and the
# source leg on a scratch source that calls one
if [ -x "$dist/native/srs-burnerd" ] && [ "$(nm_has "$dist/native/srs-burnerd" 'cpw_ps_(set|return)_')" -ge 1 ]; then ok "  self-test: the client nm check fires on a binary that has the writers (srs-burnerd, planted)"; else fail "  self-test: the client nm check did NOT fire on srs-burnerd"; fi
# the allow-list itself: a scratch folder with an allowed file that names a writer (must NOT be listed) and a client file that does (must be)
mkdir -p "$tmp/srcs" && printf 'int f(void){ return cpw_ps_return_max(0, 0, 0, 0, 0); }\n' >"$tmp/srcs/sec_cpu.c" && printf 'int g(void){ return cpw_ps_set_boost(0, 1, 0, 0); }\n' >"$tmp/srcs/cpu_pstate_w.c" && printf 'int h(void){ return cpw_ps_return_epp(0, 0, 0, 0); }\n' >"$tmp/srcs/burnerd_cpu.c"
if [ "$(cd "$tmp/srcs" && src_leaks ./*.c)" = "./sec_cpu.c" ]; then ok "  self-test: the source check lists only a planted client file (sec_cpu.c calling cpw_ps_return_max) and passes the allowed cpu_pstate_w.c and burnerd_cpu.c"; else fail "  self-test: the source allow-list does not behave on the scratch folder"; fi
# the return writers take the START RECORD, never a free value: their prototypes have no khz / word / on parameter (N-2)
if grep -E '^int +cpw_ps_return_(boost|epp|max)\(' cpu_pstate.h | grep -q 'const cpw_ps_state \*start' && ! grep -E '^int +cpw_ps_return_(boost|epp|max)\(' cpu_pstate.h | grep -qE 'khz|word|int on'; then ok "  the return writers take a start record and no free value (cpw_ps_return_boost / _epp / _max)"; else fail "  a return writer takes a free value or no start record"; fi
# the Makefile: cpu_pstate_w.c only on srs-burnerd's lists and the unit's rule
mk_check() {   # $1 = a Makefile; prints the lines that name cpu_pstate_w.c outside the three allowed places
    grep -n 'cpu_pstate_w\.c' "$1" | grep -vE '^[0-9]+:(BURNERD[[:space:]]*:=|BURNERDLIB[[:space:]]*:=|[^[:space:]:]*cpu-pstate-unit:|[[:space:]]*\$\(CC\).*tests/cpu_pstate_unit\.c|# )' || true
}
bad=$(mk_check Makefile)
if [ -z "$bad" ]; then ok "  Makefile: cpu_pstate_w.c is named only in BURNERD, BURNERDLIB and cpu-pstate-unit's own rule"; else fail "  Makefile names cpu_pstate_w.c elsewhere:"; echo "$bad"; fi
if grep -E '^SECS[[:space:]]*:=' -A6 Makefile | sed '/^SECHDRS/,$d' | grep -q 'cpu_pstate\.c' && ! grep -E '^SECS[[:space:]]*:=' -A6 Makefile | sed '/^SECHDRS/,$d' | grep -q 'cpu_pstate_w'; then ok "  SECS (the client's files) has cpu_pstate.c and not cpu_pstate_w.c"; else fail "  SECS must list cpu_pstate.c and must not list cpu_pstate_w.c"; fi
sed 's/cpu_pstate\.c sec_machine/cpu_pstate_w.c cpu_pstate.c sec_machine/; s/^SECS      := sec_core.c/SECS      := cpu_pstate_w.c sec_core.c/' Makefile >"$tmp/Makefile.planted"
if [ -n "$(mk_check "$tmp/Makefile.planted")" ]; then ok "  self-test: the Makefile check fires when cpu_pstate_w.c is planted in SECS (scratch copy)"; else fail "  self-test: the Makefile check did NOT fire on a planted SECS entry"; fi
# the reads open nothing for writing; the writer names only its three files
if grep -nE 'O_WRONLY|O_RDWR|O_CREAT|O_TRUNC|fopen\([^)]*"[wa]|fwrite|[^_a-z]write[[:space:]]*\(' cpu_pstate.c >/dev/null; then fail "  cpu_pstate.c (client side) has a write or a write-open"; else ok "  cpu_pstate.c (client side) opens nothing for writing and calls no write"; fi
bad=$(grep -oE 'sys/devices/system/cpu/[A-Za-z0-9_/%.]*' cpu_pstate_w.c | sort -u | grep -vE '^sys/devices/system/cpu/cpufreq$' || true)
if [ -z "$bad" ]; then ok "  cpu_pstate_w.c names only the cpufreq folder below sys/devices/system/cpu"; else fail "  cpu_pstate_w.c names another cpufreq path:"; echo "$bad"; fi
if grep -nE 'scaling_governor|scaling_min_freq|online|scaling_setspeed' cpu_pstate_w.c | grep -vE '^[0-9]+:[[:space:]]*(/?\*|//)|^[0-9]+: \*' | grep -q .; then fail "  cpu_pstate_w.c names scaling_governor / scaling_min_freq / online / scaling_setspeed in code"; else ok "  cpu_pstate_w.c does not touch scaling_governor, scaling_min_freq, online or scaling_setspeed in code"; fi

# ---- Task 6: D's CPU session suite log, and D's return writers
if [ -n "$dlog" ] && [ -s "$dlog" ]; then
    if grep -E 'FORBIDDEN|BLOCKED|INTERLEAVED' "$dlog" >/dev/null 2>&1; then fail "d-suite-log: a FORBIDDEN / BLOCKED / INTERLEAVED line:"; grep -E 'FORBIDDEN|BLOCKED|INTERLEAVED' "$dlog" | head
    else ok "d-suite-log: no FORBIDDEN, BLOCKED or INTERLEAVED line in burnerd-cpu-write-test's whole made-up log"; fi
    if grep -q 'cpufreq/boost' "$dlog" && grep -q 'energy_performance_preference' "$dlog" && grep -q 'scaling_max_freq' "$dlog"; then ok "  its log holds boost, EPP and highest-clock writes"; else fail "  its log lacks the boost / EPP / highest-clock writes"; fi
elif [ -n "$dlog" ]; then   # (final review M-7) never a silent skip: a missing log is a failed check, with the way to make it
    fail "d-suite-log: $dlog is not there (or is empty). Run 'make test-burnerd' first: it runs tests/burnerd-cpu-write-test.sh, which writes this log"
else
    fail "d-suite-log: no log was given (4th argument). Run 'make test-cpu-write' (it passes dist/test/burnerd-cpu-write.log after 'make test-burnerd')"
fi
d_ret_block() { sed -n '/the return (after A.s CO pass/,/a restart: the tier comes back/p' "$1"; }
d_ret_check() {   # $1 = a burnerd_cpu.c; prints what is wrong (nothing = good)
    blk=$(d_ret_block "$1")
    [ -n "$blk" ] || { echo "D's return block not found"; return; }
    printf '%s\n' "$blk" | grep -nE 'cpw_ps_set_(boost|epp|max)' | sed 's/^/a new-change writer in the return: /'
    for w in cpw_ps_return_boost cpw_ps_return_epp cpw_ps_return_max; do printf '%s\n' "$blk" | grep -q "$w(" || echo "the return does not call $w"; done
}
bad=$(d_ret_check burnerd_cpu.c)
if [ -z "$bad" ]; then ok "d-return-writers: D's return calls only cpw_ps_return_boost / _epp / _max (the start record), no cpw_ps_set_* writer"; else fail "d-return-writers:"; echo "$bad"; fi
sed '/the return (after A.s CO pass/,/a restart: the tier comes back/s/cpw_ps_return_boost(C.root, st,/cpw_ps_set_boost(C.root, 1,/' burnerd_cpu.c >"$tmp/burnerd_cpu.planted.c"
if [ -n "$(d_ret_check "$tmp/burnerd_cpu.planted.c")" ]; then ok "  self-test: the check fires when the return's boost write is planted as cpw_ps_set_boost (scratch copy)"; else fail "  self-test: the return check did NOT fire on a planted cpw_ps_set_boost"; fi
# (fix round 1, M-3) the release build always registers chain D: the call line in srs_burnerd.c is outside every #if block
if awk '/^#if/{d++} /^#endif/{d--} /bcp_register_ext\(cpw_bcp_ext_pick\(P\.test\)\)/{print d; f=1} END{if(!f) print "none"}' srs_burnerd.c | grep -qx 0; then ok "d-registered: srs_burnerd.c registers cpw_bcp_ext_pick(P.test) outside any #if (the release build always has D's return)"; else fail "d-registered: the register line is missing or inside an #if block"; fi
if sed -n '/^static void d_boost_set/,/^}/p' burnerd_cpu.c | grep -q 'cpw_ps_max_allowed(lim, i, want, DS.t.mstart\[i\]'; then ok "d-max-allowed: cpu_boost_set checks every highest clock with cpw_ps_max_allowed and the core's start value"; else fail "d-max-allowed: cpu_boost_set does not call cpw_ps_max_allowed with the start value"; fi

# ---- Task 7: NO BOOT APPLY (the CPU's boost / EPP / highest clock / limits are never written at boot or at start-up; design 10)
# (a) no CPU BDM_* name contains BOOT (the GPU has BDM_BOOT_*: set / clear / apply the start-up profile; the CPU never gets one)
cpu_bdm_names() { grep -ohE 'BDM_[A-Z0-9_]*' "$@" | sort -u | grep -E 'CPU' || true; }
names=$(cpu_bdm_names burnerd_req.h burnerd_req.c burnerd_api.c burnerd_api.h burnerd_cpu.h burnerd_cpu.c srs_burnerd.c)
if [ -n "$names" ] && ! printf '%s\n' "$names" | grep -q 'BOOT'; then ok "no-boot-apply: $(printf '%s\n' "$names" | wc -l) CPU BDM_* names, none contains BOOT"; else fail "no-boot-apply: a CPU BDM_* name contains BOOT (or none was found):"; printf '%s\n' "$names" | grep BOOT; fi
{ cat burnerd_req.h; echo '#define BDM_CPU_BOOT_APPLY 66'; } >"$tmp/planted_req.h"
if cpu_bdm_names "$tmp/planted_req.h" | grep -q 'BOOT'; then ok "  self-test: the name check fires on a planted BDM_CPU_BOOT_APPLY (scratch copy)"; else fail "  self-test: the BOOT name check did NOT fire"; fi
# no CPU method name in the request table speaks of boot (cpu_boost_set is boost, the CPU's turbo switch)
if grep -oE '"cpu_[a-z_]*"' burnerd_req.c | grep -q 'boot'; then fail "no-boot-apply: a CPU method name contains boot"; else ok "  no CPU method name in burnerd_req.c contains boot"; fi
# (b) make install-system (the system install; DESTDIR=a scratch folder) installs no CPU unit and no autostart file: the units are the GPU service's
# three, and nothing under etc, autostart, wants, cron, udev or init
inst_check() {   # $1 = an install root; prints what is wrong (nothing = good)
    root=$1
    find "$root" \( -type f -o -type l \) \( -path '*systemd*' -o -path '*autostart*' -o -path '*.wants*' -o -path '*cron*' -o -path '*udev*' -o -path '*init.d*' -o -path '*/etc/*' -o -path '*tmpfiles.d*' -o -path '*sysctl.d*' -o -path '*modules-load.d*' -o -path '*generator*' \) 2>/dev/null | sed "s|^$root||" | sort | while read -r f; do
        case "$f" in
            /usr/lib/systemd/system/srs-burnerd.service|/usr/lib/systemd/system/srs-burnerd.socket|/usr/lib/systemd/system/srs-root@.service) ;;
            /usr/lib/tmpfiles.d/srs-smn.conf)   # (SYNC 4.0-dev) chain C's SMN lock file: one active line, an empty root-only file, no CPU value
                [ "$(grep -v '^[[:space:]]*#' "$root$f" | grep -v '^[[:space:]]*$')" = "f /run/srs-smn.lock 0600 root root -" ] || echo "chain C's srs-smn.conf does more than make its empty lock file: $f" ;;
            *) echo "an installed start-up file that is not one of the three known units (or chain C's SMN lock file): $f" ;;
        esac
    done
    find "$root" -type f -iname '*cpu*' \( -path '*systemd*' -o -path '*autostart*' \) 2>/dev/null | sed "s|^$root|a CPU unit or autostart file: |"
}
inst=$tmp/inst
if make -s install-system DESTDIR="$inst" >"$tmp/inst.out" 2>&1; then
    bad=$(inst_check "$inst")
    if [ -z "$bad" ] && [ -f "$inst/usr/lib/systemd/system/srs-burnerd.service" ]; then ok "no-boot-apply: make install-system installs only the three known units and chain C's SMN lock-file entry; no CPU unit, no autostart file, nothing under etc"; else fail "no-boot-apply: make install-system:"; echo "$bad"; fi
    mkdir -p "$inst/usr/lib/systemd/system" "$inst/etc/xdg/autostart"
    : >"$inst/usr/lib/systemd/system/srs-cpu-boost-apply.service"; : >"$inst/etc/xdg/autostart/srs-cpu.desktop"
    if [ -n "$(inst_check "$inst")" ]; then ok "  self-test: the install check fires on a planted CPU unit and autostart file (scratch copy)"; else fail "  self-test: the install check did NOT fire"; fi
    for d in usr/lib/tmpfiles.d usr/lib/sysctl.d usr/lib/modules-load.d usr/lib/systemd/system-generators; do
        rm -rf "$tmp/inst2"; mkdir -p "$tmp/inst2/usr/lib/systemd/system" "$tmp/inst2/$d"
        : >"$tmp/inst2/usr/lib/systemd/system/srs-burnerd.service"; : >"$tmp/inst2/usr/lib/systemd/system/srs-burnerd.socket"; : >"$tmp/inst2/usr/lib/systemd/system/srs-root@.service"
        : >"$tmp/inst2/$d/srs.conf"
        if [ -n "$(inst_check "$tmp/inst2")" ]; then ok "  self-test: the install check fires on a planted file in $d"; else fail "  self-test: the install check did NOT fire on $d"; fi
    done
    rm -rf "$tmp/inst2"; mkdir -p "$tmp/inst2/usr/lib/tmpfiles.d"; cp packaging/tmpfiles/srs-smn.conf "$tmp/inst2/usr/lib/tmpfiles.d/"
    if [ -z "$(inst_check "$tmp/inst2")" ]; then ok "  self-test: chain C's srs-smn.conf as shipped passes"; else fail "  self-test: the shipped srs-smn.conf is refused"; fi
    echo 'w /sys/devices/system/cpu/cpufreq/boost - - - - 0' >>"$tmp/inst2/usr/lib/tmpfiles.d/srs-smn.conf"
    if [ -n "$(inst_check "$tmp/inst2")" ]; then ok "  self-test: the install check fires on an srs-smn.conf with a planted second line (a boot-time cpufreq write)"; else fail "  self-test: the install check did NOT fire on a planted line in srs-smn.conf"; fi
else
    fail "no-boot-apply: make install-system DESTDIR failed:"; tail -5 "$tmp/inst.out"
fi
# the service unit starts only the daemon: no ExecStartPre / ExecStartPost / ExecStart that applies a CPU value
if grep -E '^Exec' srs-burnerd.service.in | grep -qiE 'cpu|boost|pstate|apply|limit|co_|--set'; then fail "no-boot-apply: srs-burnerd.service.in runs something at start that names cpu / boost / apply / limit:"; grep -E '^Exec' srs-burnerd.service.in; else ok "  srs-burnerd.service.in: no Exec line applies a CPU value"; fi

# ---- Task 11: the PBO limits. ONE PM-table reader for D (cpw_pm_limits, through chain C's cpm_* under cs_smu_lock); no SMU "get" message;
# the limits return writes only the start values; no PM read from status, earlier_boot or the record code
lim_fn() { sed -n "/^static [a-z].* $2(.*[^;]\$/,/^}/p" "$1"; }   # $1 = a burnerd_cpu.c, $2 = a function name: its body (not its forward declaration)
lim_check() {   # $1 = a burnerd_cpu.c, $2 = a cpw_limits.c; prints what is wrong (nothing = good)
    d_blk=$(sed -n '/==== chain D (4.0 CPU writes) Task 6/,$p' "$1")
    [ -n "$d_blk" ] || { echo "D's block not found in $1"; return; }
    printf '%s\n' "$d_blk" | grep -nE 'cpm_[a-z_]*\(|pm_table|cs_smu_send\(' | sed 's/^/D block of burnerd_cpu.c reads the PM table or sends a raw SMU message itself: /'
    for f in d_lim_begin d_lim_item d_lim_ret; do lim_fn "$1" "$f" | grep -q 'cpw_pm_limits(C.root' || echo "$f does not read the limits through cpw_pm_limits"; done
    n=$(printf '%s\n' "$d_blk" | grep -c 'cpw_pm_limits(C.root')
    m=0; for f in d_lim_begin d_lim_item d_lim_ret; do m=$((m + $(lim_fn "$1" "$f" | grep -c 'cpw_pm_limits(C.root'))); done
    [ "$n" = "$m" ] || echo "cpw_pm_limits is called outside a begin, a cpu_limits_set and the return ($n calls, $m in those three)"
    for f in d_status d_lim_status d_earlier d_lim_earlier d_rec_key d_rec_final d_snap; do lim_fn "$1" "$f" | grep -qE 'cpw_pm_limits|cs_smu' && echo "$f reads the PM table or touches the SMU"; done
    lim_fn "$1" d_lim_ret | grep -n 'cs_smu_lim_set(' | grep -v 'cs_smu_lim_set(C.root, i, DS.t.lstart\[i\]' | sed 's/^/the limits return writes something other than a start value: /'
    lim_fn "$1" d_lim_ret | grep -q 'cs_smu_lim_set(C.root, i, DS.t.lstart\[i\]' || echo "the limits return does not write the start values"
    grep -nE 'cs_smu_(send|set|lim_set|read)|rsmu_cmd|smu_args|open\(|fopen\(' "$2" | grep -vE 'open\(f, O_WRONLY \| O_CREAT \| O_APPEND' | grep -vE '^[0-9]+:[[:space:]]*(/\*|//|\*( |$))' | sed 's/^/cpw_limits.c sends to the SMU or opens a file itself: /'
    for c in cpm_read_header cpm_gate cpm_read_table_aged cpm_decode cpm_get cs_smu_lock cs_smu_unlock; do grep -q "$c(" "$2" || echo "cpw_limits.c does not call $c"; done
}
bad=$(lim_check burnerd_cpu.c cpw_limits.c)
if [ -z "$bad" ]; then ok "d-lim-reader: cpw_pm_limits (chain C's header -> gate -> table -> decode -> cpm_get, under cs_smu_lock) is D's only PM-table read; called only by the begin, cpu_limits_set and the return; status / earlier_boot / record code read nothing; cpw_limits.c sends no SMU message (no \"get\"); the limits return writes only DS.t.lstart"
else fail "d-lim-reader:"; echo "$bad"; fi
sed '/^static void d_lim_status/,/^}/s|    gates_get(&g);|    gates_get(\&g); { cpw_limits PL; cpw_pm_limits(C.root, \&PL); }|' burnerd_cpu.c >"$tmp/burnerd_cpu.lim1.c"
if [ -n "$(lim_check "$tmp/burnerd_cpu.lim1.c" cpw_limits.c)" ]; then ok "  self-test: the check fires on a planted PM read in d_lim_status (scratch copy)"; else fail "  self-test: no hit on a planted PM read in d_lim_status"; fi
sed '/^static int d_lim_ret/,/^}/s|cs_smu_lim_set(C.root, i, DS.t.lstart\[i\]|cs_smu_lim_set(C.root, i, DS.t.lcur[i]|' burnerd_cpu.c >"$tmp/burnerd_cpu.lim2.c"
if [ -n "$(lim_check "$tmp/burnerd_cpu.lim2.c" cpw_limits.c)" ]; then ok "  self-test: ... and on a planted return write of the current value (scratch copy)"; else fail "  self-test: no hit on a planted lcur write in the return"; fi
sed 's|^\(    \*lo = t0 - age;.*\)$|\1 { unsigned o2 = 0, s2 = 0; char w2[8]; cs_smu_send(dir, 0, 0, 0x5D, 0, \&o2, \&s2, w2, 8); }|' cpw_limits.c >"$tmp/cpw_limits.planted.c"
cmp -s cpw_limits.c "$tmp/cpw_limits.planted.c" && fail "  self-test: the plant in cpw_limits.c did not apply (the anchor line moved)"
if [ -n "$(lim_check burnerd_cpu.c "$tmp/cpw_limits.planted.c")" ]; then ok "  self-test: ... and on a planted SMU message in cpw_limits.c (scratch copy)"; else fail "  self-test: no hit on a planted cs_smu_send in cpw_limits.c"; fi

[ "$fails" -eq 0 ] && { echo "never-list test: ALL OK"; exit 0; }
echo "never-list test: $fails FAILED"; exit 1
