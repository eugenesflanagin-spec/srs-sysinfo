#!/usr/bin/env bash
# tests/bench-colour-gui-test.sh - SRS 4.3 part A, Task 33b: a benchmark page shows the result of the run that just ended
# in its colours (the teal "Compared with earlier runs" title, green / red / grey vs last cells, orange notes), not in
# black. srs-gui opens Cache & Memory (SRS_OPEN=cachemem); the SRS_TEST_BENCH_AUTO hook sets the smallest settings (0.2 s a
# test, 1 thread), presses Run and answers the question Yes; with SRS_TESTING=1, SRS_TEST_BENCH_VIEW_DUMP gets the result
# view's text with each run of text after its colour ("{teal,b,m}Compared with earlier runs"). Two runs on one scratch
# home: the second has a vs last value. Run by tests/bootcheck-gui-test.sh (make test-bootcheck), or by hand:
#
#   tests/bench-colour-gui-test.sh SRS-GUI      (an absolute or relative path)
#
# SAFETY: xvfb-run (its own X server), WAYLAND_DISPLAY unset, a PRIVATE session bus (tests/private-bus.sh) and runtime
# folder (tests/private-runtime.sh: the real /run/user/UID/srs is checked untouched); a scratch HOME and all four XDG
# folders; SRS_TESTING=1, a quiet made-up /proc for the busy figures (tests/busy_fixtures/quiet) and the made-up two-CCD
# tree (tests/x3d_fixtures/2ccd-9950x3d, whole CPU chosen); SRS's GPU service socket points at nothing. The load: two
# Cache & Memory runs at the smallest settings (one thread, 0.2 s a test) under nice 19.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
. "$(dirname "$0")/private-bus.sh"
GUI=${1:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI"; exit 2; }
command -v xvfb-run >/dev/null || { echo "  skip  no xvfb-run"; exit 0; }
GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
SRC=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srs-bench-colour.XXXXXX") || exit 2
chmod 700 "$TMP"
cleanup() { for p in $(jobs -p); do kill "$p" 2>/dev/null; done; wait 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$SRC/tests/private-runtime.sh" "$TMP"
nok=0 nbad=0
ok()  { printf '  ok    %s\n' "$*"; nok=$((nok + 1)); }
bad() { printf '  FAIL  %s\n' "$*"; nbad=$((nbad + 1)); }

export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY DISPLAY APPIMAGE APPDIR SRS_TEST_BENCH_STOP_ROWS SRS_TEST_FIXED_COLS
export SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
export SRS_TEST_SYSFS_ROOT=$SRC/tests/x3d_fixtures/2ccd-9950x3d SRS_TEST_BUSY_PROC=$SRC/tests/busy_fixtures/quiet
H=$TMP/home
mkdir -p "$H/.config/srs" "$H/.cache/srs" "$H/.local/share" "$H/.local/state"
export HOME=$H XDG_CONFIG_HOME=$H/.config XDG_CACHE_HOME=$H/.cache XDG_DATA_HOME=$H/.local/share XDG_STATE_HOME=$H/.local/state
printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
TXT=$XDG_CACHE_HOME/srs/bench-cachemem.txt

# run N: one Cache & Memory run; srs-gui is ended once its log says the run ended (or did not start)
run() {
    LOG=$TMP/run$1.log DUMP=$TMP/run$1.view; rm -f "$LOG" "$DUMP"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 SRS_TEST_TERMS_ANSWER=agree SRS_TEST_BENCH_AUTO=cachemem,0.2,1,0 \
        SRS_OPEN=cachemem SRS_TEST_BENCH_VIEW_DUMP="$DUMP" \
        timeout 150 xvfb-run -a -s "-screen 0 1600x1000x24 -nolisten tcp" bash -c '
            nice -n 19 "$0" >"$1" 2>&1 & g=$!
            for i in $(seq 1 240); do grep -qE "SRS-TEST: bench .*(done|not started)" "$1" && break; kill -0 $g 2>/dev/null || break; sleep 0.5; done
            kill $g 2>/dev/null; wait $g 2>/dev/null; exit 0' "$GUI" "$LOG"
    [ -s "$LOG" ] || { bad "run $1: no log"; : >"$LOG"; }
    grep -qF 'SRS-TEST: bench cachemem done stopped=0 rc=0 run=1 status=Finished' "$LOG" && ok "run $1: Cache & Memory finished" \
        || bad "run $1: $(grep SRS-TEST "$LOG" | tail -3)"
    grep -qxF 'SRS-TEST: bench cachemem colours=1' "$LOG" && ok "  ... shown in colour (its recording matches bench-cachemem.txt)" \
        || bad "  ... not in colour: $(grep 'colours=' "$LOG" || echo 'no colours line')"
    [ -s "$DUMP" ] && ok "  ... the result view was written (SRS_TEST_BENCH_VIEW_DUMP)" || bad "  ... no view dump"
    srs_glib_check "$LOG" "run $1" && nok=$((nok + 1)) || nbad=$((nbad + 1))
}
# the view's text without the colour marks, and both texts with every space, tab and line end left out
plain() { sed 's/{[a-z]*\(,b\)\?\(,m\)\?}//g' "$DUMP"; }
bare() { tr -d ' \t\n\r'; }
# the "vs last" cells (the third tab-separated cell) of the rows under the table's heading, up to the first line without a tab
vscells() { awk -F'\t' '/\{label,m\}vs last/ { t = 1; next } t && NF < 3 { exit } t { print $3 }' "$DUMP"; }

echo "== run 1 (no earlier run: vs last is a grey '-')"
run 1
grep -qF '{teal,b,m}Compared with earlier runs' "$DUMP" && ok "  ... 'Compared with earlier runs' in teal, bold" \
    || bad "  ... title: $(grep -F 'Compared with earlier runs' "$DUMP" || echo 'not in the view')"
grep -qF '{gray,m}Nothing to compare with yet' "$DUMP" && ok "  ... 'Nothing to compare with yet' in grey" \
    || bad "  ... first run note: $(grep -F 'Nothing to compare' "$DUMP" || echo 'not in the view')"
[ "$(plain | bare)" = "$(bare <"$TXT")" ] && ok "  ... the view's text is bench-cachemem.txt's (spaces aside)" || bad "  ... the view's text differs from the file"
! grep -qF $'\u2026' "$DUMP" && ok "  ... no cell cut with '...'" || bad "  ... a cell was cut: $(grep -F $'\u2026' "$DUMP" | head -2)"

echo "== run 2 (vs last now has a value)"
run 2
grep -qF '{teal,b,m}Compared with earlier runs' "$DUMP" && ok "  ... 'Compared with earlier runs' in teal, bold" \
    || bad "  ... title: $(grep -F 'Compared with earlier runs' "$DUMP" || echo 'not in the view')"
cell=$(vscells | grep -m1 -E '^\{(green|red|gray),m\}[+-]?[0-9]')
[ -n "$cell" ] && ok "  ... a vs last cell with a value keeps its colour: $cell" \
    || bad "  ... no green / red / grey vs last cell with a value: $(vscells | head -3 | tr '\n' '|')"
n=$(grep -cE $'\t\\{(green|red|gray),m\\}[+-][0-9]' "$DUMP")
[ "$n" -ge 1 ] && ok "  ... $n coloured vs last / vs best cells with a value" || bad "  ... no coloured compared cell"
cols=$(grep -oE '\{[a-z]+' "$DUMP" | tr -d '{' | sort -u | tr '\n' ' ')
[ "$(printf '%s' "$cols" | wc -w)" -ge 4 ] && ok "  ... not all black: colours $cols" || bad "  ... too few colours: $cols"
[ "$(plain | bare)" = "$(bare <"$TXT")" ] && ok "  ... the view's text is bench-cachemem.txt's (spaces aside)" || bad "  ... the view's text differs from the file"
! grep -qF $'\u2026' "$DUMP" && ok "  ... no cell cut with '...'" || bad "  ... a cell was cut: $(grep -F $'\u2026' "$DUMP" | head -2)"

srs_rt_check && nok=$((nok + 1)) || bad "the real runtime folder changed"
echo "bench-colour-gui-test: $nok ok, $nbad FAIL"
[ $nbad = 0 ]
