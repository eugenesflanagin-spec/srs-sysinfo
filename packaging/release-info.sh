#!/bin/bash
# Small helper for the release workflow and build-all.sh. Run from anywhere.
#   release-info.sh version        print SRS_VERSION from srs.h (the one place the version lives)
#   release-info.sh check TAG      fail unless TAG is "v" + SRS_VERSION and CHANGELOG.md has a "## VER" section,
#                                  and unless the release notes are shorter than NOTES_MAX characters
#   release-info.sh notes TAG      print the release notes: packaging/release-notes/TAG.md if it exists,
#                                  else the "## VER" section of CHANGELOG.md
#   release-info.sh title TAG      print the release title (first "# " line of the notes, else "SRS VER")
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
# GitHub refuses a release text above its limit (125,000 characters, as far as is known; not confirmed here), and the
# release job runs last, after every build: so the length is checked in the first step, with room to spare
NOTES_MAX=100000
version() { sed -nE 's/^#define SRS_VERSION "([^"]+)".*/\1/p' "$ROOT/srs.h"; }
changelog_section() {  # text between "## VER" and the next "## " heading
  awk -v v="$1" '/^## / { if (on) exit; if ($2 == v || $2 == "v" v) { on = 1; next } } on' "$ROOT/CHANGELOG.md"
}
notes() {
  local tag=$1 ver=${1#v} f="$ROOT/packaging/release-notes/$1.md"
  if [ -f "$f" ]; then cat "$f"
  else
    echo "# SRS $ver"; echo
    changelog_section "$ver"
    echo; echo "Each package was built and install-tested in a clean container for its distro."
  fi
}
case ${1:-} in
  version) version ;;
  check)
    tag=${2:?tag}; ver=$(version)
    [ -n "$ver" ] || { echo "::error::could not read SRS_VERSION from srs.h"; exit 1; }
    [ "$tag" = "v$ver" ] || { echo "::error::tag $tag does not match SRS_VERSION $ver in srs.h (expected tag v$ver)"; exit 1; }
    grep -qE "^## v?$ver( |\$)" "$ROOT/CHANGELOG.md" || { echo "::error::CHANGELOG.md has no '## $ver - DATE' section"; exit 1; }
    if [ -n "$(changelog_section Unreleased | grep -v '^[[:space:]]*$' || true)" ]; then
      echo "::warning::CHANGELOG.md still has entries under '## Unreleased' (move them into '## $ver' before tagging)"
    fi
    if grep -qiE "^## v?$ver +- +unreleased" "$ROOT/CHANGELOG.md"; then
      echo "::error::CHANGELOG.md still says '## $ver - unreleased': set the release date ('## $ver - YYYY-MM-DD') before tagging"; exit 1
    fi
    n=$(notes "$tag" | wc -m)
    if [ "$n" -ge "$NOTES_MAX" ]; then
      if [ -f "$ROOT/packaging/release-notes/$tag.md" ]; then src="packaging/release-notes/$tag.md"
      else src="the '## $ver' section of CHANGELOG.md (there is no packaging/release-notes/$tag.md)"; fi
      echo "::error::the release notes are $n characters long, from $src; GitHub takes at most about 125,000. Write a shorter packaging/release-notes/$tag.md (limit here: $NOTES_MAX)"; exit 1
    fi
    echo "OK: tag $tag matches SRS_VERSION $ver; release notes $n characters" ;;
  notes) notes "${2:?tag}" ;;
  title)
    t=$(notes "${2:?tag}" | sed -n 's/^# //p' | head -1)
    echo "${t:-SRS ${2#v}}" ;;
  *) sed -n '2,9p' "$0"; exit 2 ;;
esac
