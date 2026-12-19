#!/bin/sh
# tests/x3d_fixtures/make-fixtures.sh - writes the made-up /sys and /proc trees of the X3D V-Cache panel's unit test
# (tests/x3d_unit.c, Task 25). The trees are committed; the test reads them and never runs this script. Run it again
# (from the source folder: sh tests/x3d_fixtures/make-fixtures.sh) only to change a fixture, then commit the result.
#
# Every tree is made up and shaped like the real files (sizes like "98304K", lists like "0-7,16-23", no "online" file
# for cpu0, an offline CPU without its cache and topology folders). The amd_x3d_vcache paths follow x3d-toggle's
# src/sysfs.c and src/daemon/modes.c (GPL-3.0-or-later, https://github.com/X3D-Toggle/x3d-toggle-main): facts only.
#
#   1ccd-7800x3d        one CCD, 96 MB, 16 threads; switch "cache" under the driver's folder; preferred cores on
#   2ccd-9950x3d        two CCDs, 96 MB on CCD 0 + 32 MB on CCD 1; switch "cache"; preferred cores off;
#                       CPU 31 offline (online = 0, no cache / topology folders)
#   2ccd-vcache-second  two CCDs, 32 MB on CCD 0 + 96 MB on CCD 1; switch "frequency" under /sys/devices/platform/AMDI0101:00
#                       (the driver's folder holds no device); preferred cores on
#   2ccd-9950x3d2       two CCDs, 96 MB on both; switch "cache"
#   2ccd-9950           not X3D: 32 MB on both, no driver; CPU 7 offline with its cache folder left (online = 0)
#   intel               an Intel CPU, one 36 MB L3 for all 32 threads, no amd_pstate folder
#   no-driver           a two-CCD X3D chip (96 MB + 32 MB) without the amd_x3d_vcache driver
#   xeon-big-l3         the model-name check: an Intel Xeon with one 105 MB L3 (8 threads) - not V-Cache
#   xeon-2socket        two 105 MB L3 caches of an Intel two-socket server (4 threads each) - not V-Cache
#   no-cpuinfo          one 96 MB L3 (8 threads) and no /proc/cpuinfo: the L3 rule alone - V-Cache
#   arm-no-model-name   an arm64 CPU (Grace-like): one 114 MB L3 (8 threads), /proc/cpuinfo without "model name" or
#                       "vendor_id" lines (arm64 kernels print "CPU implementer" ...) - not V-Cache
#   arm-2l3-no-model-name  the same with two equal 114 MB L3 caches (Grace-Grace-like, 4 threads each) - not V-Cache
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"

# cpu <root> <n> <l3 id> <l3 size> <shared_cpu_list> <core_id> [offline|offline-keep]
cpu() {
    d="$1/sys/devices/system/cpu/cpu$2"
    mkdir -p "$d"
    case "${7:-}" in
        offline) printf '0\n' > "$d/online"; return ;;
        offline-keep) printf '0\n' > "$d/online" ;;
        *) [ "$2" = 0 ] || printf '1\n' > "$d/online" ;;
    esac
    mkdir -p "$d/cache/index3" "$d/topology"
    printf '%s\n' "$3" > "$d/cache/index3/id"
    printf '%s\n' "$4" > "$d/cache/index3/size"
    printf '%s\n' "$5" > "$d/cache/index3/shared_cpu_list"
    printf '%s\n' "$6" > "$d/topology/core_id"
}

# cpuinfo <root> <threads> <vendor> <model name>
cpuinfo() {
    mkdir -p "$1/proc"
    : > "$1/proc/cpuinfo"
    i=0
    while [ "$i" -lt "$2" ]; do
        printf 'processor\t: %d\nvendor_id\t: %s\nmodel name\t: %s\n\n' "$i" "$3" "$4" >> "$1/proc/cpuinfo"
        i=$((i + 1))
    done
}

# cpuinfo_arm <root> <threads>: the arm64 kernel's format (no "model name", no "vendor_id")
cpuinfo_arm() {
    mkdir -p "$1/proc"
    : > "$1/proc/cpuinfo"
    i=0
    while [ "$i" -lt "$2" ]; do
        printf 'processor\t: %d\nBogoMIPS\t: 2000.00\nFeatures\t: fp asimd evtstrm aes pmull sha1 sha2 crc32 atomics\nCPU implementer\t: 0x41\nCPU architecture: 8\nCPU variant\t: 0x0\nCPU part\t: 0xd4f\nCPU revision\t: 0\n\n' "$i" >> "$1/proc/cpuinfo"
        i=$((i + 1))
    done
}

prefcore() { mkdir -p "$1/sys/devices/system/cpu/amd_pstate"; printf '%s\n' "$2" > "$1/sys/devices/system/cpu/amd_pstate/prefcore"; }

# switch_drv <root> <value>: the switch under the driver's folder (the device link is a folder here)
switch_drv() {
    d="$1/sys/bus/platform/drivers/amd_x3d_vcache"
    mkdir -p "$d/AMDI0101:00"
    : > "$d/uevent"
    printf '%s\n' "$2" > "$d/AMDI0101:00/amd_x3d_mode"
}

# two_ccd <root> <ccd0 size> <ccd1 size> [offline cpu]: 16 cores / 32 threads, CCD 0 = cores 0-7, CCD 1 = cores 8-15
two_ccd() {
    i=0
    while [ "$i" -lt 32 ]; do
        core=$((i % 16))
        if [ "$core" -lt 8 ]; then id=0; sz=$2; list="0-7,16-23"; else id=1; sz=$3; list="8-15,24-31"; fi
        if [ "${4:-}" = 31 ] && [ "$id" = 1 ]; then list="8-15,24-30"; fi
        if [ "${4:-}" = "$i" ]; then cpu "$1" "$i" "$id" "$sz" "$list" "$core" offline
        else cpu "$1" "$i" "$id" "$sz" "$list" "$core"; fi
        i=$((i + 1))
    done
}

for f in 1ccd-7800x3d 2ccd-9950x3d 2ccd-vcache-second 2ccd-9950x3d2 2ccd-9950 intel no-driver xeon-big-l3 xeon-2socket no-cpuinfo \
         arm-no-model-name arm-2l3-no-model-name; do rm -rf "./$f"; done

r=1ccd-7800x3d
i=0
while [ "$i" -lt 16 ]; do cpu "$r" "$i" 0 98304K 0-15 $((i % 8)); i=$((i + 1)); done
cpuinfo "$r" 16 AuthenticAMD "AMD Ryzen 7 7800X3D 8-Core Processor"
prefcore "$r" enabled
switch_drv "$r" cache

r=2ccd-9950x3d
two_ccd "$r" 98304K 32768K 31
cpuinfo "$r" 31 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor"
prefcore "$r" disabled
switch_drv "$r" cache

r=2ccd-vcache-second
two_ccd "$r" 32768K 98304K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor"
prefcore "$r" enabled
mkdir -p "$r/sys/bus/platform/drivers/amd_x3d_vcache" "$r/sys/devices/platform/AMDI0101:00"
: > "$r/sys/bus/platform/drivers/amd_x3d_vcache/uevent"
printf 'frequency\n' > "$r/sys/devices/platform/AMDI0101:00/amd_x3d_mode"

r=2ccd-9950x3d2
two_ccd "$r" 98304K 98304K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D2 16-Core Processor"
prefcore "$r" enabled
switch_drv "$r" cache

r=2ccd-9950
two_ccd "$r" 32768K 32768K
rm -rf "$r/sys/devices/system/cpu/cpu7"
cpu "$r" 7 0 32768K 0-7,16-23 7 offline-keep
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X 16-Core Processor"
prefcore "$r" enabled

r=intel
i=0
while [ "$i" -lt 32 ]; do
    if [ "$i" -lt 16 ]; then core=$((i / 2)); else core=$((i - 8)); fi
    cpu "$r" "$i" 0 36864K 0-31 "$core"
    i=$((i + 1))
done
cpuinfo "$r" 32 GenuineIntel "Intel(R) Core(TM) i9-14900K"

r=no-driver
two_ccd "$r" 98304K 32768K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor"
prefcore "$r" enabled

r=xeon-big-l3
i=0
while [ "$i" -lt 8 ]; do cpu "$r" "$i" 0 107520K 0-7 $((i / 2)); i=$((i + 1)); done
cpuinfo "$r" 8 GenuineIntel "Intel(R) Xeon(R) Platinum 8480+"

r=xeon-2socket
i=0
while [ "$i" -lt 8 ]; do
    if [ "$i" -lt 4 ]; then id=0; list=0-3; else id=1; list=4-7; fi
    cpu "$r" "$i" "$id" 107520K "$list" $((i / 2))
    i=$((i + 1))
done
cpuinfo "$r" 8 GenuineIntel "Intel(R) Xeon(R) Platinum 8480+"

r=no-cpuinfo
i=0
while [ "$i" -lt 8 ]; do cpu "$r" "$i" 0 98304K 0-7 $((i % 4)); i=$((i + 1)); done

r=arm-no-model-name
i=0
while [ "$i" -lt 8 ]; do cpu "$r" "$i" 0 116736K 0-7 "$i"; i=$((i + 1)); done
cpuinfo_arm "$r" 8

r=arm-2l3-no-model-name
i=0
while [ "$i" -lt 8 ]; do
    if [ "$i" -lt 4 ]; then id=0; list=0-3; else id=1; list=4-7; fi
    cpu "$r" "$i" "$id" 116736K "$list" "$i"
    i=$((i + 1))
done
cpuinfo_arm "$r" 8

echo "x3d fixtures written in $here"
