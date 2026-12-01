#!/bin/bash
# Build the Flatpak bundle srs-sysinfo-VER-x86_64.flatpak from a source tarball, with the
# manifest packaging/flatpak/io.github.eugenesflanagin_spec.srs_sysinfo.yml.
#   build-flatpak.sh SOURCE_TARBALL OUTDIR
#     SOURCE_TARBALL  srs-sysinfo-VER.tar.gz from `git archive --prefix=srs-sysinfo-VER/`
#     OUTDIR          a new or empty folder (or one an earlier run of this script made); gets the .flatpak bundle, its .sha256, the manifest that was built
#                     (manifest.yml), contents.txt (every file in the app) and build.log
# Used the same way by .github/workflows/release.yml and on your own PC.
#
# The manifest in the repository names the last RELEASED source (a url and its sha256), because
# that is what Flathub builds and updates by itself. A tag cannot contain the sha256 of its own
# tarball, so this script builds a copy of the manifest whose source is SOURCE_TARBALL instead;
# nothing else differs.
#
# Needs flatpak and flatpak-builder (no docker: flatpak-builder brings its own sandbox). The
# GNOME runtime and SDK the manifest names are installed for the current user from Flathub when
# they are missing (about 1 GB, once); the "flathub" remote is added for the user if it is not
# there. Nothing is installed system-wide, and SRS itself is not installed: the result is only
# the bundle file. To use another Flatpak user folder (a throw-away one, for example), set
# FLATPAK_USER_DIR before calling.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -euo pipefail
ID=io.github.eugenesflanagin_spec.srs_sysinfo
PKG=$(cd "$(dirname "$0")" && pwd)
MANIFEST=$PKG/flatpak/$ID.yml
TARBALL=$(readlink -f "${1:?usage: build-flatpak.sh SOURCE_TARBALL OUTDIR}")
OUT=${2:?output dir}
VER=$(basename "$TARBALL" .tar.gz); VER=${VER#srs-sysinfo-}
[[ $VER =~ ^[0-9]+(\.[0-9]+)+$ ]] || { echo "cannot get the version from $TARBALL" >&2; exit 1; }
command -v flatpak >/dev/null && command -v flatpak-builder >/dev/null || { echo "flatpak and flatpak-builder are needed" >&2; exit 1; }
# OUTDIR is emptied first. To be safe about what gets deleted: never /, the home folder or the repository itself;
# an existing folder is only emptied when it is empty already or carries this script's marker from an earlier run.
MARK=.srs-flatpak-out
OUT=$(readlink -m "$OUT")
case "$OUT" in ""|/|"$(readlink -m "$HOME")"|"$(readlink -m "$PKG/..")"|"$PKG")
  echo "refusing to use '$OUT' as the output folder" >&2; exit 1 ;; esac
if [ -e "$OUT" ]; then
  [ -d "$OUT" ] && [ ! -L "$2" ] || { echo "'$OUT' is not a plain folder" >&2; exit 1; }
  if [ -n "$(ls -A "$OUT")" ] && [ ! -e "$OUT/$MARK" ]; then
    echo "'$OUT' has files in it and was not made by this script (no $MARK): choose an empty or new folder" >&2; exit 1
  fi
  rm -rf "$OUT"
fi
mkdir -p "$OUT"; : > "$OUT/$MARK"
WORK=$(mktemp -d "${TMPDIR:-/tmp}/srs-flatpak.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
JOBS=${SRS_FLATPAK_JOBS:-$(nproc)}

echo "### flatpak: building srs-sysinfo $VER ($ID)"
# the manifest with this tarball as the source: the url line becomes a path, the sha256 this file's
SUM=$(sha256sum "$TARBALL" | cut -d' ' -f1)
sed -E -e "s|^( *)url: https://github.com/eugenesflanagin-spec/srs-sysinfo/archive/.*\$|\1path: $TARBALL|" \
       -e "s|^( *)sha256: '?[0-9a-f]{64}'?( *#.*)?\$|\1sha256: $SUM|" "$MANIFEST" > "$OUT/manifest.yml"
[ "$(grep -c "^ *path: $TARBALL\$" "$OUT/manifest.yml")" = 1 ] && [ "$(grep -c "^ *sha256: $SUM\$" "$OUT/manifest.yml")" = 1 ] \
  || { echo "could not put the source tarball into the manifest (did its 'sources:' block change?)" >&2; exit 1; }
# flatpak-builder wants the manifest named after the app id
cp "$OUT/manifest.yml" "$WORK/$ID.yml"

flatpak remote-add --user --if-not-exists flathub https://dl.flathub.org/repo/flathub.flatpakrepo
set +e
( cd "$WORK" && flatpak-builder --user --force-clean --disable-rofiles-fuse --install-deps-from=flathub --jobs="$JOBS" \
    --repo="$WORK/repo" --state-dir="$WORK/state" "$WORK/build" "$WORK/$ID.yml" ) > "$OUT/build.log" 2>&1
rc=$?
set -e
[ $rc = 0 ] || { tail -40 "$OUT/build.log"; echo "flatpak-builder failed (exit $rc); the whole log is $OUT/build.log" >&2; exit $rc; }
grep -E "warning:" "$OUT/build.log" && echo "(compiler warnings above)" || echo "compiled without warnings"

echo "### flatpak: self-check"
# the programs start inside the sandbox and say the right version
got=$(cd "$WORK" && flatpak-builder --run "$WORK/build" "$WORK/$ID.yml" sysreport-search --version | head -1)
echo "$got"
case "$got" in "sysreport-search $VER "*) ;; *) echo "FAIL: wanted 'sysreport-search $VER'" >&2; exit 1 ;; esac
F=$WORK/build/files
for f in bin/srs-gui bin/sysreport-search bin/srs-sysreport "share/applications/$ID.desktop" "share/metainfo/$ID.metainfo.xml" \
         "share/icons/hicolor/256x256/apps/$ID.png" share/doc/srs-sysinfo/SRS-User-Guide.pdf share/doc/srs-sysinfo/html/SRS-User-Guide.html \
         share/srs-sysinfo/power-zip-rates.tsv share/licenses/srs-sysinfo/LICENSE; do
  [ -e "$F/$f" ] || { echo "FAIL: $f is missing in the app" >&2; exit 1; }
done
# 3.1: the built-in explanations (compiled in, no data folder): inside the sandbox every entry loads, and a real
# sample line from the tarball's data/explain is explained
. "$PKG/explain-expect.sh"
mkdir -p "$WORK/src"; tar -xzf "$TARBALL" -C "$WORK/src" --wildcards '*/data/explain/*.txt'
explain_expect "$(ls -d "$WORK"/src/*/data/explain | head -1)"
[ -n "$EXPLAIN_N" ] || { echo "FAIL: the source tarball has no data/explain/usb.txt" >&2; exit 1; }
set +e
ex=$(cd "$WORK" && flatpak-builder --run "$WORK/build" "$WORK/$ID.yml" sysreport-search explain --entries 2>&1); rc=$?
set -e
n=$(printf '%s\n' "$ex" | sed -nE 's/^([0-9]+) explanations \(.*/\1/p' | tail -1)
[ $rc = 0 ] && [ "$n" = "$EXPLAIN_N" ] || { echo "FAIL: explain --entries in the sandbox: exit $rc, '$n' explanations, data/explain has $EXPLAIN_N" >&2; exit 1; }
echo "explain --entries: $n explanations"
set +e
ex=$(cd "$WORK" && flatpak-builder --run "$WORK/build" "$WORK/$ID.yml" sysreport-search explain --line "$EXPLAIN_LINE" 2>&1); rc=$?
set -e
if [ $rc = 0 ] && grep -q "^  Explained: .*\[$EXPLAIN_ID\]\$" <<<"$ex" && ! grep -q 'does not know this line' <<<"$ex"; then
  echo "explain --line '$EXPLAIN_LINE': $(grep -m1 '^  Explained: ' <<<"$ex" | sed 's/^ *//')"
else
  printf '%s\n' "$ex" | head -8; echo "FAIL: explain --line '$EXPLAIN_LINE' in the sandbox (exit $rc) is not explained as $EXPLAIN_ID" >&2; exit 1
fi
grep -q "<id>$ID</id>" "$F/share/metainfo/$ID.metainfo.xml" && grep -q "desktop-id\">$ID.desktop<" "$F/share/metainfo/$ID.metainfo.xml" \
  || { echo "FAIL: the metainfo does not name $ID and $ID.desktop" >&2; exit 1; }
grep -q "^Icon=$ID\$" "$F/share/applications/$ID.desktop" || { echo "FAIL: the menu entry's icon is not $ID" >&2; exit 1; }
[ ! -e "$F/lib/systemd" ] || { echo "FAIL: the boot-time unit is in the app" >&2; exit 1; }
[ ! -e "$F/lib/srs/srs-burnerd" ] || { echo "FAIL: SRS's GPU service (srs-burnerd, a root service) is in the app" >&2; exit 1; }
(cd "$F" && find . -type f -o -type l | sort) > "$OUT/contents.txt"
echo "files in the app: $(wc -l < "$OUT/contents.txt")"
echo "permissions (finish-args):"; awk '/^\[Extension/ { exit } /^\[Context\]/ { p = 1 } p' "$WORK/build/metadata"

echo "### flatpak: bundle"
B=$OUT/srs-sysinfo-$VER-x86_64.flatpak
flatpak build-bundle --runtime-repo=https://dl.flathub.org/repo/flathub.flatpakrepo "$WORK/repo" "$B" "$ID"
(cd "$OUT" && sha256sum "$(basename "$B")" > "$(basename "$B").sha256")
ls -l "$B"; cat "$B.sha256"
