#!/bin/sh
# tests/runcond_fixtures/make-fixtures.sh - writes the made-up /sys and /etc trees of the run conditions unit test
# (tests/runcond_unit.c, Task 34). The trees are committed; the test reads them and never runs this script. Run it again
# (from the source folder: sh tests/runcond_fixtures/make-fixtures.sh) only to change a fixture, then commit the result.
#
# Every tree is made up and shaped like the real files (kHz clocks, "[always] madvise never", the sched_ext ops name with
# its version and target, cpu0 without an "online" file). The THP file sits at its real path; the test points
# SRS_TEST_THP_DIR at that folder.
#
#   normal      16 CPUs (8 cores), amd-pstate-epp active, governor performance, EPP performance, boost on, scaling range
#               426189-5053000 kHz (the highest rounded 377 kHz below cpuinfo_max_freq 5053377: within the 1 % margin),
#               tuned cachyos-gaming (and /run/tuned/tuned.pid: tuned runs), sched_ext lavd, THP always
#   boost-off   normal with boost 0: cpuinfo_max_freq and scaling_max_freq fall to the nominal 4200000
#   min-locked  normal with scaling_min_freq 5053000: the lowest clock raised to the highest (pinned at full speed: no
#               warning, the author's cachyos-gaming shape)
#   pinned-low  normal with scaling_min_freq = scaling_max_freq = 3000000 (pinned, and capped below 5053377)
#   max-capped  normal with scaling_max_freq 3000000 (the CPU can reach 5053377)
#   powersave   amd-pstate passive (driver "amd-pstate", no EPP file), governor powersave
#   no-tuned    normal with an empty /etc/tuned/active_profile (tuned off)
#   tuned-stopped  normal with active_profile still "cachyos-gaming" but no /run/tuned/tuned.pid (tuned stopped: the
#               file keeps the last profile)
#   no-scx      an Intel PC: 8 CPUs, intel_pstate (no amd_pstate folder, no cpufreq/boost; intel_pstate/no_turbo 0),
#               governor powersave, EPP balance_performance on CPUs 0-5 and performance on 6-7, range 800000-5400000,
#               sched_ext state "disabled", no tuned folder, THP madvise
#   intel-no-turbo  an Intel PC whose turbo is off: 4 CPUs, intel_pstate active, intel_pstate/no_turbo 1 (what the kernel
#               shows when turbo is switched off in the firmware or by hand, and on a CPU that has no turbo at all),
#               governor powersave, EPP balance_performance, range 800000-2000000, no sched_ext, no tuned, THP madvise
#   intel-passive-no-turbo  the same PC with intel_pstate in passive mode: the kernel then names the driver
#               intel_cpufreq; governor schedutil, no EPP file, no_turbo 1
#   storage     normal plus /sys/block/nvme0n1/queue/scheduler "none mq-deadline kyber [adios] bfq"
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"

w() { mkdir -p "$(dirname "$1")"; printf '%s\n' "$2" > "$1"; }

# pc <root> <threads> <driver> <governor> <epp or -> <smin> <smax> <cinfo_min> <cinfo_max>: <threads>/2 cores, 2 threads each
pc() {
    r=$1; n=$2; cores=$(($2 / 2)); i=0
    while [ "$i" -lt "$n" ]; do
        c="$r/sys/devices/system/cpu/cpu$i"
        mkdir -p "$c/topology"
        [ "$i" = 0 ] || w "$c/online" 1
        w "$c/topology/core_id" $((i % cores))
        p="$r/sys/devices/system/cpu/cpufreq/policy$i"
        w "$p/scaling_driver" "$3"
        w "$p/scaling_governor" "$4"
        [ "$5" = - ] || w "$p/energy_performance_preference" "$5"
        w "$p/scaling_min_freq" "$6"
        w "$p/scaling_max_freq" "$7"
        w "$p/cpuinfo_min_freq" "$8"
        w "$p/cpuinfo_max_freq" "$9"
        i=$((i + 1))
    done
}
amd() { w "$1/sys/devices/system/cpu/amd_pstate/status" "$2"; w "$1/sys/devices/system/cpu/cpufreq/boost" "$3"; }
# tuned <root> <profile>: tuned running (its pid file) with that profile
tuned() { w "$1/etc/tuned/active_profile" "$2"; w "$1/run/tuned/tuned.pid" 4242; }
scx() { w "$1/sys/kernel/sched_ext/state" "$2"; [ -z "${3:-}" ] || w "$1/sys/kernel/sched_ext/root/ops" "$3"; }
thp() { w "$1/sys/kernel/mm/transparent_hugepage/enabled" "$2"; }

for f in normal boost-off min-locked pinned-low max-capped powersave no-tuned tuned-stopped no-scx intel-no-turbo intel-passive-no-turbo storage; do rm -rf "./$f"; done

# normal <root> [boost] [smin] [smax] [cinfo_max]
normal() {
    pc "$1" 16 amd-pstate-epp performance performance "${3:-426189}" "${4:-5053000}" 426189 "${5:-5053377}"
    amd "$1" active "${2:-1}"
    tuned "$1" cachyos-gaming
    scx "$1" enabled lavd_1.1.4_x86_64_unknown_linux_gnu
    thp "$1" "[always] madvise never"
}
normal normal
normal boost-off 0 426189 4200000 4200000
normal min-locked 1 5053000 5053377
normal pinned-low 1 3000000 3000000
normal max-capped 1 426189 3000000
normal no-tuned
: > no-tuned/etc/tuned/active_profile
normal tuned-stopped
rm -r tuned-stopped/run
normal storage
w storage/sys/block/nvme0n1/queue/scheduler "none mq-deadline kyber [adios] bfq"

pc powersave 16 amd-pstate powersave - 426189 5053377 426189 5053377
amd powersave passive 1
tuned powersave cachyos-gaming
scx powersave enabled lavd_1.1.4_x86_64_unknown_linux_gnu
thp powersave "[always] madvise never"

pc no-scx 8 intel_pstate powersave balance_performance 800000 5400000 800000 5400000
for i in 6 7; do w "no-scx/sys/devices/system/cpu/cpufreq/policy$i/energy_performance_preference" performance; done
w no-scx/sys/devices/system/cpu/intel_pstate/status active
w no-scx/sys/devices/system/cpu/intel_pstate/no_turbo 0
scx no-scx disabled
thp no-scx "always [madvise] never"

pc intel-no-turbo 4 intel_pstate powersave balance_performance 800000 2000000 800000 2000000
w intel-no-turbo/sys/devices/system/cpu/intel_pstate/status active
w intel-no-turbo/sys/devices/system/cpu/intel_pstate/no_turbo 1
scx intel-no-turbo disabled
thp intel-no-turbo "always [madvise] never"

pc intel-passive-no-turbo 4 intel_cpufreq schedutil - 800000 2000000 800000 2000000
w intel-passive-no-turbo/sys/devices/system/cpu/intel_pstate/status passive
w intel-passive-no-turbo/sys/devices/system/cpu/intel_pstate/no_turbo 1
scx intel-passive-no-turbo disabled
thp intel-passive-no-turbo "always [madvise] never"
