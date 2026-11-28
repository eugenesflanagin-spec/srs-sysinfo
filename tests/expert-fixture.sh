# tests/expert-fixture.sh - sourced by the expert pages' tests (SRS 3.0): ex_fixture ROOT HOME builds a made-up "/" for
# SRS Burner's expert pages - an RDNA 4 card (made-up ids of an RX 9070 series card, its firmware version, the
# power-management block's IP version 14.0.3, the Big Top's gpu_metrics and hwmon fixture of a real card, two firmware I2C
# adapters by NAME), a sleeping RDNA 3 card, an NVIDIA card, the board's own SMBus adapter, firmware files (dated with
# touch: only their dates are ever looked at), DMI, motherboard sensors labelled VRM, the kernel's debug folder, and
# srs-root's list in the made-up home. And BAIT: ROOT/dev/i2c-0, -4 and -5 as plain files that SRS must never open
# (the tests trace every program with strace).
#
# Variants (environment): EX_FW=new|old|updates|custom|none|window|epoch|future|y2024  EX_DBG=closed|patched|stock|many|none
# EX_ROOTDATA=0|1  EX_KICKER=1 (card0 is a 0x7551 rev c8 card: the "kicker" firmware file)  EX_IP2=1 (card0 has the
# firmware block 14.0.2: smu_14_0_2.bin)  EX_BTIME=<this start of the PC, seconds; default now>
# 3.0 phase 12 triple check: EX_I2CHW=1 adds hwmon chips that must NOT be read - an mp2975 regulator controller on the
# board's I2C bus (sys/devices/.../i2c-0/0-0040, labels "VRM temp" and "VRM vout", as reviewer 2 built it) and a chip on
# card0's own I2C adapter (i2c-4/4-0020) - plus card0's own amdgpu hwmon in /sys/class/hwmon and four dangling hwmon
# links (RTM review M8); EX_ODD=1 gives the board
# a VRM sensor whose label is not UTF-8 and holds a C1 control byte (0x9b); EX_DBG=many has card0's debug folder under its
# minor number, its render number and its PCI name, and two folders whose names are not addresses; EX_PSU=1 adds a power
# supply on USB (corsairpsu, "vrm temp") and a made-up USB device with a "VRM pump" label (RTM review L45: never read)
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
ex_src=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
ex_fixture() {
    local R=$1 H=$2 SRC=$ex_src F D C N P
    [ -d "$R" ] && chmod -R u+rwX "$R" 2>/dev/null; rm -rf "$R"; mkdir -p "$R"
    F=$SRC/tests/gpu_top_fixtures/rx9070xt/sys/devices/pci0000:00/0000:00:01.1/0000:01:00.0/0000:02:00.0/0000:03:00.0
    D=$R/sys/devices/pci0000:00/0000:00:01.1/0000:03:00.0
    mkdir -p "$D/power" "$D/fw_version" "$D/ip_discovery/die/0/MP1/0" "$D/hwmon/hwmon3" "$D/i2c-4" "$D/i2c-5" "$R/sys/class/drm/card0"
    printf '0x1002\n' >"$D/vendor"
    if [ "${EX_KICKER:-0}" = 1 ]; then printf '0x7551\n' >"$D/device"; printf '0xc8\n' >"$D/revision"; else printf '0x7550\n' >"$D/device"; printf '0xc0\n' >"$D/revision"; fi
    printf '0x1234\n' >"$D/subsystem_vendor"; printf '0x5678\n' >"$D/subsystem_device"
    printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:03:00.0\n' >"$D/uevent"; printf 'active\n' >"$D/power/runtime_status"
    printf '0x00685000\n' >"$D/fw_version/smc_fw_version"
    printf '14\n' >"$D/ip_discovery/die/0/MP1/0/major"; printf '0\n' >"$D/ip_discovery/die/0/MP1/0/minor"; printf '%s\n' "$([ "${EX_IP2:-0}" = 1 ] && echo 2 || echo 3)" >"$D/ip_discovery/die/0/MP1/0/revision"
    cp "$F/gpu_metrics" "$F/pp_power_profile_mode" "$F/pp_dpm_sclk" "$F/pp_dpm_mclk" "$F/power_dpm_force_performance_level" "$D/"
    cp "$F"/hwmon/*/* "$D/hwmon/hwmon3/" 2>/dev/null
    printf 'AMDGPU SMU 0\n' >"$D/i2c-4/name"; printf 'AMDGPU SMU 1\n' >"$D/i2c-5/name"
    ln -s ../../../devices/pci0000:00/0000:00:01.1/0000:03:00.0 "$R/sys/class/drm/card0/device"
    # the board's own SMBus (never listed) and the I2C adapters' sysfs entries
    mkdir -p "$R/sys/devices/pci0000:00/0000:00:14.0/i2c-0" "$R/sys/bus/i2c/devices"
    printf 'SMBus PIIX4 adapter port 0 at 0b00\n' >"$R/sys/devices/pci0000:00/0000:00:14.0/i2c-0/name"
    ln -s ../../../devices/pci0000:00/0000:00:14.0/i2c-0 "$R/sys/bus/i2c/devices/i2c-0"
    ln -s ../../../devices/pci0000:00/0000:00:01.1/0000:03:00.0/i2c-4 "$R/sys/bus/i2c/devices/i2c-4"
    ln -s ../../../devices/pci0000:00/0000:00:01.1/0000:03:00.0/i2c-5 "$R/sys/bus/i2c/devices/i2c-5"
    # BAIT: device files a VRM tool would open (never opened: the strace check)
    mkdir -p "$R/dev"; for N in 0 4 5; do printf 'BAIT - never open\n' >"$R/dev/i2c-$N"; done
    # a sleeping RDNA 3 card and an NVIDIA card
    C=$R/sys/devices/pci0000:00/0000:00:03.1/0000:0b:00.0
    mkdir -p "$C/power" "$C/fw_version" "$C/ip_discovery/die/0/MP1/0" "$R/sys/class/drm/card1"
    printf '0x1002\n' >"$C/vendor"; printf '0x744c\n' >"$C/device"; printf '0xc8\n' >"$C/revision"
    printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=0000:0b:00.0\n' >"$C/uevent"; printf 'suspended\n' >"$C/power/runtime_status"
    printf '0x004e5300\n' >"$C/fw_version/smc_fw_version"
    printf '13\n' >"$C/ip_discovery/die/0/MP1/0/major"; printf '0\n' >"$C/ip_discovery/die/0/MP1/0/minor"; printf '0\n' >"$C/ip_discovery/die/0/MP1/0/revision"
    printf 'BAIT asleep\n' >"$C/gpu_metrics"
    ln -s ../../../devices/pci0000:00/0000:00:03.1/0000:0b:00.0 "$R/sys/class/drm/card1/device"
    N=$R/sys/devices/pci0000:00/0000:00:03.2/0000:0c:00.0
    mkdir -p "$N/power" "$R/sys/class/drm/card2"
    printf '0x10de\n' >"$N/vendor"; printf '0x2684\n' >"$N/device"; printf '0xa1\n' >"$N/revision"
    printf 'DRIVER=nvidia\nPCI_SLOT_NAME=0000:0c:00.0\n' >"$N/uevent"; printf 'active\n' >"$N/power/runtime_status"
    ln -s ../../../devices/pci0000:00/0000:00:03.2/0000:0c:00.0 "$R/sys/class/drm/card2/device"
    # the GPU firmware files (stat only)
    mkdir -p "$R/lib/firmware/amdgpu" "$R/proc/sys/kernel" "$R/sys/module/firmware_class/parameters"
    printf '7.4.0-made-up\n' >"$R/proc/sys/kernel/osrelease"; printf 'cpu  1 2 3 4\nbtime %s\n' "${EX_BTIME:-$(date +%s)}" >"$R/proc/stat"; printf '\n' >"$R/sys/module/firmware_class/parameters/path"
    case ${EX_FW:-new} in
        new) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2026-10-22 07:33 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        old) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2025-11-11 12:00 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        updates) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2026-10-22 07:33 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"
                 mkdir -p "$R/lib/firmware/updates/amdgpu"; printf 'X' >"$R/lib/firmware/updates/amdgpu/smu_14_0_3.bin"; touch -d '2025-06-20 10:00 UTC' "$R/lib/firmware/updates/amdgpu/smu_14_0_3.bin" ;;
        custom) mkdir -p "$R/opt/fw/amdgpu"; printf '/opt/fw\n' >"$R/sys/module/firmware_class/parameters/path"
                printf 'X' >"$R/opt/fw/amdgpu/smu_14_0_3.bin.xz"; touch -d '2025-01-02 10:00 UTC' "$R/opt/fw/amdgpu/smu_14_0_3.bin.xz" ;;
        window) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2025-11-25 08:00 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        epoch) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '1970-01-01 00:00:00 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        future) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2099-01-01 00:00 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        y2024) printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst"; touch -d '2024-06-01 00:00 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" ;;
        none) ;;
    esac
    if [ "${EX_IP2:-0}" = 1 ]; then printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_2.bin.zst"; touch -d '2026-10-22 07:33 UTC' "$R/lib/firmware/amdgpu/smu_14_0_2.bin.zst"; fi
    if [ "${EX_KICKER:-0}" = 1 ]; then printf 'X' >"$R/lib/firmware/amdgpu/smu_14_0_3_kicker.bin.zst"; touch -d '2026-10-22 07:33 UTC' "$R/lib/firmware/amdgpu/smu_14_0_3_kicker.bin.zst"; fi
    printf 'X' >"$R/lib/firmware/amdgpu/smu_13_0_0.bin"; touch -d '2026-10-22 07:33 UTC' "$R/lib/firmware/amdgpu/smu_13_0_0.bin"
    # DMI and the motherboard's sensors
    mkdir -p "$R/sys/class/dmi/id" "$R/sys/class/hwmon/hwmon7" "$R/sys/class/hwmon/hwmon8"
    printf 'Made-Up Boards Inc.\n' >"$R/sys/class/dmi/id/board_vendor"; printf 'MU-X870 TEST\n' >"$R/sys/class/dmi/id/board_name"
    P=$R/sys/class/hwmon/hwmon7
    printf 'asusec\n' >"$P/name"; printf 'VRM\n' >"$P/temp1_label"; printf '45000\n' >"$P/temp1_input"
    printf 'CPU\n' >"$P/temp2_label"; printf '50000\n' >"$P/temp2_input"; printf 'VRM HS\n' >"$P/fan2_label"; printf '1200\n' >"$P/fan2_input"
    printf 'nvme\n' >"$R/sys/class/hwmon/hwmon8/name"; printf 'Composite\n' >"$R/sys/class/hwmon/hwmon8/temp1_label"; printf '33850\n' >"$R/sys/class/hwmon/hwmon8/temp1_input"
    if [ "${EX_ODD:-0}" = 1 ]; then printf 'VRM \351tage\233\n' >"$P/in1_label"; printf '1100\n' >"$P/in1_input"; fi
    if [ "${EX_I2CHW:-0}" = 1 ]; then
        # an I2C regulator controller (never read: reading its sensors would make its driver talk over the bus)
        I=$R/sys/devices/pci0000:00/0000:00:14.0/i2c-0/0-0040
        mkdir -p "$I/hwmon/hwmon9" "$R/sys/bus/i2c/drivers/mp2975"
        ln -s ../../../../../bus/i2c/drivers/mp2975 "$I/driver"; ln -s ../.. "$I/hwmon/hwmon9/device"
        printf 'mp2975\n' >"$I/hwmon/hwmon9/name"; printf 'VRM temp\n' >"$I/hwmon/hwmon9/temp1_label"; printf '61000\n' >"$I/hwmon/hwmon9/temp1_input"
        printf 'VRM vout\n' >"$I/hwmon/hwmon9/in1_label"; printf '1100\n' >"$I/hwmon/hwmon9/in1_input"
        ln -s ../../devices/pci0000:00/0000:00:14.0/i2c-0/0-0040/hwmon/hwmon9 "$R/sys/class/hwmon/hwmon9"
        # a chip on card0's own I2C adapter
        I=$D/i2c-4/4-0020
        mkdir -p "$I/hwmon/hwmon10" "$R/sys/bus/i2c/drivers/ir35217"
        ln -s ../../../../../../bus/i2c/drivers/ir35217 "$I/driver"; ln -s ../.. "$I/hwmon/hwmon10/device"
        printf 'ir35217\n' >"$I/hwmon/hwmon10/name"; printf 'VRM gfx\n' >"$I/hwmon/hwmon10/temp1_label"; printf '55000\n' >"$I/hwmon/hwmon10/temp1_input"
        ln -s ../../devices/pci0000:00/0000:00:01.1/0000:03:00.0/i2c-4/4-0020/hwmon/hwmon10 "$R/sys/class/hwmon/hwmon10"
        # card0's own sensors in /sys/class/hwmon (the card's part: not listed, not read here)
        printf 'amdgpu\n' >"$D/hwmon/hwmon3/name"
        ln -s ../../devices/pci0000:00/0000:00:01.1/0000:03:00.0/hwmon/hwmon3 "$R/sys/class/hwmon/hwmon3"
        # RTM review M8: hwmon links whose device is gone (unplugged, rebound between the folder list and the look) - left
        # alone and NOT listed (before: the "not read" list got a stale or uninitialised entry)
        for N in 1 2 11 12; do ln -s ../../devices/pci0000:00/0000:00:08.1/gone-$N/hwmon/hwmon$N "$R/sys/class/hwmon/hwmon$N"; done
    fi
    if [ "${EX_PSU:-0}" = 1 ]; then
        # RTM review L45: other devices' sensors labelled VRM - a power supply on USB (corsair-psu labels temp1 "vrm temp")
        # and a made-up USB device: chips on USB are NOT read (the owner's call, 2026-11-28), only listed
        I=$R/sys/devices/pci0000:00/0000:00:14.0/usb1/1-4/1-4:1.0/0003:1B1C:1C08.0001
        mkdir -p "$I/hwmon/hwmon13" "$R/sys/bus/hid/drivers/corsair-psu"; ln -s ../.. "$I/hwmon/hwmon13/device"
        ln -s ../../../../../../../bus/hid/drivers/corsair-psu "$I/driver"
        printf 'corsairpsu\n' >"$I/hwmon/hwmon13/name"; printf 'vrm temp\n' >"$I/hwmon/hwmon13/temp1_label"; printf '38250\n' >"$I/hwmon/hwmon13/temp1_input"
        ln -s ../../devices/pci0000:00/0000:00:14.0/usb1/1-4/1-4:1.0/0003:1B1C:1C08.0001/hwmon/hwmon13 "$R/sys/class/hwmon/hwmon13"
        I=$R/sys/devices/pci0000:00/0000:00:14.0/usb3/3-1/3-1:1.0
        mkdir -p "$I/hwmon/hwmon14"; ln -s ../.. "$I/hwmon/hwmon14/device"
        printf 'madeupfan\n' >"$I/hwmon/hwmon14/name"; printf 'VRM pump\n' >"$I/hwmon/hwmon14/temp1_label"; printf '31000\n' >"$I/hwmon/hwmon14/temp1_input"
        ln -s ../../devices/pci0000:00/0000:00:14.0/usb3/3-1/3-1:1.0/hwmon/hwmon14 "$R/sys/class/hwmon/hwmon14"
    fi
    # the kernel's debug folder
    case ${EX_DBG:-closed} in
        closed) mkdir -p "$R/sys/kernel/debug/dri/0"; chmod 000 "$R/sys/kernel/debug" ;;
        patched) mkdir -p "$R/sys/kernel/debug/dri/0" "$R/sys/kernel/debug/dri/0000:03:00.0"; printf 'amdgpu dev=0000:03:00.0 unique=0000:03:00.0\n' >"$R/sys/kernel/debug/dri/0/name"
                 : >"$R/sys/kernel/debug/dri/0/amdgpu_firmware_info"; : >"$R/sys/kernel/debug/dri/0/amdgpu_soft_min_sclk"; : >"$R/sys/kernel/debug/dri/0/amdgpu_soft_min_max_sclk"; chmod 000 "$R/sys/kernel/debug/dri/0/amdgpu_soft_min_sclk" "$R/sys/kernel/debug/dri/0/amdgpu_soft_min_max_sclk" ;;
        stock) mkdir -p "$R/sys/kernel/debug/dri/0"; printf 'amdgpu dev=0000:03:00.0 unique=0000:03:00.0\n' >"$R/sys/kernel/debug/dri/0/name"; : >"$R/sys/kernel/debug/dri/0/amdgpu_firmware_info" ;;
        many) for N in 0 128 0000:03:00.0 'zz:zz:zz.z' '`id`:11:11.1'; do
                  mkdir -p "$R/sys/kernel/debug/dri/$N"; printf 'amdgpu dev=0000:03:00.0 unique=0000:03:00.0\n' >"$R/sys/kernel/debug/dri/$N/name"
                  : >"$R/sys/kernel/debug/dri/$N/amdgpu_firmware_info"; : >"$R/sys/kernel/debug/dri/$N/amdgpu_soft_min_sclk"; : >"$R/sys/kernel/debug/dri/$N/amdgpu_soft_min_max_sclk"
                  chmod 000 "$R/sys/kernel/debug/dri/$N/name" "$R/sys/kernel/debug/dri/$N/amdgpu_soft_min_sclk" "$R/sys/kernel/debug/dri/$N/amdgpu_soft_min_max_sclk"
              done
              mkdir -p "$R/sys/class/drm/renderD128"; ln -s ../../../devices/pci0000:00/0000:00:01.1/0000:03:00.0 "$R/sys/class/drm/renderD128/device" ;;
        none) ;;
    esac
    rm -rf "$H/.cache/srs/root"
    if [ "${EX_ROOTDATA:-0}" = 1 ]; then
        mkdir -p "$H/.cache/srs/root"
        printf '# names only\n0000:03:00.0 amdgpu_soft_min_max_sclk\n0000:0b:00.0 -\n' >"$H/.cache/srs/root/dri-debugfs.txt"
        printf 'Thu Nov 26 10:00:00 UTC 2026\n' >"$H/.cache/srs/root/collected.txt"
        touch -d '2026-11-26 10:00 UTC' "$H/.cache/srs/root/dri-debugfs.txt"
    fi
}
