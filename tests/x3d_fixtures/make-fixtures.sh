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
# Every x86 cpuinfo carries its "cpu family" line (4.3 final review F1: Run on wants family 25 or higher - Zen 3 and
# later, one L3 cache per CCD): 25 for the 7800X3D, 26 for the 9950-series trees, 6 for Intel. Three trees for that rule:
#   zen2-1ccd-2l3       a Ryzen 5 3600 shape: family 23, ONE CCD with two L3 caches of 16 MB (3 cores each) - no Run on
#   zen2-2ccd-4l3       a Ryzen 9 3900X shape: family 23, two CCDs with four L3 caches of 16 MB (3 cores each) - no Run on
#   strix-2l3           a Strix Point shape (Ryzen AI 9 HX 370): family 26, one piece of silicon with two L3 groups (16 MB
#                       for 4 cores, 8 MB for 8 cores) - Run on is offered as "CCD 0 / CCD 1" (a known limit of 4.3)
#   no-l3               4 CPUs without a cache/index3 folder (a CPU with no L3 cache at all; final review F7)
#
# The amd-pstate extras (Task 30, stream F5). Neither file is in a released kernel; the shapes follow the public patch
# series ("[PATCH v6 1/5] cpufreq/amd-pstate: Add dynamic energy performance preference"; "[PATCH v4 06/12] amd-pstate:
# Add sysfs support for floor_freq and floor_count"; the July 2026 rework that makes "dynamic" a value of
# energy_performance_preference). Every tree is an amd-pstate PC (status, policies with affected_cpus and an EPP):
#   pstate-extras       16 CPUs; amd_pstate/dynamic_epp "enabled"; amd_pstate_floor_freq 3000000 (kHz) on every policy
#   pstate-floor-mixed  8 CPUs; policy0/dynamic_epp "0" (the documented path, no global file); floors 3000000 on CPUs
#                       0, 1, 3 and 3500000 on CPUs 2, 4, 5, 6 - policy5 has no affected_cpus (CPU 5 by its number),
#                       CPU 6's floor only in cpu6/cpufreq/ (the fallback); CPU 7 has none
#   pstate-none         4 CPUs, amd-pstate without either extra (EPP "balance_performance"): nothing is shown
#   pstate-epp-dynamic  4 CPUs; no dynamic_epp file, policy0's energy_performance_preference is "dynamic" (the rework)
#   pstate-shared-policy  2 CPUs in one policy (affected_cpus "0 1"); policy0/dynamic_epp "1"; floor 2000000
#   pstate-dyn-unknown  2 CPUs; amd_pstate/dynamic_epp holds a value SRS does not know ("auto"): "not readable"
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

# cpuinfo <root> <threads> <vendor> <model name> <cpu family>   (the kernel's order: vendor_id, cpu family, model name)
cpuinfo() {
    mkdir -p "$1/proc"
    : > "$1/proc/cpuinfo"
    i=0
    while [ "$i" -lt "$2" ]; do
        printf 'processor\t: %d\nvendor_id\t: %s\ncpu family\t: %s\nmodel name\t: %s\n\n' "$i" "$3" "$5" "$4" >> "$1/proc/cpuinfo"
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
         arm-no-model-name arm-2l3-no-model-name pstate-extras pstate-floor-mixed pstate-none pstate-epp-dynamic \
         pstate-shared-policy pstate-dyn-unknown zen2-1ccd-2l3 zen2-2ccd-4l3 strix-2l3 no-l3; do rm -rf "./$f"; done

r=1ccd-7800x3d
i=0
while [ "$i" -lt 16 ]; do cpu "$r" "$i" 0 98304K 0-15 $((i % 8)); i=$((i + 1)); done
cpuinfo "$r" 16 AuthenticAMD "AMD Ryzen 7 7800X3D 8-Core Processor" 25
prefcore "$r" enabled
switch_drv "$r" cache

r=2ccd-9950x3d
two_ccd "$r" 98304K 32768K 31
cpuinfo "$r" 31 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor" 26
prefcore "$r" disabled
switch_drv "$r" cache

r=2ccd-vcache-second
two_ccd "$r" 32768K 98304K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor" 26
prefcore "$r" enabled
mkdir -p "$r/sys/bus/platform/drivers/amd_x3d_vcache" "$r/sys/devices/platform/AMDI0101:00"
: > "$r/sys/bus/platform/drivers/amd_x3d_vcache/uevent"
printf 'frequency\n' > "$r/sys/devices/platform/AMDI0101:00/amd_x3d_mode"

r=2ccd-9950x3d2
two_ccd "$r" 98304K 98304K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D2 16-Core Processor" 26
prefcore "$r" enabled
switch_drv "$r" cache

r=2ccd-9950
two_ccd "$r" 32768K 32768K
rm -rf "$r/sys/devices/system/cpu/cpu7"
cpu "$r" 7 0 32768K 0-7,16-23 7 offline-keep
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X 16-Core Processor" 26
prefcore "$r" enabled

r=intel
i=0
while [ "$i" -lt 32 ]; do
    if [ "$i" -lt 16 ]; then core=$((i / 2)); else core=$((i - 8)); fi
    cpu "$r" "$i" 0 36864K 0-31 "$core"
    i=$((i + 1))
done
cpuinfo "$r" 32 GenuineIntel "Intel(R) Core(TM) i9-14900K" 6

r=no-driver
two_ccd "$r" 98304K 32768K
cpuinfo "$r" 32 AuthenticAMD "AMD Ryzen 9 9950X3D 16-Core Processor" 26
prefcore "$r" enabled

r=xeon-big-l3
i=0
while [ "$i" -lt 8 ]; do cpu "$r" "$i" 0 107520K 0-7 $((i / 2)); i=$((i + 1)); done
cpuinfo "$r" 8 GenuineIntel "Intel(R) Xeon(R) Platinum 8480+" 6

r=xeon-2socket
i=0
while [ "$i" -lt 8 ]; do
    if [ "$i" -lt 4 ]; then id=0; list=0-3; else id=1; list=4-7; fi
    cpu "$r" "$i" "$id" 107520K "$list" $((i / 2))
    i=$((i + 1))
done
cpuinfo "$r" 8 GenuineIntel "Intel(R) Xeon(R) Platinum 8480+" 6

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

r=zen2-1ccd-2l3
i=0
while [ "$i" -lt 12 ]; do
    core=$((i % 6))
    if [ "$core" -lt 3 ]; then cpu "$r" "$i" 0 16384K 0-2,6-8 "$core"; else cpu "$r" "$i" 1 16384K 3-5,9-11 "$core"; fi
    i=$((i + 1))
done
cpuinfo "$r" 12 AuthenticAMD "AMD Ryzen 5 3600 6-Core Processor" 23

r=zen2-2ccd-4l3
i=0
while [ "$i" -lt 24 ]; do
    core=$((i % 12)); id=$((core / 3))
    cpu "$r" "$i" "$id" 16384K "$((id * 3))-$((id * 3 + 2)),$((id * 3 + 12))-$((id * 3 + 14))" "$core"
    i=$((i + 1))
done
cpuinfo "$r" 24 AuthenticAMD "AMD Ryzen 9 3900X 12-Core Processor" 23

r=strix-2l3
i=0
while [ "$i" -lt 24 ]; do
    core=$((i % 12))
    if [ "$core" -lt 4 ]; then cpu "$r" "$i" 0 16384K 0-3,12-15 "$core"; else cpu "$r" "$i" 1 8192K 4-11,16-23 "$core"; fi
    i=$((i + 1))
done
cpuinfo "$r" 24 AuthenticAMD "AMD Ryzen AI 9 HX 370 w/ Radeon 890M" 26

r=no-l3
i=0
while [ "$i" -lt 4 ]; do
    mkdir -p "$r/sys/devices/system/cpu/cpu$i/topology"
    [ "$i" = 0 ] || printf '1\n' > "$r/sys/devices/system/cpu/cpu$i/online"
    printf '%s\n' "$i" > "$r/sys/devices/system/cpu/cpu$i/topology/core_id"
    i=$((i + 1))
done
cpuinfo "$r" 4 GenuineIntel "Intel(R) Core(TM)2 Quad CPU Q6600 @ 2.40GHz" 6

# pstate_cpus <root> <n>: cpu0..n-1 (no "online" file for cpu0), amd_pstate status "active", prefcore "enabled"
pstate_cpus() {
    i=0
    while [ "$i" -lt "$2" ]; do
        mkdir -p "$1/sys/devices/system/cpu/cpu$i"
        [ "$i" = 0 ] || printf '1\n' > "$1/sys/devices/system/cpu/cpu$i/online"
        i=$((i + 1))
    done
    mkdir -p "$1/sys/devices/system/cpu/amd_pstate"
    printf 'active\n' > "$1/sys/devices/system/cpu/amd_pstate/status"
    printf 'enabled\n' > "$1/sys/devices/system/cpu/amd_pstate/prefcore"
}

# policy <root> <n> <affected_cpus|-> <epp> [floor kHz]: cpufreq/policyN of the amd-pstate-epp driver
policy() {
    d="$1/sys/devices/system/cpu/cpufreq/policy$2"
    mkdir -p "$d"
    [ "$3" = - ] || printf '%s\n' "$3" > "$d/affected_cpus"
    printf 'amd-pstate-epp\n' > "$d/scaling_driver"
    printf '%s\n' "$4" > "$d/energy_performance_preference"
    printf 'default performance balance_performance balance_power power\n' > "$d/energy_performance_available_preferences"
    [ -z "${5:-}" ] || printf '%s\n' "$5" > "$d/amd_pstate_floor_freq"
}

r=pstate-extras
pstate_cpus "$r" 16
printf 'enabled\n' > "$r/sys/devices/system/cpu/amd_pstate/dynamic_epp"
i=0
while [ "$i" -lt 16 ]; do policy "$r" "$i" "$i" balance_performance 3000000; i=$((i + 1)); done

r=pstate-floor-mixed
pstate_cpus "$r" 8
policy "$r" 0 0 balance_performance 3000000
printf '0\n' > "$r/sys/devices/system/cpu/cpufreq/policy0/dynamic_epp"
policy "$r" 1 1 balance_performance 3000000
policy "$r" 2 2 balance_performance 3500000
policy "$r" 3 3 balance_performance 3000000
policy "$r" 4 4 balance_performance 3500000
policy "$r" 5 - balance_performance 3500000
policy "$r" 6 6 balance_performance
mkdir -p "$r/sys/devices/system/cpu/cpu6/cpufreq"
printf '3500000\n' > "$r/sys/devices/system/cpu/cpu6/cpufreq/amd_pstate_floor_freq"
policy "$r" 7 7 balance_performance

r=pstate-none
pstate_cpus "$r" 4
i=0
while [ "$i" -lt 4 ]; do policy "$r" "$i" "$i" balance_performance; i=$((i + 1)); done

r=pstate-epp-dynamic
pstate_cpus "$r" 4
policy "$r" 0 0 dynamic
i=1
while [ "$i" -lt 4 ]; do policy "$r" "$i" "$i" dynamic; i=$((i + 1)); done

r=pstate-shared-policy
pstate_cpus "$r" 2
policy "$r" 0 "0 1" balance_performance 2000000
printf '1\n' > "$r/sys/devices/system/cpu/cpufreq/policy0/dynamic_epp"

r=pstate-dyn-unknown
pstate_cpus "$r" 2
printf 'auto\n' > "$r/sys/devices/system/cpu/amd_pstate/dynamic_epp"
policy "$r" 0 0 balance_performance
policy "$r" 1 1 balance_performance

echo "x3d fixtures written in $here"
