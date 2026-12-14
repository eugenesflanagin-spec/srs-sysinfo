#!/bin/bash
# Fresh-container install + read-only checks for srs-sysinfo
# (run by test-in-container.sh as: docker run -e KIND=arch|deb|rpm -e VER=x.y.z -v pkgs:/pkgs -v packaging:/pkg IMAGE bash /pkg/test.sh)
set -u
. /pkg/test-common.sh
install_pkgs
for b in srs-gui sysreport-search srs-root srs-sysreport; do
  command -v $b >/dev/null && echo "OK installed: $(command -v $b)" || fail "missing $b"
done
check_ldd /usr/bin/srs-gui /usr/bin/sysreport-search
run_cmd "sysreport-search --help" sysreport-search --help
run_cmd "sysreport-search --version" sysreport-search --version
sysreport-search --version 2>&1 | head -1 | grep -q "^sysreport-search ${VER} " && echo "OK version ${VER}" || fail "--version is not ${VER}"
run_cmd "srs-gui --help" srs-gui --help
run_cmd "srs-gui --version" srs-gui --version
ls -lL /usr/share/hwdata/pci.ids /usr/share/hwdata/usb.ids 2>&1

# 3.1: the explanations of Problems and errors are compiled in (no data folder is installed): the installed program
# loads every entry and explains a real sample line from data/explain (EXPLAIN_N / _ID / _LINE: test-in-container.sh)
echo "--- the built-in explanations (Problems and errors)"
out=$(sysreport-search explain --entries 2>&1); rc=$?
n=$(printf '%s\n' "$out" | sed -nE 's/^([0-9]+) explanations \(.*/\1/p' | tail -1)
if [ $rc -ne 0 ] || [ -z "$n" ]; then fail "explain --entries: exit $rc: $(printf '%s\n' "$out" | tail -1)"
elif [ -z "${EXPLAIN_N:-}" ]; then fail "explain --entries: $n explanations, but no expected count was given (EXPLAIN_N)"
elif [ "$n" != "$EXPLAIN_N" ]; then fail "explain --entries: $n explanations, data/explain has $EXPLAIN_N"
else echo "OK explain --entries: $n explanations (data/explain has $EXPLAIN_N)"; fi
if [ -z "${EXPLAIN_LINE:-}" ] || [ -z "${EXPLAIN_ID:-}" ]; then fail "no sample line given (EXPLAIN_LINE / EXPLAIN_ID)"
else
  out=$(sysreport-search explain --line "$EXPLAIN_LINE" 2>&1); rc=$?
  if [ $rc -eq 0 ] && grep -q "^  Explained: .*\[$EXPLAIN_ID\]\$" <<<"$out" && ! grep -q 'does not know this line' <<<"$out"; then
    echo "OK explain --line '$EXPLAIN_LINE': $(grep -m1 '^  Explained: ' <<<"$out" | sed 's/^ *//')"
    echo "   in plain words: $(grep -A1 '^  In plain words' <<<"$out" | tail -1 | sed 's/^ *//')"
  else fail "explain --line '$EXPLAIN_LINE' (exit $rc) is not explained as $EXPLAIN_ID"; printf '%s\n' "$out" | head -8; fi
fi
[ -s /usr/share/srs-sysinfo/power-zip-rates.tsv ] && echo "OK power-zip-rates.tsv" || fail "missing /usr/share/srs-sysinfo/power-zip-rates.tsv"

echo "--- benchmark commands (help only, and the not-started path; nothing is measured)"
for c in bench ipi latency pi crypto prime cachemem storage os-latency compute work net gpu gpu-burn gpu-compare; do
  sysreport-search $c --help >/dev/null 2>&1 && echo "OK $c --help" || fail "$c --help"
done
# no terminal and no --yes: every benchmark must refuse to start (exit 2), on any distro
for c in "compute" "work" "net" "gpu" "gpu-burn" "gpu-compare"; do
  out=$(sysreport-search $c </dev/null 2>&1); rc=$?
  [ $rc -eq 2 ] && echo "OK $c without a terminal: not started (${out%%$'\n'*})" || fail "$c without a terminal: exit $rc"
done
# the optional libraries are loaded at run time: missing ones (libvulkan, zlib, libcurl ...) must give a plain
# message, never a crash. gpu --list exits 0 with devices or 2 with the reason
out=$(sysreport-search gpu --list 2>&1); rc=$?
{ [ $rc -eq 0 ] || [ $rc -eq 2 ]; } && echo "OK gpu --list (exit $rc): ${out%%$'\n'*}" || fail "gpu --list exit $rc"
out=$(sysreport-search gpu-burn --list --backend vulkan 2>&1); rc=$?
[ $rc -eq 0 ] && echo "OK gpu-burn --list --backend vulkan: ${out%%$'\n'*}" || fail "gpu-burn --list --backend vulkan exit $rc"

echo "--- user guide"
D=/usr/share/doc/srs-sysinfo
pdf=$D/SRS-User-Guide.pdf html=$D/html/SRS-User-Guide.html
[ -f "$pdf" ] && [ "$(head -c5 "$pdf")" = "%PDF-" ] && echo "OK real PDF: $pdf ($(stat -c %s "$pdf") bytes)" || fail "$pdf missing or not a PDF"
[ -e "$pdf.gz" ] && fail "$pdf.gz exists (compressed)"
[ -f "$html" ] && grep -qi '<html' "$html" && echo "OK html: $html ($(stat -c %s "$html") bytes)" || fail "$html missing or not HTML"
[ -e "$html.gz" ] && fail "$html.gz exists (compressed)"
for f in USER-GUIDE.md CLI-REFERENCE.md GLOSSARY.md README.md CHANGELOG.md EVIDENCE.md; do
  [ -f "$D/$f" ] && echo "OK $D/$f" || fail "missing $D/$f"
done
ls $D/CHECKLIST.tsv* >/dev/null 2>&1 && echo "OK $(ls $D/CHECKLIST.tsv*)" || fail "missing CHECKLIST.tsv"
n=$(ls $D/SECTIONS/*.md 2>/dev/null | wc -l); [ "$n" -gt 0 ] && echo "OK SECTIONS/*.md: $n" || fail "no SECTIONS/*.md"
n=$(ls $D/images/*.png 2>/dev/null | wc -l); [ "$n" -gt 0 ] && echo "OK images/*.png: $n" || fail "no images/*.png"
z=$(find $D -name '*.gz' | tr '\n' ' '); echo "compressed files in $D: ${z:-none}"
# every image the HTML guide references must exist
for img in $(grep -o 'src="\.\./images/[^"]*"' "$html" | sed 's/^src="\.\.\///; s/"$//' | sort -u); do
  [ -f "$D/$img" ] || fail "html references missing $D/$img"
done
echo "OK html image references resolve"
run_cmd "sysreport-search guide sensors --print" sysreport-search guide sensors --print
sysreport-search guide sensors --print 2>&1 | grep -E "^Command .*($D/SRS-User-Guide\.pdf|$D/html/SRS-User-Guide\.html)#" >/dev/null \
  && echo "OK guide command points at the installed guide" || fail "guide --print does not point at $D"
[ -f /usr/share/applications/srs-user-guide.desktop ] && echo "OK srs-user-guide.desktop" || fail "missing srs-user-guide.desktop"

echo "--- desktop-file-validate"
if [ "$KIND" = arch ]; then pacman -S --noconfirm --needed desktop-file-utils >/dev/null 2>&1
elif [ "$KIND" = deb ]; then apt-get install -y -q --no-install-recommends desktop-file-utils >/dev/null 2>&1
elif command -v dnf >/dev/null; then dnf -y -q install desktop-file-utils >/dev/null 2>&1
else zypper -n -q install --no-recommends desktop-file-utils >/dev/null 2>&1; fi
if command -v desktop-file-validate >/dev/null; then
  for f in /usr/share/applications/srs-*.desktop; do
    out=$(desktop-file-validate "$f" 2>&1); rc=$?
    [ $rc -eq 0 ] && echo "OK desktop-file-validate $(basename $f)${out:+ ($out)}" || { fail "desktop-file-validate $f"; echo "$out"; }
  done
else echo "(desktop-file-validate not available)"; fi
# 4.2 part D: each menu entry's icon is installed (srs-benchmark, srs-burnin, srs-sysreport: links to srs.png) or is a
# theme-standard name (the User Guide's application-pdf)
for f in /usr/share/applications/srs-*.desktop; do
  i=$(sed -n 's/^Icon=//p' "$f")
  if [ "$i" = application-pdf ]; then echo "OK icon $i of $(basename $f) (theme-standard)"
  elif [ -f "/usr/share/icons/hicolor/256x256/apps/$i.png" ]; then echo "OK icon $i of $(basename $f)"
  else fail "icon '$i' of $f is not in /usr/share/icons/hicolor/256x256/apps"; fi
done

# RTM review L82: SRS's GPU service is in every package, is never switched on by installing, and removing the package
# runs its hook (srs-burnerd --remove for a set-up service) without an error. Last, because it removes the package.
echo "--- SRS's GPU service (srs-burnerd)"
B=/usr/lib/srs/srs-burnerd
[ -x $B ] && echo "OK installed: $B" || fail "missing $B"
for u in srs-burnerd.socket srs-burnerd.service; do
  f=$(ls /usr/lib/systemd/system/$u /lib/systemd/system/$u 2>/dev/null | head -1)
  [ -n "$f" ] && echo "OK unit: $f" || fail "missing unit $u"
done
for m in man1/srs-gui.1 man1/sysreport-search.1 man1/srs-sysreport.1 man1/srs-root.1; do
  ls /usr/share/man/$m* >/dev/null 2>&1 && zcat -f /usr/share/man/$m* 2>/dev/null | head -1 | grep -q "\"srs-sysinfo ${VER}\"" \
    && echo "OK man page $m (srs-sysinfo ${VER})" || fail "man page $m missing or not stamped ${VER}"
done
ls /usr/share/man/man8/srs-burnerd.8* >/dev/null 2>&1 && echo "OK man page: $(ls /usr/share/man/man8/srs-burnerd.8*)" || fail "missing srs-burnerd.8"
zcat -f /usr/share/man/man8/srs-burnerd.8* 2>/dev/null | head -1 | grep -q "\"srs-sysinfo ${VER}\"" && echo "OK srs-burnerd.8 says srs-sysinfo ${VER}" \
  || fail "srs-burnerd.8 does not say srs-sysinfo ${VER}: $(zcat -f /usr/share/man/man8/srs-burnerd.8* 2>/dev/null | head -1)"
run_cmd "srs-burnerd --version" $B --version
$B --version 2>&1 | grep -q "^srs-burnerd (SRS) ${VER}," && echo "OK srs-burnerd version ${VER}" || fail "srs-burnerd --version is not ${VER}"
run_cmd "srs-burnerd --help" $B --help
# installing never switches it on: no enable link, no settings file
links=$(find /etc/systemd/system -name 'srs-burnerd*' 2>/dev/null | tr '\n' ' ')
[ -z "$links" ] && echo "OK not switched on by installing (no srs-burnerd link in /etc/systemd/system)" || fail "installing switched srs-burnerd on: $links"
[ ! -e /etc/srs-burner ] && echo "OK no /etc/srs-burner after installing" || fail "/etc/srs-burner exists after installing"
# a set-up service as --setup would leave it (made up: nothing is started here), then the removal
mkdir -p /etc/srs-burner /etc/systemd/system/srs-burnerd.service.d /var/lib/srs-burnerd
printf 'allowed_uids = 1000\nagreement = 1\n' >/etc/srs-burner/srs-burnerd.conf
printf 'voltage_floor_mv = -130\n' >/etc/srs-burner/limits.conf
printf '[Service]\nPrivateDevices=no\n' >/etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf
chmod 700 /var/lib/srs-burnerd; printf 'uid = 1000\n' >/var/lib/srs-burnerd/boot-profile
if [ "$KIND" = arch ]; then pacman -R --noconfirm srs-sysinfo >/tmp/remove.log 2>&1; rc=$?
elif [ "$KIND" = deb ]; then apt-get remove -y -q srs-sysinfo >/tmp/remove.log 2>&1; rc=$?
elif command -v dnf >/dev/null; then dnf -y remove srs-sysinfo >/tmp/remove.log 2>&1; rc=$?
else zypper -n remove srs-sysinfo >/tmp/remove.log 2>&1; rc=$?; fi
echo "--- removing the package (exit $rc)"; grep -i "srs" /tmp/remove.log | head -20
[ $rc -eq 0 ] && echo "OK removed with the distro package manager" || { fail "removing the package: exit $rc"; tail -20 /tmp/remove.log; }
# (the package manager may not pass the hook's words through: the files decide, the words are only noted)
grep -q "srs-burnerd --remove" /tmp/remove.log && echo "OK the hook said it runs srs-burnerd --remove" || echo "note: the hook's words are not in the package manager's output"
[ ! -e /etc/systemd/system/srs-burnerd.service.d/50-srs-nvidia.conf ] && echo "OK the NVIDIA drop-in is gone" || fail "the NVIDIA drop-in stayed"
[ ! -e /etc/srs-burner/srs-burnerd.conf ] && [ ! -e /var/lib/srs-burnerd/boot-profile ] && echo "OK the settings file and the start-up profile are gone" || fail "the settings file or the start-up profile stayed"
[ -f /etc/srs-burner/limits.conf ] && echo "OK the limits file stays" || fail "the limits file was removed"
grep -q "kept: /etc/srs-burner" /tmp/remove.log && echo "OK the removal says the limits file stays" || echo "note: 'kept: /etc/srs-burner' is not in the package manager's output"
[ ! -e /usr/lib/srs ] && echo "OK /usr/lib/srs is gone" || fail "/usr/lib/srs stayed: $(ls -A /usr/lib/srs 2>&1)"
if [ "$KIND" = deb ]; then
  apt-get purge -y -q srs-sysinfo >/tmp/purge.log 2>&1; rc=$?
  [ $rc -eq 0 ] && [ ! -e /etc/srs-burner ] && [ ! -e /var/lib/srs-burnerd ] && echo "OK apt purge deleted /etc/srs-burner and /var/lib/srs-burnerd" \
    || { fail "apt purge: exit $rc"; ls -la /etc/srs-burner /var/lib/srs-burnerd 2>&1; tail -10 /tmp/purge.log; }
fi
finish
