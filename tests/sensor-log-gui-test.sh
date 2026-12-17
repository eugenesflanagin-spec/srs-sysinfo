#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's (tray, notifications)
# tests/sensor-log-gui-test.sh - 4.2.1: the Sensors tab's "Log to file..." button (sensor_log_gui.c), under Xvfb on a made-up
# /sys (SRS_TESTING=1 + SRS_TEST_SYSFS_ROOT). SRS_OPEN=sensors opens the Sensors tab; SRS_TEST_SENSOR_LOG=FILE starts a log
# as the file chooser would (the dialog itself is GTK's):
#   gui_duration  a 2 s log every 0.5 s ends by itself: the CSV (header, rows), the summary, the status line says so
#   gui_close     a log with no end, then SIGTERM (the window closing): the summary is written ("stopped"), the rows kept
#
#   tests/sensor-log-gui-test.sh SRS-GUI
#
# SAFETY: read only (a made-up sensor tree); a throw-away HOME, XDG folders and runtime folder.
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
GUI=${1:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
TMP=$(mktemp -d); chmod 700 "$TMP"
cleanup() { [ -n "${G:-}" ] && kill "$G" 2>/dev/null; [ -n "${XPID:-}" ] && kill "$XPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export SRS_TESTING=1 LC_ALL=C.UTF-8 TZ=UTC SRS_TEST_SYSFS_ROOT=$TMP/root
mkdir -p "$XDG_CONFIG_HOME/srs" "$HOME/.cache/srs"
printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\nLayout=side\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
HW=$TMP/root/sys/class/hwmon
mkdir -p "$HW/hwmon0" "$HW/hwmon1"
echo k10temp >"$HW/hwmon0/name"; echo Tctl >"$HW/hwmon0/temp1_label"; echo 51000 >"$HW/hwmon0/temp1_input"
echo nct6799 >"$HW/hwmon1/name"; echo 1200 >"$HW/hwmon1/fan1_input"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
XPID=
for try in 1 2 3; do
    d=:$((70 + RANDOM % 20))
    Xvfb "$d" -screen 0 1400x1000x24 -nolisten tcp >/dev/null 2>&1 & XPID=$!
    sleep 1
    kill -0 "$XPID" 2>/dev/null && break
    XPID=
done
[ -n "$XPID" ] || { echo "  FAIL  Xvfb did not start (display in use?) - re-run"; exit 1; }
# open NAME [VAR=VALUE...]: the window with the Sensors tab and a test log to $TMP/NAME.csv (every 0.5 s)
open() {
    local name=$1; shift
    env -u WAYLAND_DISPLAY GDK_BACKEND=x11 DISPLAY=$d SRS_OPEN=sensors SRS_TEST_SENSOR_LOG="$TMP/$name.csv" "$@" "$GUI" >"$TMP/log.$name" 2>&1 & G=$!
}

echo "== gui_duration: a 2 s log ends by itself"
open dur SRS_TEST_SENSOR_LOG_SECONDS=2
for i in $(seq 1 60); do grep -q 'SRS-TEST: sensor log: ' "$TMP/log.dur" && break; sleep 0.5; done
kill $G 2>/dev/null; wait $G 2>/dev/null; G=
grep -q 'SRS-TEST: sensor log started: dur.csv' "$TMP/log.dur" && ok "the Sensors tab started the log" || bad "not started: $(grep -i 'SRS-TEST\|error\|critical' "$TMP/log.dur" | head -5)"
L=$(grep 'SRS-TEST: sensor log: ' "$TMP/log.dur" | tail -1)
grep -qE 'Sensor log ended \(the duration was reached\): [0-9]+ rows over 0:0[12] in dur.csv; minimum, average and maximum in dur.csv.summary.txt\.' <<<"$L" \
    && ok "status line: ${L#*sensor log: }" || bad "status line: $L"
H=$(head -1 "$TMP/dur.csv" 2>/dev/null | tr -d '\r')
[[ $H == "time,elapsed [s],run,"* ]] && [[ $H == *",k10temp Tctl [C]"* ]] && [[ $H == *",nct6799 fan1 [RPM]"* ]] && [ "$(tr ',' '\n' <<<"$H" | wc -l)" = 5 ] && ok "CSV header: $H" || bad "header: $(head -1 "$TMP/dur.csv" 2>&1)"
n=$(($(wc -l <"$TMP/dur.csv") - 1))
[ $n -ge 4 ] && [ $n -le 6 ] && ok "$n rows in 2 s" || bad "$n rows"
grep -q 'Ended by: *the duration was reached' "$TMP/dur.csv.summary.txt" 2>/dev/null && ok "summary written" || bad "no summary"
! grep -qE '(Gtk|GLib|GLib-GObject|Gdk)-(CRITICAL|WARNING)' "$TMP/log.dur" && ok "no GTK / GLib criticals or warnings" || bad "GTK: $(grep -E '(Gtk|GLib|GLib-GObject|Gdk)-(CRITICAL|WARNING)' "$TMP/log.dur" | head -3)"

echo "== gui_close: SIGTERM while it logs"
open close
for i in $(seq 1 60); do [ "$(cat "$TMP/close.csv" 2>/dev/null | wc -l)" -ge 5 ] && break; sleep 0.25; done
kill -TERM $G; wait $G 2>/dev/null; G=
[ -s "$TMP/close.csv" ] && [ "$(wc -l <"$TMP/close.csv")" -ge 4 ] && ok "rows kept ($(($(wc -l <"$TMP/close.csv") - 1)))" || bad "rows: $(wc -l <"$TMP/close.csv" 2>&1)"
grep -q 'Ended by: *stopped' "$TMP/close.csv.summary.txt" 2>/dev/null && ok "summary written when the window was closed" || bad "no summary after SIGTERM: $(tail -3 "$TMP/log.close")"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "sensor-log-gui-test: all ok" || echo "sensor-log-gui-test: FAILED"
exit $fail
