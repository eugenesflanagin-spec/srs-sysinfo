#!/bin/bash
# Make the SRPM for Fedora Copr from this git tree (called by .copr/Makefile; 4.2.1).
#   copr-srpm.sh OUTDIR
# Same steps as packaging/build-rpm.sh: the source tarball (git archive of the committed tree, HEAD), the man pages and
# the spec, with the version from srs.h and the date from CHANGELOG.md stamped in (packaging/lib-version.sh).
# On the commit of a release tag (vVER) the package is VER-1; on any other commit it is a snapshot,
# VER-0.1.YYYYMMDDgitHASH, which sorts below the release VER-1.
# Needs bash, git, rpmbuild, sed, awk, GNU date. Writes only into a temporary folder and OUTDIR.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -euo pipefail
OUT=${1:?usage: copr-srpm.sh OUTDIR}
ROOT=$(cd "$(dirname "$0")/.." && pwd)
. "$ROOT/packaging/lib-version.sh"
# Copr runs this as root in a clone made by another user: git then refuses the folder ("dubious ownership") unless told
# it is safe, for these commands only
g() { git -c safe.directory="$ROOT" -C "$ROOT" "$@"; }

VER=$("$ROOT/packaging/release-info.sh" version)
[ -n "$VER" ] || { echo "copr-srpm.sh: no SRS_VERSION in srs.h" >&2; exit 1; }
mkdir -p "$OUT"; OUT=$(cd "$OUT" && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/srs-copr.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/SOURCES" "$T/SPECS"

g archive --format=tar.gz --prefix="srs-sysinfo-$VER/" -o "$T/SOURCES/srs-sysinfo-$VER.tar.gz" HEAD
cp "$ROOT"/packaging/man/*.1 "$ROOT"/packaging/man/*.8 "$T/SOURCES/"
cp "$ROOT/packaging/rpm/srs-sysinfo.spec" "$T/SPECS/"
SPEC=$T/SPECS/srs-sysinfo.spec
DATE=$(release_date "$VER" "$ROOT/CHANGELOG.md")
stamp_spec "$SPEC" "$VER" "$DATE"
stamp_man "$VER" "$DATE" "$T"/SOURCES/*.1 "$T"/SOURCES/*.8

# not the release tag's commit: a snapshot release number (below VER-1)
TAGGED=$(g tag --points-at HEAD | grep -Fx "v$VER" || true)
if [ -z "$TAGGED" ]; then
    SNAP="0.1.$(g log -1 --format=%cd --date=format:%Y%m%d HEAD)git$(g rev-parse --short=7 HEAD)"
    sed -i -E "s/^(Release:[[:space:]]+)1%\{\?dist\}/\1$SNAP%{?dist}/" "$SPEC"
    echo "copr-srpm.sh: HEAD is not tagged v$VER: snapshot $VER-$SNAP"
fi

rpmbuild -bs --define "_topdir $T" --define "_srcrpmdir $OUT" "$SPEC"
ls -l "$OUT"/*.src.rpm
