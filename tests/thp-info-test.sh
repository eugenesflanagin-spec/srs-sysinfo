#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/thp-info-test.sh - builds and runs tests/thp_info_unit.c (SRS 4.2 A): the shared huge-page reader thp_info.c:
# the parsers, the "few huge pages" sentences, the stall hint and the SRS_TEST_THP_DIR hook, all on made-up text.
#
#   tests/thp-info-test.sh [SYSREPORT-SEARCH]     (the argument is accepted and ignored)
#   SANITIZE=1 tests/thp-info-test.sh             (adds AddressSanitizer + UBSan)
#
# SAFETY: read only; a throw-away HOME; the hook folder is a temp dir of made-up files; nothing is written outside it.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
TMP=$(mktemp -d)
chmod 700 "$TMP"
trap 'rm -rf "$TMP"' EXIT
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
if gcc -std=c11 -Wall -Wextra -Werror -O1 -D_DEFAULT_SOURCE -I. $SAN -o "$TMP/thp_unit" tests/thp_info_unit.c thp_info.c -lm 2>"$TMP/cc.err"; then
    ok "thp_info.c and the unit test build without warnings"
else
    bad "build failed: $(head -5 "$TMP/cc.err")"
    echo "thp-info-test: FAILED"
    exit 1
fi
echo "== unit test"
if ASAN_OPTIONS=detect_leaks=0 "$TMP/thp_unit" >"$TMP/out" 2>&1; then ok "$(tail -1 "$TMP/out")"; else bad "unit test: $(head -3 "$TMP/out")"; fi
[ $fail = 0 ] && echo "thp-info-test: all ok" || echo "thp-info-test: FAILED"
exit $fail
