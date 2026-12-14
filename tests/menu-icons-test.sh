#!/usr/bin/env bash
# tests/menu-icons-test.sh - the menu entries' icons (4.2 part D): every .desktop file SRS installs names an icon that is
# there after the install - a theme-standard name (application-pdf) or an icon SRS installs in hicolor - and passes
# desktop-file-validate. The companion entries have icon names of their own (srs-benchmark, srs-burnin, srs-sysreport),
# so an icon theme can draw each one differently; srs-gui keeps srs. Without such a theme each is the same picture as srs.
# The packages that drop the companion entries (Flatpak, snap, AppImage) drop their icons too, and the RPM lists them.
#
#   tests/menu-icons-test.sh        (make test-menu-icons; needs the native build: make native)
#
# Installs only into a scratch folder: make install-system DESTDIR=<scratch>, and the hicolor lines of the user install
# (make install) with PREFIX=<scratch>. Never into /usr or the home folder.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/.." && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsicons.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

STANDARD="application-pdf"                       # icon names every icon theme has (the User Guide's entry)
COMPANIONS="srs-benchmark srs-burnin srs-sysreport"
# the entry -> the icon name it must have
want_icon() { case "$1" in srs-gui) echo srs ;; srs-user-guide) echo application-pdf ;; *) echo "$1" ;; esac; }

icon_of() { sed -n 's/^Icon=//p' "$1"; }

# an installed icon named $2 under the folder $1 (share/): a file, or a relative link to a file in the same folder
check_icon() {
  local share=$1 name=$2 f found=
  for f in "$share"/icons/hicolor/*/apps/"$name".png "$share"/icons/hicolor/*/apps/"$name".svg; do
    [ -e "$f" ] || [ -L "$f" ] || continue
    found=$f
    if [ -L "$f" ]; then
      local to; to=$(readlink "$f")
      case "$to" in */*) bad "$name: $f links to '$to' (not a file in the same folder)"; return ;; esac
      [ -f "$(dirname "$f")/$to" ] || { bad "$name: $f links to '$to', which is not installed"; return; }
    fi
  done
  [ -n "$found" ] && ok "icon $name: ${found#"$TMP"/}" || bad "icon $name: nothing in $share/icons/hicolor/*/apps"
}

echo "--- the menu entries in the source tree"
for d in "$TOP"/srs-*.desktop; do
  e=$(basename "$d" .desktop); i=$(icon_of "$d"); w=$(want_icon "$e")
  [ "$i" = "$w" ] && ok "$e.desktop: Icon=$i" || bad "$e.desktop: Icon=$i, wanted $w"
done

echo "--- make install-system DESTDIR=<scratch>"
D=$TMP/sys
if ! make -s -C "$TOP" CC="${CC:-gcc}" DESTDIR="$D" SYSPREFIX=/usr install-system >"$TMP/install.log" 2>&1; then
  tail -20 "$TMP/install.log"; bad "make install-system failed"; exit 1
fi
A=$D/usr/share/applications
n=0; seen=
for d in "$A"/*.desktop; do
  [ -f "$d" ] || continue
  n=$((n + 1)); e=$(basename "$d" .desktop); i=$(icon_of "$d"); w=$(want_icon "$e")
  [ "$(grep -c '^Icon=' "$d")" = 1 ] || bad "$e.desktop: not exactly one Icon= line"
  [ "$i" = "$w" ] && ok "$e.desktop: Icon=$i" || bad "$e.desktop: Icon=$i, wanted $w"
  case " $STANDARD " in
    *" $i "*) ok "$e.desktop: $i is a theme-standard name" ;;
    *) case "$i" in /*) bad "$e.desktop: Icon= is a path ($i), not a name" ;; *) check_icon "$D/usr/share" "$i" ;; esac ;;
  esac
  case " $seen " in *" $i "*) [ "$i" = srs ] || bad "$e.desktop: Icon=$i is used by two entries" ;; esac
  seen="$seen $i"
  if command -v desktop-file-validate >/dev/null; then
    out=$(desktop-file-validate "$d" 2>&1) && ok "desktop-file-validate $e.desktop${out:+ ($out)}" \
      || bad "desktop-file-validate $e.desktop: $out"
  fi
done
[ "$n" = 5 ] && ok "$n menu entries installed" || bad "$n menu entries installed, wanted 5"
command -v desktop-file-validate >/dev/null || bad "desktop-file-validate is not installed (desktop-file-utils)"
for c in $COMPANIONS; do
  [ -L "$D/usr/share/icons/hicolor/256x256/apps/$c.png" ] && [ "$(readlink "$D/usr/share/icons/hicolor/256x256/apps/$c.png")" = srs.png ] \
    && ok "$c.png -> srs.png (the same picture until a theme draws its own)" || bad "$c.png is not a link to srs.png"
done

echo "--- make install PREFIX=<scratch>: its icon lines (the rest of it cross-builds for Windows)"
U=$TMP/user
lines=$(make -s -n -C "$TOP" install PREFIX="$U" 2>"$TMP/n.log" | grep 'share/icons/hicolor')
if [ -z "$lines" ]; then cat "$TMP/n.log"; bad "make -n install shows no icon lines"
elif (cd "$TOP" && printf '%s\n' "$lines" | bash -e) >"$TMP/user.log" 2>&1; then
  for c in srs $COMPANIONS; do check_icon "$U/share" "$c"; done
else cat "$TMP/user.log"; bad "the user install's icon lines failed"; fi

echo "--- the packages"
SPEC=$TOP/packaging/rpm/srs-sysinfo.spec
for f in $(cd "$D/usr/share/icons" && find . \( -type f -o -type l \) | sed 's|^\./||' | sort); do
  grep -qxF "%{_datadir}/icons/$f" "$SPEC" && ok "the RPM lists icons/$f" || bad "packaging/rpm/srs-sysinfo.spec does not list icons/$f"
done
for p in packaging/flatpak/io.github.eugenesflanagin_spec.srs_sysinfo.yml snap/snapcraft.yaml packaging/build-appimage.sh; do
  for c in $COMPANIONS; do
    grep -q "$c\.desktop" "$TOP/$p" || grep -q 'srs-{burnin,benchmark,sysreport' "$TOP/$p" || continue   # keeps the entry: keeps the icon
    grep -v '^ *#' "$TOP/$p" | grep -q "$c\.png" && ok "$p removes $c.png with $c.desktop" || bad "$p removes $c.desktop but not $c.png"
  done
done

[ $fail = 0 ] && echo "menu-icons-test: all passed" || echo "menu-icons-test: FAILED"
exit $fail
