#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/redact-oom-test.sh - redaction that runs out of memory FAILS CLOSED everywhere (SRS 4.0 chain C polish wave, owner rule:
# text that could not be checked is never written, copied or shown as it is): the saved report's lines, its header's host name,
# and the command line's "explain" page. The out-of-memory is injected (SRS_TESTING=1 + SRS_TEST_REDACT_OOM=1).
#
#   tests/redact-oom-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; made-up msrs.txt in a throw-away HOME; a private runtime folder; no MSR, no hardware.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d); chmod 700 "$TMP"; trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
HOST=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)
R=$HOME/.cache/srs/root; mkdir -p "$R"
printf 'MSR Name CPU-0\n0xC0010015 HWCR 0000000009000011\n' >"$R/msrs.txt"; date >"$R/collected.txt"
MSG='[hidden: out of memory while hiding identifiers]'

echo "== saved report, redaction on, out of memory: nothing as it was, the notice instead"
SRS_TEST_REDACT_OOM=1 timeout 60 "$BIN" "-save=[msrs]=STDOUT" >"$TMP/o1" 2>"$TMP/e1"
grep -qF "$MSG" "$TMP/o1" && ok "the report says: $MSG" || bad "no out-of-memory notice in the report"
grep -q 'HWCR' "$TMP/o1" && bad "an item line was written as it was (HWCR)" || ok "no item line was written as it was"
T=$(head -1 "$TMP/o1" | awk '{print $7}')
[ "$T" != "$HOST" ] && [ ${#T} -eq ${#HOST} ] && [ -z "$(tr -d X <<<"$T")" ] && ok "the header's host name is X, same length (${#HOST})" || bad "the header's host name was not masked with X (length ${#T} vs ${#HOST})"

echo "== the same with redaction on and no out of memory: the lines are written (control)"
timeout 60 "$BIN" "-save=[msrs]=STDOUT" >"$TMP/o2" 2>/dev/null
grep -q 'HWCR' "$TMP/o2" && ok "control: item lines are written" || bad "control: no HWCR line"
grep -qF "$MSG" "$TMP/o2" && bad "control: the notice appears without a failure" || ok "control: no notice"

echo "== --no-redact: out of memory is irrelevant (nothing is hidden)"
SRS_TEST_REDACT_OOM=1 timeout 60 "$BIN" "-save=[msrs]=STDOUT" --no-redact >"$TMP/o3" 2>/dev/null
grep -q 'HWCR' "$TMP/o3" && ok "--no-redact keeps the lines" || bad "--no-redact lost the lines"

echo "== explain --line, out of memory: the whole line is masked"
LINE='SENTINELWORD error at 192.168.77.5 for device'
SRS_TEST_REDACT_OOM=1 timeout 60 "$BIN" explain --line "$LINE" >"$TMP/o4" 2>"$TMP/e4"
grep -q 'SENTINELWORD' "$TMP/o4" && bad "explain showed the line as it was" || ok "explain: the line is not shown as it was"
grep -q 'XXXXXXXXXXXX' "$TMP/o4" && ok "explain: masked with X" || bad "explain: no X mask: $(head -3 "$TMP/o4")"
SRS_TEST_REDACT_OOM=1 timeout 60 "$BIN" explain --line "$LINE" --json >"$TMP/o5" 2>/dev/null
grep -q 'SENTINELWORD' "$TMP/o5" && bad "explain --json showed the line as it was" || ok "explain --json: not shown as it was"
timeout 60 "$BIN" explain --line "$LINE" >"$TMP/o6" 2>/dev/null
grep -q 'SENTINELWORD' "$TMP/o6" && ok "control: without the failure the line is shown" || bad "control: the line is missing"
exit $fail
