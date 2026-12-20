#!/bin/sh
# tests/battery_fixtures/make-fixtures.sh - writes the made-up /sys/class/power_supply trees of the battery list's check
# (sec_sensors.c's [battery] item, rendered by tests/x3d_unit.c, Task 37). The trees are committed; the test reads them and
# never runs this script. Run it again (from the source folder: sh tests/battery_fixtures/make-fixtures.sh) only to change a
# fixture, then commit the result. All values are made up; the file names are the kernel's standard power_supply names.
#
#   laptop   AC (Mains, online) and BAT0 (Battery) with the kernel's charge limits: charge_control_start_threshold 75,
#            charge_control_end_threshold 80, charge_behaviour "[auto] inhibit-charge force-discharge"
#   desktop  a wireless mouse's battery only (scope Device), without any charge-limit file
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -eu
cd "$(dirname "$0")"
for t in laptop desktop; do rm -rf "$t"; done

w() {   # w TREE SUPPLY FILE VALUE
    mkdir -p "$1/sys/class/power_supply/$2"
    printf '%s\n' "$4" >"$1/sys/class/power_supply/$2/$3"
}

w laptop AC type Mains
w laptop AC online 1
w laptop BAT0 type Battery
w laptop BAT0 status "Not charging"
w laptop BAT0 capacity 78
w laptop BAT0 technology Li-ion
w laptop BAT0 manufacturer MadeUp
w laptop BAT0 model_name "MadeUp 5000"
w laptop BAT0 serial_number 12345
w laptop BAT0 cycle_count 112
w laptop BAT0 energy_now 39000000
w laptop BAT0 energy_full 50000000
w laptop BAT0 energy_full_design 57000000
w laptop BAT0 charge_control_start_threshold 75
w laptop BAT0 charge_control_end_threshold 80
w laptop BAT0 charge_behaviour "[auto] inhibit-charge force-discharge"

w desktop hidpp_battery_0 type Battery
w desktop hidpp_battery_0 scope Device
w desktop hidpp_battery_0 status Discharging
w desktop hidpp_battery_0 capacity_level Normal
w desktop hidpp_battery_0 model_name "MadeUp Mouse"
