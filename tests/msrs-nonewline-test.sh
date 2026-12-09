#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/msrs-nonewline-test.sh - review N-1 (SRS 4.0 chain C): msrs_allowed_rows() wrote one byte past its buffer when srs-root's
# cached msrs.txt had no newline after its last row and no row was dropped (a cut-off file). Made-up cache in a throw-away HOME,
# read by the three pages that filter it. Run by make test-reports and, with the ASan build, by make test-asan (where the old
# code aborts with "heap-buffer-overflow").
#
#   tests/msrs-nonewline-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; no MSR is read (the cache is made up). SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d); chmod 700 "$TMP"; trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 ASAN_OPTIONS=${ASAN_OPTIONS:-verify_asan_link_order=0:abort_on_error=0:detect_leaks=0}
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
R=$HOME/.cache/srs/root; mkdir -p "$R"; date >"$R/collected.txt"
echo "== msrs.txt with no newline after the last row (header + one allowed row, nothing dropped)"
for item in '[msrs]' '[msr-view]' '[msr-setup]'; do
    printf 'MSR Name CPU-0\n0xC0010015 HWCR 0000000009000011' >"$R/msrs.txt"
    timeout 60 "$BIN" "-save=$item=STDOUT" --no-redact >"$TMP/out" 2>"$TMP/err"; rc=$?
    if grep -qE 'Sanitizer|runtime error' "$TMP/err" || [ $rc -ge 128 ]; then bad "$item: crashed / sanitizer report (exit $rc): $(grep -m1 -i 'error' "$TMP/err")"
    else ok "$item: no crash, no sanitizer report (exit $rc)"; fi
    [ "$item" = '[msrs]' ] && { grep -qE '^0xC0010015 +HWCR +0000000009000011' "$TMP/out" && ok "[msrs]: the last row (no newline after it) is shown" || bad "[msrs]: the last row was lost"; }
done
exit $fail
