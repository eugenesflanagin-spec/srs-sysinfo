#!/usr/bin/env bash
# tests/reset-history-test.sh - 4.2.1: Reset history ("Why did my PC restart?") from the command line, a saved report and the
# window, against a STAND-IN journalctl (a script that prints made-up journal text) and made-up pstore folders. Checks: the
# rows newest first, how each start-up ended (clean power off, ended abruptly, clean restart, running), the AMD reset reason
# on the row of the start-up BEFORE the one that logged it, a fault reason in the summary, machine checks and pstore per
# start-up, the arguments SRS gives journalctl (fixed fields and matches, no pattern search), the plain table when the JSON
# list is not there (or journalctl ignores -o json), --boots, a PC without journalctl, test mode without the stand-in, a pstore folder only root may list,
# and the window's item (read in a worker thread, then drawn) under Xvfb on a private bus.
#
#   tests/reset-history-test.sh SYSREPORT-SEARCH [SRS-GUI]
#
# SAFETY: SRS_TESTING=1 everywhere; the real journal and the real pstore folders are never read (SRS runs only the stand-in
# and lists only the made-up folders; without the stand-in it reads nothing). Every boot ID and line is made up.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/private-bus.sh"
BIN=${1:-}; GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); [ -n "$GUI" ] && GUI=$(abs "$GUI")
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsrh.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID=
cleanup() { [ -n "$XPID" ] && { kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; }; chmod -R u+rwx "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
fail=0 n=0
ok()  { n=$((n + 1)); printf '  ok    %s\n' "$*"; }
bad() { n=$((n + 1)); printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_STATE_HOME"
. "$HERE/private-runtime.sh" "$TMP"
export SRS_TESTING=1 TZ=UTC LC_ALL=C
unset SRS_TEST_RESETS_JOURNALCTL SRS_TEST_RESETS_PSTORE

# ---- the made-up journal: four start-ups on 2026-03-01 (UTC), each an hour long ----
A=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1 B=bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2 C=ccccccccccccccccccccccccccccccc3 D=ddddddddddddddddddddddddddddddd4
t() { echo $(( $(date -u -d "2026-03-01 $1" +%s) * 1000000 )); }
cat >|"$TMP/boots.json" <<EOF
[{"index":-3,"boot_id":"$A","first_entry":$(t 08:00:00),"last_entry":$(t 09:00:00)},{"index":-2,"boot_id":"$B","first_entry":$(t 09:05:00),"last_entry":$(t 10:00:00)},{"index":-1,"boot_id":"$C","first_entry":$(t 10:05:00),"last_entry":$(t 11:00:00)},{"index":0,"boot_id":"$D","first_entry":$(t 11:05:00),"last_entry":$(t 11:30:00)}]
EOF
cat >|"$TMP/boots.txt" <<EOF
IDX BOOT ID                          FIRST ENTRY                 LAST ENTRY
 -3 $A Sun 2026-03-01 08:00:00 UTC Sun 2026-03-01 09:00:00 UTC
 -2 $B Sun 2026-03-01 09:05:00 UTC Sun 2026-03-01 10:00:00 UTC
 -1 $C Sun 2026-03-01 10:05:00 UTC Sun 2026-03-01 11:00:00 UTC
  0 $D Sun 2026-03-01 11:05:00 UTC Sun 2026-03-01 11:30:00 UTC
EOF
# A: logind powers down, a stop job times out, then /home's unmount stop job (4.3: the shutdown finished; the author's 12-19
# shape); B: the initrd's journal stop and start only (ended abruptly); C: logind restarts, then the journal stops
cat >|"$TMP/markers.json" <<EOF
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:00:03)","MESSAGE_ID":"d93fb3c9c24d451a97cea615ce59c00b","MESSAGE":"Journal stopped"}
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:00:04)","MESSAGE_ID":"f77379a8490b408bbe5f6940505a777b","MESSAGE":"Journal started"}
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:59:50)","MESSAGE_ID":"98268866d1d54a499c4e98921d93bc40","MESSAGE":"System is powering down."}
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:59:55)","MESSAGE_ID":"d9b373ed55a64feb8242e02dbe79a49c","UNIT":"example-loader.service","UNIT_RESULT":"timeout","MESSAGE":"example-loader.service: Failed with result 'timeout'."}
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:59:58)","MESSAGE_ID":"9d1aaa27d60140bd96365438aad20286","UNIT":"home.mount","JOB_TYPE":"stop","JOB_RESULT":"failed","MESSAGE":"Failed unmounting /home."}
{"_BOOT_ID":"$A","__REALTIME_TIMESTAMP":"$(t 08:59:59)","MESSAGE_ID":"9d1aaa27d60140bd96365438aad20286","UNIT":"boot.mount","JOB_TYPE":"stop","JOB_RESULT":"done","MESSAGE":"Unmounted /boot."}
{"_BOOT_ID":"$B","__REALTIME_TIMESTAMP":"$(t 09:05:03)","MESSAGE_ID":"d93fb3c9c24d451a97cea615ce59c00b","MESSAGE":"Journal stopped"}
{"_BOOT_ID":"$B","__REALTIME_TIMESTAMP":"$(t 09:05:04)","MESSAGE_ID":"f77379a8490b408bbe5f6940505a777b","MESSAGE":"Journal started"}
{"_BOOT_ID":"$C","__REALTIME_TIMESTAMP":"$(t 10:59:40)","MESSAGE_ID":"98268866d1d54a499c4e98921d93bc40","MESSAGE":"System is rebooting."}
{"_BOOT_ID":"$C","__REALTIME_TIMESTAMP":"$(t 10:59:58)","MESSAGE_ID":"d93fb3c9c24d451a97cea615ce59c00b","MESSAGE":"Journal stopped"}
EOF
# 4.3: the same journal with other endings. notice: A's request only (a PC that logs at notice level: no completion line in
# any earlier start-up, so "less certain"); hang: C's restart waits for a stop job that times out, nothing after it; frozen:
# C's restart request and nothing after it, on a PC whose earlier shutdown (A) logged a completion line
grep -v -e d9b373ed55a64feb8242e02dbe79a49c -e 9d1aaa27d60140bd96365438aad20286 "$TMP/markers.json" >|"$TMP/markers-notice.json"
grep -v "\"$C\".*d93fb3c9c24d451a97cea615ce59c00b" "$TMP/markers.json" >|"$TMP/markers-frozen.json"
{ cat "$TMP/markers-frozen.json"
  echo "{\"_BOOT_ID\":\"$C\",\"__REALTIME_TIMESTAMP\":\"$(t 10:59:50)\",\"MESSAGE_ID\":\"d9b373ed55a64feb8242e02dbe79a49c\",\"UNIT\":\"example-hang.service\",\"UNIT_RESULT\":\"timeout\",\"MESSAGE\":\"example-hang.service: Failed with result 'timeout'.\"}"
} >|"$TMP/markers-hang.json"
# hang0: the hang's timeout on a PC that never logs completion lines (A's request only): not proof of a hang there
{ grep -v "\"$C\".*d93fb3c9c24d451a97cea615ce59c00b" "$TMP/markers-notice.json"; grep "example-hang" "$TMP/markers-hang.json"; } >|"$TMP/markers-hang0.json"
# 4.3 final review (B2): failmix = frozen, but A's only line after its request is the FAILED unmount of a busy /home (no good
# unmount): that does not prove this PC logs a finished shutdown, so C's request with nothing after it is not "did not finish"
grep -v '"UNIT":"boot.mount"' "$TMP/markers-frozen.json" >|"$TMP/markers-failmix.json"
printf 'Linux version 6.99.0 (made-up)\nACPI: made-up line\n' >|"$TMP/k-$A.txt"
printf 'Linux version 6.99.0 (made-up)\nx86/amd: Previous system reset reason [0x00200800]: ACPI power state transition occurred\n' >|"$TMP/k-$B.txt"
cat >|"$TMP/k-$C.txt" <<'EOF'
Linux version 6.99.0 (made-up)
x86/amd: Previous system reset reason [0x08000800]: an uncorrected error caused a data fabric sync flood event
mce: [Hardware Error]: Machine check events logged
[Hardware Error]: Corrected error, no action required.
[Hardware Error]: CPU:3 (19:61:2) MC3_STATUS[-|CE|MiscV|-|-|-|-|-|-|-]: 0x9820000000010150
[Hardware Error]: IPID: 0x000300b020049600
[Hardware Error]: Decode Unit Ext. Error Code: 1
EOF
cat >|"$TMP/k-$D.txt" <<'EOF'
Linux version 6.99.0 (made-up)
x86/amd: Previous system reset reason [0x00300800]: software wrote 0xE to reset control register 0xCF9
x86/amd: Previous system reset reason [0x00300800]: ACPI power state transition occurred
EOF
# the stand-in journalctl (SRS runs it with a fixed environment, so every path is written into it)
mkstand() {   # mkstand FILE [no-json|json-ignored|missing|slow|list-fails] [MARKERS-SUFFIX (4.3: -notice, -hang, -frozen)]
    {
        echo '#!/bin/sh'
        [ "${2:-}" = missing ] && echo 'exit 127'
        echo "printf '%s\\n' \"\$*\" >>\"$TMP/args.log\""
        echo 'case " $* " in'
        echo '  *" --list-boots "*)'
        if [ "${2:-}" = no-json ]; then echo "    case \" \$* \" in *\" -o json \"*) echo 'Unknown output format json' >&2; exit 1 ;; *) cat \"$TMP/boots.txt\" ;; esac ;;"
        elif [ "${2:-}" = json-ignored ]; then echo "    cat \"$TMP/boots.txt\" ;;"   # an older journalctl that ignores -o json for the list
        elif [ "${2:-}" = list-fails ]; then echo "    cat \"$TMP/boots.json\"; exit 1 ;;"   # the list, then an error status
        else echo "    case \" \$* \" in *\" -o json \"*) cat \"$TMP/boots.json\" ;; *) cat \"$TMP/boots.txt\" ;; esac ;;"; fi
        [ "${2:-}" = slow ] && echo "  *\" -k -b \"*) sleep 2; for a in \"\$@\"; do [ \${#a} = 32 ] && cat \"$TMP/k-\$a.txt\" 2>/dev/null; done ;;"
        echo "  *\" -k -b \"*) for a in \"\$@\"; do [ \${#a} = 32 ] && cat \"$TMP/k-\$a.txt\" 2>/dev/null; done ;;"
        if [ "${2:-}" = markers-fail ]; then echo "  *MESSAGE_ID=*) cat \"$TMP/markers${3:-}.json\"; exit 1 ;;"   # the lines, then an error status
        else echo "  *MESSAGE_ID=*) cat \"$TMP/markers${3:-}.json\" ;;"; fi
        echo 'esac'
        echo 'exit 0'
    } >|"$1"
    chmod 755 "$1"
}
mkstand "$TMP/journalctl"
mkstand "$TMP/journalctl-nojson" no-json
mkstand "$TMP/journalctl-jsonignored" json-ignored
mkstand "$TMP/journalctl-missing" missing
mkstand "$TMP/journalctl-slow" slow
mkstand "$TMP/journalctl-listfails" list-fails
mkstand "$TMP/journalctl-notice" "" -notice
mkstand "$TMP/journalctl-hang" "" -hang
mkstand "$TMP/journalctl-frozen" "" -frozen
mkstand "$TMP/journalctl-hang0" "" -hang0
mkstand "$TMP/journalctl-failmix" "" -failmix
mkstand "$TMP/journalctl-markersfail" markers-fail
mkdir -p "$TMP/pstore/sys" "$TMP/pstore/var"
echo made-up >|"$TMP/pstore/sys/dmesg-efi-177235380000001"; touch -d "2026-03-01 09:30:00 UTC" "$TMP/pstore/sys/dmesg-efi-177235380000001"

echo "== sysreport-search resets (the stand-in journal, made-up pstore)"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out1" 2>&1; rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc"
has "$TMP/out1" "Reset history - why did my PC restart?" "the title"
has "$TMP/out1" "4, all the journal keeps (newest first)" "all four start-ups"
has "$TMP/out1" "How they ended  2 clean, 1 ended abruptly" "the summary: 2 clean, 1 abrupt"
has "$TMP/out1" "Reset reasons  1 point at a fault" "one reason points at a fault (the sync flood)"
has "$TMP/out1" "Machine checks  logged in 1 of these start-ups" "machine checks in one start-up"
grep -E '^2026-03-01 11:05 +running +Still running +- ' "$TMP/out1" >/dev/null && ok "D: running, no reason yet" || bad "D's row: $(grep '^2026-03-01 11:05' "$TMP/out1")"
grep -E '^2026-03-01 10:05 +2026-03-01 11:00 +Clean restart +0x00300800 +1 corrected +none' "$TMP/out1" >/dev/null \
    && ok "C: clean restart; D's reset reason (CF9 + ACPI) on C's row; 1 corrected machine check" || bad "C's row: $(grep '^2026-03-01 10:05' "$TMP/out1")"
grep -E '^2026-03-01 09:05 +2026-03-01 10:00 +Ended abruptly +0x08000800 +none +1 record' "$TMP/out1" >/dev/null \
    && ok "B: ended abruptly (the initrd's journal stop does not count); C's sync flood value; the pstore record" || bad "B's row: $(grep '^2026-03-01 09:05' "$TMP/out1")"
grep -E '^2026-03-01 08:00 +2026-03-01 09:00 +Clean power off +0x00200800 ' "$TMP/out1" >/dev/null \
    && ok "A: clean power off; B's ACPI value" || bad "A's row: $(grep '^2026-03-01 08:00' "$TMP/out1")"
has "$TMP/out1" "    Reset reason 0x08000800, logged at the next start-up: an uncorrected error caused a data fabric sync flood event" "  ... the kernel's own words under B's row"
has "$TMP/out1" "    Reset reason 0x00300800, logged at the next start-up: software wrote 0xE to reset control register 0xCF9; ACPI power state transition occurred" "  ... both of D's lines, once"
awk '/^2026-03-01 11:05/{a=NR} /^2026-03-01 10:05/{b=NR} /^2026-03-01 09:05/{c=NR} /^2026-03-01 08:00/{d=NR} END{exit !(a<b && b<c && c<d)}' "$TMP/out1" \
    && ok "newest first" || bad "row order"
has "$TMP/out1" "/sys/fs/pstore/dmesg-efi-177235380000001  (8 bytes)" "the pstore list (names, dates, sizes only)"
has "$TMP/out1" "How to read this" "the plain-words footer"
grep -q "$A\|$B\|$C\|$D" "$TMP/out1" && bad "a boot ID is printed" || ok "no boot ID printed"

echo "== the arguments SRS gave journalctl"
has "$TMP/args.log" "--list-boots -o json --no-pager -q" "the boot list as JSON first"
grep -E -- '^-o json --no-pager -q --output-fields=MESSAGE,MESSAGE_ID,UNIT,JOB_TYPE,JOB_RESULT,UNIT_RESULT --since=@[0-9]+ MESSAGE_ID=98268866d1d54a499c4e98921d93bc40 \+ MESSAGE_ID=d93fb3c9c24d451a97cea615ce59c00b \+ MESSAGE_ID=f77379a8490b408bbe5f6940505a777b \+ MESSAGE_ID=39f53479d3a045ac8e11786248231fbf UNIT=shutdown.target' "$TMP/args.log" >/dev/null \
    && ok "one query for the shutdown lines: fixed fields and matches, since the oldest start-up" || { bad "the shutdown-line query"; cat "$TMP/args.log"; }
grep -E -- ' UNIT=final\.target UNIT=umount\.target \+ MESSAGE_ID=9d1aaa27d60140bd96365438aad20286 JOB_TYPE=stop \+ MESSAGE_ID=d9b373ed55a64feb8242e02dbe79a49c UNIT_RESULT=timeout$' "$TMP/args.log" >/dev/null \
    && ok "  ... 4.3: with umount.target, unmount/swapoff stop jobs (JOB_TYPE=stop) and stop-job timeouts (UNIT_RESULT=timeout)" || { bad "the shutdown-line query's 4.3 terms"; cat "$TMP/args.log"; }
for id in $A $B $C $D; do grep -qx -- "-k -b $id -o cat --no-pager -q" "$TMP/args.log" || bad "no kernel-line query for a start-up"; done; ok "one kernel-line query per start-up (-k -b ID -o cat)"
grep -E -- '(^| )(-g|--grep)( |=|$)' "$TMP/args.log" >/dev/null && bad "a pattern search was used" || ok "no pattern search (works on journalctl builds without PCRE2)"
[ "$(wc -l <"$TMP/args.log")" = 6 ] && ok "6 journalctl runs in all (list, shutdown lines, 4 start-ups)" || bad "$(wc -l <"$TMP/args.log") journalctl runs"

echo "== the plain table when there is no JSON boot list (older systemd)"
: >|"$TMP/args.log"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-nojson SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q -- "--list-boots --no-pager -q" "$TMP/args.log" && ok "the JSON list failed: the plain table was read (exit 0)" || bad "fallback: exit $rc"
diff <(grep -E '^2026-03-01' "$TMP/out1") <(grep -E '^2026-03-01' "$TMP/out2") >/dev/null && ok "  ... the same rows" || bad "the rows differ: $(diff <(grep -E '^2026' "$TMP/out1") <(grep -E '^2026' "$TMP/out2") | head -4)"

: >|"$TMP/args.log"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-jsonignored SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out2b" 2>&1; rc=$?
[ $rc = 0 ] && diff <(grep -E '^2026-03-01' "$TMP/out1") <(grep -E '^2026-03-01' "$TMP/out2b") >/dev/null \
    && ok "a journalctl that ignores -o json (prints the plain table, exit 0): the same rows" || bad "json ignored: exit $rc, $(grep -cE '^2026' "$TMP/out2b") rows"

echo "== Fable review finding 5: a slow journal - the newest start-ups' kernel lines first, the skipped oldest named"
# 2 s per kernel-line query and a 5 s limit (SRS_TEST_RESETS_TOTAL_SECS, test mode only; 30 s normally): D and C are read,
# B's run is cut at the limit, A is not started. The reasons that tell why the PC LAST restarted (logged by D and C) are there
SRS_TEST_RESETS_TOTAL_SECS=5 SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-slow SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out8" 2>&1; rc=$?
[ $rc = 0 ] && ok "slow journal: exit 0" || bad "slow journal: exit $rc"
grep -E '^2026-03-01 10:05 +2026-03-01 11:00 +Clean restart +0x00300800 +1 corrected' "$TMP/out8" >/dev/null \
    && ok "  ... the newest start-ups read first: D's reset reason on C's row, C's machine check" || bad "  ... C's row: $(grep '^2026-03-01 10:05' "$TMP/out8")"
grep -E '^2026-03-01 09:05 .*0x08000800' "$TMP/out8" >/dev/null && ok "  ... C's sync flood on B's row (the fault that ended B)" || bad "  ... B's row: $(grep '^2026-03-01 09:05' "$TMP/out8")"
has "$TMP/out8" "the kernel lines of the oldest start-up shown (started 2026-03-01 08:00) were not read" "  ... the note names the oldest start-up as the one skipped"
grep -q "newest start-up" "$TMP/out8" && bad "  ... a note about the newest" || ok "  ... no newest start-up skipped"

echo "== finding 8: journalctl ends with an error status after the list"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-listfails SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out9" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(grep -cE '^2026-03-01 [0-9:]+ +(running|2026-)' "$TMP/out9")" = 4 ] && ok "the list that came is shown (4 rows)" || bad "list then status 1: exit $rc, $(grep -cE '^2026-03-01' "$TMP/out9") rows"
has "$TMP/out9" "The list of start-ups may be incomplete (journalctl ended with status 1 after 1 line)." "  ... and the note says it may be incomplete"

echo "== --boots"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets --boots 2 >|"$TMP/out3" 2>&1
has "$TMP/out3" "the newest 2 of the 4 the journal keeps (newest first)" "--boots 2: the newest two"
[ "$(grep -cE '^2026-03-01 [0-9:]+ +(running|2026-)' "$TMP/out3")" = 2 ] && ok "  ... two rows" || bad "  ... rows: $(grep -cE '^2026-03-01 [0-9:]+ +(running|2026-)' "$TMP/out3")"
grep -E '^2026-03-01 10:05 .*Clean restart +0x00300800' "$TMP/out3" >/dev/null && ok "  ... the oldest row shown still has its reason (from the newer start-up)" || bad "  ... C's row"
for a in 0 101 x ''; do
    SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl "$BIN" resets --boots $a >/dev/null 2>&1; rc=$?
    [ $rc = 2 ] && ok "--boots '$a': usage error (exit 2)" || bad "--boots '$a': exit $rc"
done
"$BIN" resets --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "an unknown option: exit 2" || bad "an unknown option"

echo "== no journalctl; test mode without the stand-in"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-missing "$BIN" resets >|"$TMP/out4" 2>&1; rc=$?
[ $rc = 1 ] && ok "no journalctl: exit 1" || bad "no journalctl: exit $rc"
has "$TMP/out4" "Not read: there is no journalctl on this PC (not a systemd system?)" "  ... and the reason, no table"
grep -q "How it ended" "$TMP/out4" && bad "  ... a table was shown" || ok "  ... no empty table"
"$BIN" resets >|"$TMP/out5" 2>&1; rc=$?
[ $rc = 1 ] && ok "test mode without the stand-in: exit 1" || bad "test mode: exit $rc"
has "$TMP/out5" "Not read: test mode: the systemd journal is never read" "  ... it says so (the real journal is never read in a test)"

echo "== a pstore folder only root may list"
if [ "$(id -u)" = 0 ]; then echo "  skip  running as root"
else
    chmod 000 "$TMP/pstore/sys"
    SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out6" 2>&1
    chmod 755 "$TMP/pstore/sys"
    has "$TMP/out6" "/sys/fs/pstore needs root to list" "the summary says it needs root"
    grep -E '^2026-03-01 09:05 .* needs root$' "$TMP/out6" >/dev/null && ok "  ... and so do the rows" || bad "  ... B's row: $(grep '^2026-03-01 09:05' "$TMP/out6")"
fi

echo "== 4.3: a finished shutdown, a less certain one, one that hung"
# (out1 above: A's request, a timeout, then /home's unmount stop job -> "Clean power off", no doubt in its row)
grep -E '^2026-03-01 08:00 .*no .finished. line' "$TMP/out1" >/dev/null && bad "A (finished: an unmount after the timeout) is shown as less certain" || ok "A: the unmount after the timeout makes it a finished power off"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-notice SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out10" 2>&1; rc=$?
grep -E "^2026-03-01 08:00 +2026-03-01 09:00 +Clean power off \(no 'finished' line logged\) +0x00200800 " "$TMP/out10" >/dev/null \
    && ok "notice level: A's request alone -> \"Clean power off (no 'finished' line logged)\" (exit $rc)" || bad "notice level, A's row: $(grep '^2026-03-01 08:00' "$TMP/out10")"
has "$TMP/out10" "How they ended  2 clean, 1 ended abruptly" "  ... still counted as clean"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-hang SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out11" 2>&1; rc=$?
grep -E '^2026-03-01 10:05 +2026-03-01 11:00 +Shutdown started but did not finish \(waiting for example-hang\.service\) +0x00300800 ' "$TMP/out11" >/dev/null \
    && ok "hang: C's restart waited for a stop job that timed out -> did not finish, the unit named (exit $rc)" || bad "hang, C's row: $(grep '^2026-03-01 10:05' "$TMP/out11")"
has "$TMP/out11" "How they ended  1 clean, 1 ended abruptly, 1 where a shutdown did not finish" "  ... the summary counts it"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-frozen SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out12" 2>&1; rc=$?
grep -E '^2026-03-01 10:05 +2026-03-01 11:00 +Shutdown started but did not finish +0x00300800 ' "$TMP/out12" >/dev/null \
    && ok "frozen: a restart request, nothing after it, on a PC whose earlier shutdown logged a completion -> did not finish (exit $rc)" || bad "frozen, C's row: $(grep '^2026-03-01 10:05' "$TMP/out12")"
grep -E '^2026-03-01 10:05 .*waiting for' "$TMP/out12" >/dev/null && bad "  ... a unit is named" || ok "  ... no unit named"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-hang0 SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out13" 2>&1; rc=$?
grep -E "^2026-03-01 10:05 +2026-03-01 11:00 +Clean restart \(no 'finished' line logged; a stop job timed out: example-hang\.service\) +0x00300800 " "$TMP/out13" >/dev/null \
    && ok "hang, notice level (no completion line in any earlier shutdown): clean restart, less certain, the timeout shown (exit $rc)" || bad "hang0, C's row: $(grep '^2026-03-01 10:05' "$TMP/out13")"
has "$TMP/out13" "How they ended  2 clean, 1 ended abruptly" "  ... counted as clean"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-failmix SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out14" 2>&1; rc=$?
grep -E "^2026-03-01 10:05 +2026-03-01 11:00 +Clean restart \(no 'finished' line logged\) +0x00300800 " "$TMP/out14" >/dev/null \
    && ok "B2: the earlier shutdown logged only a FAILED unmount (no proof a good shutdown is logged): C's request alone is a clean restart, less certain (exit $rc)" || bad "B2 failmix, C's row: $(grep '^2026-03-01 10:05' "$TMP/out14")"
grep -q 'did not finish' <(grep '^2026-03-01 ' "$TMP/out14") && bad "  ... a row says 'did not finish'" || ok "  ... no row says 'did not finish'"
grep -E '^2026-03-01 08:00 +2026-03-01 09:00 +Clean power off +0x00200800 ' "$TMP/out14" >/dev/null \
    && ok "  ... and A itself stays a finished power off (its failed unmount shows the system manager was still at work)" || bad "B2 failmix, A's row: $(grep '^2026-03-01 08:00' "$TMP/out14")"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl-markersfail SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" resets >|"$TMP/out15" 2>&1
has "$TMP/out15" 'so a start-up may show "Ended abruptly" or "did not finish" though it was shut down cleanly.' "B11: the 'shutdown lines may be incomplete' note names both wrong rows"

echo "== a saved report"
SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl SRS_TEST_RESETS_PSTORE=$TMP/pstore "$BIN" '-save=[resets]' >|"$TMP/out7" 2>&1
has "$TMP/out7" "[resets]  [windows]" "-save=[resets]: the item's header"
has "$TMP/out7" "Clean restart" "  ... and its table"

if [ -n "$GUI" ] && command -v Xvfb >/dev/null; then
    echo "== the window's item (the journal read in a worker thread, then drawn)"
    export XDG_RUNTIME_DIR GTK_USE_PORTAL=0 GIO_USE_VFS=local
    unset WAYLAND_DISPLAY
    printf '[SRSDEF]\nTheme=Light\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    Xvfb -displayfd 3 -screen 0 1400x1000x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
    for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
    dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
    if [ -z "$dn" ]; then bad "Xvfb did not start"
    else
        for how in --gui-new --gui-classic; do
            rm -f "$TMP/gui.rep"
            env -u GTK_THEME GDK_BACKEND=x11 DISPLAY=:$dn SRS_TEST_RESETS_JOURNALCTL=$TMP/journalctl SRS_TEST_RESETS_PSTORE=$TMP/pstore \
                SRS_TEST_RESETS_REPORT="$TMP/gui.rep" timeout 60 "$GUI" "$how" --gui-open=resets >"$TMP/gui$how.out" 2>&1
            if grep -q '^---report ' "$TMP/gui.rep" 2>/dev/null && grep -q "Clean restart" "$TMP/gui.rep" && grep -q "Ended abruptly" "$TMP/gui.rep" \
               && ! grep -q "Reading the systemd journal" "$TMP/gui.rep"; then ok "$how: the item drawn again with the reading once it was in"
            else bad "$how: $(head -c 300 "$TMP/gui.rep" 2>/dev/null) / $(tail -3 "$TMP/gui$how.out")"; fi
            srs_glib_check "$TMP/gui$how.out" "resets $how" || fail=1
        done
    fi
else echo "  skip  the window (no SRS-GUI given, or no Xvfb)"; fi

srs_rt_check || fail=1
[ $fail = 0 ] && echo "reset-history-test: ALL OK ($n checks)" || echo "reset-history-test: FAILED"
exit $fail
