#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-expert-gui-test.sh - the SRS Burner tab's expert pages (SRS 3.0) under Xvfb on a made-up "/"
# (tests/expert-fixture.sh): the second row only while Options > Show expert GPU pages is on, the question that turns it on
# (the agreement again with one more paragraph, I ACCEPT), and THE VRM PAGE'S WARNING: a large modal dialog with one
# button, OK, shown BEFORE the page every time it is opened - by every way in (the row, a page switch as Find or
# --gui-open make it, the menu entry's function, coming back from another tab, the window hidden and shown again,
# --gui-open=gputune-vrm), and again on every one of many visits; closed without OK (Escape, the window's close button)
# the page is NOT shown; no other page shows it. The whole window runs under strace: no /dev/i2c* is ever opened, no
# module load and no modprobe / insmod / srs-root / pkexec is ever tried. SRS_SHOT_DIR=docs/images also saves the
# guide's screenshots (made-up data only).
#
#   tests/burner-expert-gui-test.sh SRS-GUI [SYSREPORT-SEARCH]
#
# With SYSREPORT-SEARCH, the warning "burner vrm" prints first is compared with the dialog's: the same words.
#
# SAFETY: Xvfb on its own display, a PRIVATE D-Bus bus that activates nothing, a private runtime folder, throw-away HOME
# and XDG folders, no portal, no Wayland, the made-up "/" only (SRS_TESTING=1), no GPU service (a socket path that does not
# exist), the leak watch before and after every window. No GPU load. Never the real /sys, /dev or any device.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
GUI=${1:-}; SRS=${2:-}
[ -x "$GUI" ] || { echo "usage: $0 SRS-GUI [SYSREPORT-SEARCH]"; exit 2; }
command -v Xvfb >/dev/null || { echo "  skip  no Xvfb"; exit 0; }
command -v strace >/dev/null || { echo "  skip  no strace"; exit 0; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
GUI=$(abs "$GUI")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsx.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsx.XXXXXX) || exit 2; }
chmod 700 "$TMP"
XPID= GPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null
    chmod -R u+rwX "$TMP" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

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
. "$HERE/private-runtime.sh" "$TMP"
. "$HERE/expert-fixture.sh"
R=$TMP/root
ex_fixture "$R" "$HOME"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_TEST_GPU_ROOT=$R
ini_on()  { printf '[SRSDEF]\nTheme=Light\nExpert GPU Pages=1, 2026-11-27\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
ini_off() { printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }

echo "== Xvfb and the private bus"
Xvfb -displayfd 3 -screen 0 1600x1300x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
[ -n "$dn" ] || { bad "Xvfb did not start"; cat "$TMP/xvfb.log"; exit 1; }
d=:$dn
ok "Xvfb on its own free display ($d); bus: ${DBUS_SESSION_BUS_ADDRESS%%,*}"
SHOTS=$TMP/shots; mkdir -p "$SHOTS"

# gui TAG OPEN: the window under strace (every process it starts, every file and process call, module loads)
gui() {
    local tag=$1 open=$2 p
    leakcheck "before the window ($tag)"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d "SRS_TEST_EXPERT_SCRIPT=$TMP/script-$tag" "SRS_TEST_EXPERT_LOG=$TMP/gui-$tag.log" \
        timeout 240 nice -n 19 strace -f -qq -o "$TMP/strace-$tag.txt" -e trace=%file,%process,init_module,finit_module,delete_module \
        "$GUI" --gui-new "--gui-open=$open" >"$TMP/gui-$tag.out" 2>&1 & GPID=$!
    for i in $(seq 1 120); do grep -q "^> " "$TMP/gui-$tag.log" 2>/dev/null && break; sleep 0.25; done
    for p in $(pgrep -P "$GPID" 2>/dev/null); do ps -o args= -p "$p" >>"$TMP/gui-args.txt" 2>/dev/null; done
    wait "$GPID" 2>/dev/null; GPID=
    grep -q "script: end\|script: quit" "$TMP/gui-$tag.log" 2>/dev/null || { bad "$tag: the script did not finish"; tail -20 "$TMP/gui-$tag.out"; tail -30 "$TMP/gui-$tag.log"; }
    leakcheck "after the window ($tag)"
}
# the n-th answer of the script (the lines after its n-th "> " command)
sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -30; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; sed 's/^/        /' "$1" | head -30; } || ok "$3"; }
nwarn() { grep -c '^warning: shown' "$1"; }
# the no-I2C proof on one strace output: no call names /dev/i2c, no module call, no program but srs-gui itself started
i2c_check() {
    local t=$1 what=$2 n
    [ -s "$t" ] || { bad "$what: strace wrote nothing (the check would prove nothing)"; return; }
    grep -qF "$R/sys/class/drm/card0/device/fw_version/smc_fw_version" "$t" && ok "$what: strace saw the window read the made-up card (the trace is real)" || bad "$what: the trace shows no read of the made-up card"
    if grep -E '"[^"]*/dev/i2c' "$t" >"$TMP/i2c.hits"; then bad "$what: a /dev/i2c* path was used: $(head -3 "$TMP/i2c.hits")"; else ok "$what: no call ever named a /dev/i2c* path (real or made-up)"; fi
    if grep -E '(^|[ )])(init_module|finit_module|delete_module)\(' "$t" >"$TMP/mod.hits"; then bad "$what: a module call: $(head -2 "$TMP/mod.hits")"; else ok "$what: no init_module / finit_module / delete_module call"; fi
    if grep -E 'execve(at)?\("[^"]*/(modprobe|insmod|rmmod|kmod|srs-root|pkexec|sudo|i2cdetect|i2cdump|i2cget|i2cset)"' "$t" >"$TMP/exec.hits"; then
        bad "$what: a forbidden program was started: $(head -2 "$TMP/exec.hits")"
    else ok "$what: no modprobe / insmod / kmod / srs-root / pkexec / i2c tool was ever started"; fi
    # what else ran (GTK's own image loaders run sandboxed helpers): their names, for the record
    n=$(grep -E 'execve(at)?\("' "$t" | grep -vF "\"$GUI\"" | grep -v '= -1 E' | sed -nE 's/.*execve(at)?\("([^"]*)".*/\2/p' | sort -u | tr '\n' ' ')
    echo "        (other programs started, by GTK, not by SRS: ${n:-none})"
}

echo "== the expert pages OFF (the default): no row, no way in; then Options > Show expert GPU pages"
ini_off
printf '%s\n' dump "go vrm" dump "menu-entry vrm" dump enable wait-dialog dialog "shot $SHOTS/burner-expert-enable.png" "dialog-press Show the expert pages" dialog \
    "dialog-tick 0" "dialog-type 0 i accept" "dialog-press Show the expert pages" dialog "dialog-type 0 I ACCEPT" "dialog-press Show the expert pages" dump \
    "row vrm" wait-dialog dialog "press-ok" dump disable dump quit >"$TMP/script-off"
gui off gputune
L=$TMP/gui-off.log
sect "$L" 1 >"$TMP/o1"
has "$TMP/o1" "  row: hidden" "off: the Expert pages row is not shown"
has "$TMP/o1" "  first-row: [Try a setting] [Undervolt] [Overclock] [Efficiency] [VRAM speed] [Profiles] [Report]" "off: the first row as before"
has "$TMP/o1" "  visible: tune" "off: the tab opens on Try a setting"
sect "$L" 3 >"$TMP/o3"
has "$TMP/o3" "  visible: tune" "off: a switch to the VRM page (as Find or --gui-open would) bounces back to Try a setting"
has "$TMP/o3" "  warnings: 0" "  ... and no warning, no page"
has "$TMP/o3" "  text vrm: 0 bytes" "  ... the VRM page's content was never drawn"
sect "$L" 5 >"$TMP/o5"; has "$TMP/o5" "  visible: tune" "off: the menu entry's own handler (as its click) leaves the tab on Try a setting"; has "$TMP/o5" "  warnings: 0" "  ... no warning, no page"
has "$TMP/o5" "  text vrm: 0 bytes" "  ... nothing drawn"
sect "$L" 7 >"$TMP/o7"
has "$TMP/o7" "dialog: Show the expert GPU pages" "Show expert GPU pages asks first"
has "$TMP/o7" "default: _Cancel" "  ... Cancel is the default"
has "$TMP/o7" "GPU tuning is at your own risk" "  ... the agreement again"
has "$TMP/o7" "The expert pages." "  ... with one more paragraph"
has "$TMP/o7" "Warranty." "  ... warranty"
sect "$L" 14 >"$TMP/o14"; has "$TMP/o14" "dialog: Show the expert GPU pages" "  ... Show is greyed before the tick and I ACCEPT (still open)"
sect "$L" 17 >"$TMP/o17"
grep -q "dialog-press: the button is greyed" "$L" && ok "  ... the button said greyed" || bad "  ... Show was not greyed"
sect "$L" 14 >"$TMP/o14"
has "$TMP/o17" "  row: shown" "I ACCEPT typed: the Expert pages row is shown"
grep -q "^enable: on" "$L" && ok "  ... the window says the expert pages are on" || bad "  ... no 'enable: on'"
sect "$L" 19 >"$TMP/o19"; has "$TMP/o19" "dialog: Power stages (VRM): read this first" "  ... the VRM page from the row: the warning first"
sect "$L" 23 >"$TMP/o23"
has "$TMP/o23" "  row: hidden" "Show expert GPU pages off again: the row is gone"
has "$TMP/o23" "  visible: tune" "  ... and the tab left the expert page for Try a setting"
grep -q "^Expert GPU Pages" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && bad "  ... the setting is still in SRSDEF.ini" || ok "  ... and SRSDEF.ini no longer has it"
i2c_check "$TMP/strace-off.txt" "off / on"

echo "== the VRM page: the warning on EVERY visit, by every way in; never without it"
ini_on
{
    echo dump                                  # 1  Try a setting: the row, no warning
    echo "go report"; echo dump                # 2-3  another page: no warning
    echo "row vrm"; echo wait-dialog; echo dialog; echo "shot $SHOTS/burner-expert-vrm-warning.png"; echo dump   # 4-7  the row: warning, page empty
    echo press-ok; echo dump; echo "shot $SHOTS/burner-expert-vrm.png"                         # 8-10 OK: the page
    echo "row power-details"; echo dump; echo "shot $SHOTS/burner-expert-power.png"            # 11-13
    echo "row clock-limits"; echo dump; echo "shot $SHOTS/burner-expert-clock.png"             # 14-16
    echo "row vrm"; echo wait-dialog; echo dialog; echo press-ok; echo dump                    # 17-20 visit 2
    echo "go tune"; echo "go vrm"; echo wait-dialog; echo dialog; echo press-ok; echo dump                       # 21-25 a page switch (Find, --gui-open)
    echo "go profiles"; echo "menu-entry vrm"; echo wait-dialog; echo dialog; echo press-ok; echo dump           # 26-30 the menu entry (its own handler)
    echo "tab-away"; echo dump; echo "tab-back"; echo wait-dialog; echo dialog; echo press-ok; echo dump         # 31-36 another tab and back
    echo "hide-window"; echo "show-window"; echo wait-dialog; echo dialog; echo press-ok; echo dump              # 37-41 hidden (the tray) and back
    for i in 1 2 3 4 5 6; do echo "go tune"; echo "row vrm"; echo wait-dialog; echo dialog; echo press-ok; done  # 42-65 six more visits
    echo dump                                                                                   # 66
    echo "go tune"; echo "row vrm"; echo wait-dialog; echo dump; echo escape; echo dump                           # 67-71 Escape: not shown
    echo "go profiles"; echo "row vrm"; echo wait-dialog; echo close-dialog; echo dump                            # 72-75 the close button: not shown
    for p in tune search overclock efficiency vram profiles report clock-limits power-details; do echo "go $p"; echo dump; done   # 76-93
    echo quit
} >"$TMP/script-visits"
gui visits gputune
L=$TMP/gui-visits.log
sect "$L" 1 >"$TMP/v1"
has "$TMP/v1" "  row: shown" "on: the second row Expert pages is shown"
has "$TMP/v1" "  row-button vrm: Power stages (VRM)" "  ... Power stages (VRM)"
has "$TMP/v1" "  row-button clock-limits: Clock floor / ceiling" "  ... Clock floor / ceiling"
has "$TMP/v1" "  row-button power-details: Driver power details" "  ... Driver power details"
has "$TMP/v1" "  warnings: 0" "  ... no warning on Try a setting"
has "$TMP/v1" "  first-row: [Try a setting] [Undervolt] [Overclock] [Efficiency] [VRAM speed] [Profiles] [Report]" "the first row: its seven pages only (no empty buttons for the expert pages)"
w=$(sed -n 's/^window width: \([0-9]*\) (smallest \([0-9]*\), natural [0-9]*)$/\1 \2/p' "$TMP/v1" | tail -1)
w0=$(sed -n 's/^window width: [0-9]* (smallest \([0-9]*\), natural [0-9]*)$/\1/p' "$TMP/gui-off.log" | head -1)
[ -n "$w0" ] && [ "${w#* }" = "$w0" ] && ok "  ... the second row makes the window no wider (smallest $w0 pixels with and without it)" || echo "        (smallest width without the row: ${w0:-?}, with it: ${w#* })"
[ -n "$w" ] && [ "${w% *}" -le 1600 ] && [ "${w#* }" -le 1600 ] && ok "the window with the second row is ${w% *} pixels wide (smallest ${w#* }), at most 1600" || bad "window width '$w'"
sect "$L" 3 >"$TMP/v3"; has "$TMP/v3" "  warnings: 0" "the Report page: no warning"
sect "$L" 5 >"$TMP/v5"
has "$TMP/v5" "dialog: Power stages (VRM): read this first" "the row: the large warning comes first"
has "$TMP/v5" "  modal: 1" "  ... modal"
has "$TMP/v5" "  buttons: 1" "  ... with ONE button"
has "$TMP/v5" "  button: _OK" "  ... OK"
has "$TMP/v5" "  default: _OK" "  ... OK is the default"
has "$TMP/v5" "  image: 96 px" "  ... a large warning sign (96 px)"
sz=$(sed -n 's/^  size: \([0-9]*\) x \([0-9]*\)$/\1 \2/p' "$TMP/v5" | head -1)
[ -n "$sz" ] && [ "${sz% *}" -ge 800 ] && [ "${sz#* }" -ge 600 ] && [ "${sz% *}" -le 1600 ] && ok "  ... large: ${sz% *} x ${sz#* } pixels" || bad "  ... the dialog's size '$sz'"
has "$TMP/v5" "Warning: this page is about the power stages that feed your graphics card" "  ... its big line"
has "$TMP/v5" "What the VRM is." "  ... what the VRM is"
has "$TMP/v5" "SRS never talks to the VRM controller" "  ... SRS never talks to the VRM controller"
has "$TMP/v5" "this page sends nothing over I2C or SMBus" "  ... no I2C, no SMBus"
has "$TMP/v5" "Why other tools that do talk to it are dangerous." "  ... the risk of other tools"
has "$TMP/v5" "damage it for good" "  ... damage"
has "$TMP/v5" "Warranty." "  ... warranty"
has "$TMP/v5" "This warning is shown every time you open this page." "  ... every time"
hasnt "$TMP/v5" "show again" "  ... no \"don't show again\""
hasnt "$TMP/v5" "tick:" "  ... no tick box"
sect "$L" 7 >"$TMP/v7"
has "$TMP/v7" "  visible: vrm" "while the warning is open the tab is on the VRM page ..."
has "$TMP/v7" "body=hidden veil=shown ack=0" "  ... but its content is hidden"
has "$TMP/v7" "  text vrm: 0 bytes" "  ... and not even drawn"
sect "$L" 9 >"$TMP/v9"
has "$TMP/v9" "body=shown veil=hidden ack=1" "OK: the page appears"
has "$TMP/v9" "  warnings: 1" "  ... after exactly one warning"
has "$TMP/v9" "Power stages (VRM) - detection only" "  ... the page"
has "$TMP/v9" "104.80.0 (0x00685000)" "  ... the running firmware, from the made-up card"
has "$TMP/v9" "AMDGPU SMU 0 (i2c-4), AMDGPU SMU 1 (i2c-5) - the driver lists them; SRS never opens them" "  ... the firmware's I2C buses by name only"
has "$TMP/v9" "closed the path to the regulator chips since late 2025" "  ... the firmware fact"
has "$TMP/v9" "VRM sensor: VRM" "  ... the board's VRM sensor (read only)"
sect "$L" 12 >"$TMP/v12"; has "$TMP/v12" "  warnings: 1" "Driver power details: no warning"; has "$TMP/v12" "Driver power details - read only" "  ... its page"
has "$TMP/v12" "  text vrm: 0 bytes" "  ... the VRM page's content is gone once it is left"
sect "$L" 15 >"$TMP/v15"; has "$TMP/v15" "  warnings: 1" "Clock floor / ceiling: no warning"; has "$TMP/v15" "Exact clock floor / ceiling - needs a patched kernel" "  ... its page"
sect "$L" 18 >"$TMP/v18"; has "$TMP/v18" "dialog: Power stages (VRM): read this first" "visit 2 by the row: the warning again"
sect "$L" 20 >"$TMP/v20"; has "$TMP/v20" "  warnings: 2" "  ... 2 warnings for 2 visits"
sect "$L" 23 >"$TMP/v23"; has "$TMP/v23" "dialog: Power stages (VRM): read this first" "a page switch (as Find or --gui-open make it): the warning again"
sect "$L" 25 >"$TMP/v25"; has "$TMP/v25" "  warnings: 3" "  ... 3"
sect "$L" 27 >"$TMP/v26"; has "$TMP/v26" "menu-entry: activated gputune-vrm" "the menu entry Benchmarks & Stress > SRS Burner: Power stages (VRM), expert... (its own handler)"
sect "$L" 28 >"$TMP/v28"; has "$TMP/v28" "dialog: Power stages (VRM): read this first" "  ... the warning again"
sect "$L" 30 >"$TMP/v30"; has "$TMP/v30" "  warnings: 4" "  ... 4"
sect "$L" 32 >"$TMP/v32"; has "$TMP/v32" "vrm: mapped=0" "another tab: the VRM page is off screen"; has "$TMP/v32" "  text vrm: 0 bytes" "  ... and its content gone"
sect "$L" 34 >"$TMP/v34"; has "$TMP/v34" "dialog: Power stages (VRM): read this first" "back to the SRS Burner tab (still on the VRM page): the warning again"
sect "$L" 36 >"$TMP/v36"; has "$TMP/v36" "  warnings: 5" "  ... 5"
sect "$L" 39 >"$TMP/v39"; has "$TMP/v39" "dialog: Power stages (VRM): read this first" "the window hidden (as in the tray) and shown again: the warning again"
sect "$L" 41 >"$TMP/v41"; has "$TMP/v41" "  warnings: 6" "  ... 6"
sect "$L" 66 >"$TMP/v66"; has "$TMP/v66" "  warnings: 12" "six more visits by the row: 12 warnings for 12 visits"
n=$(grep -c '^warning: answered OK' "$L"); [ "$n" = 12 ] && ok "  ... each one answered OK before its page appeared (12)" || bad "  ... OK answers: $n"
sect "$L" 69 >"$TMP/v69"; has "$TMP/v69" "body=hidden veil=shown ack=0" "visit 13: the page hidden while the warning is open"
sect "$L" 71 >"$TMP/v71"
has "$TMP/v71" "  visible: tune" "Escape: the page is NOT shown - the tab goes back to the page before (Try a setting)"
has "$TMP/v71" "  text vrm: 0 bytes" "  ... nothing of it was drawn"
has "$TMP/v71" "  warnings: 13" "  ... (the 13th warning)"
sect "$L" 75 >"$TMP/v75"
has "$TMP/v75" "  visible: profiles" "the window's close button on the warning: NOT shown either - back to Profiles"
has "$TMP/v75" "  text vrm: 0 bytes" "  ... nothing drawn"
has "$TMP/v75" "  warnings: 14" "  ... (the 14th)"
n=$(grep -c '^warning: answered without OK' "$L"); [ "$n" = 2 ] && ok "  ... both closed without OK" || bad "  ... closed answers: $n"
for k in 77 79 81 83 85 87 89 91 93; do sect "$L" $k; done >"$TMP/vall"
[ "$(grep -c '^  warnings: 14$' "$TMP/vall")" = 9 ] && [ "$(grep -c '^  dialog: none$' "$TMP/vall")" = 9 ] && ok "no other page (Try a setting, the four searches, Profiles, Report, Clock floor / ceiling, Driver power details) shows the warning" || { bad "another page showed a warning"; grep -E '^  (visible|warnings|dialog):' "$TMP/vall"; }
[ "$(nwarn "$L")" = 14 ] && ok "14 warnings in all, one for each of the 14 visits of the VRM page" || bad "warnings in all: $(nwarn "$L")"
i2c_check "$TMP/strace-visits.txt" "the visits"

if [ -n "$SRS" ] && [ -x "$SRS" ]; then
    echo "== the command line's warning is the dialog's, word for word"
    "$SRS" burner vrm >"$TMP/cli.txt" 2>&1
    sed -n '1,/^==== end of the warning ====/p' "$TMP/cli.txt" | tr '\n' ' ' | tr -s ' ' >"$TMP/cli.join"
    miss=0
    while IFS= read -r line; do
        t=$(printf '%s' "${line#  text: }" | tr -s ' ')
        grep -qF -- "$t" "$TMP/cli.join" || { miss=$((miss + 1)); echo "        not in the command line's warning: ${t:0:90}"; }
    done < <(grep '^  text: ' "$TMP/v5")
    n=$(grep -c '^  text: ' "$TMP/v5")
    [ "$n" -ge 7 ] && [ $miss = 0 ] && ok "every text of the dialog ($n lines: the big line, five paragraphs, the last line) is in what burner vrm prints first" || bad "$miss of $n dialog texts are not in the command line's warning"
fi

echo "== the tab closed on the VRM page and opened again by the menu entry: a fresh warning, nothing left of the old tab"
printf '%s\n' menu-items "row vrm" wait-dialog press-ok dump close-tab dump "menu-entry vrm" wait-dialog dialog press-ok dump quit >"$TMP/script-tab"
gui tab gputune
L=$TMP/gui-tab.log
sect "$L" 1 >"$TMP/t1"; grep -qE "^menu-items: [1-9][0-9]*, [1-9][0-9]* shown" "$TMP/t1" && ok "the menu entry is there and shown while the expert pages are on ($(grep '^menu-items' "$TMP/t1"))" || bad "menu entry: $(cat "$TMP/t1")"
sect "$L" 5 >"$TMP/t5"; has "$TMP/t5" "tab: its expert pages are gone" "the tab closed while on the VRM page: its expert pages are gone (no crash)"
sect "$L" 6 >"$TMP/t6"; has "$TMP/t6" "state: no SRS Burner tab" "  ... no tab now"
sect "$L" 8 >"$TMP/t8"; has "$TMP/t8" "dialog: Power stages (VRM): read this first" "opened again by the menu entry: the warning first"
sect "$L" 10 >"$TMP/t10"; has "$TMP/t10" "  warnings: 2" "  ... a second warning for the second visit"; has "$TMP/t10" "body=shown veil=hidden ack=1" "  ... OK: the new tab's page"
grep -q "^script: quit" "$L" && ok "the window ended normally after the tab was closed and opened again" || bad "the window did not end normally"
printf '%s\n' menu-items quit >"$TMP/script-items"
ini_off; gui items gputune
grep -qE "^menu-items: [1-9][0-9]*, 0 shown" "$TMP/gui-items.log" && ok "off: the menu entry is hidden" || bad "off menu items: $(grep menu-items "$TMP/gui-items.log")"
ini_on

echo "== --gui-open=gputune-vrm (the command line's way in): the warning before the page"
printf '%s\n' wait-dialog dialog dump press-ok dump quit >"$TMP/script-open"
gui open gputune-vrm
L=$TMP/gui-open.log
sect "$L" 1 >"$TMP/g1"; has "$TMP/g1" "dialog: Power stages (VRM): read this first" "--gui-open=gputune-vrm: the warning is up first"
sect "$L" 2 >"$TMP/g2"; has "$TMP/g2" "  text vrm: 0 bytes" "  ... the page not drawn yet"
sect "$L" 4 >"$TMP/g4"; has "$TMP/g4" "body=shown veil=hidden ack=1" "  ... OK: the page"; has "$TMP/g4" "  warnings: 1" "  ... one warning"
i2c_check "$TMP/strace-open.txt" "--gui-open"
grep -q -- "--gui-open=gputune" "$TMP/gui-args.txt" 2>/dev/null && ok "(ps -o args: the windows were this test's own)" || bad "the window's process was not seen"

kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=
n=0; for f in burner-expert-enable burner-expert-vrm-warning burner-expert-vrm burner-expert-power burner-expert-clock; do [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing"; done
[ $n = 5 ] && ok "5 screenshots drawn (made-up data)"
if command -v tesseract >/dev/null; then
    hn=$(cat /proc/sys/kernel/hostname)
    leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
    [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
else echo "  skip  OCR (no tesseract)"; fi
if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR"; fi
leakcheck "at the end"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
