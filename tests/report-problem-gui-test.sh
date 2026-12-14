#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/report-problem-gui-test.sh - "Report a Problem..." (4.2 C) under Xvfb: the main window's Menu entry, the About
# tab's button and the classic About panel's button each open the same dialog (its hints, the version line, its buttons
# and their Alt+letters); Copy version puts --version's first line on the clipboard and keeps the dialog open; Open the
# report form opens exactly the issue-form chooser address (nothing added to it); Cancel opens nothing. No GLib / GTK
# warnings.
#
#   tests/report-problem-gui-test.sh SRS-GUI SYSREPORT-SEARCH
#
# SAFETY: Xvfb on its own display, a PRIVATE D-Bus bus, a private runtime folder, throw-away HOME and XDG folders, no
# portal, no Wayland. NEVER a real browser: SRS_TESTING=1 with SRS_TEST_URI_LOG makes SRS write the address into a file
# instead of opening it, and xdg-open / gio / browsers on PATH are stand-ins that only record that they were started (a
# test fails if one is). SRS_TESTING=1 without SRS_TEST_URI_LOG: SRS refuses to open anything (checked too). Read only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}
CLI=${2:-}
[ -x "$GUI" ] && [ -x "$CLI" ] || { echo "usage: $0 SRS-GUI SYSREPORT-SEARCH"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsrp.XXXXXX") || exit 2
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
URL=https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose
VLINE=$("$CLI" --version | head -1)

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

# run TAG ENTRY ANSWERS URILOG WINDOW-ARGS...: SRS_TEST_REPORT_ENTRY presses that entry (its own handler), the dialog
# answers itself (SRS_TEST_REPORT_ANSWER) and SRS ends; standard error in $TMP/gui-TAG.out
run() {
    local tag=$1 entry=$2 ans=$3 log=$4; shift 4
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_REPORT_ENTRY="$entry" SRS_TEST_REPORT_ANSWER="$ans" \
        ${log:+SRS_TEST_URI_LOG=$log} timeout 120 nice -n 19 "$GUI" "$@" >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    wait "$GPID"; GRC=$?; GPID=
    [ "$GRC" = 0 ] || bad "$tag: the window ended with $GRC ($(grep SRS-TEST "$TMP/gui-$tag.out" | tail -2))"
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1
}
has() { grep -qxF -- "$2" "$TMP/gui-$1.out"; }

echo "== Menu -> Report a Problem...: the dialog, Copy version, Open the report form"
run menu header copy,open "$TMP/uri-menu" --gui-new --gui-open=windows
O=menu
has $O 'SRS-TEST: report entry header: label=Report a _Problem... underline=1 accessible=Report a Problem...' \
    && ok "the window's Menu: \"Report a _Problem...\" (Alt+P), accessible name \"Report a Problem...\"" || bad "menu entry: $(grep 'entry header' "$TMP/gui-$O.out")"
grep -q '^SRS-TEST: report entry header: after=User _Guide before=A_bout SRS$' "$TMP/gui-$O.out" && ok "  ... between User Guide and About SRS" || bad "  ... place: $(grep 'after=' "$TMP/gui-$O.out")"
has $O 'SRS-TEST: report dialog: title=Report a Problem - SRS' && ok "the dialog's title" || bad "title: $(grep 'title=' "$TMP/gui-$O.out")"
has $O 'SRS-TEST: report dialog: text=Report a problem on GitHub' && ok "its heading" || bad "heading"
grep -q '^SRS-TEST: report dialog: text=.*opens the page on GitHub where you choose a form.*SRS sends nothing itself' "$TMP/gui-$O.out" \
    && ok "it says what opens and that SRS sends nothing" || bad "what opens / sends nothing"
has $O 'SRS-TEST: report dialog: text=The form asks for your SRS version and, if you can, a saved report: Menu -> Save Report..., with Menu -> Options -> Redact on (the default), hides serial numbers, MAC addresses and your PC'"'"'s name. IP addresses, Wi-Fi names and folder paths (which can hold your user name) are not hidden: check the file before you post it.' \
    && ok "hint: the version and a saved report with Redact (the design's words)" || bad "hint: $(grep 'The form asks' "$TMP/gui-$O.out")"
has $O "SRS-TEST: report dialog: text=Your SRS version: $VLINE" && ok "the version line: --version's first line" || bad "version line: $(grep 'Your SRS version' "$TMP/gui-$O.out")"
grep -q '^SRS-TEST: report dialog: buttons=Copy _version|_Cancel|_Open the report form default=_Open the report form$' "$TMP/gui-$O.out" \
    && ok "buttons: Copy _version, _Cancel, _Open the report form (the default)" || bad "buttons: $(grep 'buttons=' "$TMP/gui-$O.out")"
has $O "SRS-TEST: report dialog: answer copy -> clipboard=$VLINE" && ok "Copy version: the version line is on the clipboard" || bad "copy: $(grep 'answer copy' "$TMP/gui-$O.out")"
has $O 'SRS-TEST: report dialog: text=Copied: the version line is on the clipboard.' && ok "  ... the dialog stays open and says it was copied" || bad "  ... no 'Copied' line after Copy"
[ -f "$TMP/uri-menu" ] && [ "$(cat "$TMP/uri-menu")" = "$URL" ] && ok "Open the report form: exactly the issue-form chooser address, once" || bad "opened: $(cat "$TMP/uri-menu" 2>/dev/null | head -3)"
has $O 'SRS-TEST: report entry header: done' && ok "  ... and the dialog closed" || bad "  ... not done"

echo "== Cancel opens nothing"
run cancel header cancel "$TMP/uri-cancel" --gui-new --gui-open=windows
[ -e "$TMP/uri-cancel" ] && bad "Cancel opened: $(cat "$TMP/uri-cancel")" || ok "Cancel: nothing opened"
has cancel 'SRS-TEST: report entry header: done' && ok "  ... the dialog closed" || bad "  ... not done"

echo "== the About tab's button (main window)"
run tab about-tab open "$TMP/uri-tab" --gui-new --gui-open=about
grep -qx 'SRS-TEST: report entry about-tab: label=Report a Problem\.\.\.' "$TMP/gui-tab.out" && ok "the About tab: a \"Report a Problem...\" button (no Alt+letter: every letter is taken on the tab bar)" || bad "about tab: $(grep 'entry about-tab' "$TMP/gui-tab.out" | head -2)"
[ "$(cat "$TMP/uri-tab" 2>/dev/null)" = "$URL" ] && ok "  ... opens the same address" || bad "  ... opened: $(cat "$TMP/uri-tab" 2>/dev/null)"

echo "== the classic About panel's button"
run panel about-panel open "$TMP/uri-panel" --gui-classic --gui-open=about
grep -qx 'SRS-TEST: report entry about-panel: label=Report a _Problem\.\.\.' "$TMP/gui-panel.out" && ok "the classic About panel: a \"Report a _Problem...\" button" || bad "about panel: $(grep 'entry about-panel' "$TMP/gui-panel.out" | head -2)"
[ "$(cat "$TMP/uri-panel" 2>/dev/null)" = "$URL" ] && ok "  ... opens the same address" || bad "  ... opened: $(cat "$TMP/uri-panel" 2>/dev/null)"

echo "== SRS_TESTING=1 without SRS_TEST_URI_LOG: SRS refuses to open anything"
run refuse header open "" --gui-new --gui-open=windows
grep -q '^SRS-TEST: not opening https://github.com/eugenesflanagin-spec/srs-sysinfo/issues/new/choose (SRS_TESTING=1 without SRS_TEST_URI_LOG)$' "$TMP/gui-refuse.out" \
    && ok "refused, and said so" || bad "refuse: $(grep -i 'opening' "$TMP/gui-refuse.out" | head -2)"

echo "== without SRS_TESTING=1 the test hooks do nothing (the window just runs; ended after 8 s)"
env -u WAYLAND_DISPLAY -u GTK_THEME -u SRS_TESTING GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_REPORT_ENTRY=header SRS_TEST_REPORT_ANSWER=open SRS_TEST_URI_LOG="$TMP/uri-nohook" \
    timeout 8 nice -n 19 "$GUI" --gui-new --gui-open=windows >"$TMP/gui-nohook.out" 2>&1 & GPID=$!
wait "$GPID"; GRC=$?; GPID=
[ "$GRC" = 124 ] && ok "the window ran until stopped (no hook ended it)" || bad "the window ended with $GRC"
grep -q 'SRS-TEST: report' "$TMP/gui-nohook.out" && bad "a report hook ran: $(grep -m1 'SRS-TEST: report' "$TMP/gui-nohook.out")" || ok "no report hook ran"
[ -e "$TMP/uri-nohook" ] && bad "an address was written: $(cat "$TMP/uri-nohook")" || ok "no address written"

[ -e "$TMP/started" ] && bad "a browser / xdg-open stand-in was started: $(cat "$TMP/started")" || ok "no browser or xdg-open was ever started"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
