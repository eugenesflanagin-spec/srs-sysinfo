#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/save-report-gui-test.sh - 4.3.2: the window's Save Report under Xvfb. A report that can be written is written and
# nothing is said; a folder that does not exist and a full disk (/dev/full) each give an error box that names the file and
# the reason (until 4.3.2 the window said nothing). No GLib / GTK warnings.
#
#   tests/save-report-gui-test.sh SRS-GUI
#
# SAFETY: Xvfb on its own display, a PRIVATE D-Bus bus, a private runtime folder, throw-away HOME and XDG folders, no
# portal, no Wayland. The report is written into the throw-away folder, compared there, never printed. Read only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srssr.XXXXXX") || exit 2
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

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR" "$TMP/bin"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"
printf '[SRSDEF]\nTheme=Light\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
for p in xdg-open gio kde-open kde-open5 gnome-open firefox chromium google-chrome; do
    printf '#!/bin/sh\necho "$0 $*" >>"%s/started"\n' "$TMP" >"$TMP/bin/$p"; chmod +x "$TMP/bin/$p"
done
export PATH=$TMP/bin:$PATH BROWSER=$TMP/bin/firefox
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1000x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; exit 1; }
d=:$dn
ok "Xvfb on its own display ($d)"

run() {   # run TAG FILE
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_SAVE_REPORT="$2" \
        timeout 200 nice -n 19 "$GUI" --gui-new --gui-open=windows >"$TMP/gui-$1.out" 2>&1 & GPID=$!
    wait "$GPID"; GRC=$?; GPID=
    [ "$GRC" = 0 ] && grep -qx 'SRS-TEST: save report: done' "$TMP/gui-$1.out" || bad "$1: the window ended with $GRC"
    srs_glib_check "$TMP/gui-$1.out" "$1" || fail=1
}

echo "== a report that can be written"
run good "$TMP/report.txt"
[ -s "$TMP/report.txt" ] && head -1 "$TMP/report.txt" | grep -q 'identifiers redacted' && ok "saved, and redacted" || bad "no report"
grep -q 'save failed' "$TMP/gui-good.out" && bad "an error box for a good save" || ok "no error box"

echo "== a report that cannot be written"
run nodir "$TMP/no-such-folder/report.txt"
grep -q '^SRS-TEST: save failed: The report was not saved | .*/no-such-folder/report.txt .*No such file or directory' "$TMP/gui-nodir.out" && ok "a missing folder: the box names the file and the reason" || bad "missing folder: $(grep -c 'save failed' "$TMP/gui-nodir.out") boxes"
if [ -c /dev/full ]; then
    run full /dev/full
    grep -q '^SRS-TEST: save failed: The report was not saved | /dev/full .*No space left on device.*not complete' "$TMP/gui-full.out" && ok "a full disk: the box says so, and that the file is not complete" || bad "full disk: $(grep -c 'save failed' "$TMP/gui-full.out") boxes"
fi
echo "== DNS Names: the tab's Copy hides the names too"
env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_TAB_DUMP="$TMP/dump.txt" SRS_TEST_TAB_COPY="$TMP/copy.txt" \
    timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=dns-names >"$TMP/gui-copy.out" 2>&1 & GPID=$!
wait "$GPID"; GPID=
H=$(cat /proc/sys/kernel/hostname); H=${H%%.*}; FULLN=$(getent passwd "$(id -u)" | cut -d: -f5 | cut -d, -f1)
grep -q '^NetBIOS Name' "$TMP/copy.txt" 2>/dev/null && ok "the page was copied" || bad "no DNS Names text on the clipboard"
[ "$(grep -ciF -- "$H" "$TMP/copy.txt")" = 0 ] && ok "the PC's name is in no line" || bad "the PC's name is in $(grep -ciF -- "$H" "$TMP/copy.txt") lines"
[ ${#FULLN} -lt 3 ] || { [ "$(grep -ciF -- "$FULLN" "$TMP/copy.txt")" = 0 ] && ok "the full name is hidden" || bad "the full name is there"; }
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
