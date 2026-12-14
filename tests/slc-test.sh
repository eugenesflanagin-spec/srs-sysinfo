#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/slc-test.sh - builds and runs tests/slc_unit.c (SRS 4.2 A): the SLC cache test's pure logic slc.c: the safety plan,
# the knee / drop detector, the HMPRE and HMB-log parsers, the DRAM line and the btrfs member scan, all on made-up numbers.
#
#   tests/slc-test.sh [SYSREPORT-SEARCH]     (the argument is accepted and ignored)
#   SANITIZE=1 tests/slc-test.sh             (adds AddressSanitizer + UBSan)
#
# SAFETY: nothing is written to a drive; a throw-away HOME; the btrfs member scan reads a made-up tree in a temp dir.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
TMP=$(mktemp -d)
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
export SRS_TESTING=1
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
cd "$(dirname "$0")/.." || exit 2
SAN=
if [ "${SANITIZE:-0}" = 1 ] || [ -n "${ASAN_OPTIONS:-}" ] || [[ "${1:-}" == */asan/* ]]; then SAN="-fsanitize=address,undefined -fno-sanitize-recover=undefined"; fi
echo "== build"
# shellcheck disable=SC2086
if gcc -std=c11 -Wall -Wextra -Werror -O1 -D_DEFAULT_SOURCE -I. $SAN -o "$TMP/slc_unit" tests/slc_unit.c slc.c -lm 2>"$TMP/cc.err"; then
    ok "slc.c and the unit test build without warnings"
else
    bad "build failed: $(head -5 "$TMP/cc.err")"
    echo "slc-test: FAILED"
    exit 1
fi
echo "== unit test"
if ASAN_OPTIONS=detect_leaks=0 "$TMP/slc_unit" >"$TMP/out" 2>&1; then ok "$(tail -1 "$TMP/out")"; else bad "unit test: $(head -3 "$TMP/out")"; fi
[ $fail = 0 ] && echo "slc-test: all ok" || echo "slc-test: FAILED"
exit $fail
