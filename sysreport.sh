#!/bin/bash
# Full native system report — the thorough-SIV-style dump, from Linux's own data sources.
# Writes a dated folder with an index.html linking each section, then opens it.
set -u
SELF_DIR=$(cd "$(dirname "$0")" && pwd)  # before the cd below
OUT="$HOME/sysreports/sysreport-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$OUT" || exit 1
cd "$OUT" || exit 1

run() { # run <file> <cmd...>
  local f="$1"; shift
  { echo "### $* ###"; "$@"; } >"$f" 2>&1 || echo "(exit $? — may need root, see note in index)" >>"$f"
}

# No-root sections
run inxi.txt            inxi -c 0 -Fxxxzart
run lscpu.txt           lscpu
run cpuid.txt           sh -c 'command -v cpuid >/dev/null && cpuid -1 || echo "cpuid not installed"'
run sensors.txt         sensors -A
run lspci.txt           lspci -vvnn
run lsusb.txt           lsusb -tv
run drm.txt             sh -c 'for d in /sys/class/drm/card*/device; do echo "== $d =="; cat "$d/uevent" 2>/dev/null; done'
run meminfo.txt         cat /proc/meminfo
run lsblk.txt           lsblk -O
run mounts.txt          findmnt -A
run kernel.txt          sh -c 'uname -a; echo; cat /proc/cmdline'
run devices.txt         "$SELF_DIR/sysreport-search" devices  # SIV-style ID resolution

# Root sections via pkexec (one prompt); fall back to non-root note.
# The root part writes only into a folder of its own that nobody else can enter, and sends the files back through a pipe;
# this script, as the user, unpacks them. So root never writes into a folder of the user's (where a link could be waiting),
# and no path of the user's is part of what the root shell runs
if command -v pkexec >/dev/null; then
  pkexec sh -c '
    d=$(mktemp -d /run/srs-sysreport.XXXXXX 2>/dev/null) || d=$(mktemp -d /tmp/srs-sysreport.XXXXXX) || exit 1
    trap "cd /; rm -rf \"$d\"" EXIT
    trap "exit 130" HUP INT TERM
    cd "$d" || exit 1
    dmidecode            > dmidecode.txt      2>&1
    command -v decode-dimms >/dev/null && decode-dimms > spd-dimms.txt 2>&1
    hwinfo --all         > hwinfo-all.txt     2>&1
    lshw -html           > lshw.html          2>&1
    for n in /dev/nvme?n1 /dev/sd?; do
      [ -e "$n" ] && { echo "===== $n ====="; smartctl -x "$n"; } >> smart.txt 2>&1
    done
    tar -cf - -- *
  ' | tar -xf - --no-same-owner 2>/dev/null
  st=("${PIPESTATUS[@]}")
  if [ "${st[0]}" != 0 ] || [ "${st[1]}" != 0 ]; then
    echo "the root part did not finish (declined, or an error) — root sections (dmidecode, SPD, hwinfo, lshw, SMART) skipped or incomplete" > root-sections-skipped.txt
  fi
fi

# Build index.html
{
  echo "<!doctype html><meta charset=utf-8><title>System Report $(date)</title>"
  echo "<style>body{font:14px system-ui;margin:2rem;max-width:60rem}a{display:block;padding:.2rem 0}h1{font-size:1.3rem}</style>"
  echo "<h1>System Report — $(hostname) — $(date)</h1>"
  for f in lshw.html *.txt; do [ -e "$f" ] && echo "<a href=\"$f\">$f</a>"; done
} > index.html

command -v xdg-open >/dev/null && xdg-open "$OUT/index.html" >/dev/null 2>&1 &
echo "Report written to: $OUT"
echo "Search it with: sysreport-search find PATTERN   (or: sysreport-search id VVVV:DDDD)"
