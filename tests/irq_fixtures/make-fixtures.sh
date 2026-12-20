#!/bin/sh
# tests/irq_fixtures/make-fixtures.sh - writes the made-up /proc trees and /proc/interrupts samples of "Where interrupts
# land" (irq_map.c; tests/x3d_unit.c, Task 26). The trees are committed; the test reads them and never runs this script.
# Run it again (from the source folder: sh tests/irq_fixtures/make-fixtures.sh) only to change a fixture, then commit.
#
# Every file is made up and shaped like the kernel's: /proc/interrupts with a "CPUn" header (an offline CPU has no
# column), numbered lines (count per CPU column, chip, hardware IRQ + type, action names) and the per-CPU lines (NMI, LOC,
# CAL, TLB, ERR, MIS), /proc/irq/N/smp_affinity_list and effective_affinity_list, /proc/<pid>/comm.
#
#   16cpu         16 CPUs: an amdgpu GPU (most on CPU 5), its HDMI audio, two xhci_hcd USB controllers, an NVMe drive
#                 with 17 queues (nvme0q0 .. nvme0q16, nvme0q4 on CPU 3 the busiest), an igc-style network card with
#                 4 TxRx queues plus its own vector, iwlwifi, the IO-APIC lines; irqbalance runs (pid 1234)
#   4cpu-offline  4 of 8 CPUs online: the header has CPU0 CPU1 CPU4 CPU5 only; no irqbalance (a process called
#                 "irqbalancer" does not count)
#   no-effective  an old kernel: no effective_affinity_list anywhere, no "IR-" prefix, "PCI-MSI 524288-edge" style;
#                 IRQ 41 has no /proc/irq/41 folder at all
#   note/         16-CPU /proc/interrupts samples 10 s apart for the per-core note: before, and one "after" per case
#   fake-systemctl  the stand-in for "systemctl is-active irqbalance.service" (SRS_TEST_SYSTEMCTL); not written here
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
cd "$here"

# interrupts <file> <cpu list "0 1 4 5"> : reads the lines from stdin and writes a /proc/interrupts
#   numbered:  IRQ|chip|hwirq-type|names|cpu=count cpu=count ...
#   per-CPU:   LOC|-|-|Local timer interrupts|cpu=count ... (or "*=count" for every CPU)
interrupts() {
    mkdir -p "$(dirname "$1")"
    awk -v cpus="$2" -F'|' '
        BEGIN { n = split(cpus, c, " "); printf "    "; for (i = 1; i <= n; i++) printf " %10s", "CPU" c[i]; printf "\n" }
        {
            delete v; all = ""
            m = split($5, kv, " ")
            for (j = 1; j <= m; j++) { split(kv[j], p, "="); if (p[1] == "*") all = p[2]; else v[p[1]] = p[2] }
            printf "%4s:", $1
            for (i = 1; i <= n; i++) printf " %10s", (c[i] in v) ? v[c[i]] : (all != "" ? all : 0)
            if ($2 == "-") printf "   %s\n", $4
            else printf "  %-24s %-10s %s\n", $2, $3, $4
        }' > "$1"
}

# aff <root> <irq> <smp_affinity_list> [effective_affinity_list]
aff() {
    mkdir -p "$1/proc/irq/$2"
    printf '%s\n' "$3" > "$1/proc/irq/$2/smp_affinity_list"
    if [ $# -ge 4 ]; then printf '%s\n' "$4" > "$1/proc/irq/$2/effective_affinity_list"; fi
}

# comm <root> <pid> <name>
comm() { mkdir -p "$1/proc/$2"; printf '%s\n' "$3" > "$1/proc/$2/comm"; }

rm -rf 16cpu 4cpu-offline no-effective note

# ---- 16cpu ----
{
    echo '0|IR-IO-APIC|2-edge|timer|0=44'
    echo '1|IR-IO-APIC|1-edge|i8042|0=1200'
    echo '8|IR-IO-APIC|8-edge|rtc0|'
    echo '9|IR-IO-APIC|9-fasteoi|acpi|0=310'
    echo '24|IR-PCI-MSI-0000:00:01.1|0-edge|PCIe PME|0=2'
    echo '27|IR-PCI-MSI-0000:0e:00.3|0-edge|xhci_hcd|2=88000'
    echo '28|IR-PCI-MSI-0000:03:00.0|0-edge|amdgpu|5=990000 6=10000'
    echo '29|IR-PCI-MSI-0000:03:00.1|0-edge|snd_hda_intel:card0|7=4500'
    echo '30|IR-PCI-MSIX-0000:01:00.0|0-edge|nvme0q0|0=60'
    q=1
    while [ "$q" -le 16 ]; do
        cnt=2000; [ "$q" = 4 ] && cnt=400000
        echo "$((30 + q))|IR-PCI-MSIX-0000:01:00.0|$q-edge|nvme0q$q|$((q - 1))=$cnt"
        q=$((q + 1))
    done
    echo '47|IR-PCI-MSIX-0000:05:00.0|1-edge|enp5s0-TxRx-0|8=30000'
    echo '48|IR-PCI-MSIX-0000:05:00.0|2-edge|enp5s0-TxRx-1|9=20000'
    echo '49|IR-PCI-MSIX-0000:05:00.0|3-edge|enp5s0-TxRx-2|10=10000'
    echo '50|IR-PCI-MSIX-0000:05:00.0|4-edge|enp5s0-TxRx-3|11=5000'
    echo '51|IR-PCI-MSIX-0000:05:00.0|0-edge|enp5s0|8=12'
    echo '52|IR-PCI-MSI-0000:0f:00.3|0-edge|xhci_hcd|12=7000'
    echo '53|IR-PCI-MSIX-0000:06:00.0|0-edge|iwlwifi:default_queue|13=900'
    echo 'NMI|-|-|Non-maskable interrupts|*=3'
    echo 'LOC|-|-|Local timer interrupts|*=5000000'
    echo 'CAL|-|-|Function call interrupts|*=7000'
    echo 'TLB|-|-|TLB shootdowns|*=900'
} | interrupts 16cpu/proc/interrupts "0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15"
printf 'ERR:          0\nMIS:          0\n' >> 16cpu/proc/interrupts
for i in 0 1 8 9 24; do aff 16cpu "$i" 0-15 0; done
aff 16cpu 27 0-15 2
aff 16cpu 28 0-15 5
aff 16cpu 29 0-15 7
aff 16cpu 30 0-15 0
q=1
while [ "$q" -le 16 ]; do aff 16cpu "$((30 + q))" "$((q - 1))" "$((q - 1))"; q=$((q + 1)); done
aff 16cpu 47 0-15 8
aff 16cpu 48 0-15 9
aff 16cpu 49 0-15 10
aff 16cpu 50 0-15 11
aff 16cpu 51 0-15 8
aff 16cpu 52 0-15 12
aff 16cpu 53 0-15 13
comm 16cpu 1 systemd
comm 16cpu 1234 irqbalance

# ---- 4cpu-offline: CPUs 2, 3, 6, 7 offline ----
{
    echo '0|IR-IO-APIC|2-edge|timer|0=20'
    echo '28|IR-PCI-MSI-0000:03:00.0|0-edge|amdgpu|1=500'
    echo '30|IR-PCI-MSIX-0000:01:00.0|0-edge|nvme0q0|0=10'
    echo '31|IR-PCI-MSIX-0000:01:00.0|1-edge|nvme0q1|4=7000'
    echo '32|IR-PCI-MSIX-0000:01:00.0|2-edge|nvme0q2|5=3000'
    echo 'NMI|-|-|Non-maskable interrupts|*=0'
    echo 'LOC|-|-|Local timer interrupts|*=800000'
} | interrupts 4cpu-offline/proc/interrupts "0 1 4 5"
aff 4cpu-offline 0 0-1,4-5 0
aff 4cpu-offline 28 0-1,4-5 1
aff 4cpu-offline 30 0-1,4-5 0
aff 4cpu-offline 31 4 4
aff 4cpu-offline 32 5 5
comm 4cpu-offline 1 systemd
comm 4cpu-offline 88 irqbalancer

# ---- no-effective: an old kernel ----
{
    echo '0|IO-APIC|2-edge|timer|0=10'
    echo '16|IO-APIC|16-fasteoi|ehci_hcd:usb1|1=300'
    echo '40|PCI-MSI|524288-edge|nvme0q0|0=5'
    echo '41|PCI-MSI|524289-edge|nvme0q1|2=900'
    echo 'LOC|-|-|Local timer interrupts|*=1000'
} | interrupts no-effective/proc/interrupts "0 1 2 3 4 5 6 7"
aff no-effective 0 0-7
aff no-effective 16 0-7
aff no-effective 40 0-7
comm no-effective 1 init

# ---- note/: 10 s apart; nvme0q1 .. nvme0q8 on CPUs 0 .. 7 (nvme0q4 on CPU 3), amdgpu on CPU 5 ----
# sample <name> <timer cpu3> <amdgpu cpu5> <q1> .. <q8> <LOC cpu3>
sample() {
    f=note/$1
    t3=$2 gpu=$3 l3=${12}
    {
        echo "0|IR-IO-APIC|2-edge|timer|0=50 3=$t3"
        echo "28|IR-PCI-MSI-0000:03:00.0|0-edge|amdgpu|5=$gpu"
        echo '30|IR-PCI-MSIX-0000:01:00.0|0-edge|nvme0q0|0=10'
        echo "31|IR-PCI-MSIX-0000:01:00.0|1-edge|nvme0q1|0=$4"
        echo "32|IR-PCI-MSIX-0000:01:00.0|2-edge|nvme0q2|1=$5"
        echo "33|IR-PCI-MSIX-0000:01:00.0|3-edge|nvme0q3|2=$6"
        echo "34|IR-PCI-MSIX-0000:01:00.0|4-edge|nvme0q4|3=$7"
        echo "35|IR-PCI-MSIX-0000:01:00.0|5-edge|nvme0q5|4=$8"
        echo "36|IR-PCI-MSIX-0000:01:00.0|6-edge|nvme0q6|5=$9"
        echo "37|IR-PCI-MSIX-0000:01:00.0|7-edge|nvme0q7|6=${10}"
        echo "38|IR-PCI-MSIX-0000:01:00.0|8-edge|nvme0q8|7=${11}"
        echo '40|IR-PCI-MSI-0000:0e:00.3|0-edge|xhci_hcd|2=500'
        echo 'NMI|-|-|Non-maskable interrupts|*=1'
        echo "LOC|-|-|Local timer interrupts|*=1000 3=$l3"
    } | interrupts "$f" "0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15"
}
#              timer3  gpu5   q1    q2    q3    q4     q5     q6     q7     q8     LOC3
sample before        0  1000   100   100   100   100    100    100    100    100    1000
sample after-41000   0  1000   200   200   200 41100    200    200    200    200   11000   # core 3: 41,000 of 41,700
sample after-5000    0  1000   200   200   200  5100    200    200    200    200   11000   # 500/s: too few
sample after-spread8 0  1000  5225  5225  5225  5225   5225   5225   5225   5225   11000   # 41,000 over 8 cores
sample after-share45 0  1000   100   100   100 41100  12600  12600  12600  12600   11000   # 41,000 of 91,000 (45 %)
sample after-half    0  1000   100   100   100 10100  10100    100    100    100   11000   # exactly 1000/s and 50 %
sample after-below-half 0 1000 100   100   100 10100  10101    100    100    100   11000   # 10,000 of 20,001
sample after-rate9999 0 1000   100   100   100 10099    100    100    100    100   11000   # 999.9/s
sample after-gpu     0 31000   100   100   100   100    100    100    100    100   11000   # GPU on core 5: 30,000
sample after-loc 100000  1000  100   100   100   100    100    100    100    100 1001000   # timer and LOC only
