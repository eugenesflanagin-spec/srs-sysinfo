#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/explain-gui-test.sh - the Operating system page's "Problems and errors" tab (SRS 3.1) under Xvfb, on MADE-UP logs:
# the tab opens on its Problems page (Report second), the list (level, count, first, last, from, line; serious first,
# repeats grouped, the harmless line hidden and counted), the explanation of a chosen line in the design's order, Open
# device page (it opens SRS's USB tree item), Copy for a bug report (identifiers removed: a made-up IP address and user
# name, and this PC's host name in a made-up line - compared in the throw-away folder, never printed), the Explain a line
# box (the owner's boot line pasted), the accessible names, the mnemonics, no GLib / GTK warnings; screenshots of the
# page, OCR-checked for this PC's host name. SRS_SHOT_DIR=docs/images also saves them for the guide.
#
#   tests/explain-gui-test.sh SRS-GUI
#
# SAFETY: Xvfb on its own display, a PRIVATE D-Bus bus, a private runtime folder, throw-away HOME and XDG folders, no
# portal, no Wayland; SRS_TESTING=1 and made-up logs only (never this PC's kernel log or journal), a made-up /sys for the
# device lookup. The window is read only. No load.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsx.XXXXXX") || exit 2
chmod 700 "$TMP"
XPID= GPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    wait 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
HOST=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)   # kept in the throw-away folder only

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_EXPLAIN_BOOT=1764000000 SRS_TEST_EXPLAIN_USER=testuser SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock

# made-up logs and a made-up /sys
K=$TMP/kmsg J=$TMP/journal S=$TMP/sys
cat >"$K" <<'EOF'
3,100,2000000,-;usb 1-2: device descriptor read/64, error -71
3,101,2100000,-;usb 1-2: device descriptor read/64, error -71
3,102,2200000,-;usb 1-2: device descriptor read/64, error -71
3,104,2400000,-;ACPI BIOS Error (bug): Could not resolve symbol [\_SB.PCI0.XYZ], AE_NOT_FOUND (20240827/dswload2-162)
4,106,9000000,-;made-up driver: link to 192.168.1.20 lost
3,108,600000000,-;nvme nvme0: I/O tag 87 (1057) opcode 0x2 (Read) QID 5 timeout, aborting req_op:READ(0) size:4096
EOF
echo '{"MESSAGE":"example-backup.service: Failed with result '"'"'exit-code'"'"'.","PRIORITY":"4","__REALTIME_TIMESTAMP":"1764000100000000","_SYSTEMD_UNIT":"init.scope"}' >"$J"
mkdir -p "$S/sys/bus/usb/devices/1-2" "$S/sys/class/nvme/nvme0"
echo "Made-up Inc." >"$S/sys/bus/usb/devices/1-2/manufacturer"; echo "Test Keyboard" >"$S/sys/bus/usb/devices/1-2/product"
echo 1d6b >"$S/sys/bus/usb/devices/1-2/idVendor"; echo 0abc >"$S/sys/bus/usb/devices/1-2/idProduct"
echo "MADE-UP NVME 1TB" >"$S/sys/class/nvme/nvme0/model"
J2=$TMP/journal-host
echo '{"MESSAGE":"made-up-sync: cannot reach HOSTNAME for testuser","PRIORITY":"3","__REALTIME_TIMESTAMP":"1764000300000000","SYSLOG_IDENTIFIER":"made-up-sync"}' | sed "s/HOSTNAME/$HOST/" >"$J2"

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1000x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; exit 1; }
d=:$dn
ok "Xvfb on its own display ($d)"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"

# gui TAG JOURNAL [VAR=VALUE ...]: the window on the page; its dump in $TMP/dump-TAG
gui() {
    local tag=$1 jr=$2; shift 2
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNAL="$jr" SRS_TEST_EXPLAIN_SYS="$S" \
        SRS_TEST_EXPLAIN_GUI_DUMP="$TMP/dump-$tag" "$@" timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=problems >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    wait "$GPID"; GRC=$?; GPID=
    [ "$GRC" = 0 ] || bad "$tag: the window ended with $GRC"
    [ -s "$TMP/dump-$tag" ] || { bad "$tag: no dump"; tail -5 "$TMP/gui-$tag.out"; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
sect() { awk -v s="---$2" '$0 == s { on = 1; next } /^---/ { on = 0 } on' "$1"; }

echo "== the page on made-up logs, the first row chosen"
gui page "$J" SRS_TEST_EXPLAIN_SELECT=0 SRS_TEST_EXPLAIN_SHOT="$SHOTS/problems-page.png"
D=$TMP/dump-page
grep -q '^row=Fix soon|1|Nov 24 16:10:00|Nov 24 16:10:00|kernel|nvme nvme0: I/O tag 87' "$D" && ok "first row: the NVMe timeout (Fix soon), with its time" || bad "first row: $(grep -m1 '^row=' "$D")"
grep -q '^row=Worth a look|3|Nov 24 16:00:02|Nov 24 16:00:02|kernel|usb 1-2: device descriptor read/64, error -71$' "$D" && ok "the owner's line: grouped, 3 times" || bad "owner row: $(grep 'usb 1-2' "$D")"
grep -q '^row=Worth a look|1|.*|init.scope|example-backup.service' "$D" && ok "a service's line" || bad "service row"
grep -q '^row=Unknown (warning)|1|.*made-up driver' "$D" && ok "an unknown warning, last" || bad "unknown row"
grep -q '^hidden=1 line known to be harmless hidden$' "$D" && ! grep -q 'ACPI' "$D" && ok "the harmless ACPI line hidden and counted" || bad "hidden: $(grep '^hidden' "$D")"
grep -q '^status=4 warnings and errors (repeats grouped)\. Kernel lines: the kernel log (/dev/kmsg)\. Service lines: the system journal (journalctl)' "$D" && ok "the status line says where the lines came from" || bad "status: $(grep '^status' "$D")"
sect "$D" explanation | grep -v '^$' | awk 'NR==2 || /^(In plain words|Does it matter|Detail|What you can do|Which device is it\?|Words used|Sources)/' >"$TMP/heads"
printf '%s\n' "Explained: Fix soon" "In plain words" "Does it matter? Fix soon" "Detail" "What you can do" "Which device is it?" "Words used" "Sources" >"$TMP/heads.want"
cmp -s "$TMP/heads" "$TMP/heads.want" && ok "the explanation in the design's order" || bad "order: $(tr '\n' '|' <"$TMP/heads")"
sect "$D" explanation | grep -q '^NVMe drive nvme0\. Now: MADE-UP NVME 1TB$' && ok "which device: the made-up NVMe drive" || bad "device text"
grep -q '^device_button=1 copy_button=1 clear_button=0' "$D" && ok "Open device page and Copy can be pressed; nothing pasted to clear" || bad "buttons: $(grep '^device_button' "$D")"
for a in Period "Lines from" "Hide lines known to be harmless" "Read the logs again" "Warnings and errors" Explanation "Open the device's page" \
         "Copy for a bug report, identifiers removed" "Lines to explain" "Explain the pasted lines" "Clear the pasted lines"; do
    grep -qx "accessible=$a" "$D" || bad "no accessible name '$a'"
done
ok "accessible names of every control"
for m in "_Period:" "Fro_m:" "Hide _known harmless lines" "_Read the logs again" "Open _device page" "Copy for a _bug report" "E_xplain" "Cl_ear pasted lines"; do
    grep -qxF "mnemonic=$m" "$D" || bad "no mnemonic '$m'"
done
ok "mnemonics on the controls"

echo "== Open device page and Copy for a bug report (the owner's line)"
gui dev "$J" SRS_TEST_EXPLAIN_SELECT=2 SRS_TEST_EXPLAIN_PRESS=copy,device
D=$TMP/dump-dev
grep -q 'opened=usb-tree' "$D" && ok "Open device page opens SRS's USB tree item" || bad "device: $(grep opened "$D")"
sect "$D" explanation | grep -q '^USB bus 1, port 2\. Now: Made-up Inc\. Test Keyboard (1d6b:0abc)$' && ok "the port's device now, from the made-up /sys" || bad "usb device text"
sect "$D" copy | head -1 | grep -q '^Log line (seen 3 times; identifiers removed' && sect "$D" copy | grep -q 'Does it matter? Worth a look' && ok "the copy: the line, how often, the explanation" || bad "copy: $(sect "$D" copy | head -3)"

echo "== Copy removes identifiers (made-up line with this PC's host name, a user name)"
: >"$TMP/empty"
gui host "$J2" SRS_TEST_EXPLAIN_KMSG="$TMP/empty" SRS_TEST_EXPLAIN_SELECT=0 SRS_TEST_EXPLAIN_PRESS=copy
D=$TMP/dump-host
sect "$D" explanation | grep -qF -- "$HOST" && ok "on screen the line is as it is (the user's own PC)" || bad "on-screen text changed"
c=$(sect "$D" copy)
if [ -n "$c" ] && ! printf '%s' "$c" | grep -qiF -- "$HOST" && ! printf '%s' "$c" | grep -q testuser; then ok "the copy has no host name and no user name"
else bad "the copy keeps identifiers (counts: host $(printf '%s' "$c" | grep -ciF -- "$HOST") user $(printf '%s' "$c" | grep -c testuser))"; fi

echo "== Explain a line: the owner's boot line pasted"
gui paste "$J" "SRS_TEST_EXPLAIN_PASTE=[    3.141592] usb 1-2: device descriptor read/64, error -71
something nobody knows" SRS_TEST_EXPLAIN_SHOT="$SHOTS/problems-explain-line.png"
D=$TMP/dump-paste
grep -q '^row=Worth a look|1|-|-|pasted|usb 1-2: device descriptor read/64, error -71$' "$D" && grep -q '^row=Unknown|1|-|-|pasted|something nobody knows$' "$D" \
    && ok "both pasted lines at the top, cleaned, one explained, one unknown" || bad "pasted rows: $(grep pasted "$D")"
sect "$D" explanation | grep -q 'EPROTO' && sect "$D" explanation | sed -n 2p | grep -qx 'Explained: Worth a look' && ok "the first pasted line explained (EPROTO)" || bad "pasted explanation"
grep -q 'clear_button=1' "$D" && ok "Clear pasted lines can be pressed" || bad "clear button"

echo "== the page reads nothing until it is shown (the Operating system page open on General Info, under strace)"
if command -v strace >/dev/null; then
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNAL="$J" SRS_TEST_TAB_DUMP="$TMP/dump-other" \
        timeout 120 nice -n 19 strace -f -qq -o "$TMP/strace-other" -e trace=%file "$GUI" --gui-new --gui-open=windows >"$TMP/gui-other.out" 2>&1
    grep -q '^item=windows' "$TMP/dump-other" 2>/dev/null && ok "the window opened on General Info (its tab dump)" || bad "no General Info dump: $(tail -3 "$TMP/gui-other.out")"
    ! grep -qF -- "$K" "$TMP/strace-other" && ! grep -qF -- "$J" "$TMP/strace-other" && ok "  ... the made-up logs were never opened" || bad "  ... the logs were read with the page not shown"
    # the positive control: the same window opened on Problems and errors does open them
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNAL="$J" SRS_TEST_EXPLAIN_GUI_DUMP="$TMP/dump-pc" \
        timeout 120 nice -n 19 strace -f -qq -o "$TMP/strace-pc" -e trace=%file "$GUI" --gui-new --gui-open=problems >"$TMP/gui-pc.out" 2>&1
    grep -qF -- "$K" "$TMP/strace-pc" && grep -qF -- "$J" "$TMP/strace-pc" && ok "  ... positive control: opened on Problems and errors, they are read" || bad "  ... positive control: not read on the page itself"
else ok "skip strace (not installed)"; fi

echo "== Explain an Error... from the menus: Problems and errors opens on its page, the keyboard in the Explain a line box"
# menu TAG MENU WINDOW-ARGS...: the window on General Info (or the classic view), then SRS_TEST_EXPLAIN_MENU builds that
# menu with its own builder and activates its entry (the entry's own handler); the page's dump says what is shown
menu() {
    local tag=$1 m=$2; shift 2
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNAL="$J" SRS_TEST_EXPLAIN_SYS="$S" \
        SRS_TEST_EXPLAIN_GUI_DUMP="$TMP/dump-$tag" ${m:+SRS_TEST_EXPLAIN_MENU=$m} timeout 120 nice -n 19 "$GUI" "$@" >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    wait "$GPID"; GRC=$?; GPID=
    [ "$GRC" = 0 ] || bad "$tag: the window ended with $GRC ($(grep SRS-TEST "$TMP/gui-$tag.out" | tail -2))"
    [ -s "$TMP/dump-$tag" ] || bad "$tag: no dump of the page"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
# where TAG WHAT: the page shown and the keyboard in the box
where() {
    grep -qx 'shown=problems' "$TMP/dump-$1" && grep -qx 'focus=Lines to explain' "$TMP/dump-$1" \
        && ok "$2: the Problems page is shown, the keyboard is in the Explain a line box" || bad "$2: $(grep -E '^(shown|focus)=' "$TMP/dump-$1" | tr '\n' ' ')"
}
menu mhead header --gui-new --gui-open=windows
grep -qxF 'SRS-TEST: explain menu header: label=E_xplain an Error... underline=1 accessible=Explain an Error...' "$TMP/gui-mhead.out" \
    && ok "the window's menu: \"E_xplain an Error...\" (Alt+X), accessible name \"Explain an Error...\"" || bad "header entry: $(grep 'label=' "$TMP/gui-mhead.out")"
grep -qxF 'SRS-TEST: explain menu header: now page=Operating system tab=problems' "$TMP/gui-mhead.out" && ok "  ... it goes from General Info to Operating system > Problems and errors" || bad "  ... $(grep 'now page' "$TMP/gui-mhead.out")"
where mhead "  ... the window's menu"
menu mclassic classic --gui-classic
grep -qxF 'SRS-TEST: explain menu classic: label=Explain an Error (_Kernel and Service Logs)... underline=1 accessible=Explain an Error (Kernel and Service Logs)...' "$TMP/gui-mclassic.out" \
    && ok "the Classic Menu (also the tray's SRS Menu): \"Explain an Error (_Kernel and Service Logs)...\" (Alt+K)" || bad "classic entry: $(grep 'label=' "$TMP/gui-mclassic.out")"
grep -qxF 'SRS-TEST: explain menu classic: now page=Operating system tab=problems' "$TMP/gui-mclassic.out" && ok "  ... from the classic view it opens the main window on the page (the box is only there)" || bad "  ... $(grep 'now page' "$TMP/gui-mclassic.out")"
where mclassic "  ... the Classic Menu"
menu mtray tray --gui-new --gui-open=windows
grep -qxF 'SRS-TEST: explain menu tray: label=Explain an Error... underline=0 accessible=Explain an Error...' "$TMP/gui-mtray.out" \
    && ok "the tray icon's menu: \"Explain an Error...\" (no Alt+letters there, like its other entries)" || bad "tray entry: $(grep 'label=' "$TMP/gui-mtray.out")"
where mtray "  ... the tray icon's menu"
menu mreport header,report --gui-new --gui-open=windows
grep -qxF 'SRS-TEST: explain menu: before: tab problems on report' "$TMP/gui-mreport.out" && ok "with the tab already open on its Report ..." || bad "report first: $(grep 'before' "$TMP/gui-mreport.out")"
where mreport "  ... the entry still shows the Problems page"
menu mopen "" --gui-new --gui-open=explain
where mopen "srs-gui --gui-open=explain (the desktop launcher's Explain an Error action)"

echo "== the Report reads the logs in a worker thread, never on the window's main thread (strace: who opened, who started journalctl)"
# strace -f prefixes every line with the thread id; the main thread's id is the process id (the first line, execve). The
# made-up kmsg file must be opened, and the journalctl stand-in started, by another thread. Report tab (new window) and
# classic panel; SRS_TEST_PROBLEMS_REPORT writes the item's text once the worker's reading is in, then SRS ends.
FJ=$TMP/fake-journalctl
printf '#!/bin/sh\ncat "%s"\n' "$J" >"$FJ"; chmod +x "$FJ"
# offmain TAG: the trace $TMP/strace-TAG and the dump $TMP/report-TAG
offmain() {
    local t=$TMP/strace-$1 main ktids child forker
    [ -s "$t" ] || { bad "$1: strace wrote nothing (the check would prove nothing)"; return; }
    main=$(awk 'NR == 1 { print $1; exit }' "$t")
    ktids=$(grep -F "\"$K\"" "$t" | grep -E 'open(at2?)?\(' | grep -v ENOENT | awk '{ print $1 }' | sort -u | paste -sd' ')
    child=$(grep -F "execve(\"$FJ\"" "$t" | awk '{ print $1; exit }')
    forker=
    [ -n "$child" ] && forker=$(grep -E '(clone3?|v?fork)\(|resumed>' "$t" | grep -E "= $child( |\$)" | awk '{ print $1; exit }')
    if [ -n "$ktids" ] && ! printf ' %s' "$ktids" | grep -qw -- "$main"; then ok "$1: the made-up kmsg was opened by thread(s) $ktids, not the main thread $main"
    else bad "$1: kmsg opened by '$ktids' (main thread $main)"; fi
    if [ -n "$forker" ] && [ "$forker" != "$main" ]; then ok "$1: journalctl (the stand-in) was started by thread $forker, not the main thread"
    else bad "$1: journalctl started by '$forker' (child '$child', main thread $main)"; fi
    [ -s "$TMP/report-$1" ] && grep -qx -- "---report $2" "$TMP/report-$1" || { bad "$1: no dump of the item's $2 (the reading never ended, or the item was not drawn)"; return; }
    sect "$TMP/report-$1" "report $2" | grep -q 'nvme nvme0: I/O tag 87' && sect "$TMP/report-$1" "report $2" | grep -q 'example-backup.service' \
        && ok "$1: the report holds the made-up kernel and service lines (positive control: the worker's reading is shown)" || bad "$1: report text: $(head -c 300 "$TMP/report-$1")"
    sect "$TMP/report-$1" "report $2" | grep -q 'Reading the kernel log' && bad "$1: the placeholder is still shown" || ok "$1: the placeholder was replaced by the report"
}
if command -v strace >/dev/null; then
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNALCTL="$FJ" SRS_TEST_PROBLEMS_REPORT="$TMP/report-tab" \
        timeout 120 nice -n 19 strace -f -qq -o "$TMP/strace-tab" -e trace=%file,%process "$GUI" --gui-new --gui-open=problems >"$TMP/gui-rtab.out" 2>&1
    srs_glib_check "$TMP/gui-rtab.out" "report tab" || fail=1
    offmain tab tab
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNALCTL="$FJ" SRS_TEST_PROBLEMS_REPORT="$TMP/report-panel" \
        timeout 120 nice -n 19 strace -f -qq -o "$TMP/strace-panel" -e trace=%file,%process "$GUI" --gui-classic --gui-open=problems >"$TMP/gui-rpanel.out" 2>&1
    srs_glib_check "$TMP/gui-rpanel.out" "classic panel" || fail=1
    offmain panel panel
else ok "skip strace (not installed)"; fi

echo "== Copy pressed while the Report is still reading: the finished report is copied, not \"Reading ...\""
# a stand-in journalctl that takes 2 s; SRS_TEST_PROBLEMS_COPY presses the real Copy button 0.3 s into the reading
FJS=$TMP/slow-journalctl
printf '#!/bin/sh\nsleep 2\ncat "%s"\n' "$J" >"$FJS"; chmod +x "$FJS"
for w in tab panel; do
    [ $w = tab ] && wa=--gui-new || wa=--gui-classic
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_EXPLAIN_KMSG="$K" SRS_TEST_EXPLAIN_JOURNALCTL="$FJS" SRS_TEST_PROBLEMS_REPORT="$TMP/copy-$w" \
        SRS_TEST_PROBLEMS_COPY=1 timeout 120 nice -n 19 "$GUI" $wa --gui-open=problems >"$TMP/gui-copy-$w.out" 2>&1
    srs_glib_check "$TMP/gui-copy-$w.out" "copy $w" || fail=1
    grep -qx "SRS-TEST: problems copy pressed ($w, button found) while reading=1" "$TMP/gui-copy-$w.out" && ok "$w: Copy pressed while the reading ran" || bad "$w: $(grep 'copy pressed' "$TMP/gui-copy-$w.out")"
    c=$(sect "$TMP/copy-$w" copy)
    if printf '%s' "$c" | grep -q 'nvme nvme0: I/O tag 87' && printf '%s' "$c" | grep -q 'example-backup.service' && ! printf '%s' "$c" | grep -q 'Reading the kernel log'; then
        ok "$w: the clipboard holds the finished report (the made-up lines), not the placeholder"
    else bad "$w: clipboard: $(printf '%s' "$c" | head -c 300)"; fi
done

echo "== screenshots (made-up data), OCR"
for f in problems-page problems-explain-line; do [ -s "$SHOTS/$f.png" ] && ok "$f.png drawn" || bad "$f.png missing"; done
if command -v tesseract >/dev/null; then
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$HOST" && basename "$f"; done)
    [ -z "$leak" ] && ok "OCR: no host name in the screenshots" || bad "host name in: $leak"
    tesseract "$SHOTS/problems-page.png" - 2>/dev/null | grep -q 'Problems and errors' && ok "OCR reads the page's own words (positive control)" || bad "OCR positive control"
else ok "skip OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi

[ $fail = 0 ] && echo "explain-gui-test: all ok" || echo "explain-gui-test: FAILED"
exit $fail
