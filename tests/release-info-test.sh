#!/usr/bin/env bash
# tests/release-info-test.sh - packaging/release-info.sh check (RTM review M26): the first step of the release
# workflow refuses a tag whose release notes GitHub would refuse (too long: the 3.0.0 changelog section alone is over
# 130,000 characters) and a changelog heading that still says "unreleased"; the real v3.0.0 notes pass.
# Runs a copy of the script in a scratch folder with a made-up srs.h and CHANGELOG.md; nothing is sent anywhere.
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsr.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
mkdir -p "$TMP/packaging/release-notes"
cp "$TOP/packaging/release-info.sh" "$TMP/packaging/"
printf '#define SRS_VERSION "3.0.0"\n' >"$TMP/srs.h"
long() { python3 -I -c 'print("\n".join("- item %d: %s" % (i, "x" * 120) for i in range(1200)))'; }
{ printf '# Changelog\n\n## 3.0.0 - unreleased\n\n- a small change\n\n## 2.7.0 - 2026-11-24\n\n- old\n'; } >"$TMP/CHANGELOG.md"
out=$("$TMP/packaging/release-info.sh" check v3.0.0 2>&1); rc=$?
[ $rc = 1 ] && grep -q "still says '## 3.0.0 - unreleased'" <<<"$out" && ok "'## 3.0.0 - unreleased': refused" || bad "unreleased: exit $rc: $out"
{ printf '# Changelog\n\n## 3.0.0 - 2026-12-01\n\n'; long; printf '\n## 2.7.0 - 2026-11-24\n\n- old\n'; } >"$TMP/CHANGELOG.md"
out=$("$TMP/packaging/release-info.sh" check v3.0.0 2>&1); rc=$?
[ $rc = 1 ] && grep -q "the release notes are [0-9]* characters long, from the '## 3.0.0' section of CHANGELOG.md" <<<"$out" \
    && ok "no notes file and a changelog section over the limit: refused, and it says why" || bad "long: exit $rc: $out"
long >"$TMP/packaging/release-notes/v3.0.0.md"
out=$("$TMP/packaging/release-info.sh" check v3.0.0 2>&1); rc=$?
[ $rc = 1 ] && grep -q "from packaging/release-notes/v3.0.0.md" <<<"$out" && ok "a notes file over the limit: refused" || bad "long notes file: exit $rc: $out"
cp "$TOP/packaging/release-notes/v3.0.0.md" "$TMP/packaging/release-notes/v3.0.0.md"
out=$("$TMP/packaging/release-info.sh" check v3.0.0 2>&1); rc=$?
[ $rc = 0 ] && grep -q "^OK: tag v3.0.0 matches SRS_VERSION 3.0.0; release notes [0-9]* characters" <<<"$out" \
    && ok "the real packaging/release-notes/v3.0.0.md: accepted ($out)" || bad "real notes: exit $rc: $out"
t=$("$TMP/packaging/release-info.sh" title v3.0.0)
[ "${t#SRS 3.0.0 - }" != "$t" ] && ok "its title: $t" || bad "title: $t"
out=$("$TMP/packaging/release-info.sh" check v3.0.1 2>&1); rc=$?
[ $rc = 1 ] && grep -q "does not match SRS_VERSION" <<<"$out" && ok "a tag that is not SRS_VERSION: refused (as before)" || bad "wrong tag: exit $rc"
[ $fail = 0 ] && echo "release-info-test: PASS" || echo "release-info-test: FAIL"
exit $fail
