#!/usr/bin/env bash
# tests/redact-test.sh - saved system reports are redacted BY DEFAULT (3.0, owner decision 2026-11-28): "-save" masks the
# host name, serial numbers, MAC addresses, UUIDs and the boot ID unless --no-redact is given (--redact still works), the
# report's header says what was removed and how to keep it, and the window's Options > Redact is on by default - also for
# an SRSDEF.ini that an earlier SRS wrote with "Redact Reports=0" (every option is saved together, so that 0 was never a
# choice), while an untick made with 3.0 is kept.
#
#   tests/redact-test.sh SYSREPORT-SEARCH [SRS-GUI]      (make test-reports passes both)
#
# SAFETY / PRIVACY: read-only report items only ([product-ids], [mac-address], [drives], [system-cmos] from a made-up
# CMOS image via SRS_TEST_CMOS_FILE). The reports are compared with this PC's own identifiers (host name, boot ID, MAC
# addresses, drive serials) INSIDE the throw-away folder; a failure prints counts only, never an identifier or a report
# line. The window part starts srs-gui with a test switch that reads and saves its settings file and exits before any
# window (no display); throw-away HOME and XDG folders, a private runtime folder.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
[ -z "$GUI" ] && [ -x "$(dirname "$BIN")/srs-gui" ] && GUI=$(dirname "$BIN")/srs-gui
TMP=$(mktemp -d)
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export LC_ALL=C.UTF-8
fail=0
ok()   { printf '  ok    %s\n' "$*"; }
bad()  { printf '  FAIL  %s\n' "$*"; fail=1; }
skip() { printf '  skip  %s\n' "$*"; }

# this PC's identifiers, kept in the throw-away folder only
HOST=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)
BOOT=$(cat /proc/sys/kernel/random/boot_id 2>/dev/null)
: >"$TMP/macs"; : >"$TMP/serials"
for a in /sys/class/net/*/address; do v=$(cat "$a" 2>/dev/null); case $v in ""|00:00:00:00:00:00) ;; *) echo "$v" >>"$TMP/macs" ;; esac; done
# 4.2.3 (CI): a drive serial as SRS shows it - the ends trimmed, spaces INSIDE kept (SRS and udev keep them; a cloud
# runner's NVMe disk can have a serial with a space inside, which the earlier "tr -d ' '" turned into a string no report
# holds, so the --no-redact row failed and the redacted row checked nothing). For a disk with a readable kernel serial,
# udev's ID_SERIAL_SHORT is listed too: the [drives] item prints that one first.
trimv() { sed -e 's/^[[:space:]]*//' -e 's/[[:space:]]*$//' "$@"; }
for s in /sys/class/nvme/*/serial /sys/block/*/device/serial; do
    [ -r "$s" ] || continue
    v=$(trimv "$s" 2>/dev/null); [ ${#v} -ge 4 ] || continue   # unreadable (USB card readers: ENXIO) or too short
    echo "$v" >>"$TMP/serials"
    case $s in /sys/block/*) mm=$(cat "${s%/device/serial}/dev" 2>/dev/null)
        v=$(sed -n 's/^E:ID_SERIAL_SHORT=//p' "/run/udev/data/b$mm" 2>/dev/null | trimv); [ ${#v} -ge 4 ] && echo "$v" >>"$TMP/serials" ;;
    esac
done
sort -u -o "$TMP/macs" "$TMP/macs"; sort -u -o "$TMP/serials" "$TMP/serials"
# hits FILE LIST: how many entries of LIST appear in FILE (case-insensitive: SRS may print MACs in capitals)
hits() { local n=0 v; while read -r v; do [ -n "$v" ] && grep -qiF -- "$v" "$1" && n=$((n + 1)); done <"$2"; echo $n; }
count() { grep -ciF -- "$2" "$1"; }
ITEMS='[product-ids][mac-address][drives]'
save() { timeout 60 "$BIN" "-save=$ITEMS=$1" "${@:2}" >/dev/null 2>"$TMP/save.err"; }

echo "== -save with no switch: redacted (the default)"
save "$TMP/def.txt"; rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc"
head -1 "$TMP/def.txt" | grep -q '  (identifiers redacted)$' && ok "the first line ends with (identifiers redacted)" || bad "first line: no '(identifiers redacted)'"
sed -n 2p "$TMP/def.txt" | grep -q '^Identifiers removed for sharing: host name, serial numbers, MAC addresses (vendor half kept), UUIDs, boot and machine IDs\. To keep them: add --no-redact to the -save command, or untick Menu > Options > Redact identifiers in the window\.$' \
    && ok "the second line says what was removed and how to keep it (--no-redact, Options > Redact)" || bad "second line: not the redaction note"
[ -z "$(sed -n 3p "$TMP/def.txt")" ] && ok "then a blank line before the items" || bad "line 3 is not blank"
[ "$(count "$TMP/def.txt" "$HOST")" = 0 ] && ok "the host name appears nowhere" || bad "the host name appears $(count "$TMP/def.txt" "$HOST") times"
[ -n "$BOOT" ] && { [ "$(count "$TMP/def.txt" "$BOOT")" = 0 ] && ok "the boot ID appears nowhere" || bad "the boot ID appears"; }
[ "$(hits "$TMP/def.txt" "$TMP/macs")" = 0 ] && ok "none of this PC's $(wc -l <"$TMP/macs") MAC addresses appears whole" || bad "$(hits "$TMP/def.txt" "$TMP/macs") MAC addresses appear whole"
[ "$(hits "$TMP/def.txt" "$TMP/serials")" = 0 ] && ok "none of this PC's $(wc -l <"$TMP/serials") drive serial numbers appears" || bad "$(hits "$TMP/def.txt" "$TMP/serials") drive serials appear"
grep -qE '[0-9A-Fa-f]{8}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{4}-[0-9A-Fa-f]{12}' "$TMP/def.txt" && bad "an unmasked UUID-shaped value is left" || ok "no UUID-shaped value is left (masked as XXXXXXXX-...)"

echo "== -save --no-redact: everything as it is (the earlier behaviour)"
save "$TMP/raw.txt" --no-redact; rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc"
! head -1 "$TMP/raw.txt" | grep -q 'identifiers redacted' && ok "the first line does not say redacted" || bad "--no-redact: the first line says redacted"
! grep -q '^Identifiers removed' "$TMP/raw.txt" && [ -z "$(sed -n 2p "$TMP/raw.txt")" ] && ok "no redaction note; a blank line under the header as before" || bad "--no-redact: line 2 is not blank"
[ "$(count "$TMP/raw.txt" "$HOST")" -ge 1 ] && ok "the host name is kept (in the header)" || bad "--no-redact: no host name"
if [ -n "$BOOT" ]; then [ "$(count "$TMP/raw.txt" "$BOOT")" -ge 1 ] && ok "the boot ID is kept ([product-ids])" || bad "--no-redact: no boot ID"; fi
if [ -s "$TMP/macs" ]; then [ "$(hits "$TMP/raw.txt" "$TMP/macs")" -ge 1 ] && ok "MAC addresses are kept ($(hits "$TMP/raw.txt" "$TMP/macs") of $(wc -l <"$TMP/macs"))" || bad "--no-redact: no MAC address"
else skip "this PC shows no MAC address"; fi
if [ -s "$TMP/serials" ]; then [ "$(hits "$TMP/raw.txt" "$TMP/serials")" -ge 1 ] && ok "drive serial numbers are kept ($(hits "$TMP/raw.txt" "$TMP/serials") of $(wc -l <"$TMP/serials"))" || bad "--no-redact: no drive serial"
else skip "no readable drive serial number on this PC"; fi

echo "== --redact still works, and the two switches together are refused"
save "$TMP/red.txt" --redact; rc=$?
[ $rc = 0 ] && head -1 "$TMP/red.txt" | grep -q 'identifiers redacted' && [ "$(count "$TMP/red.txt" "$HOST")" = 0 ] && [ "$(hits "$TMP/red.txt" "$TMP/macs")" = 0 ] \
    && ok "--redact: redacted as by default" || bad "--redact: rc $rc"
timeout 20 "$BIN" "-save=$ITEMS=$TMP/both.txt" --redact --no-redact >/dev/null 2>"$TMP/both.err"; rc=$?
[ $rc = 2 ] && grep -q -- '--redact and --no-redact do not go together' "$TMP/both.err" && [ ! -e "$TMP/both.txt" ] && ok "--redact --no-redact: exit 2, says why, nothing saved" || bad "both switches: rc $rc"
timeout 60 "$BIN" "--no-redact" "-save=[mac-address]=STDOUT" >"$TMP/front.txt" 2>/dev/null
! grep -q 'identifiers redacted' "$TMP/front.txt" && ok "--no-redact before -save counts too (anywhere on the line)" || bad "--no-redact in front: still redacted"
timeout 60 "$BIN" "-save=[mac-address]" >"$TMP/stdout.txt" 2>/dev/null
grep -q 'identifiers redacted' "$TMP/stdout.txt" && [ "$(hits "$TMP/stdout.txt" "$TMP/macs")" = 0 ] && ok "-save to the console (no file named) is redacted too" || bad "console -save: not redacted"

echo "== a made-up CMOS image (hexdump lines): masked by default, shown with --no-redact"
CM=$TMP/cmos.bin
{ head -c $((0x40 - 0x0E)) /dev/zero; printf 'PASSWORD'; head -c $((0x80 - 0x48)) /dev/zero; } >"$CM"
SRS_TEST_CMOS_FILE=$CM timeout 60 "$BIN" '-save=[system-cmos]=STDOUT' >"$TMP/cmos.txt" 2>/dev/null
SRS_TEST_CMOS_FILE=$CM timeout 60 "$BIN" '-save=[system-cmos]=STDOUT' --no-redact >"$TMP/cmos-raw.txt" 2>/dev/null
! grep -q 'PASSWORD\|50 41 53 53' "$TMP/cmos.txt" && grep -qE '^003E  (XX ){16}' "$TMP/cmos.txt" && ok "default: the CMOS bytes are XX" || bad "CMOS bytes shown by default"
grep -q '50 41 53 53 57 4F 52 44' "$TMP/cmos-raw.txt" && ok "--no-redact: the CMOS bytes are shown" || bad "--no-redact: CMOS bytes not shown"

echo "== 4.3.2: passwords in environment values, the PC's name in capitals, a report that cannot be written"
ENVIT='[environment]'
for m in default --no-redact; do
    a=(); [ $m = default ] || a=("$m")
    MYSQL_PWD=made-up-1 http_proxy='http://joe:made-up-2@proxy:3128' DATABASE_URL='postgres://joe:made@up-3@db/x' ODBC_LINE='Server=db;Password=made-up-4;' \
        timeout 60 "$BIN" "-save=$ENVIT=STDOUT" "${a[@]}" >"$TMP/env.txt" 2>/dev/null
    grep -q '^MYSQL_PWD' "$TMP/env.txt" && [ "$(grep -cE 'made-up-|up-3' "$TMP/env.txt")" = 0 ] && ok "$m: none of 4 made-up passwords is in [environment]" || bad "$m: $(grep -cE 'made-up-|up-3' "$TMP/env.txt") lines with a password"
    grep -q '^http_proxy.*@proxy:3128' "$TMP/env.txt" && grep -qE "^PWD[[:space:]].*/" "$TMP/env.txt" && ok "$m: the proxy's address and the folder in PWD are still shown" || bad "$m: address or PWD missing"
done
timeout 60 "$BIN" '-save=[dns-names]=STDOUT' >"$TMP/dns.txt" 2>/dev/null
[ "$(count "$TMP/dns.txt" "${HOST%%.*}")" = 0 ] && grep -q 'NetBIOS Name' "$TMP/dns.txt" && ok "[dns-names]: the host name appears in no form (small or capital letters)" || bad "[dns-names]: the host name appears $(count "$TMP/dns.txt" "${HOST%%.*}") times"
FULLN=$(getent passwd "$(id -u)" | cut -d: -f5 | cut -d, -f1)
if [ ${#FULLN} -ge 3 ]; then [ "$(count "$TMP/dns.txt" "$FULLN")" = 0 ] && ok "[dns-names]: the user's full name is hidden" || bad "[dns-names]: the user's full name appears"; else skip "this account has no full name"; fi
if [ -c /dev/full ]; then
    timeout 60 "$BIN" "-save=$ITEMS=/dev/full" >/dev/null 2>"$TMP/full.err"; rc=$?
    [ $rc = 2 ] && grep -q 'could not be written completely: No space left on device' "$TMP/full.err" && ok "-save to a full disk: exit 2 and says so" || bad "full disk: rc $rc"
    timeout 60 "$BIN" "-save=$ITEMS" >/dev/full 2>"$TMP/full.err"; rc=$?
    [ $rc = 2 ] && grep -q 'could not be written completely: No space left on device' "$TMP/full.err" && ok "-save > a full disk: exit 2 and says so" || bad "full disk (output): rc $rc"
else skip "no /dev/full"; fi

echo "== the window: Options > Redact on by default, also over an older SRSDEF.ini; a 3.0 untick is kept"
if [ -n "$GUI" ] && [ -x "$GUI" ]; then
    INI=$XDG_CONFIG_HOME/srs/SRSDEF.ini
    gset() { SRS_TESTING=1 SRS_TEST_SETTINGS_REDACT=1 timeout 20 "$GUI" 2>"$TMP/gui.err" </dev/null; }
    rm -f "$INI"
    [ "$(gset)" = "SRS-TEST: redact reports = 1" ] && ok "no settings file yet: on" || bad "fresh: $(gset) $(head -c 200 "$TMP/gui.err")"
    grep -qx 'Redact Reports=1' "$INI" && grep -qx 'Redact Reports Default=3' "$INI" && ok "  ... saved as on, with the 3.0 marker (Redact Reports Default=3)" || bad "fresh ini: $(grep Redact "$INI" | tr '\n' ' ')"
    printf '[SRSDEF]\nTray Icon=1\nRedact Reports=0\nClassic View=0\n' >"$INI"
    [ "$(gset)" = "SRS-TEST: redact reports = 1" ] && ok "an SRSDEF.ini from before 3.0 with Redact Reports=0 (never a choice for 3.0): on" || bad "old ini: $(gset)"
    grep -qx 'Redact Reports=1' "$INI" && grep -qx 'Redact Reports Default=3' "$INI" && ok "  ... saved as on with the marker, so it happens once" || bad "old ini saved: $(grep Redact "$INI" | tr '\n' ' ')"
    sed -i 's/^Redact Reports=1$/Redact Reports=0/' "$INI"
    [ "$(gset)" = "SRS-TEST: redact reports = 0" ] && ok "unticked with 3.0 (Redact Reports=0 beside the marker): stays off" || bad "3.0 untick: $(gset)"
    grep -qx 'Redact Reports=0' "$INI" && ok "  ... and is saved as off again" || bad "3.0 untick saved: $(grep Redact "$INI" | tr '\n' ' ')"
    printf '[SRSDEF]\nRedact Reports=1\n' >"$INI"
    [ "$(gset)" = "SRS-TEST: redact reports = 1" ] && ok "an older SRSDEF.ini that had it on: stays on" || bad "old on: $(gset)"
else skip "no srs-gui beside the command line: the window's default is not checked"; fi

[ $fail = 0 ] && echo "redact-test: all ok" || echo "redact-test: FAILED"
exit $fail
