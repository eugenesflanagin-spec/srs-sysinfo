#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/report-engine-test.sh - 4.3.3: a report asks other programs less often and says the same. Stand-ins for systemctl,
# fc-list, powerprofilesctl and mokutil (each writes down how it was called) come first in PATH:
#   - one systemctl call for all units of a page; an older systemctl that stops at an unknown unit: each unit by itself
#   - one fc-list call for the font page; without its "lang" answer: one call per language, the same page
#   - the active power profile from the list; "get" only when the list marks none
#   - an answer is used twice in one report only when the program worked
#
#   tests/report-engine-test.sh SYSREPORT-SEARCH
#
# SAFETY: read only; a throw-away HOME; no real systemctl is asked by the pages below.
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
mkdir -p "$HOME" "$TMP/bin"; export LOG=$TMP/log PATH=$TMP/bin:$PATH
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
stub() { cat >"$TMP/bin/$1"; chmod 755 "$TMP/bin/$1"; }
page() { : >"$LOG"; timeout 60 "$BIN" "-save=$1=STDOUT" --no-redact 2>/dev/null </dev/null | tail -n +3; }
calls() { grep -c -- "$1" "$LOG"; }
row() { grep -E "^$1 " <<<"$out" | tr -s ' '; }

echo "== systemctl: one call for all units"
stub systemctl <<'S'
#!/bin/sh
echo "systemctl $*" >>"$LOG"
v=$1; shift
for u; do
    case $v:$u in
        is-active:sshd.service) echo active;; is-active:*) echo inactive;;
        is-enabled:sshd.service) echo enabled;; is-enabled:smb.service) echo disabled;;
        is-enabled:*) if [ "${OLD:-}" = 1 ]; then echo "Failed to get unit file state for $u: No such file or directory" >&2; exit 1; else echo not-found; fi;;
    esac
done
exit 1
S
out=$(page "[reg-srv]")
[ "$(row sshd.service)" = "sshd.service active enabled" ] && [ "$(row smb.service)" = "smb.service inactive disabled" ] &&
    [ "$(row libvirtd.service)" = "libvirtd.service inactive not-found" ] && ok "each unit has its own answer" || bad "answers: $out"
[ "$(calls systemctl)" = 2 ] && ok "2 calls" || bad "$(calls systemctl) calls: $(cat "$LOG")"

echo "== an older systemctl stops at a unit that does not exist"
export OLD=1; out=$(page "[reg-srv]"); unset OLD
[ "$(row sshd.service)" = "sshd.service active enabled" ] && [ "$(row smb.service)" = "smb.service inactive disabled" ] &&
    [ "$(row libvirtd.service)" = "libvirtd.service inactive not installed" ] && ok "each unit was asked by itself" || bad "answers: $out"
[ "$(calls is-active)" = 1 ] && [ "$(calls is-enabled)" = 8 ] && ok "is-active in one call, is-enabled 1 + 7" || bad "calls: $(cat "$LOG")"

echo "== a unit that is an init script: is-enabled answers for it first, out of order"
stub systemctl <<'S'
#!/bin/sh
echo "systemctl $*" >>"$LOG"
v=$1; shift
one() { case $v:$1 in is-active:*) echo inactive;; *:webmin.service) echo enabled;; *) echo disabled;; esac; }
[ "$v" = is-enabled ] && for u; do [ "$u" = webmin.service ] && one "$u"; done
for u; do [ "$v:$u" = is-enabled:webmin.service ] || one "$u"; done
S
mkdir -p "$TMP/initd"; : >"$TMP/initd/webmin"
out=$(SRS_TEST_INITD=$TMP/initd page "[reg-srv]")
[ "$(row webmin.service)" = "webmin.service inactive enabled" ] && [ "$(row sshd.service)" = "sshd.service inactive disabled" ] &&
    ok "each unit has its own answer" || bad "answers: $out"

echo "== no answer at all"
stub systemctl <<'S'
#!/bin/sh
exit 1
S
out=$(page "[reg-srv]")
[ "$(row sshd.service)" = "sshd.service - not installed" ] && ok "shown as before: - / not installed" || bad "answers: $out"

echo "== fonts: one fc-list call"
fcstub() { stub fc-list <<S
#!/bin/sh
echo "fc-list \$*" >>"\$LOG"
case "\$*" in
    ": family lang") $1 ;;
    ": family") printf '%s\n' 'Plain' 'Two Names,Zwei' 'Odd \:YES T\-2y' 'No Languages' 'Plain' 'Han' ;;
    ":lang=en family") printf '%s\n' Plain 'Odd \:YES T\-2y' ;;
    ":lang=zh-cn family") echo Han ;;
    ":lang=ru family") printf '%s\n' 'Two Names,Zwei' ;;
esac
S
}
fcstub "printf '%s\\n' 'Plain:lang=aa|en|fr' 'Two Names,Zwei:lang=ru' 'Odd \\:YES T\\-2y:lang=en' 'No Languages' 'Plain:lang=fr' 'Han:lang=zh-cn|zh-sg'"
new=$(page "[fonts]"); n=$(calls fc-list)
[ "$n" = 1 ] && ok "1 call" || bad "$n calls"
grep -qF 'Unique 5 font families' <<<"$new" && ok "5 families" || bad "families: $(grep Unique <<<"$new")"
grep -qE ' 2 \(:lang=en\)' <<<"$new" && grep -qE ' 1 \(:lang=zh-cn\)' <<<"$new" && grep -qE ' 0 \(:lang=zh-tw\)' <<<"$new" && grep -qE ' 1 \(:lang=ru\)' <<<"$new" &&
    ok "fonts per language (zh-cn is not zh-tw)" || bad "languages: $(grep ':lang=' <<<"$new")"
fcstub ":"
old=$(page "[fonts]"); n=$(calls fc-list)
[ "$n" -gt 10 ] && [ "$new" = "$old" ] && ok "no such answer: one call per language ($n), the same page" || bad "$n calls, or the pages differ: $(diff <(echo "$new") <(echo "$old") | head -5)"
stub fc-list <<'S'
#!/bin/sh
exit 1
S
grep -qF 'Unique 0 font families' <<<"$(page "[fonts]")" && ok "no fonts at all: an empty list" || bad "no fonts"

echo "== the active power profile"
stub powerprofilesctl <<'S'
#!/bin/sh
echo "powerprofilesctl $*" >>"$LOG"
case $1 in
    list) printf '  performance:\n    Driver: x\n\n%s balanced:\n    Driver: x\n' "${MARK-*}";;
    get) echo asked;;
esac
S
stub tuned-adm </dev/null
out=$(page "[power-scheme]")
[ "$(row power-profiles-daemon)" = "power-profiles-daemon balanced" ] && [ "$(calls ' get')" = 0 ] && [ "$(calls ' list')" = 1 ] && ok "taken from the list" || bad "profile: $out"
grep -q '^\* balanced:' <<<"$out" && ok "the list is shown" || bad "no list"
export MARK=' '; out=$(page "[power-scheme]"); unset MARK
[ "$(row power-profiles-daemon)" = "power-profiles-daemon asked" ] && ok "no mark in the list: asked" || bad "profile: $out"
stub powerprofilesctl <<'S'
#!/bin/sh
exit 1
S
out=$(page "[power-scheme]")
[ "$(grep -c 'not running' <<<"$out")" -ge 2 ] && ok "no daemon: not running" || bad "no daemon: $out"

echo "== one answer for two pages of a report"
stub mokutil <<'S'
#!/bin/sh
echo "mokutil $*" >>"$LOG"
echo "SecureBoot enabled"
exit ${RC:-0}
S
out=$(page "[boot-mode][integrity]")
[ "$(calls mokutil)" = 1 ] && [ "$(grep -c 'SecureBoot enabled' <<<"$out")" = 2 ] && ok "asked once, shown twice" || bad "$(calls mokutil) calls"
export RC=1; out=$(page "[boot-mode][integrity]"); unset RC
[ "$(calls mokutil)" = 2 ] && ok "a failed answer is not kept" || bad "$(calls mokutil) calls after a failure"

[ $fail = 0 ] && echo "report-engine-test: passed" || echo "report-engine-test: FAILED"
exit $fail
