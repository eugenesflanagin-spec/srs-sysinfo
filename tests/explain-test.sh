#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/explain-test.sh - "sysreport-search explain" (SRS 3.1, Problems and errors) on MADE-UP logs only: the list of a
# start-up from a made-up /dev/kmsg and a made-up journal, repeats grouped, the harmless filter and --all, kernel /
# services only, the periods (the journalctl argument list each one runs), the fallbacks (kernel log not allowed -> srs-root's
# saved dmesg.txt -> the journal's copy; a saved copy from an earlier start-up is not used), the journal read through a
# stand-in journalctl program (the pipe and the line reader), --line (the owner's boot line in several forms, a line SRS
# does not know, standard input), --entries, --data (a folder with a new entry; a broken one), the JSON outputs (parsed),
# redaction by default (this PC's host name and made-up IP addresses and user name in made-up lines, compared in the
# throw-away folder and never printed) and --no-redact, the exit codes, and the report item [problems].
# Finally the whole command under strace: it never opens /dev/kmsg, never runs journalctl and never reads the real
# srs-root cache while SRS_TESTING=1.
#
#   tests/explain-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; SRS_TESTING=1 everywhere; a throw-away HOME; never this PC's kernel log or journal.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d)
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
. "$HERE/private-runtime.sh" "$TMP"
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_EXPLAIN_BOOT=1764000000 SRS_TEST_EXPLAIN_USER=testuser
unset SRS_TEST_EXPLAIN_KMSG SRS_TEST_EXPLAIN_JOURNAL SRS_TEST_EXPLAIN_ROOT SRS_TEST_EXPLAIN_SYS SRS_TEST_EXPLAIN_JOURNALCTL SRS_TEST_EXPLAIN_ARGV
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
HOST=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)   # kept in the throw-away folder only, never printed
jsonok() { python3 -I -c 'import json,sys; json.load(open(sys.argv[1]))' "$1" 2>/dev/null; }

# ---- made-up logs (boot at 1764000000 = 2025-11-24 16:00:00 UTC)
K=$TMP/kmsg
cat >"$K" <<'EOF'
3,100,2000000,-;usb 1-2: device descriptor read/64, error -71
 SUBSYSTEM=usb
3,101,2100000,-;usb 1-2: device descriptor read/64, error -71
3,102,2200000,-;usb 1-2: device descriptor read/64, error -71
3,104,2400000,-;ACPI BIOS Error (bug): Could not resolve symbol [\_SB.PCI0.XYZ], AE_NOT_FOUND (20240827/dswload2-162)
4,106,9000000,-;made-up driver: something odd happened at 192.168.1.20
6,107,9100000,-;made-up driver: all fine
3,108,600000000,-;BTRFS warning (device sdz1): csum failed root 5 ino 2611 off 4096 csum 0x8941f998 expected csum 0x1b4e5ad3 mirror 1
EOF
J=$TMP/journal
{
    echo '{"MESSAGE":"example-backup.service: Failed with result '"'"'exit-code'"'"'.","PRIORITY":"4","__REALTIME_TIMESTAMP":"1764000100000000","_SYSTEMD_UNIT":"init.scope"}'
    echo '{"MESSAGE":"usb 1-2: device descriptor read/64, error -71","PRIORITY":"3","_TRANSPORT":"kernel","__REALTIME_TIMESTAMP":"1764000002000000"}'
    echo '{"MESSAGE":"backup to HOSTNAME failed for /home/testuser/docs","PRIORITY":"3","__REALTIME_TIMESTAMP":"1764000200000000","SYSLOG_IDENTIFIER":"made-up-backup"}'
} | sed "s/HOSTNAME/$HOST/" >"$J"

run() { "$BIN" explain "$@" >"$TMP/out" 2>"$TMP/err"; echo $?; }

echo "== this start-up from made-up kmsg + journal"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run)
[ "$rc" = 0 ] && ok "exit 0" || bad "exit $rc: $(head -3 "$TMP/err")"
grep -q '^Problems and errors - this start-up, kernel and services$' "$TMP/out" && ok "title" || bad "title: $(head -1 "$TMP/out")"
grep -q '^Read from: the kernel log (/dev/kmsg); the system journal (journalctl)$' "$TMP/out" && ok "read from kmsg and the journal" || bad "read from: $(grep Read "$TMP/out")"
grep -q '^Worth a look          3  Nov 24 16:00:02  Nov 24 16:00:02  kernel           usb 1-2: device descriptor read/64, error -71$' "$TMP/out" \
    && ok "the owner's line: Worth a look, 3 times, grouped, the journal's kernel copy not counted again" || bad "owner line row: $(grep 'usb 1-2' "$TMP/out")"
grep -q '^1 line known to be harmless hidden (--all shows them)\.$' "$TMP/out" && ! grep -q 'ACPI BIOS' "$TMP/out" && ok "the ACPI line hidden as harmless, counted" || bad "harmless: $(grep -i harmless "$TMP/out")"
head -8 "$TMP/out" | grep -q '^Serious ' && ok "the serious Btrfs line first" || bad "order: $(sed -n 7,8p "$TMP/out")"
grep -q '^Unknown (warning) .*made-up driver: something odd happened at XXX\.XXX\.X\.XX$' "$TMP/out" && ok "an unknown warning, its IP address masked" || bad "unknown: $(grep made-up "$TMP/out")"
! grep -q 'all fine' "$TMP/out" && ok "an info line nobody explains is left out" || bad "info line shown"
grep -Eq '^Worth a look .*init\.scope +example-backup\.service: Failed with result' "$TMP/out" && ok "a service's line from the journal" || bad "service: $(grep example-backup "$TMP/out")"
grep -q 'made-up-backup' "$TMP/out" && ! grep -qiF -- "$HOST" "$TMP/out" && ! grep -q testuser "$TMP/out" && grep -q '/home/XXXXXXXX/docs' "$TMP/out" \
    && ok "redacted by default: no host name, no user name" || bad "redaction (counts only): host $(grep -ciF -- "$HOST" "$TMP/out") user $(grep -c testuser "$TMP/out")"
grep -q '^Identifiers removed' "$TMP/out" && ok "says identifiers were removed" || bad "no redaction note"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --no-redact)
grep -qF -- "$HOST" "$TMP/out" && grep -q '192.168.1.20' "$TMP/out" && ! grep -q '^Identifiers removed' "$TMP/out" && ok "--no-redact keeps them" || bad "--no-redact"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --all)
grep -q '^Harmless .*ACPI BIOS Error' "$TMP/out" && ! grep -q 'hidden' "$TMP/out" && ok "--all shows the harmless line" || bad "--all"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --kernel)
! grep -q 'example-backup\|made-up-backup' "$TMP/out" && grep -q 'usb 1-2' "$TMP/out" && ok "--kernel: kernel lines only" || bad "--kernel"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --services)
! grep -q 'usb 1-2\|BTRFS' "$TMP/out" && grep -q 'example-backup' "$TMP/out" && ok "--services: service lines only" || bad "--services"

echo "== JSON"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --json)
cp "$TMP/out" "$TMP/list.json"
if jsonok "$TMP/list.json"; then
    python3 -I - "$TMP/list.json" <<'EOF' && ok "list JSON: format, period, redacted, groups with levels, entries and counts" || bad "list JSON fields"
import json, sys
d = json.load(open(sys.argv[1]))
assert d["format"] == "srs-explain" and d["period"] == "boot" and d["redacted"] is True and d["hidden_harmless"] == 1
g = {x["line"]: x for x in d["groups"]}
u = g["usb 1-2: device descriptor read/64, error -71"]
assert u["entry"] == "usb-descriptor-read-eproto" and u["level"] == "worth-a-look" and u["count"] == 3 and u["first"] == 1764000002 and u["origin"] == "kernel"
assert d["groups"][0]["level"] == "serious"
assert any(x["level"] == "unknown" and x["entry"] is None and x["priority"] == "warning" for x in d["groups"])
EOF
else bad "list JSON does not parse"; fi
[ "$rc" = 0 ] || bad "--json exit $rc"

echo "== periods: the journalctl argument list (made-up journal)"
: >"$TMP/argv"
for p in "" "--prev-boot" "--since 24h" "--since 7d"; do
    # shellcheck disable=SC2086
    SRS_TEST_EXPLAIN_ARGV=$TMP/argv SRS_TEST_EXPLAIN_JOURNAL=$J "$BIN" explain $p >/dev/null 2>&1
done
cat >"$TMP/argv.want" <<'EOF'
journalctl -o json --no-pager -q --priority=warning -n 20000 -b 0
journalctl -o json --no-pager -q --priority=warning -n 20000 -b -1
journalctl -o json --no-pager -q --priority=warning -n 20000 --since=-24h
journalctl -o json --no-pager -q --priority=warning -n 20000 --since=-7d
EOF
cmp -s "$TMP/argv" "$TMP/argv.want" && ok "boot, prev-boot, 24h, 7d: the fixed argument lists (no shell)" || bad "argv: $(cat "$TMP/argv")"
rc=$(SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J run --prev-boot)
! grep -q 'kernel log (/dev/kmsg)' "$TMP/out" && grep -q "the system journal's copy of the kernel log" "$TMP/out" && ok "--prev-boot: kernel lines from the journal, not from this start-up's kmsg" || bad "prev-boot sources: $(grep Read "$TMP/out")"
rc=$(SRS_TEST_EXPLAIN_JOURNAL=fail run --prev-boot)
grep -q 'The start-up before is not kept on this PC' "$TMP/out" && [ "$rc" = 1 ] && ok "a journal without the start-up before: said plainly, exit 1" || bad "prev-boot fail rc $rc: $(grep Note "$TMP/out")"

echo "== fallbacks for the kernel log"
R=$TMP/rootcache; mkdir -p "$R"
printf '[    2.000000] usb 1-2: device descriptor read/64, error -71\n[    3.000000] made-up thing: all good\n[    4.000000] made-up thing: firmware load failed\n' >"$R/dmesg.txt"
touch -d @1764000500 "$R/dmesg.txt"
rc=$(SRS_TEST_EXPLAIN_KMSG=denied SRS_TEST_EXPLAIN_ROOT=$R run)
grep -q "srs-root's saved copy of the kernel log" "$TMP/out" && grep -q 'usb 1-2' "$TMP/out" && grep -q '^Unknown (no level) .*firmware load failed' "$TMP/out" && ! grep -q 'all good' "$TMP/out" \
    && ok "kmsg not allowed: srs-root's dmesg.txt (no levels: known lines and problem-looking lines only)" || bad "root cache: $(cat "$TMP/out")"
# 3.1: srs-root also saves "dmesg -r" (dmesg-raw.txt, every line with its level); the made-up cache has both files
printf '<3>[    2.000000] usb 1-2: device descriptor read/64, error -71\n<6>[    3.000000] made-up thing: firmware load failed\n<4>[    4.000000] made-up driver: odd reply\n<30>[    5.000000] made-up-daemon: started\n' >"$R/dmesg-raw.txt"
touch -d @1764000500 "$R/dmesg-raw.txt"
rc=$(SRS_TEST_EXPLAIN_KMSG=denied SRS_TEST_EXPLAIN_ROOT=$R run)
grep -q "^Read from: srs-root's saved copy of the kernel log, with levels (dmesg-raw.txt)" "$TMP/out" && grep -q '^Worth a look .*usb 1-2' "$TMP/out" \
    && grep -q '^Unknown (warning) .*made-up driver: odd reply' "$TMP/out" && ! grep -q 'firmware load failed\|made-up-daemon' "$TMP/out" \
    && ok "dmesg-raw.txt: used first, with levels (an info line that only looks like a problem is left out now)" || bad "raw cache: $(cat "$TMP/out")"
printf 'dmesg: invalid option -- '"'"'r'"'"'\n' >"$R/dmesg-raw.txt"; touch -d @1764000500 "$R/dmesg-raw.txt"
rc=$(SRS_TEST_EXPLAIN_KMSG=denied SRS_TEST_EXPLAIN_ROOT=$R run)
grep -q "(dmesg.txt; it has no levels" "$TMP/out" && grep -q '^Unknown (no level) .*firmware load failed' "$TMP/out" \
    && ok "a dmesg-raw.txt without levels (a dmesg that has no -r): dmesg.txt as before" || bad "raw without levels: $(grep '^Read' "$TMP/out")"
rm -f "$R/dmesg-raw.txt"
rc=$(SRS_TEST_EXPLAIN_KMSG=denied SRS_TEST_EXPLAIN_ROOT=$R run)
grep -q "(dmesg.txt; it has no levels" "$TMP/out" && ok "a cache from before 3.1 (dmesg.txt only) still loads" || bad "old cache: $(grep '^Read' "$TMP/out")"
printf '<3>[    2.000000] usb 1-2: device descriptor read/64, error -71\n' >"$R/dmesg-raw.txt"
touch -d @1763990000 "$R/dmesg.txt" "$R/dmesg-raw.txt"
rc=$(SRS_TEST_EXPLAIN_KMSG=denied SRS_TEST_EXPLAIN_ROOT=$R SRS_TEST_EXPLAIN_JOURNAL=$J run)
grep -q 'is from an earlier start-up' "$TMP/out" && grep -q 'kernel.dmesg_restrict=1' "$TMP/out" && grep -q "the system journal's copy of the kernel log" "$TMP/out" \
    && ok "saved copies (both formats) from an earlier start-up are not used; the journal's copy is" || bad "stale root cache: $(grep -i 'note\|read' "$TMP/out")"

echo "== the journal through a stand-in journalctl program"
FJ=$TMP/fake-journalctl
printf '#!/bin/sh\necho "$*" >>"%s/fj.argv"\ncat "%s"\n' "$TMP" "$J" >"$FJ"; chmod +x "$FJ"
rc=$(SRS_TEST_EXPLAIN_JOURNALCTL=$FJ run --services)
grep -q 'example-backup' "$TMP/out" && grep -q 'made-up-backup' "$TMP/out" && [ "$(cat "$TMP/fj.argv")" = "-o json --no-pager -q --priority=warning -n 20000 -b 0" ] \
    && ok "read through a pipe from the program, its argument list as given" || bad "stand-in journalctl: $(cat "$TMP/fj.argv" 2>/dev/null) / $(head -5 "$TMP/out")"
printf '#!/bin/sh\nexit 1\n' >"$FJ"
rc=$(SRS_TEST_EXPLAIN_JOURNALCTL=$FJ run --prev-boot)
grep -q 'The start-up before is not kept' "$TMP/out" && ok "journalctl failing with no lines: said plainly" || bad "fake fail: $(cat "$TMP/out")"

echo "== --line"
rc=$(run --line "usb 1-2: device descriptor read/64, error -71")
[ "$rc" = 0 ] && grep -q '^  Explained: Worth a look \[usb-descriptor-read-eproto\]$' "$TMP/out" && ok "the owner's boot line: explained, exit 0" || bad "owner line rc $rc"
awk '/^  [A-Z]/ { print }' "$TMP/out" | sed 's/^  //' >"$TMP/heads"
printf '%s\n' "Explained: Worth a look [usb-descriptor-read-eproto]" "In plain words" "Does it matter? Worth a look" "Detail" "What you can do" "Which device is it?" "Words used" "Sources" >"$TMP/heads.want"
cmp -s "$TMP/heads" "$TMP/heads.want" && ok "the design's order: plain words, matters, detail, options, device, words, sources" || bad "order: $(tr '\n' '|' <"$TMP/heads")"
grep -q 'EPROTO' "$TMP/out" && grep -q 'cable' "$TMP/out" && grep -q 'USB bus 1, port 2. No working device there right now.' "$TMP/out" && ok "EPROTO, cable, the port" || bad "owner line text"
! grep -q 'not been checked against its sources' "$TMP/out" && ok "a source-checked entry has no 'not checked' note" || bad "checked note on a checked entry"
for form in "[    3.141592] usb 1-2: device descriptor read/64, error -71" "Nov 28 10:00:00 MYPC kernel: usb 1-2: device descriptor read/64, error -71" "<3>usb 1-2: device descriptor read/64, error -71"; do
    rc=$(run --line "$form"); [ "$rc" = 0 ] && grep -q 'usb-descriptor-read-eproto' "$TMP/out" || bad "form not explained: $form"
done
ok "dmesg, syslog and dmesg -r forms of the line explained"
rc=$(run --line "made-up driver: nobody knows this")
[ "$rc" = 3 ] && grep -q 'SRS does not know this line yet' "$TMP/out" && ok "an unknown line: said plainly, exit 3" || bad "unknown rc $rc"
rc=$(printf 'usb usb1-port2: over-current condition\n\nmade-up: no\nOut of memory: Killed process 4242 (firefox) total-vm:1kB, anon-rss:1kB, file-rss:0kB, shmem-rss:0kB, UID:1000 pgtables:1kB oom_score_adj:0\n' | run --line - --json)
cp "$TMP/out" "$TMP/lines.json"
jsonok "$TMP/lines.json" && python3 -I - "$TMP/lines.json" <<'EOF' && [ "$rc" = 0 ] && ok "--line - (standard input), JSON: 3 lines, 2 explained, the parts filled in" || bad "stdin JSON rc $rc"
import json, sys
d = json.load(open(sys.argv[1]))
assert d["format"] == "srs-explain-lines" and d["explained"] == 2 and d["unknown"] == 1 and len(d["lines"]) == 3
e = d["lines"][0]["entry"]
assert e["id"] == "usb-port-over-current" and e["level"] == "fix-soon" and e["device"]["item"] == "usb-tree" and "bus 1, port 2" in e["plain"]
assert d["lines"][2]["entry"]["plain"].find('"firefox"') > 0 and d["lines"][1]["entry"] is None
assert all(w["term"] and w["meaning"] for w in e["words"]) and e["sources"][0].startswith("https://")
EOF

echo "== --entries and --data"
rc=$(run --entries)
N=$(cat "$HERE"/../data/explain/*.txt | grep -c '^id: ')
[ "$rc" = 0 ] && grep -q '^usb-descriptor-read-eproto' "$TMP/out" && grep -q "^$N explanations" "$TMP/out" && [ "$(grep -c '^[a-z0-9-]* ' "$TMP/out")" -ge "$N" ] && ok "--entries lists the $N entries of data/explain" || bad "--entries ($N): $(tail -1 "$TMP/out")"
D=$TMP/data; mkdir -p "$D"
cat >"$D/mine.txt" <<'EOF'
id: made-up-widget
match: ^widget ([0-9]+): jammed$
parts: n=1
source: any
level: fix-soon
sample: widget 3: jammed
checked: no
plain: Widget {n} is jammed.
matters: m
detail: d
do: unjam it
sources: https://example.org/widget - a made-up source
EOF
rc=$(run --data "$D" --line "widget 7: jammed")
[ "$rc" = 0 ] && grep -q 'Widget 7 is jammed\.' "$TMP/out" && ok "--data: a new entry tried before it is sent in" || bad "--data rc $rc"
grep -q 'This explanation has not been checked against its sources yet\.' "$TMP/out" && ok "an entry with checked: no says it is not source-checked yet" || bad "no 'not checked' note for checked: no"
printf 'id: bad\nmatch: ^a\\d\n' >"$D/mine.txt"
rc=$(run --data "$D" --line "x")
[ "$rc" = 1 ] && grep -q 'mine.txt:2: match: a backslash before a letter or digit' "$TMP/err" && ok "--data with a broken entry: file:line and why, exit 1" || bad "--data broken rc $rc: $(cat "$TMP/err")"

echo "== usage"
for a in "--since 3d" "--boot --prev-boot" "--kernel --services" "--line x --all" "--entries --line x" "--bogus" "--redact --no-redact"; do
    # shellcheck disable=SC2086
    "$BIN" explain $a >/dev/null 2>&1; r=$?
    [ $r = 2 ] || bad "explain $a: exit $r (want 2)"
done
ok "bad options: exit 2"
"$BIN" explain --help | grep -q '^usage: sysreport-search explain' && ok "--help" || bad "--help"

echo "== the report item [problems]"
"$BIN" --list 2>/dev/null | grep -q '^problems ' && ok "[problems] is in the item list, so -save=[all] (every listed item) includes it" || bad "problems not in --list"
SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J "$BIN" '-save=[problems]=STDOUT' >"$TMP/rep" 2>/dev/null
grep -q '^\[problems\]  \[windows\]' "$TMP/rep" && grep -q 'Problems and errors - this start-up' "$TMP/rep" && grep -q 'In plain words' "$TMP/rep" && grep -q 'Does it matter? Serious' "$TMP/rep" \
    && ok "saved report: the list and each explained line's explanation" || bad "report item: $(head -12 "$TMP/rep")"
! grep -qiF -- "$HOST" "$TMP/rep" && ! grep -q 'testuser\|192\.168\.1\.20' "$TMP/rep" && ok "the saved report is redacted (host, user, IP)" || bad "report not redacted (counts: host $(grep -ciF -- "$HOST" "$TMP/rep"))"

echo "== under strace: nothing of this PC's logs"
if command -v strace >/dev/null; then
    SRS_TEST_EXPLAIN_KMSG=$K SRS_TEST_EXPLAIN_JOURNAL=$J strace -f -qq -o "$TMP/strace" -e trace=%file,%process "$BIN" explain --all >/dev/null 2>&1
    SRS_TEST_EXPLAIN_KMSG=denied strace -f -qq -o "$TMP/strace2" -e trace=%file,%process "$BIN" explain --prev-boot >/dev/null 2>&1
    "$BIN" --version >/dev/null 2>&1   # (the positive control: strace records file calls at all)
    grep -q 'openat' "$TMP/strace" || bad "strace recorded nothing (no positive control)"
    if grep -h '/dev/kmsg\|journalctl\|\.cache/srs/root' "$TMP/strace" "$TMP/strace2" | grep -v ENOENT | grep -q .; then bad "touched /dev/kmsg, journalctl or the real root cache"
    else ok "no /dev/kmsg, no journalctl, no real root cache (strace, two runs)"; fi
    ! grep -q 'execve(' <(grep -v "execve(\"$BIN\"" "$TMP/strace" "$TMP/strace2") && ok "no program started" || bad "a program was started: $(grep execve "$TMP/strace" | grep -v "$BIN" | head -2)"
else ok "skip strace (not installed)"; fi

[ $fail = 0 ] && echo "explain-test: all ok" || echo "explain-test: FAILED"
exit $fail
