#!/usr/bin/env bash
# tests/item-count-check.sh - the number of items SRS has, as the docs and the package descriptions name it, is the one
# the program itself gives (sysreport-search --list: one line per item). 3.1.1 (review F8 of 3.1.0): the docs said 558,
# 560 and 561 at the same time; the real number was 561 (387 Linux + 136 absent here + 38 Windows-only).
#
#   tests/item-count-check.sh SYSREPORT-SEARCH
#
# Reads only the program's --list and the repository's own text files. Left out on purpose: CHANGELOG.md and
# packaging/release-notes/ (history: each version's own count), packaging/flatpak/SUBMIT.md (a dated measurement of the
# 2.7 code), SIV's own count (538) and the default save list's size. The User Guide's HTML and PDF are built from these files (make guide).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
ROOT=$(cd "$(dirname "$0")/.." && pwd)
n=$("$BIN" --list | wc -l)
[ "$n" -gt 0 ] || { echo "  FAIL  sysreport-search --list printed nothing"; exit 1; }
echo "== the item count: $n (sysreport-search --list)"
FILES=(README.md docs/USER-GUIDE.md docs/CLI-REFERENCE.md docs/GLOSSARY.md docs/SECTIONS/*.md packaging/arch/PKGBUILD
       packaging/debian/control packaging/rpm/srs-sysinfo.spec packaging/man/*.1 packaging/README.md)
fail=0 seen=0
while IFS= read -r hit; do
    file=${hit%%:*}; rest=${hit#*:}; line=${rest%%:*}; text=${rest#*:}
    num=$(grep -oE '[0-9]{3}' <<<"$text" | head -1)
    [ "$num" = 538 ] && continue   # SIV 5.87's own count, not SRS's
    sed -n "${line}p" "$ROOT/$file" | grep -q "default save" && continue   # (srs-items.md: the default save list, about 120)
    seen=$((seen + 1))
    if [ "$num" = "$n" ]; then echo "  ok    $file:$line  $text"
    else echo "  FAIL  $file:$line  \"$text\" - SRS has $n items"; fail=1; fi
done < <(cd "$ROOT" && grep -noE '\b[0-9]{3}\*{0,2} (report )?items\b|\b[0-9]{3} in total\b|\([0-9]{3} lines\)|every one of the [0-9]{3}|all [0-9]{3} of them' "${FILES[@]}" 2>/dev/null)
[ "$seen" -gt 0 ] || { echo "  FAIL  no item count found in the docs (has the wording changed? then change this check too)"; fail=1; }
[ $fail = 0 ] && echo "item-count-check: ALL OK ($seen mentions)" || echo "item-count-check: FAILED"
exit $fail
