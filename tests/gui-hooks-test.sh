#!/usr/bin/env bash
# tests/gui-hooks-test.sh - RTM review L60 / L43: the gate of the SRS Burner pages' test scripts, without a window
# (tests/gui_hooks_unit.c), then the same run under strace: it opens nothing under /sys/class/drm or /sys/bus/pci (no
# card file - some reads wake a sleeping card) and connects to no socket.
#
#   tests/gui-hooks-test.sh GUI-HOOKS-UNIT
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
U=${1:-}
[ -x "$U" ] || { echo "usage: $0 GUI-HOOKS-UNIT"; exit 2; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsgh.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT
fail=0
"$U" "$TMP" || fail=1
if command -v strace >/dev/null; then
    ASAN_OPTIONS=${ASAN_OPTIONS:-}:detect_leaks=0 strace -f -qq -e trace=open,openat,connect -o "$TMP/strace.out" "$U" "$TMP" >/dev/null   # (LeakSanitizer does not work under ptrace)
    if grep -E '"/sys/(class/drm|bus/pci)' "$TMP/strace.out"; then echo "  FAIL  the gate opened a card file"; fail=1
    else echo "  ok    under strace: nothing under /sys/class/drm or /sys/bus/pci was opened"; fi
    if grep -q 'connect(' "$TMP/strace.out"; then echo "  FAIL  the gate connected to a socket: $(grep -m1 'connect(' "$TMP/strace.out")"; fail=1
    else echo "  ok    under strace: no socket was connected to"; fi
else echo "  skip  the strace check (no strace)"; fi
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
