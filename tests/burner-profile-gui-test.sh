#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-profile-gui-test.sh - the SRS Burner tab's "Profiles" page (SRS 3.0) under Xvfb: the list, Apply...
# (staged on Try a setting, whose own Apply dialog asks; Cancel sends nothing), Save for LACT... (a new file, LACT's
# names refused, LACT's file unchanged), Use at start-up... (the large warning, its tick box, the service keeps it, the
# autostart entry), Stop using at start-up, Import a search result..., Save current values as..., Rename..., the tier,
# Delete... (Enter = Cancel), Import from Tux Burner..., and the page inside a made-up Flatpak. SRS_SHOT_DIR=docs/images
# also saves the guide's screenshots (from the made-up card only).
#
#   tests/burner-profile-gui-test.sh SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: as tests/burner-profile-test.sh (made-up /sys, the service's test build on a scratch socket with the recording
# made-up driver, made-up LACT and Tux Burner files in the throw-away HOME / made-up root). The window runs on Xvfb (its
# own free display, -displayfd) on a PRIVATE D-Bus bus that activates no service (private-bus.sh), with a private
# runtime folder (tests/private-runtime.sh), throw-away HOME and XDG folders, no portal, no Wayland. Before and after every window the test checks
# that no new gvfsd*, xdg-*portal*, kwalletd* or gnome-keyring* process of this user appeared and that the mounts under
# /run/user/UID did not change; it stops on any leak. Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
SRS=${1:-}; GUI=${2:-}; BIN=${3:-${BURNERD_TEST_BIN:-}}; SHIM=${4:-${FAKE_SYSFS_SO:-}}
[ -x "$SRS" ] && [ -x "$GUI" ] && [ -x "$BIN" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-GUI SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
SRS=$(abs "$SRS"); GUI=$(abs "$GUI"); BIN=$(abs "$BIN"); SHIM=$(abs "$SHIM")
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srspg.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srspg.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID= XPID=
cleanup() {
    [ -n "${KEEP_TMP:-}" ] && { echo "kept $TMP"; kill "$DPID" "$XPID" 2>/dev/null; return; }
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${DPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
hasnt() { grep -qF -- "$2" "$1" && bad "$3 (found '$2')" || ok "$3"; }

ME=$(id -u)
helpers() { ps -u "$ME" -o pid=,args= | awk '{ n = $2; sub(".*/", "", n) } n ~ /^(gvfsd|xdg-[a-z-]*portal|xdg-permission-store|kwalletd|gnome-keyring)/ { print $1, n }' | sort; }
mounts() { awk -v p="/run/user/$ME" '$5 ~ "^"p { print $5 }' /proc/self/mountinfo | sort; }
helpers >"$TMP/helpers.before"; mounts >"$TMP/mounts.before"
leakcheck() {
    helpers >"$TMP/helpers.now"; mounts >"$TMP/mounts.now"
    local nh; nh=$(comm -13 "$TMP/helpers.before" "$TMP/helpers.now")
    if [ -n "$nh" ] || ! cmp -s "$TMP/mounts.before" "$TMP/mounts.now"; then
        bad "$1: a desktop helper started or a mount changed - STOP and fix the isolation first: ${nh:-} $(diff "$TMP/mounts.before" "$TMP/mounts.now" | tail -3)"
        exit 1
    fi
    ok "$1: no new gvfsd / portal / kwalletd / gnome-keyring process, /run/user/$ME mounts unchanged"
}

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME" "$XDG_RUNTIME_DIR"; chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$ME" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$(dirname "$0")/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

# ---------------------------------------------------------------- the made-up card and the service's test build
R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon3
PCI=0000:0c:00.0
LOG=$TMP/writes.log
rm -rf "$R"; mkdir -p "$D0/power" "$H0" "$R/proc/sys/kernel/random" "$R/proc/77" "$R/run" "$R/usr/share/libdrm" "$R/etc/lact"
printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1234\n' >"$D0/subsystem_vendor"; printf '0x5678\n' >"$D0/subsystem_device"
printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=%s\n' "$PCI" >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage"
printf 'amdgpu\n' >"$H0/name"
printf '304000000\n' >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
printf 'edge\n' >"$H0/temp1_label"; printf '41000\n' >"$H0/temp1_input"
printf 'bash\n' >"$R/proc/77/comm"
printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
printf '22222222-3333-4444-5555-666666666666\n' >"$R/proc/sys/kernel/random/boot_id"
printf 'version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-%s:\n    power_cap: 304.0\nprofiles:\n  Game:\n    gpus: {}\ncurrent_profile: null\n' "$PCI" >"$R/etc/lact/config.yaml"
cp "$R/etc/lact/config.yaml" "$TMP/lact.keep"
: >"$LOG"
SOCK=$TMP/bd.sock CONF=$TMP/etc/srs-burnerd.conf STATE=$TMP/state UEV=$TMP/uevents
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"; : >"$UEV"
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$UEV FAKE_SYSFS_ROOT=$R
mkdir -p "$TMP/runenv-host"; export SRS_TEST_RUNENV_ROOT=$TMP/runenv-host   # an empty made-up "/": the VM / sandbox check reads nothing of this PC (not its DMI names)
env SRS_BURNERD_TEST_QUIET_MS=300 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 & DPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && grep -q ready "$TMP/daemon.log" && break; sleep 0.05; done
[ -S "$SOCK" ] && ok "srs-burnerd's test build on a scratch socket, the made-up card" || { bad "the service did not start"; cat "$TMP/daemon.log"; exit 1; }
writes() { cut -f2 "$LOG" | paste -sd'|'; }

# the profiles the page starts with (made on the command line, as tests/burner-profile-test.sh checks it)
RD=$XDG_DATA_HOME/srs/burner-results; mkdir -p "$RD"
printf '{"format":"srs-burner-result","format_version":1,"kind":"undervolt","run":"undervolt-20261125-101010-w1","card":{"pci":"%s","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678","name":"Made-Up Radeon RX Test"},"values":{"voltage_offset_mv":-60},"other_values_during_search":{"sclk_offset_mhz":0,"mclk_max_mhz":1258,"power_limit_w":304},"tier":null,"checked":true,"checked_by":{"test":"SRS GPU Burnin (vulkan)","seconds_per_step":60,"step":10,"margin":20,"final_check_s":600,"final_check":"passed (600 s)"}}\n' "$PCI" >"$RD/undervolt-20261125-101010-w1.json"
"$SRS" burner profile import-result undervolt-20261125-101010-w1 --name "uv found" --yes >/dev/null 2>&1 || bad "import-result for the page"
"$SRS" burner profile save "typed 250W" --voltage-offset -40 --power-limit 250 --tier efficiency --yes >/dev/null 2>&1 || bad "save for the page"
TB=$HOME/.config/TuxBurner/auto-uv-profiles; mkdir -p "$TB"
printf '{"format_version": 1, "profile_id": "amd-ladder-balanced", "display_name": "ladder-balanced", "profile_source": "auto-uv-final", "gpu_identity": {"name": "Made-Up Radeon RX Test", "pci_bus_id": "00000000:0C:00.0", "pci_device_id": "0x75501002"}, "power_limit_w": 374, "amd": {"voltage_offset_mv": -70, "sclk_offset_mhz": 0}, "final_verified": true, "verification_status": "verified (OpenCL ladder only)", "profile_tier": "balanced"}\n' >"$TB/auto-uv-profile-amd-ladder-balanced.json"
P=$XDG_CONFIG_HOME/srs/gpu-profiles

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"
gui() {   # gui TAG [ENV=V...]: the window with $TMP/script-TAG (Profiles) and $TMP/try-TAG (Try a setting, if there)
    local tag=$1; shift
    leakcheck "before the window ($tag)"
    : >"$TMP/try-$tag.log"
    [ -f "$TMP/try-$tag" ] || printf 'wait-profile\nquit\n' >"$TMP/try-$tag"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_PROFILE_SCRIPT="$TMP/script-$tag" SRS_TEST_PROFILE_LOG="$TMP/gui-$tag.log" \
        SRS_TEST_BURNER_SCRIPT="$TMP/try-$tag" SRS_TEST_BURNER_LOG="$TMP/try-$tag.log" "$@" \
        timeout 120 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$tag.out" 2>&1
    grep -q "script: end\|script: quit" "$TMP/gui-$tag.log" "$TMP/try-$tag.log" 2>/dev/null || { bad "$tag: the script did not finish"; tail -20 "$TMP/gui-$tag.out"; tail -20 "$TMP/gui-$tag.log"; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    leakcheck "after the window ($tag)"
}
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }

echo "== the list; Apply... stages on Try a setting, whose own Apply dialog asks (Cancel sends nothing)"
printf 'show\ndump\nshot %s/burner-profiles.png\nselect uv found\ndump\nclick apply\nend\n' "$SHOTS" >"$TMP/script-list"
printf 'wait-profile\ndump\ndialog\nshot %s/burner-profile-apply.png\ndialog-press Cancel\ndump\nquit\n' "$SHOTS" >"$TMP/try-list"
gui list
sect "$TMP/gui-list.log" 2 >"$TMP/l1"
has "$TMP/l1" "row: typed 250W | 0000:0c:00.0 | -40 mV | - | - | 250 W | Efficiency | not checked (typed by hand) | " "the list: a typed profile (values, tier, not checked)"
has "$TMP/l1" "row: uv found | 0000:0c:00.0 | -60 mV | - | - | - | - | SRS GPU Burnin (vulkan), 60 s per step, 20 mV margin, final check 10 min: passed (600 s) | " "the list: the imported result (-60 mV only, checked and how)"
has "$TMP/l1" "startup: Start-up profile: none (off)" "the start-up line: none, off"
has "$TMP/l1" "buttons: apply=0 save=1 result=1 rename=0 delete=0 lact=0 start=0 stop=0 tux=1" "nothing chosen: only Save, Import and Tux Burner"
sect "$TMP/gui-list.log" 5 >"$TMP/l2"
has "$TMP/l2" "buttons: apply=1 save=1 result=1 rename=1 delete=1 lact=1 start=1 stop=0 tux=1" "a checked profile chosen: Apply, Save for LACT and Use at start-up are on"
grep -q "Lower the GPU voltage by 60 mV" "$TMP/try-list.log" && grep -q "button: _Apply -60 mV" "$TMP/try-list.log" && grep -q "default: _Cancel" "$TMP/try-list.log" \
    && ok "Apply...: Try a setting's own warning dialog for -60 mV, Cancel the default" || { bad "the Try a setting dialog"; cat "$TMP/try-list.log" | head -60; }
[ -z "$(writes)" ] && ok "Cancel: nothing was sent to the card" || bad "something was written: $(writes)"
grep -q "From a checked profile. Checked: SRS GPU Burnin (vulkan)" "$TMP/try-list.log" && ! grep -q "has not been checked on your card" "$TMP/try-list.log" \
    && ok "... the dialog of a CHECKED profile says how it was checked, not \"This value has not been checked on your card\"" || { bad "the checked profile's last line"; grep -n "checked" "$TMP/try-list.log" | head; }
printf 'show\nselect typed 250W\nclick apply\nend\n' >"$TMP/script-unchk"
printf 'wait-profile\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/try-unchk"
gui unchk
grep -q "has not been checked on your card" "$TMP/try-unchk.log" && ! grep -q "From a checked profile" "$TMP/try-unchk.log" && ok "... the dialog of an unchecked profile still says \"not checked\"" || { bad "the unchecked profile's last line"; grep -n "checked" "$TMP/try-unchk.log" | head; }
[ -z "$(writes)" ] && ok "... nothing was sent" || bad "something was written: $(writes)"
echo "== triple check: a checked profile on a card whose other values are not those of its search: the apply counts as NOT checked"
cp "$D0/pp_od_clk_voltage" "$TMP/od.keep"
sed -i '/^OD_SCLK_OFFSET:/{n;s/.*/300Mhz/}' "$D0/pp_od_clk_voltage"   # (the made-up card runs +300 MHz now; "uv found" was checked at +0 MHz)
printf 'show\nselect uv found\nclick apply\nend\n' >"$TMP/script-stack"
printf 'wait-profile\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/try-stack"
gui stack
grep -q "From a checked profile, but NOT checked for this apply: the card's core clock offset is +300 MHz, but the search that checked this profile ran at +0 MHz" "$TMP/try-stack.log" \
    && ! grep -q "From a checked profile. Checked:" "$TMP/try-stack.log" && ok "the Apply dialog says plainly that this apply is NOT checked, and why (+300 MHz on the card, +0 MHz during its search)" || { bad "the stacked apply"; grep -n "checked" "$TMP/try-stack.log" | head; }
[ -z "$(writes)" ] && ok "  ... Cancel: nothing was sent" || bad "something was written: $(writes)"
cp "$TMP/od.keep" "$D0/pp_od_clk_voltage"
printf 'show\nselect uv found\nclick apply\nend\n' >"$TMP/script-apply"
printf 'wait-profile\ndialog-press Apply -60 mV\ndump\nquit\n' >"$TMP/try-apply"
gui apply
[ "$(writes)" = "vo -60|s 0|m 1 1258|c" ] && ok "Apply -60 mV in that dialog: the service wrote vo -60 (the other lines staged again as they are), c" || { bad "apply from the profile: writes $(writes)"; tail -30 "$TMP/try-apply.log"; }
: >"$LOG"

echo "== Save for LACT: a new file; LACT's names refused; LACT's file unchanged"
printf 'show\nselect uv found\nclick lact\ndialog\nshot %s/burner-profile-lact.png\ndialog-type 0 Game\ndialog\ndialog-press ok\ndialog-type 0 srs-gui-test\ndialog-press ok\ndump\nquit\n' "$SHOTS" >"$TMP/script-lact"
gui lact
sect "$TMP/gui-lact.log" 4 >"$TMP/x1"
has "$TMP/x1" "does not change LACT's settings file" "the dialog says LACT's file is not changed"
has "$TMP/x1" "      1002:7550-1234:5678-0000:0c:00.0:" "... it shows every line of the file (LACT's key for the card)"
has "$TMP/x1" "button: Cancel (default)" "... Cancel is the default"
has "$TMP/x1" "Not yet tried with a real LACT" "... and that this was not yet tried with a real LACT (keep a copy)"
has "$TMP/x1" "SRS tested these values against this card's ranges and SRS's own limits" "... the file's comment says what was tested"
has "$TMP/x1" "  'srs-uv-found-" "... the LACT name is written in quotes"
sect "$TMP/gui-lact.log" 7 >"$TMP/x2"
has "$TMP/x2" "LACT already has a profile named \"Game\"" "a name LACT's file has: said, and"
has "$TMP/x2" "button: Write this file (greyed)" "... Write this file is greyed"
grep -q "dialog-press: the button is greyed" "$TMP/gui-lact.log" && ok "... it cannot be pressed" || bad "greyed write pressed"
LX=$XDG_DATA_HOME/srs/lact-export
[ -f "$LX/srs-gui-test.yaml" ] && grep -q '^        voltage_offset: -60$' "$LX/srs-gui-test.yaml" && [ ! -e "$LX/Game.yaml" ] && ok "another name: the file is written (only -60 mV)" || { bad "lact file"; ls -l "$LX" 2>&1; }
cmp -s "$R/etc/lact/config.yaml" "$TMP/lact.keep" && ok "LACT's settings file is unchanged" || bad "LACT's file changed"
[ -z "$(writes)" ] && ok "nothing reached the card" || bad "writes: $(writes)"
"$SRS" burner profile save "power 330" --power-limit 330 --yes >/dev/null 2>&1 || bad "save power 330"
: >"$R/run/lactd.sock"   # made-up LACT "running": the values are tested all the same
printf 'show\nselect power 330\nclick lact\ndialog\ndump\nquit\n' >"$TMP/script-lact2"
gui lact2
has "$TMP/gui-lact2.log" "dialog: none" "Save for LACT of a power limit above factory, LACT running: no dialog at all"
has "$TMP/gui-lact2.log" "SRS does not write these values into a LACT entry (needs-confirmation): power limit 330 W is above the card's factory limit (304 W)" "... refused, with the reason (never more power)"
rm -f "$R/run/lactd.sock"
[ -z "$(ls "$LX" | grep -v '^srs-gui-test.yaml$')" ] && ok "... nothing was written" || { bad "an export file was written"; ls "$LX"; }
printf 'version: 5\r\ndaemon:\r\n  x: 1\r\nprofiles:\r\n  Game:\r\n    gpus: {}\r\n' >"$R/etc/lact/config.yaml"
printf 'show\nselect uv found\nclick lact\ndialog\ndump\nquit\n' >"$TMP/script-lact3"
gui lact3
has "$TMP/gui-lact3.log" "is not written the way LACT writes its settings file" "LACT's file with Windows line ends: SRS cannot tell its names - refused"
cp "$TMP/lact.keep" "$R/etc/lact/config.yaml"
"$SRS" burner profile delete "power 330" --yes >/dev/null 2>&1

echo "== Use at start-up: the warning and its tick box; Stop using at start-up"
AS=$XDG_CONFIG_HOME/autostart/srs-burner-startup.desktop
printf 'show\nselect typed 250W\ndump\nselect uv found\nclick start\ndialog\nshot %s/burner-profile-startup.png\ndialog-press ok\ndialog-tick 0\ndialog-press ok\ndump\nshot %s/burner-profiles-startup.png\nclick stop\ndump\nquit\n' "$SHOTS" "$SHOTS" >"$TMP/script-start"
gui start
sect "$TMP/gui-start.log" 3 >"$TMP/s1"
has "$TMP/s1" "start=0" "an unchecked profile: Use at start-up is greyed"
sect "$TMP/gui-start.log" 6 >"$TMP/s2"
has "$TMP/s2" "Use a profile at start-up - read this first" "the large warning's title"
has "$TMP/s2" "Warranty:" "... warranty"
has "$TMP/s2" "How to undo:" "... how to undo"
has "$TMP/s2" "button: Use at start-up (greyed)" "... Use at start-up greyed until the tick box is ticked"
has "$TMP/s2" "button: Cancel (default)" "... Cancel is the default"
sect "$TMP/gui-start.log" 11 >"$TMP/s3"
has "$TMP/s3" "Start-up profile: \"uv found\" - applied once after each start of the PC" "ticked and confirmed: the start-up line names it"
has "$TMP/s3" "row: uv found | 0000:0c:00.0 | -60 mV | - | - | - | - | SRS GPU Burnin" "the list marks it"
grep -q "| yes$" "$TMP/s3" && ok "... start-up column: yes" || bad "start-up column"
sect "$TMP/gui-start.log" 14 >"$TMP/s4"
has "$TMP/s4" "Start-up profile: none (off)" "Stop using at start-up: none again"
[ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && ok "... the service forgot it, the autostart entry is gone" || bad "start-up leftovers"
[ -z "$(writes)" ] && ok "nothing reached the card (it applies only after the next start)" || bad "writes: $(writes)"

echo "== the page acts on the service as it is NOW (the command line changed the start-up profile meanwhile); Stop without the service"
rm -f "$TMP/go"
( sleep 4; "$SRS" burner startup on "uv found" --yes >/dev/null 2>&1; : >"$TMP/go" ) & CP=$!
printf 'show\ndump\nwait-file %s\nselect uv found\nclick delete\ndialog\ndialog-press Cancel\nselect uv found\nclick rename\ndialog\ndialog-type 0 typed 250W\ndialog-press ok\ndump\nquit\n' "$TMP/go" >"$TMP/script-stale"
gui stale
wait $CP
sect "$TMP/gui-stale.log" 2 >"$TMP/q0"
has "$TMP/q0" "Start-up profile: none (off)" "the page was filled while no start-up profile was chosen"
sect "$TMP/gui-stale.log" 6 >"$TMP/q1"
has "$TMP/q1" "This is your start-up profile: it is turned off first." "Delete... after the command line chose it as start-up profile: the dialog knows (the service is asked again)"
sect "$TMP/gui-stale.log" 10 >"$TMP/q2"
has "$TMP/q2" "This is your start-up profile: renaming it turns the start-up profile off" "Rename...: it knows too"
sect "$TMP/gui-stale.log" 13 >"$TMP/q3"
has "$TMP/q3" "Not renamed: a profile named \"typed 250W\" exists already. Nothing was changed." "a rename onto a name that exists: refused"
grep -q '^state = on$' "$STATE/boot-profile" && [ -f "$AS" ] && [ -f "$P/uv-found.json" ] && ok "... BEFORE the start-up profile is turned off: it is still on" || bad "the refused rename turned the start-up profile off"
kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=
printf 'show\ndump\nclick stop\ndump\nquit\n' >"$TMP/script-nosvc"
gui nosvc
sect "$TMP/gui-nosvc.log" 2 >"$TMP/n1"
has "$TMP/n1" "stop=1" "the service gone, the autostart entry there: Stop using at start-up can still be pressed"
sect "$TMP/gui-nosvc.log" 4 >"$TMP/n2"
has "$TMP/n2" "The autostart entry is removed, so your desktop no longer asks for it after login" "Stop using at start-up without the service: it says the service still keeps it, the autostart entry is removed"
[ ! -e "$AS" ] && [ -f "$STATE/boot-profile" ] && ok "... the autostart entry is gone (as on the command line); the service's record is still there" || bad "stop without the service"
# the record as the service leaves it after it turned the start-up profile off (a made-up reason), then the service again
sed -i -e 's/^state = on$/state = off/' -e 's/^why = .*/why = a made-up reason of this test/' "$STATE/boot-profile"
env SRS_BURNERD_TEST_QUIET_MS=300 LD_PRELOAD="$SHIM" FAKE_SYSFS_LOG="$LOG" "$BIN" >>"$TMP/daemon.log" 2>&1 & DPID=$!
for i in $(seq 1 100); do [ -S "$SOCK" ] && "$SRS" burner startup status >/dev/null 2>&1 && break; sleep 0.05; done
: >"$R/run/lactd.sock"   # and a made-up LACT "running"
printf 'show\ndump\nselect uv found\nclick start\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/script-whyoff"
gui whyoff
rm -f "$R/run/lactd.sock"
sect "$TMP/gui-whyoff.log" 2 >"$TMP/w1"
has "$TMP/w1" "is TURNED OFF: a made-up reason of this test" "a start-up profile the service turned off: the start-up line says why"
grep -q "| OFF$" "$TMP/w1" && ok "... start-up column: OFF" || bad "start-up column OFF"
sect "$TMP/gui-whyoff.log" 5 >"$TMP/w2"
has "$TMP/w2" "SRS's GPU service TURNED the start-up profile \"uv found\" OFF: a made-up reason of this test. Turn a start-up profile on again only when you know why that happened." "Use at start-up... again: the dialog shows first why the service turned it off"
has "$TMP/w2" "LACT runs (or is set to start) on this PC: SRS's GPU service SKIPS the start-up profile every time while that is so." "... and, with LACT running, that the start-up profile is skipped every time"
"$SRS" burner startup off >/dev/null 2>&1; [ ! -e "$STATE/boot-profile" ] && ok "the service is back; the start-up profile is off for the rest of the test" || bad "the service did not come back"
: >"$LOG"

echo "== Import a search result, Save current values as, Rename, the tier, Delete (Enter = Cancel), Import from Tux Burner"
cat >"$TMP/script-files" <<EOF
show
click result
dialog
dialog-type 0 uv from gui
dialog-press ok
click save
dialog
dialog-type 0 card gui
dialog-press ok
select card gui
click rename
dialog-type 0 card renamed
dialog-press ok
select card renamed
tier balanced
dump
select card renamed
click delete
dialog
dialog-enter
dump
select card renamed
click delete
dialog-press ok
click tux
dialog
shot $SHOTS/burner-profile-tux.png
dialog-press ok
dump
quit
EOF
gui files
sect "$TMP/gui-files.log" 3 >"$TMP/f1"
has "$TMP/f1" "It sets: voltage offset -60 mV (for Made-Up Radeon RX Test, PCI 0000:0c:00.0). Nothing else." "Import a search result: exactly what it sets"
has "$TMP/f1" "button: Cancel (default)" "... Cancel is the default"
[ -f "$P/uv-from-gui.json" ] && ok "... saved as \"uv from gui\"" || bad "result not saved"
sect "$TMP/gui-files.log" 16 >"$TMP/f1b"
grep -q "^row: card renamed | 0000:0c:00.0 | .* | Balanced | not checked (the card's values when it was saved) | " "$TMP/f1b" && ! grep -q "^row: card gui " "$TMP/f1b" \
    && ok "Save current values as (not checked), Rename, the tier: the list follows" || { bad "save/rename/tier"; cat "$TMP/f1b"; }
sect "$TMP/gui-files.log" 21 >"$TMP/f2"
grep -q "row: card renamed" "$TMP/f2" && ok "Delete, Enter: Cancel (the profile stays)" || { bad "delete enter"; cat "$TMP/f2"; }
[ ! -e "$P/card-renamed.json" ] && ok "Delete, then the Delete button: gone" || bad "delete"
sect "$TMP/gui-files.log" 26 >"$TMP/f3"
has "$TMP/f3" "-> profile \"tb amd-ladder-balanced\": voltage offset -70 mV; tier Balanced" "Import from Tux Burner: what it would import"
has "$TMP/f3" "374 W (not taken over" "... its power limit not taken over"
[ -f "$P/tb-amd-ladder-balanced.json" ] && grep -q '"checked":false' "$P/tb-amd-ladder-balanced.json" && ok "... imported, not checked" || bad "tb import"
[ -z "$(writes)" ] && ok "nothing reached the card" || bad "writes: $(writes)"

echo "== inside a made-up Flatpak: what needs the GPU service is greyed, with the reason"
RE=$TMP/runenv-flatpak; mkdir -p "$RE"; printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\n' >"$RE/.flatpak-info"; : >"$RE/environ"
printf 'show\nselect uv found\ndump\nquit\n' >"$TMP/script-sbx"
gui sbx SRS_TEST_RUNENV_ROOT=$RE
sect "$TMP/gui-sbx.log" 3 >"$TMP/b1"
has "$TMP/b1" "apply=0" "Flatpak: Apply... greyed"
has "$TMP/b1" "start=0 stop=0" "Flatpak: Use at start-up / Stop greyed"
has "$TMP/b1" "Flatpak sandbox" "Flatpak: the reason is shown"
[ -z "$(writes)" ] && ok "Flatpak: nothing reached the card" || bad "writes: $(writes)"

echo "== RTM review M7 / M14: the window goes away while a Profiles dialog is up - Cancel, nothing saved, no crash"
# (as the tray's Quit SRS does it: the dialog is destroyed with its window. Freed memory is filled - MALLOC_PERTURB_ - and a
#  GLib critical aborts, so a touch of the freed dialog, its name field or the page's message line shows)
# gone TAG WHAT EXPECT
gone() {
    local rc
    leakcheck "before the window ($1)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d G_DEBUG=fatal-criticals MALLOC_PERTURB_=165 GSETTINGS_BACKEND=memory \
        SRS_TEST_PROFILE_SCRIPT="$TMP/script-$1" SRS_TEST_PROFILE_LOG="$TMP/gui-$1.log" timeout 60 nice -n 19 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$1.out" 2>&1; rc=$?
    grep -q "^  button: " "$TMP/gui-$1.log" && grep -q "^destroy-window: the window goes" "$TMP/gui-$1.log" && grep -qF -- "$3" "$TMP/gui-$1.log" && [ $rc = 0 ] && ok "$2" ||
        { bad "$2 (exit $rc)"; tail -6 "$TMP/gui-$1.log" | sed 's/^/        /'; tail -5 "$TMP/gui-$1.out" | sed 's/^/        /'; }
    srs_glib_check "$TMP/gui-$1.out" "$1 (G_DEBUG=fatal-criticals)" || fail=1
    leakcheck "after the window ($1)"
}
PROF=$XDG_CONFIG_HOME/srs/gpu-profiles
np=$(command ls "$PROF" 2>/dev/null | wc -l)
printf '%s\n' show "click save" dialog destroy-window >"$TMP/script-gonesave"
gone gonesave "Save current values as a profile...: the window destroyed under the dialog - Cancel, the page's gone message line not written" \
    "message (the page is gone, not shown): Cancelled. Nothing was saved."
printf '%s\n' show "select uv found" "click rename" dialog destroy-window >"$TMP/script-gonerename"
gone gonerename "Rename...: the window destroyed under the dialog - its name field is not read" "destroy-window: the window goes"
[ "$(command ls "$PROF" 2>/dev/null | wc -l)" = "$np" ] && ok "  ... no profile was saved or renamed" || bad "the profiles changed: $(command ls "$PROF")"
[ -z "$(writes)" ] && ok "  ... nothing reached the card" || bad "writes: $(writes)"

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=
n=0; for f in burner-profiles burner-profile-apply burner-profile-lact burner-profile-startup burner-profiles-startup burner-profile-tux; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 6 ] && ok "6 screenshots drawn"
if command -v tesseract >/dev/null; then
    hn=$(cat /proc/sys/kernel/hostname)
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
    [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
grep -q "AddressSanitizer\|runtime error" "$TMP/daemon.log" && bad "the service's test build reported a sanitizer error" || ok "no sanitizer report from the service"
leakcheck "at the end"
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
