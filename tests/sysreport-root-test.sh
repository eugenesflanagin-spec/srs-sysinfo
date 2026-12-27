#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-or-later
# tests/sysreport-root-test.sh - sysreport.sh's root part (4.3.3): it never writes into the user's folder and runs no text
# of the user's. pkexec and the programs it starts are stand-ins; nothing here runs as root.
#   - the files arrive in the report's folder
#   - a link waiting there under a report file's name: its target is not touched, the link is replaced by the file
#   - a home folder named like a shell command: nothing is run
#   - declined: a note, no empty files
#   - the root part's own folder is gone afterwards
#
#   tests/sysreport-root-test.sh SYSREPORT.SH
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SH=${1:-}
[ -f "$SH" ] || { echo "usage: $0 SYSREPORT.SH"; exit 2; }
TMP=$(mktemp -d); chmod 700 "$TMP"; trap 'rm -rf "$TMP"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
mkdir -p "$TMP/bin" "$TMP/srs"; cp "$SH" "$TMP/srs/sysreport.sh"
stub() { cat >"$TMP/bin/$1"; chmod 755 "$TMP/bin/$1"; }
for p in inxi lscpu cpuid sensors lspci lsusb lsblk findmnt xdg-open dmidecode decode-dimms hwinfo lshw smartctl; do
    printf '#!/bin/sh\necho "made-up %s"\n' "$p" | stub "$p"; done
printf '#!/bin/sh\necho made-up\n' >"$TMP/srs/sysreport-search"; chmod 755 "$TMP/srs/sysreport-search"
stub mktemp <<S
#!/bin/sh
/usr/bin/env -i PATH=/usr/bin:/bin mktemp -d "$TMP/rootpart.XXXXXX"
S
stub pkexec <<'S'
#!/bin/sh
[ "${DECLINE:-}" = 1 ] && exit 126
d=$(ls -d "$HOME"/sysreports/sysreport-* | tail -1)
[ -n "${PLANT:-}" ] && { ln -s "$PLANT" "$d/dmidecode.txt"; ln -s "$PLANT" "$d/smart.txt"; }
printf '%s\n' "$*" >"$SEEN"
exec "$@"
S
export PATH=$TMP/bin:$PATH SEEN=$TMP/seen LC_ALL=C.UTF-8
run() { ( cd "$TMP" && timeout 60 bash "$TMP/srs/sysreport.sh" >"$TMP/out" 2>&1 ); R=$(ls -d "$HOME"/sysreports/sysreport-* 2>/dev/null | tail -1); }

echo "== the files arrive; a link waiting in the folder"
export HOME=$TMP/home; mkdir "$HOME"; echo precious >"$TMP/target"
PLANT=$TMP/target run
[ "$(cat "$TMP/target")" = precious ] && ok "the link's target is untouched" || bad "target: $(head -c 200 "$TMP/target")"
[ -f "$R/dmidecode.txt" ] && [ ! -L "$R/dmidecode.txt" ] && [ "$(cat "$R/dmidecode.txt")" = "made-up dmidecode" ] && ok "dmidecode.txt is the file" || bad "$(ls -l "$R")"
[ -s "$R/lshw.html" ] && [ -s "$R/hwinfo-all.txt" ] && [ -s "$R/spd-dimms.txt" ] && ok "the other files arrived" || bad "$(ls -l "$R")"
[ ! -e "$R/root-sections-skipped.txt" ] && grep -q dmidecode.txt "$R/index.html" && ok "listed in the index, no note" || bad "note or index: $(cat "$R"/root-sections-skipped.txt 2>/dev/null)"
grep -qF "$HOME" "$SEEN" && bad "the user's path is in the root shell's text" || ok "the user's path is not in the root shell's text"
ls -d "$TMP"/rootpart.* >/dev/null 2>&1 && bad "the root part's folder is left behind" || ok "the root part's folder is gone"

echo "== a home folder named like a command"
export HOME="$TMP/h\$(touch $TMP/PWNED)\"x"; mkdir -p "$HOME"; run
[ ! -e "$TMP/PWNED" ] && [ -s "$R/dmidecode.txt" ] && ok "nothing was run, the files arrived" || bad "PWNED=$(ls "$TMP/PWNED" 2>&1) $(ls "$R")"

echo "== declined"
export HOME=$TMP/home2; mkdir "$HOME"; DECLINE=1 run
[ -s "$R/root-sections-skipped.txt" ] && [ ! -e "$R/dmidecode.txt" ] && [ -s "$R/index.html" ] && ok "a note, no root files, the rest is there" || bad "$(ls "$R")"
[ $fail = 0 ] && echo "sysreport-root-test: passed"
exit $fail
