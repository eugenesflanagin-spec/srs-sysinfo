#!/bin/sh
# tests/pcie_fixtures/make-fixtures.sh - writes the made-up /sys trees of the PCIe power-saving summary's unit test
# (pcie_pm.c, tests/x3d_unit.c, Task 37). The trees are committed; the test reads them and never runs this script. Run it
# again (from the source folder: sh tests/pcie_fixtures/make-fixtures.sh) only to change a fixture, then commit the result.
#
# Shaped like the real files: /sys/bus/pci/devices/<0000:bb:dd.f>/power/control ("auto" / "on"),
# /sys/module/pcie_aspm/parameters/policy (the choices with the one in use in brackets), <dev>/link/l1_aspm etc. ("0" / "1").
# The real devices/ entries are links into /sys/devices; plain folders here. Git keeps no empty folder, so the test makes
# the empty link/ folders itself (as the kernel shows them when the BIOS kept ASPM control).
#
#   desktop    56 devices, 29 "auto", 27 "on"; policy "default"; every device has an EMPTY link/ folder (made by the test)
#   links      6 devices, 4 "auto", 2 "on"; policy "powersupersave"; 5 link/ folders: 0000:00:01.0 l1 on, 0000:00:01.1
#              l1 on, 0000:00:01.2 l1 off (l0s on), 0000:00:01.3 empty (made by the test), 0000:00:01.4 clkpm only;
#              0000:00:01.5 has none
#   no-policy  3 devices, 1 "auto", 1 "on", 1 without power/control; no pcie_aspm module folder; no link/ folders
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -eu
cd "$(dirname "$0")"
for t in desktop links no-policy; do rm -rf "$t"; done

dev() {   # dev TREE NAME CONTROL
    mkdir -p "$1/sys/bus/pci/devices/$2/power"
    [ -z "$3" ] || printf '%s\n' "$3" >"$1/sys/bus/pci/devices/$2/power/control"
}
policy() {   # policy TREE TEXT
    mkdir -p "$1/sys/module/pcie_aspm/parameters"
    printf '%s\n' "$2" >"$1/sys/module/pcie_aspm/parameters/policy"
}
lnk() {   # lnk TREE NAME FILE VALUE
    mkdir -p "$1/sys/bus/pci/devices/$2/link"
    printf '%s\n' "$4" >"$1/sys/bus/pci/devices/$2/link/$3"
}

i=0
while [ $i -lt 56 ]; do
    b=$((i / 8)); d=$((i % 8))
    if [ $i -lt 29 ]; then c=auto; else c=on; fi
    dev desktop "$(printf '0000:%02x:%02x.0' $b $d)" $c
    i=$((i + 1))
done
policy desktop "[default] performance powersave powersupersave "

dev links 0000:00:01.0 auto; lnk links 0000:00:01.0 l1_aspm 1; lnk links 0000:00:01.0 l0s_aspm 0; lnk links 0000:00:01.0 clkpm 1
dev links 0000:00:01.1 auto; lnk links 0000:00:01.1 l1_aspm 1
dev links 0000:00:01.2 auto; lnk links 0000:00:01.2 l1_aspm 0; lnk links 0000:00:01.2 l0s_aspm 1
dev links 0000:00:01.3 on
dev links 0000:00:01.4 auto; lnk links 0000:00:01.4 clkpm 0
dev links 0000:00:01.5 on
policy links "default performance powersave [powersupersave] "

dev no-policy 0000:00:00.0 auto
dev no-policy 0000:00:01.0 on
dev no-policy 0000:00:02.0 ""
