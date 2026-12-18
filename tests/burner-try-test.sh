#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/burner-try-test.sh - SRS Burner "Try a setting" (SRS 3.0 phase 4): the one-time agreement, "burner agree /
# apply / restore" on the command line, and the SRS Burner tab's page and every dialog under Xvfb - on a made-up card
# and a stand-in for SRS's GPU service that RECORDS every request (tests/fake-srs-burnerd.py, mode tuning).
#
#   tests/burner-try-test.sh SYSREPORT-SEARCH [SRS-GUI]
#   BURNERD_TEST_BIN=dist/test/srs-burnerd-test FAKE_SYSFS_SO=dist/test/fake-sysfs.so   also the end-to-end runs with
#                                                     srs-burnerd's TEST build on the made-up card (writes recorded by the
#                                                     preloaded made-up driver); skipped without them
#   SRS_SHOT_DIR=docs/images                          also save the screenshots for the guide (from the made-up card only)
#
# What it proves: nothing is sent before Apply (every Cancel, Show what would change and the default button send nothing);
# the default button of every dialog is Cancel (Enter cancels); a typed number is needed above the factory power limit
# and above the suggested clock cap, and the request then carries the flag; the power slider ends at the card's own
# maximum; the service's refusals are shown in plain words (foreign-value, LACT running, asleep, agreement missing, out
# of range); the badge follows the card; the go-back buttons send what they say.
#
# SAFETY: no GPU, no real service, no LACT. A made-up /sys, /proc and /run (SRS_TEST_SYSFS_ROOT) with a made-up card
# (PCI 0000:0c:00.0, ids 1002:7550 / 1234:5678, named "Made-Up Radeon RX Test"); the service is the stand-in or the TEST
# build on a socket in this test's scratch folder (SRS_TESTING=1); LACT's command is a stand-in script named lact first
# on PATH (SRS runs no lact that is installed on the system in a test; /usr/bin/lact is never run). Throw-away HOME and XDG folders; a private runtime folder (tests/private-runtime.sh; mode 700; the test stops if it would
# be the real /run/user/UID); a private D-Bus bus; no portal (GTK_USE_PORTAL=0, GIO_USE_VFS=local), no Wayland.
# Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
# inside the private bus (private-bus.sh): the bus and everything it starts must have a scratch runtime folder
if command -v dbus-run-session >/dev/null && [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ]; then echo "ABORT: the private bus has the real runtime folder"; exit 2; fi
BIN=${1:-}
GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
[ -z "$GUI" ] && [ -x "$(dirname "$BIN")/srs-gui" ] && GUI=$(dirname "$BIN")/srs-gui
[ -n "$GUI" ] && GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
BD=${BURNERD_TEST_BIN:-}; SHIM=${FAKE_SYSFS_SO:-}
[ -n "$BD" ] && BD=$(cd "$(dirname "$BD")" && pwd)/$(basename "$BD")
[ -n "$SHIM" ] && SHIM=$(cd "$(dirname "$SHIM")" && pwd)/$(basename "$SHIM")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsb.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsb.XXXXXX) || exit 2; }   # a socket path must stay short
chmod 700 "$TMP"
DPID= XPID= GPID=
cleanup() {
    [ -n "$GPID" ] && kill -9 "$GPID" 2>/dev/null
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$XPID" ] && kill "$XPID" 2>/dev/null
    set -- ${GPID:-} ${RPID:-} ${HPID:-} ${DPID:-} ${XPID:-}; [ $# -gt 0 ] && wait "$@" 2>/dev/null   # (3.0 triple check: the helpers it ended are gone before it exits)
    rm -rf "$TMP"
}
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY
mkdir -p "$HOME" "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/srs"
chmod 700 "$XDG_RUNTIME_DIR"
[ "$XDG_RUNTIME_DIR" = "/run/user/$(id -u)" ] && { echo "ABORT: the runtime folder would be the real one"; exit 2; }
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -50; }; }
hasnt() { grep -qF -- "$2" "$1" && bad "$3 (found '$2')" || ok "$3"; }

# ---------------------------------------------------------------- the made-up machine
R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon3
SOCK=$TMP/bd.sock
LOG=$TMP/requests.log
PCI=0000:0c:00.0
fixture() {   # fixture VO SCLK MCLK POWER_W   the made-up card (RDNA 4 table; power 212 .. 374 W, factory 304 W)
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/77" "$R/run" "$R/usr/share/libdrm" "$R/etc"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1234\n' >"$D0/subsystem_vendor"; printf '0x5678\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=%s\n' "$PCI" >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n%sMhz\nOD_MCLK:\n0: 97Mhz\n1: %sMHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n%smV\n' "$2" "$3" "$1" >"$D0/pp_od_clk_voltage"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage.factory"
    printf 'amdgpu\n' >"$H0/name"
    printf '%s000000\n' "$4" >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf 'edge\n' >"$H0/temp1_label"; printf '41000\n' >"$H0/temp1_input"; printf '58000000\n' >"$H0/power1_average"; printf '812\n' >"$H0/in0_input"
    printf 'bash\n' >"$R/proc/77/comm"
    printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
    mkdir -p "$R/proc/sys/kernel/random"; printf 'made-up-boot-id-1\n' >"$R/proc/sys/kernel/random/boot_id"
}
lact_on() {   # lact_on [PROFILE]: LACT "running" (its socket file and a process), its saved profile PROFILE (default '456', in force)
    local pf=${1:-"'456'"} cur=${2-}
    [ $# -lt 2 ] && cur=$pf
    mkdir -p "$R/proc/4242" "$R/etc/lact"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
    printf 'version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-%s:\n    power_cap: 304.0\nprofiles:\n  %s:\n    gpus:\n      1002:7550-1234:5678-%s:\n        power_cap: 374.0\n        voltage_offset: -121\ncurrent_profile: %s\n' "$PCI" "$pf" "$PCI" "$cur" >"$R/etc/lact/config.yaml"
}
lact_off() { rm -rf "$R/proc/4242" "$R/run/lactd.sock" "$R/etc/lact"; }
export SRS_TEST_SYSFS_ROOT=$R SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK FAKE_ROOT=$R FAKE_PCI=$PCI
# LACT's command: a stand-in named lact, first on PATH; it records its arguments one by one, in brackets
mkdir -p "$TMP/bin"
printf '#!/bin/sh\n{ printf "fake lact:"; for a in "$@"; do printf " [%%s]" "$a"; done; echo; } >>"%s/lact-run.log"\necho "profile applied"\n' "$TMP" >"$TMP/bin/lact"; chmod +x "$TMP/bin/lact"
export PATH=$TMP/bin:$PATH
: >"$TMP/lact-run.log"
svc_stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; rm -f "$SOCK"; }
fake() {   # fake MODE [ENV=V...]: the recording stand-in for SRS's GPU service
    svc_stop
    : >"$LOG"; rm -f "$LOG.refuse" "$LOG.start" "$LOG.cc"
    env "${@:2}" python3 -I "$HERE/fake-srs-burnerd.py" "$SOCK" "$LOG" "$1" >"$TMP/daemon.out" 2>&1 &
    DPID=$!
    for i in $(seq 1 50); do grep -q ready "$TMP/daemon.out" 2>/dev/null && return 0; sleep 0.1; done
    bad "the stand-in service did not start"; cat "$TMP/daemon.out"; return 1
}
changes() { grep -cE '"method":"gpu_(apply|reset)' "$LOG"; }    # change requests the service got
last_change() { grep -E '"method":"gpu_(apply|reset)' "$LOG" | tail -1; }
nothing_sent() { [ "$(changes)" = 0 ] && ok "$1: nothing was sent to the service" || { bad "$1: a change was sent"; grep -E 'gpu_(apply|reset)' "$LOG"; }; }
sent() {   # sent PYTHON-EXPR WHAT: the last change request, as JSON d (eval of this test's own expression, never of the request)
    local l; l=$(last_change)
    if [ -n "$l" ] && python3 -I -c 'import json,sys
d = json.loads(sys.argv[1]); sys.exit(0 if eval(sys.argv[2]) else 1)' "$l" "$1"; then ok "$2"; else bad "$2 (last request: ${l:-none})"; fi
}
refuse_next() { printf '%s\t%s\n' "$1" "$2" >>"$LOG.refuse"; }
agree_file() { printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
no_agree_file() { printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
S() { "$BIN" burner "$@"; }
# tty INPUT ARGS...: run the command on a pseudo-terminal, typing INPUT (lines), output in $TMP/tty.out; returns its exit code
tty() {
    python3 -I - "$BIN" "$@" >"$TMP/tty.out" 2>&1 <<'EOF'
import os, pty, sys, time
binp, typed, args = sys.argv[1], sys.argv[2], sys.argv[3:]
pid, fd = pty.fork()
if pid == 0:
    os.execv(binp, [binp, "burner"] + args)
out = b""
time.sleep(0.6)
for line in typed.split("|"):
    if line:
        os.write(fd, line.encode() + b"\n")
        time.sleep(0.3)
while True:
    try:
        b = os.read(fd, 4096)
    except OSError:
        break
    if not b:
        break
    out += b
sys.stdout.write(out.decode("utf-8", "replace"))
sys.exit(os.waitpid(pid, 0)[1] >> 8)
EOF
}

fixture -60 0 1250 304
fake tuning || exit 1

echo "== the agreement (burner agree), per user"
no_agree_file
S apply --voltage-offset -80 --yes >"$TMP/a0" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "burner agree" "$TMP/a0" && ok "apply without the agreement: exit 2, says how to agree" || { bad "apply without agreement: exit $rc"; cat "$TMP/a0"; }
nothing_sent "apply without the agreement"
S agree </dev/null >"$TMP/a1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "needs a terminal" "$TMP/a1" && grep -q "permanently damage" "$TMP/a1" && grep -q "Warranty" "$TMP/a1" && ok "agree without a terminal: shows the text (damage, warranty), refuses (exit 2)" || { bad "agree, no terminal: exit $rc"; cat "$TMP/a1"; }
tty "i accept" agree; rc=$?
[ $rc = 1 ] && grep -q "Not accepted" "$TMP/tty.out" && ok "agree, other words typed (i accept): not accepted (exit 1)" || { bad "agree wrong words: exit $rc"; cat "$TMP/tty.out"; }
grep -q "GPU Tuning Agreement" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && bad "the agreement was stored" || ok "nothing stored"
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q "^Theme=Light" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "agree, I ACCEPT typed: stored in SRSDEF.ini (version 1, the date), the other settings kept" || { bad "agree: exit $rc"; cat "$TMP/tty.out"; cat "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
S agree --show >"$TMP/a2" 2>&1 && grep -q "You have accepted" "$TMP/a2" && ok "agree --show: accepted" || bad "agree --show"
S status --json >"$TMP/st.json" 2>&1
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["agreement_accepted"] is True and d["modified_from_stock"] is True and d["badge"].startswith("voltage -60 mV") and d["can_write"] is True else 1)' "$TMP/st.json" && ok "status --json: agreement_accepted, modified_from_stock, the badge's words, can_write" || { bad "status json"; head -c 800 "$TMP/st.json"; }
S status >"$TMP/st.txt" 2>&1
grep -q "MODIFIED FROM STOCK: voltage -60 mV" "$TMP/st.txt" && ok "burner status: the badge line" || bad "status badge: $(grep -i modified "$TMP/st.txt")"
grep "Your Agreement" "$TMP/st.txt" | grep -q "accepted (GPU tuning at your own risk)" && ! grep "Your Agreement" "$TMP/st.txt" | grep -qE '20[0-9][0-9]-[01][0-9]' && ok "the report (as saved) says the agreement is accepted, without its date" || bad "report agreement line: $(grep 'Your Agreement' "$TMP/st.txt")"
nothing_sent "agree and status"

echo "== (3.0, owner F4) burner agree: the programs that conflict with GPU tuning; switched off only after I ACCEPT"
# the stand-ins: pkexec (it runs only the systemctl stand-in) and systemctl, honoured only with SRS_TESTING=1 and the made-up root
export SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh SRS_TEST_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_PKEXEC_SYSTEMCTL=$HERE/fake-systemctl.sh
export FAKE_PKEXEC_LOG=$TMP/pkexec.log FAKE_SYSTEMCTL_LOG=$TMP/sc.log FAKE_SYSTEMCTL_DIR=$TMP/scdir
mkdir -p "$TMP/scdir"; : >"$TMP/pkexec.log"
cp "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/srsdef.f4"
tux_on() {   # Tux Burner installed by hand: its program and profiles, its unit file; enabled and running (the systemctl stand-in)
    mkdir -p "$R/var/opt/tux-burner/libexec" "$R/var/lib/tux-burner/profiles" "$R/etc/systemd/system"
    printf 'x\n' >"$R/var/opt/tux-burner/libexec/tux-burnerd"; printf '{"name":"mine"}\n' >"$R/var/lib/tux-burner/profiles/mine.json"
    printf '[Service]\nExecStart=/var/opt/tux-burner/libexec/tux-burnerd\n' >"$R/etc/systemd/system/tux-burnerd.service"
    printf 'tux-burnerd.service\n' >"$TMP/scdir/enabled"; printf 'tux-burnerd.service\n' >"$TMP/scdir/active"
}
tux_off() { rm -rf "$R/var/opt" "$R/var/lib/tux-burner" "$R/etc/systemd/system/tux-burnerd.service"; : >"$TMP/scdir/enabled"; : >"$TMP/scdir/active"; }
tuxfp() { (cd "$R" && find var/opt/tux-burner var/lib/tux-burner etc/systemd/system -type f -print0 | sort -z | xargs -0 sha256sum) | sha256sum; }
no_agree_file
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && ! grep -q "CONFLICT WITH GPU TUNING" "$TMP/tty.out" && [ ! -s "$TMP/pkexec.log" ] &&
    ok "F4: nothing conflicts: no section, no systemctl call" || { bad "F4 nothing found: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
tux_on; TFP=$(tuxfp); no_agree_file
tty "i accept" agree; rc=$?
[ $rc = 1 ] && grep -q "To tune your graphics card, SRS needs these programs switched off:" "$TMP/tty.out" && grep -q "^- Tux Burner (its service tux-burnerd.service is installed)" "$TMP/tty.out" &&
    grep -q "When you type I ACCEPT, SRS switches their services off (systemctl disable --now tux-burnerd.service). Their files and settings are kept; you can switch them on again with systemctl enable --now tux-burnerd.service." "$TMP/tty.out" &&
    [ ! -s "$TMP/pkexec.log" ] && ok "F4: Tux Burner installed: the section is shown; other words typed: no systemctl call" || { bad "F4 tux, wrong words: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && [ "$(wc -l <"$TMP/pkexec.log")" = 1 ] && grep -qx "$HERE/fake-systemctl.sh disable --now -- tux-burnerd.service" "$TMP/pkexec.log" &&
    grep -q "tux-burnerd.service: switched off (not running, does not start with the PC)." "$TMP/tty.out" && grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" &&
    ok "F4: I ACCEPT: the agreement stored, then exactly ONE pkexec systemctl disable --now -- tux-burnerd.service, the result per unit" || { bad "F4 tux, I ACCEPT: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
[ "$(tuxfp)" = "$TFP" ] && ok "F4: ... Tux Burner's program, profiles and unit file are all still there, unchanged" || bad "F4: a Tux Burner file changed or went"
tux_on; no_agree_file; : >"$TMP/pkexec.log"
FAKE_PKEXEC_EXIT=126 tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q "Not changed: the administrator password was not given" "$TMP/tty.out" &&
    grep -q "refuses every change while they run" "$TMP/tty.out" && grep -qx "tux-burnerd.service" "$TMP/scdir/active" &&
    ok "F4: the password not given (pkexec 126): the agreement is still saved, and it says the program still runs and changes stay refused" || { bad "F4 cancel: exit $rc"; cat "$TMP/tty.out"; }
lact_on; mkdir -p "$R/proc/4343"; printf 'coolercontrold\n' >"$R/proc/4343/comm"; tux_on; no_agree_file; : >"$TMP/pkexec.log"
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && grep -q "LACT runs: SRS works alongside it and never switches it off" "$TMP/tty.out" && grep -q "CoolerControl runs: SRS works alongside it and never switches it off" "$TMP/tty.out" &&
    [ "$(wc -l <"$TMP/pkexec.log")" = 1 ] && ! grep -qi "lact\|cooler" "$TMP/pkexec.log" &&
    ok "F4: LACT and CoolerControl run: each named in one line, never in the systemctl call" || { bad "F4 lact/cc: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
lact_off; rm -rf "$R/proc/4343"; tux_off
# (second Fable check M3) after the switch-off SRS looks again (bc_tux_burner_still): systemctl says off, but Tux Burner is
# still in the way - a process named tux-burnerd with no unit (started by hand), or only its socket file left over
mkdir -p "$R/proc/4545"; printf 'tux-burnerd\n' >"$R/proc/4545/comm"; no_agree_file; : >"$TMP/pkexec.log"
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && [ "$(wc -l <"$TMP/pkexec.log")" = 1 ] && grep -q "^- Tux Burner (its service runs: a process named tux-burnerd)" "$TMP/tty.out" &&
    grep -q "But Tux Burner still runs: a process named tux-burnerd still runs (started by hand or by another unit, so systemctl did not stop it). SRS's GPU service refuses every change while it is there. Quit it (sudo pkill -x tux-burnerd)" "$TMP/tty.out" &&
    ok "M3: a tux-burnerd process with no unit: after the one call SRS does not say it is off - it says it still runs, and what to do" || { bad "M3 process: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
rm -rf "$R/proc/4545"; : >"$R/run/tux-burnerd.sock"; no_agree_file; : >"$TMP/pkexec.log"
tty "I ACCEPT" agree; rc=$?
[ $rc = 0 ] && [ "$(wc -l <"$TMP/pkexec.log")" = 1 ] &&
    grep -q "But Tux Burner is not gone yet: its socket file /run/tux-burnerd.sock is left over, but no tux-burnerd process runs: the file goes at the next restart of the PC, or remove it: sudo rm /run/tux-burnerd.sock." "$TMP/tty.out" &&
    ok "M3: only a leftover socket file: said so, with how it goes (the next restart, or sudo rm)" || { bad "M3 socket: exit $rc"; cat "$TMP/tty.out" "$TMP/pkexec.log"; }
[ -e "$R/run/tux-burnerd.sock" ] && ok "M3: ... SRS removed nothing" || bad "M3: the socket file went"
rm -f "$R/run/tux-burnerd.sock"
# (second Fable check L4) a systemctl that never answers: each question ends after 3 s and counts as "cannot say" - the
# unit stays named (the safe side) - instead of a window frozen for good
tux_on; : >"$TMP/scdir/hang"; no_agree_file; : >"$TMP/pkexec.log"
t0=$(date +%s); tty "i accept" agree; rc=$?; t1=$(date +%s)
rm -f "$TMP/scdir/hang"
[ $rc = 1 ] && grep -q "^- Tux Burner (its service tux-burnerd.service is installed)" "$TMP/tty.out" && [ $((t1 - t0)) -ge 3 ] && [ $((t1 - t0)) -lt 20 ] && [ ! -s "$TMP/pkexec.log" ] &&
    ok "L4: systemctl does not answer: given up after 3 s ($((t1 - t0)) s in all), Tux Burner's service still named (cannot say = counted), nothing switched off" || { bad "L4 hang: exit $rc, $((t1 - t0)) s"; cat "$TMP/tty.out"; }
tux_off
# (owner F4 + F6) the CoolerControl line takes the service's answer (status "coolercontrol"; only the service can read
# CoolerControl's settings): "controls" = SRS leaves that fan to CoolerControl, "reads-only" = it does not control this card's fan
mkdir -p "$R/proc/4343"; printf 'coolercontrold\n' >"$R/proc/4343/comm"
printf 'controls\namdgpu\n' >|"$LOG.cc"
S agree --show >"$TMP/f4cc1" 2>&1
grep -qF "CoolerControl runs: SRS works alongside it and never switches it off (it may drive your case fans). It controls a graphics card's fan (device settings for amdgpu): SRS leaves that fan to CoolerControl." "$TMP/f4cc1" &&
    ok "F4 + F6: the service says CoolerControl's settings set a graphics card's fan: the line says SRS leaves that fan to CoolerControl" || { bad "F4 + F6 controls"; cat "$TMP/f4cc1"; }
printf 'reads-only\n' >|"$LOG.cc"
S agree --show >"$TMP/f4cc2" 2>&1
grep -qF "CoolerControl runs: SRS works alongside it and never switches it off (it may drive your case fans). It does not control this card's fan" "$TMP/f4cc2" &&
    ! grep -qF "SRS leaves that fan to CoolerControl" "$TMP/f4cc2" && ! grep -qF "SRS leaves that card's fan" "$TMP/f4cc2" &&
    ok "F4 + F6: the service says CoolerControl only reads: the line says it does not control this card's fan" || { bad "F4 + F6 reads-only"; cat "$TMP/f4cc2"; }
printf 'unknown\n' >|"$LOG.cc"
S agree --show >"$TMP/f4cc3" 2>&1
grep -qF "SRS's GPU service could not read CoolerControl's settings, so SRS leaves the graphics cards' fans to CoolerControl." "$TMP/f4cc3" &&
    ok "F4 + F6: the service could not read CoolerControl's settings: the line says SRS leaves the fans to CoolerControl" || { bad "F4 + F6 unknown"; cat "$TMP/f4cc3"; }
rm -rf "$R/proc/4343"
printf 'none\n' >|"$LOG.cc"
S agree --show >"$TMP/f4cc4" 2>&1
! grep -q "CoolerControl" "$TMP/f4cc4" && ok "F4 + F6: CoolerControl neither runs nor is set to start (the service: none): no line" || { bad "F4 + F6 none"; cat "$TMP/f4cc4"; }
rm -f "$LOG.cc"
cp "$TMP/srsdef.f4" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

echo "== apply asks for the agreement on a terminal (design 4.3); a refused first change leaves no \"how it was\""
cp "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/srsdef.keep"; no_agree_file
tty "nope" apply --voltage-offset -70; rc=$?
[ $rc = 2 ] && grep -q "GPU TUNING IS AT YOUR OWN RISK\|GPU tuning is at your own risk" "$TMP/tty.out" && grep -q "Not accepted. Nothing was sent." "$TMP/tty.out" && ok "apply on a terminal without the agreement: shows it; other words typed = nothing sent" || { bad "inline agreement, wrong words: exit $rc"; cat "$TMP/tty.out"; }
nothing_sent "the refused inline agreement"
cp "$TMP/srsdef.keep" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
rm -rf "$XDG_STATE_HOME/srs"
refuse_next out-of-range "voltage offset -70 mV is outside the driver's range for this card"
S apply --voltage-offset -70 --yes >"$TMP/n1" 2>&1; rc=$?
S status --json >"$TMP/hw.json" 2>/dev/null
[ $rc = 1 ] && python3 -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1]))["how_it_was"] is None else 1)' "$TMP/hw.json" && ok "the service refused the first change: no \"how it was\" (the service notes it only when a change goes ahead)" || { bad "stale start note: exit $rc"; cat "$TMP/hw.json"; }
: >"$LOG"

echo "== burner apply: warnings, typed numbers, nothing without a yes"
S apply --voltage-offset -80 </dev/null >"$TMP/b1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Lower the GPU voltage by 80 mV?" "$TMP/b1" && grep -q "Warranty" "$TMP/b1" && grep -q "your decision and your responsibility" "$TMP/b1" && grep -q "To undo" "$TMP/b1" && grep -q "pass --yes" "$TMP/b1" \
    && ok "apply without a terminal or --yes: the warning (what can go wrong, damage, warranty, responsibility, undo), not sent (exit 2)" || { bad "apply no yes: exit $rc"; cat "$TMP/b1"; }
nothing_sent "apply without --yes"
tty "no" apply --voltage-offset -80; rc=$?
[ $rc = 2 ] && grep -q "Cancelled. Nothing was sent." "$TMP/tty.out" && ok "apply on a terminal, answered no: cancelled (exit 2)" || { bad "apply, no: exit $rc"; cat "$TMP/tty.out"; }
nothing_sent "apply answered no"
tty "yes" apply --voltage-offset -80; rc=$?
[ $rc = 0 ] && grep -q "Done" "$TMP/tty.out" && ok "apply on a terminal, answered yes: done (exit 0)" || { bad "apply yes: exit $rc"; cat "$TMP/tty.out"; }
sent 'd["method"] == "gpu_apply_settings" and d["voltage_offset_mv"] == -80 and d["pci"] == "'$PCI'" and d["vendor_id"] == "0x1002" and d["device_id"] == "0x7550" and d["subsystem_vendor_id"] == "0x1234" and d["subsystem_device_id"] == "0x5678" and "above_factory_power" not in d and "override_lact" not in d' \
     "the request: gpu_apply_settings, the card by PCI address and its four ids, the voltage only, no flags"
S status --json >"$TMP/hw.json" 2>/dev/null
python3 -I -c 'import json,sys; sys.exit(0 if json.load(open(sys.argv[1]))["how_it_was"]["voltage_offset_mv"] == -60 else 1)' "$TMP/hw.json" && ok "\"how it was\" (kept by the service) is the card before the first change (-60 mV)" || { bad "start values not noted"; cat "$TMP/hw.json"; }
# the card's file shows the driver's STAGED table: a value it shows already is sent (and committed) all the same
n0=$(changes)
S apply --voltage-offset -80 --yes >"$TMP/b1b" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(changes)" = $((n0 + 1)) ] && grep -q "sent and" "$TMP/b1b" && grep -q "^Done\. The card reads" "$TMP/b1b" && ok "apply of the value the card's file shows (-80 mV): sent again, the warning says why, the answer says done (exit 0)" || { bad "apply of the shown value: exit $rc"; cat "$TMP/b1b"; }
sent 'd["voltage_offset_mv"] == -80 and "power_limit_w" not in d' "the request names -80 mV again"
n0=$(changes)
S apply --power-limit 350 --yes </dev/null >"$TMP/b2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Raise the power limit to 350 W?" "$TMP/b2" && grep -q "8-pin" "$TMP/b2" && grep -q "needs --confirm power=350" "$TMP/b2" && ok "power above factory, --yes but no --confirm: the cable ratings, needs --confirm power=350 (exit 2)" || { bad "power no confirm: exit $rc"; cat "$TMP/b2"; }
S apply --power-limit 350 --yes --confirm power=349 </dev/null >"$TMP/b2" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && ok "--confirm power=349 for 350 W: not sent" || bad "wrong --confirm: exit $rc"
S apply --power-limit 350 --yes --confirm 350 </dev/null >"$TMP/b2" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && grep -q "takes WHAT=VALUE" "$TMP/b2" && ok "a bare --confirm 350 (not saying for what): a wrong option, not sent (exit 2)" || { bad "bare --confirm: exit $rc"; cat "$TMP/b2"; }
S apply --power-limit 350 --yes --confirm clock=350 </dev/null >"$TMP/b2" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && ok "--confirm clock=350 does not confirm a power limit of 350 W: not sent" || { bad "confirm for the wrong item: exit $rc"; cat "$TMP/b2"; }
S apply --power-limit 350 --yes --confirm power=350 >"$TMP/b3" 2>&1; rc=$?
[ $rc = 0 ] && ok "power 350 W with --confirm power=350: done" || { bad "power 350: exit $rc"; cat "$TMP/b3"; }
sent 'd["power_limit_w"] == 350 and d["above_factory_power"] is True' "the request carries above_factory_power"
n0=$(changes)
S apply --power-limit 350 --yes </dev/null >"$TMP/b3b" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(changes)" = "$n0" ] && grep -q "Nothing to change: the card already has this power limit" "$TMP/b3b" && ok "the power limit the card has (350 W) alone: nothing to change, nothing sent (exit 0)" || { bad "equal power alone: exit $rc"; cat "$TMP/b3b"; }
S apply --voltage-offset -80 --power-limit 350 --yes </dev/null >"$TMP/b3c" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(changes)" = $((n0 + 1)) ] && ok "the shown voltage with the power limit the card has (350 W, above factory): sent, no typed number needed (exit 0)" || { bad "shown voltage + equal power: exit $rc"; cat "$TMP/b3c"; }
sent 'd["voltage_offset_mv"] == -80 and "power_limit_w" not in d and "above_factory_power" not in d' "and only the voltage goes in the request (an equal power limit is the one value left out)"
S apply --power-limit 340 --yes </dev/null >"$TMP/b4" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Lower the power limit to 340 W?" "$TMP/b4" && grep -q "It stays above the factory power" "$TMP/b4" && ok "lowering 350 -> 340 W, still above factory: still needs the typed number" || { bad "lower above factory: exit $rc"; cat "$TMP/b4"; }
n0=$(changes)
S apply --power-limit 400 --yes --confirm power=400 >"$TMP/b5" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && grep -q "374 W" "$TMP/b5" && grep -q "nothing was sent" "$TMP/b5" && ok "400 W (above the card's maximum 374 W): refused before sending (exit 2: nothing was sent)" || { bad "400 W: exit $rc"; cat "$TMP/b5"; }
S apply --sclk-offset 650 --yes </dev/null >"$TMP/b6" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "+650 MHz is above the suggested limit (+500 MHz)" "$TMP/b6" && grep -q "needs --confirm clock=650" "$TMP/b6" && ok "clock +650 MHz: needs --confirm clock=650" || { bad "clock 650: exit $rc"; cat "$TMP/b6"; }
S apply --sclk-offset 650 --yes --confirm clock=+650 >"$TMP/b7" 2>&1; rc=$?
[ $rc = 0 ] && ok "clock +650 with --confirm clock=+650: done" || { bad "clock 650 confirmed: exit $rc"; cat "$TMP/b7"; }
sent 'd["sclk_offset_mhz"] == 650 and d["past_suggested_cap"] is True' "the request carries past_suggested_cap"
S apply --voltage-offset -150 --yes >"$TMP/b8" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "floor" "$TMP/b8" && grep -q "nothing was sent" "$TMP/b8" && ok "-150 mV (below the -110 mV floor): refused before sending (exit 2: nothing was sent)" || { bad "below floor: exit $rc"; cat "$TMP/b8"; }
# two items past a rated limit: each --confirm counts for its own item only
n0=$(changes)
S apply --power-limit 360 --sclk-offset 700 --yes --confirm power=700 --confirm clock=360 </dev/null >"$TMP/b9" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && grep -q "needs --confirm clock=700" "$TMP/b9" && ok "power 360 W and clock +700 MHz with the numbers swapped (power=700, clock=360): not sent" || { bad "swapped confirms: exit $rc"; cat "$TMP/b9"; }
S apply --power-limit 360 --sclk-offset 700 --yes --confirm power=360 </dev/null >"$TMP/b9" 2>&1; rc=$?
[ $rc = 2 ] && [ "$(changes)" = "$n0" ] && grep -q "needs --confirm clock=700" "$TMP/b9" && ok "only power=360 given: the clock still needs its own (clock=700), not sent" || { bad "one confirm missing: exit $rc"; cat "$TMP/b9"; }
S apply --power-limit 360 --sclk-offset 700 --yes --confirm power=360 --confirm power=360 </dev/null >"$TMP/b9" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "two --confirm for power" "$TMP/b9" && ok "two --confirm for the same item: a wrong option (exit 2)" || { bad "double confirm: exit $rc"; cat "$TMP/b9"; }
S apply --power-limit 360 --sclk-offset 700 --yes --confirm clock=700 --confirm power=360 >"$TMP/b9" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(changes)" = $((n0 + 1)) ] && ok "each confirmed with its own number (in any order): sent (exit 0)" || { bad "both confirmed: exit $rc"; cat "$TMP/b9"; }
sent 'd["power_limit_w"] == 360 and d["above_factory_power"] is True and d["sclk_offset_mhz"] == 700 and d["past_suggested_cap"] is True' "one request with both values and both flags"

echo "== the service's refusals, in plain words"
for c in "foreign-value|the commit would also send voltage offset -121 mV|another value in that" \
         "asleep|the card is asleep|The card is asleep (powered down" \
         "out-of-range|memory clock 1600 MHz is outside the driver's range|outside what the card's driver accepts" \
         "no-agreement|changes are locked: accept with --accept-agreement=1|has not been accepted for the service itself" \
         "lact-running|LACT is running and controls|LACT is running and controls this card, so the GPU service left"; do
    code=${c%%|*}; rest=${c#*|}; svc=${rest%%|*}; words=${rest#*|}
    refuse_next "$code" "$svc"
    S apply --voltage-offset -90 --yes >"$TMP/r-$code" 2>&1; rc=$?
    [ $rc = 1 ] && grep -qF "$words" "$TMP/r-$code" && grep -qF "The service said: $svc" "$TMP/r-$code" && ok "$code: plain words and the service's own sentence (exit 1)" || { bad "$code: exit $rc"; cat "$TMP/r-$code"; }
done

echo "== inside a sandbox or a virtual machine (the VM / sandbox notice; made-up roots, SRS_TEST_RUNENV_ROOT)"
# a made-up Flatpak sandbox (/.flatpak-info) and a made-up QEMU / KVM machine (hypervisor flag, CPUID signature, DMI name);
# nothing of the real system decides (runenv.c reads only these folders with SRS_TESTING=1)
RE=$TMP/runenv-flatpak RV=$TMP/runenv-vm
rm -rf "$RE" "$RV"; mkdir -p "$RE" "$RV/proc" "$RV/sys/class/dmi/id"
printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\n' >"$RE/.flatpak-info"; : >"$RE/environ"
printf 'processor\t: 0\nflags\t\t: fpu sse sse2 hypervisor svm\n' >"$RV/proc/cpuinfo"; printf 'KVMKVMKVM\n' >"$RV/cpuid-hv"; : >"$RV/environ"
printf 'QEMU\n' >"$RV/sys/class/dmi/id/sys_vendor"; printf 'Standard PC (Q35 + ICH9, 2009)\n' >"$RV/sys/class/dmi/id/product_name"
n0=$(changes) nreq=$(wc -l <"$LOG")
SRS_TEST_RUNENV_ROOT=$RE S apply --voltage-offset -80 --yes </dev/null >"$TMP/sb1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "SRS runs inside the Flatpak sandbox" "$TMP/sb1" && grep -q "Nothing was sent" "$TMP/sb1" && [ "$(changes)" = "$n0" ] \
    && ok "Flatpak: burner apply refuses before sending, with the reason (exit 2)" || { bad "Flatpak apply: exit $rc"; cat "$TMP/sb1"; }
SRS_TEST_RUNENV_ROOT=$RE S status </dev/null >"$TMP/sb2" 2>&1
has "$TMP/sb2" "not used inside the Flatpak sandbox" "Flatpak: burner status says the GPU service is not used inside the sandbox"
has "$TMP/sb2" "Try a setting and Find a safe undervolt are not available here" "Flatpak: ... and that Try a setting and Find a safe undervolt are not available"
hasnt "$TMP/sb2" "--setup" "Flatpak: no set-up command is suggested (it cannot work from a sandbox)"
has "$TMP/sb2" "MODIFIED FROM STOCK" "Flatpak: the card's values are still read (the badge)"
SRS_TEST_RUNENV_ROOT=$RE S status --json </dev/null >"$TMP/sb3.json" 2>/dev/null
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["can_write"] is False and "Flatpak sandbox" in d["why_not"] else 1)' "$TMP/sb3.json" \
    && ok "Flatpak: status --json: can_write false, why_not names the sandbox" || { bad "Flatpak json"; head -c 600 "$TMP/sb3.json"; }
grep -c '"method":"tuning_session_begin"' "$LOG" >"$TMP/sb.n"
SRS_TEST_RUNENV_ROOT=$RE SRS_TEST_STEP_CMD=/nonexistent/srs-test-no-step S search undervolt --plan </dev/null >"$TMP/sb4" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "not started - SRS runs inside the Flatpak sandbox" "$TMP/sb4" && [ "$(changes)" = "$n0" ] && [ "$(grep -c '"method":"tuning_session_begin"' "$LOG")" = "$(cat "$TMP/sb.n")" ] \
    && ok "Flatpak: burner search (Find a safe undervolt) does not start, says why, begins no session (exit 2)" || { bad "Flatpak search: exit $rc"; cat "$TMP/sb4"; }
[ "$(wc -l <"$LOG")" = "$nreq" ] && ok "Flatpak: the GPU service was not even asked (no request at all)" || { bad "Flatpak: requests reached the service"; tail -n +$((nreq + 1)) "$LOG" | head -5; }
# a first-time sandbox user has no agreement (the Flatpak keeps its own settings): the sandbox reason comes first, and
# no damage agreement is offered for something that cannot work there
cp "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/srsdef.keep"; no_agree_file
SRS_TEST_RUNENV_ROOT=$RE S apply --voltage-offset -80 --yes </dev/null >"$TMP/sb5" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "SRS runs inside the Flatpak sandbox" "$TMP/sb5" && ! grep -q "burner agree" "$TMP/sb5" \
    && ok "Flatpak, no agreement, no terminal: the sandbox reason, not \"accept the agreement\" (exit 2)" || { bad "Flatpak no agreement: exit $rc"; cat "$TMP/sb5"; }
SRS_TEST_RUNENV_ROOT=$RE tty "I ACCEPT" apply --voltage-offset -80; rc=$?
[ $rc = 2 ] && grep -q "SRS runs inside the Flatpak sandbox" "$TMP/tty.out" && ! grep -qi "at your own risk" "$TMP/tty.out" && ! grep -q "GPU Tuning Agreement" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "Flatpak, no agreement, on a terminal: the agreement is not shown or stored, the sandbox reason is (exit 2)" || { bad "Flatpak no agreement tty: exit $rc"; cat "$TMP/tty.out"; }
SRS_TEST_RUNENV_ROOT=$RE SRS_TEST_STEP_CMD=/nonexistent/srs-test-no-step S search undervolt --plan </dev/null >"$TMP/sb6" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "not started - SRS runs inside the Flatpak sandbox" "$TMP/sb6" && ! grep -q "agreement" "$TMP/sb6" \
    && ok "Flatpak, no agreement: burner search names the sandbox, not the agreement (exit 2)" || { bad "Flatpak search no agreement: exit $rc"; cat "$TMP/sb6"; }
[ "$(changes)" = "$n0" ] && [ "$(wc -l <"$LOG")" = "$nreq" ] && ok "Flatpak, no agreement: nothing sent, the service not asked" || bad "Flatpak no agreement: something reached the service"
cp "$TMP/srsdef.keep" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
# burner restore start|stock|lact in a sandbox: the sandbox reason, exit 2, nothing sent and LACT's command not run (also
# while LACT "runs", so restore lact cannot get past the gate either)
lact_on; cp "$TMP/lact-run.log" "$TMP/lact-run.sb"
for m in start stock lact; do
    SRS_TEST_RUNENV_ROOT=$RE S restore $m --yes </dev/null >"$TMP/sbr-$m" 2>&1; rc=$?
    [ $rc = 2 ] && grep -q "SRS runs inside the Flatpak sandbox" "$TMP/sbr-$m" && grep -q "Nothing was sent" "$TMP/sbr-$m" && ! grep -q "has not changed this card" "$TMP/sbr-$m" \
        && ok "Flatpak: burner restore $m gives the sandbox reason (exit 2)" || { bad "Flatpak restore $m: exit $rc"; cat "$TMP/sbr-$m"; }
done
cmp -s "$TMP/lact-run.log" "$TMP/lact-run.sb" && ok "Flatpak: restore lact did not run LACT's command" || { bad "Flatpak: restore lact ran LACT's command"; cat "$TMP/lact-run.log"; }
lact_off
[ "$(changes)" = "$n0" ] && [ "$(wc -l <"$LOG")" = "$nreq" ] && ok "Flatpak: restore sent nothing, the service not asked" || bad "Flatpak restore: something reached the service"
SRS_TEST_RUNENV_ROOT=$RV S apply --voltage-offset -80 --yes </dev/null >"$TMP/vm1" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(changes)" = $((n0 + 1)) ] && ok "virtual machine: not refused (a card passed through to it is a real card), sent (exit 0)" || { bad "VM apply: exit $rc"; cat "$TMP/vm1"; }
SRS_TEST_RUNENV_ROOT=$RV S status </dev/null >"$TMP/vm2" 2>&1
has "$TMP/vm2" "SRS runs in a virtual machine (QEMU / KVM): an emulated or virtual graphics card has nothing to" "virtual machine: burner status says what a virtual machine means for SRS Burner"
S status </dev/null >"$TMP/vm3" 2>&1
if grep -qw hypervisor /proc/cpuinfo; then ok "(this PC is itself a virtual machine: the no-VM line check is skipped)"
else hasnt "$TMP/vm3" "SRS runs in a virtual machine" "on a real PC (no made-up root): no virtual machine line"; fi

echo "== burner restore"
S restore start --yes >"$TMP/c1" 2>&1; rc=$?
[ $rc = 0 ] && ok "restore start: done" || { bad "restore start: exit $rc"; cat "$TMP/c1"; }
sent 'd["voltage_offset_mv"] == -60 and d["sclk_offset_mhz"] == 0 and d["power_limit_w"] == 304' "restore start sends the values from before the first change (-60 mV, +0 MHz, 304 W)"
# "how it was" with another program's -121 mV (below SRS's floor): not written back, the rest is
printf '{"voltage_offset_mv": -121, "sclk_offset_mhz": 300, "mclk_max_mhz": null, "power_limit_w": 304}\n' >| "$LOG.start"
S restore start --yes >"$TMP/c1b" 2>&1; rc=$?
# (RTM review L33: exit 1 - the card is not fully back on how it was, and it says so)
[ $rc = 1 ] && grep -q "below SRS's floor (-110 mV): SRS cannot write it back" "$TMP/c1b" && grep -q "Not fully back" "$TMP/c1b" && ok "restore start with -121 mV noted: says it cannot write it back, puts the rest back, exit 1 (not fully back)" || { bad "restore start -121: exit $rc"; cat "$TMP/c1b"; }
sent '"voltage_offset_mv" not in d and d.get("sclk_offset_mhz") == 300' "and the request has the clock, not the -121 mV"
S restore stock </dev/null >"$TMP/c2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Go back to factory settings?" "$TMP/c2" && ok "restore stock without --yes: asks, not sent" || { bad "restore stock no yes: exit $rc"; cat "$TMP/c2"; }
has "$TMP/c2" "card's own fan settings back to the driver's defaults" "  ... the driver's own reset, the card's fan settings included (no fan owner)"
# 3.0 RTM final fixes (p1-F7, the service's rule): while CoolerControl (or LACT) controls the fan, the confirmation says the fan
# and the memory clock are not written (the service resets line by line, no "r"; 4.2.1: on older kernels the commit can
# still put the memory clock back to factory, said)
mkdir -p "$R/sys/class/drm/card0/device/gpu_od/fan_ctrl" "$R/proc/4250"; printf 'coolercontrold\n' >"$R/proc/4250/comm"
S restore stock </dev/null >"$TMP/c2f" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "CoolerControl controls this card's fan, so SRS leaves the fan alone" "$TMP/c2f" && grep -q "The memory clock" "$TMP/c2f" && grep -q "is not written" "$TMP/c2f" && grep -q "before 7.3.9" "$TMP/c2f" && ! grep -q "card's own fan settings back" "$TMP/c2f" \
    && ok "  ... CoolerControl controls the fan: the confirmation says the fan and the memory clock are not written (and that an older kernel's commit can still reset the memory clock)" || { bad "restore stock, fan owner: exit $rc"; cat "$TMP/c2f"; }
rm -rf "$R/sys/class/drm/card0/device/gpu_od" "$R/proc/4250"
S restore stock --yes >"$TMP/c3" 2>&1; rc=$?
[ $rc = 0 ] && ok "restore stock --yes: done" || { bad "restore stock: exit $rc"; cat "$TMP/c3"; }
sent 'd["method"] == "gpu_reset_defaults" and set(d) == {"method", "pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id"}' "restore stock sends gpu_reset_defaults with the card's identity only"
S restore lact --yes >"$TMP/c4" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "LACT is not running" "$TMP/c4" && ok "restore lact without LACT: exit 2" || { bad "restore lact no LACT: exit $rc"; cat "$TMP/c4"; }
lact_on
S restore lact --yes >"$TMP/c5" 2>&1; rc=$?
[ $rc = 0 ] && grep -qxF "fake lact: [cli] [profile] [set] [--] [456]" "$TMP/lact-run.log" && ok "restore lact: LACT's own command (the stand-in on PATH) with its active profile, after --: cli profile set -- 456" || { bad "restore lact: exit $rc"; cat "$TMP/c5" "$TMP/lact-run.log"; }
lact_on "'-x'"
S restore lact --yes >"$TMP/c5b" 2>&1; rc=$?
[ $rc = 0 ] && grep -qxF "fake lact: [cli] [profile] [set] [--] [-x]" "$TMP/lact-run.log" && ok "a profile named -x: passed after --, so it stays a name" || { bad "restore lact -x: exit $rc"; cat "$TMP/c5b" "$TMP/lact-run.log"; }
lact_on "'456'" null
cp "$TMP/lact-run.log" "$TMP/lact-run.keep"
S restore lact --yes >"$TMP/c5c" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "LACT has no profile selected" "$TMP/c5c" && grep -q "does not guess one" "$TMP/c5c" && cmp -s "$TMP/lact-run.log" "$TMP/lact-run.keep" && ok "LACT with no profile in force (current_profile: null): refused, says why, LACT's command not run (no \"default\" guessed)" || { bad "restore lact, no profile: exit $rc"; cat "$TMP/c5c" "$TMP/lact-run.log"; }
lact_on
S apply --voltage-offset -90 --yes >"$TMP/c6" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "needs --override-lact" "$TMP/c6" && ok "apply while LACT runs, no --override-lact: not sent" || { bad "apply with LACT: exit $rc"; cat "$TMP/c6"; }
lact_off
# a test never runs a lact installed on the system: here "lact" first on PATH is a link to /usr/bin/true (harmless if it ran)
lact_on
mkdir -p "$TMP/sysbin"; ln -sf /usr/bin/true "$TMP/sysbin/lact"
cp "$TMP/lact-run.log" "$TMP/lact-run.keep"
env PATH="$TMP/sysbin:/usr/bin:/bin" "$BIN" burner restore lact --yes >"$TMP/c7" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "is a program installed on the system" "$TMP/c7" && ok "in a test, a lact that is a program installed on the system is never run (here a link to /usr/bin/true)" || { bad "system lact in a test: exit $rc"; cat "$TMP/c7"; }
env PATH="$TMP/nolact" "$BIN" burner restore lact --yes >"$TMP/c7b" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "no stand-in named lact on PATH" "$TMP/c7b" && cmp -s "$TMP/lact-run.log" "$TMP/lact-run.keep" && ok "no stand-in on PATH: nothing run, says so" || { bad "no stand-in: exit $rc"; cat "$TMP/c7b"; }
lact_off
echo "== burner profile apply --until-exit with the stand-in (RTM review M3 / M4 / M5)"
cp "$D0/pp_od_clk_voltage" "$TMP/keep.od"; cp "$H0/power1_cap" "$TMP/keep.cap"
agree_file
S profile save until1 --voltage-offset -80 --yes >"$TMP/u0" 2>&1 || { bad "profile save until1"; cat "$TMP/u0"; }
# M3: the game's own arguments after -- (a Source-engine "-h 1080", a --help) are the game's: it starts
fake tuning || exit 1
S profile apply until1 --until-exit --yes -- sh -c 'echo ran >"$1"; exit 5' sh "$TMP/m3ran" -h 1080 --help >"$TMP/u1" 2>&1; rc=$?
[ $rc = 5 ] && [ "$(cat "$TMP/m3ran" 2>/dev/null)" = ran ] && ! grep -q "^usage:" "$TMP/u1" && grep -q '"method":"tuning_session_end"' "$LOG" \
    && ok "M3: -h and --help after -- belong to the game: the game ran (exit 5), no usage printed" || { bad "M3: exit $rc"; cat "$TMP/u1"; }
# M5: while the session is open the service answers "status" too late (1.5 s): the heartbeat and the end still go out
fake tuning FAKE_SLOW_STATUS_IN_SESSION=1 || exit 1
S profile apply until1 --until-exit --yes -- sh -c 'sleep 7' >"$TMP/u2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q '"method":"tuning_session_heartbeat"' "$LOG" && grep -q '"method":"tuning_session_end".*"restore":"start"' "$LOG" && grep -q "the card is back on what it had before the profile" "$TMP/u2" \
    && ok "M5: a slow status answer during the game does not stop the heartbeat; the session is ended with the start values back" || { bad "M5: exit $rc"; cat "$TMP/u2"; grep session "$LOG"; }
# M4: the service ANSWERS that putting the card back failed: said so, with its words and the way back - not "did not answer"
fake tuning FAKE_END_FAIL=return-failed || exit 1
S profile apply until1 --until-exit --yes -- sh -c 'exit 3' >"$TMP/u3" 2>&1; rc=$?
[ $rc = 3 ] && grep -q "putting the card back FAILED (return-failed): the fake service could not put the start values back" "$TMP/u3" && grep -q "burner restore start" "$TMP/u3" \
    && ! grep -q "did not answer" "$TMP/u3" && ok "M4: a failed return is reported as FAILED with the service's words and the way back (exit 3 is the game's)" || { bad "M4: exit $rc"; cat "$TMP/u3"; }
# M4: the change refused after the session began: its end is said too (here the end fails as well)
fake tuning FAKE_END_FAIL=return-failed || exit 1
refuse_next write-failed "the made-up driver refused the voltage offset"
S profile apply until1 --until-exit --yes -- sh -c 'exit 4' >"$TMP/u4" 2>&1; rc=$?
[ $rc = 4 ] && grep -q "was NOT applied" "$TMP/u4" && grep -q "putting the card back FAILED (return-failed)" "$TMP/u4" \
    && ok "M4: a change that did not go through, then a failed end: both said, the game still runs (exit 4)" || { bad "M4 early: exit $rc"; cat "$TMP/u4"; }
cp "$TMP/keep.od" "$D0/pp_od_clk_voltage"; cp "$TMP/keep.cap" "$H0/power1_cap"

echo "== the LACT fingerprint (design 4.7): a copy of LACT's settings file before a change; a line when it changed afterwards"
lact_on
fake tuning FAKE_ALLOW_LACT=1 || exit 1
BK=$XDG_DATA_HOME/srs/lact-backups
rm -rf "$BK"
S apply --power-limit 300 --override-lact --yes >"$TMP/f1" 2>&1; rc=$?
nb=$(command ls "$BK"/config-*.yaml 2>/dev/null | wc -l)
[ $rc = 0 ] && [ "$nb" = 1 ] && cmp -s "$BK"/config-*.yaml "$R/etc/lact/config.yaml" && [ "$(stat -c %a "$BK"/config-*.yaml)" = 600 ] && [ "$(stat -c %a "$BK")" = 700 ] \
    && ok "before the change: one copy of LACT's file in ~/.local/share/srs/lact-backups (0600, folder 0700)" || { bad "LACT backup: exit $rc, $nb copies"; cat "$TMP/f1"; command ls -la "$BK"; }
S status >"$TMP/f2" 2>&1
hasnt "$TMP/f2" "changed after SRS's last change" "LACT's file unchanged: no line"
S apply --power-limit 290 --override-lact --yes >/dev/null 2>&1
[ "$(command ls "$BK"/config-*.yaml | wc -l)" = 1 ] && ok "a second change with the same LACT file: no second copy" || bad "a copy of the same file again"
sed -i 's/power_cap: 374.0/power_cap: 360.0/' "$R/etc/lact/config.yaml"   # LACT (or somebody) saved other settings
S status >"$TMP/f3" 2>&1
has "$TMP/f3" "LACT's saved settings (/etc/lact/config.yaml) changed after SRS's last change of this card (SRS never writes that file)" "LACT's file changed afterwards: the report says so"
has "$TMP/f3" "The copy from before: ~/.local/share/srs/lact-backups/config-" "with the copy's name (the home folder as ~)"
has "$TMP/f3" "- power_cap: 374.0" "the line that went"
has "$TMP/f3" "+ power_cap: 360.0" "and the line that came"
hasnt "$TMP/f3" "$HOME" "no home folder path in the report"
S status --json >"$TMP/f4.json" 2>&1
python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["lact"]["changed_since_srs_change"] is True and d["lact"]["backup"].startswith("~/") else 1)' "$TMP/f4.json" \
    && ok "JSON: lact.changed_since_srs_change, lact.backup" || { bad "JSON fingerprint"; head -c 800 "$TMP/f4.json"; }
sleep 1   # (the copies are named by the second)
S apply --power-limit 300 --override-lact --yes >/dev/null 2>&1
S status >"$TMP/f5" 2>&1
[ "$(command ls "$BK"/config-*.yaml | wc -l)" = 2 ] && ! grep -q "changed after SRS's last change" "$TMP/f5" && ok "the next change keeps a copy of the new file; the line is gone" || { bad "after the next change"; command ls -la "$BK"; }
printf 'made-up-boot-id-2\n' >"$R/proc/sys/kernel/random/boot_id"
sed -i 's/power_cap: 360.0/power_cap: 350.0/' "$R/etc/lact/config.yaml"
S status >"$TMP/f6" 2>&1
hasnt "$TMP/f6" "changed after SRS's last change" "after a restart of the PC (another boot) the line is not shown"
printf 'made-up-boot-id-1\n' >"$R/proc/sys/kernel/random/boot_id"
grep -rq "lact-backups" "$R/etc" && bad "SRS wrote into LACT's folder" || ok "SRS never wrote into LACT's folder"
rm -rf "$BK"   # the later parts start without a copy (their LACT file is another one)
lact_off
fake locked || exit 1
S apply --voltage-offset -90 --yes >"$TMP/c8" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "changes locked" "$TMP/c8" && ok "a service with changes locked (no agreement there): not sent, says so" || { bad "locked: exit $rc"; cat "$TMP/c8"; }
svc_stop
S apply --voltage-offset -90 --yes >"$TMP/c9" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "not set up or not running\|not installed" "$TMP/c9" && ok "no service: not sent (exit 2), says why" || { bad "no service: exit $rc"; cat "$TMP/c9"; }

# ---------------------------------------------------------------- the end-to-end run: srs-burnerd's TEST build on the made-up driver
if [ -n "$BD" ] && [ -x "$BD" ] && [ -n "$SHIM" ] && [ -f "$SHIM" ]; then
    echo "== burner apply through srs-burnerd's test build (made-up driver, writes recorded)"
    fixture -60 0 1250 304
    mkdir -p "$TMP/etc"; CONF=$TMP/etc/srs-burnerd.conf
    printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >"$CONF"; chmod 644 "$CONF"
    WLOG=$TMP/writes.log; : >"$WLOG"
    rm -f "$SOCK"
    ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >"$TMP/burnerd.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
    S apply --voltage-offset -80 --yes >"$TMP/e1" 2>&1; rc=$?
    [ $rc = 0 ] && [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -80|s 0|m 1 1250|c" ] && ok "apply -80 mV: the service wrote vo -80, staged the other lines again as they are, then c" || { bad "e2e apply: exit $rc, writes $(cut -f2 "$WLOG" | paste -sd'|')"; cat "$TMP/e1"; }
    : >"$WLOG"
    S apply --voltage-offset -80 --yes >"$TMP/e1b" 2>&1; rc=$?
    [ $rc = 0 ] && [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -80|s 0|m 1 1250|c" ] && grep -q "^Done\. The card reads" "$TMP/e1b" && ok "apply -80 mV again (the file shows it): staged and committed again, vo -80, c; the answer says done" || { bad "e2e apply again: exit $rc, writes $(cut -f2 "$WLOG" | paste -sd'|')"; cat "$TMP/e1b"; }
    : >"$WLOG"
    S apply --power-limit 330 --yes --confirm power=330 >"$TMP/e2" 2>&1; rc=$?
    [ $rc = 0 ] && grep -q "power1_cap" "$WLOG" && ok "power 330 W confirmed: written by the service (above_factory_power accepted)" || { bad "e2e power: exit $rc"; cat "$TMP/e2"; cat "$WLOG"; }
    : >"$WLOG"
    S apply --sclk-offset 650 --yes --confirm clock=650 >"$TMP/e2b" 2>&1; rc=$?
    [ $rc = 0 ] && [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "s 650|vo -80|m 1 1250|c" ] && ok "clock +650 MHz confirmed: past_suggested_cap accepted by the service, it wrote s 650, c" || { bad "e2e clock: exit $rc, writes $(cut -f2 "$WLOG" | paste -sd'|')"; cat "$TMP/e2b"; }
    : >"$WLOG"
    S restore stock --yes >"$TMP/e2c" 2>&1; rc=$?
    [ $rc = 0 ] && cut -f2 "$WLOG" | paste -sd'|' | grep -q '^r|c|304000000$' && ok "restore stock: gpu_reset_defaults accepted, the service wrote r, c, then the factory power limit" || { bad "e2e restore stock: exit $rc, writes $(cut -f2 "$WLOG" | paste -sd'|')"; cat "$TMP/e2c"; }
    fixture -121 300 1375 374      # the owner's card shape: LACT's -121 mV below SRS's floor stays in the table
    : >"$WLOG"
    S apply --sclk-offset 250 --yes >"$TMP/e3" 2>&1; rc=$?
    [ $rc = 2 ] && grep -q "outside SRS's limits\|foreign" "$TMP/e3" && ! grep -q 'ok$' "$WLOG" && ok "a clock change with -121 mV in the table: refused before sending (foreign-value, exit 2), nothing written" || { bad "e2e foreign: exit $rc"; cat "$TMP/e3"; cat "$WLOG"; }
    grep -q "BLOCKED" "$WLOG" && bad "a real /sys path was opened for writing" || ok "no real /sys path was opened for writing"
    svc_stop
else echo "  skip  the end-to-end run (BURNERD_TEST_BIN and FAKE_SYSFS_SO not given)"; fi

# ---------------------------------------------------------------- the SRS Burner tab under Xvfb
if [ -n "$GUI" ] && [ -x "$GUI" ] && command -v Xvfb >/dev/null; then
    echo "== GUI: the SRS Burner tab's Try a setting page (Xvfb, private bus)"
    case "${DBUS_SESSION_BUS_ADDRESS:-}" in *"$TMP"*|*nonexistent*|*/srs-bus-rt.*|unix:path=/tmp/dbus-*|unix:abstract=*) ok "the session bus is a private one" ;; *) echo "  note  bus address: ${DBUS_SESSION_BUS_ADDRESS:-unset}" ;; esac
    # Xvfb picks a free display itself and writes its number to fd 3 once it accepts connections
    Xvfb -displayfd 3 -screen 0 1600x1200x24 -nolisten tcp 3>"$TMP/xvfb.fd" >"$TMP/xvfb.log" 2>&1 & XPID=$!
    for i in $(seq 1 100); do [ -s "$TMP/xvfb.fd" ] && break; kill -0 "$XPID" 2>/dev/null || break; sleep 0.1; done
    dn=$(head -n1 "$TMP/xvfb.fd" 2>/dev/null | tr -cd '0-9')
    if [ -z "$dn" ] || ! kill -0 "$XPID" 2>/dev/null; then
        bad "Xvfb did not start (no display number within 10 s)"; sed 's/^/        /' "$TMP/xvfb.log" | head -20
        echo "SOME FAILED"; exit 1
    fi
    d=:$dn
    ok "Xvfb started on its own free display ($d)"
    SHOTS=$TMP/shots; mkdir -p "$SHOTS"
    gui() {   # gui TAG: run the page with $TMP/script-TAG, its log in $TMP/gui-TAG.log
        env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_BURNER_SCRIPT="$TMP/script-$1" SRS_TEST_BURNER_LOG="$TMP/gui-$1.log" \
            timeout 120 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-$1.out" 2>&1
        grep -q "script: end\|script: quit" "$TMP/gui-$1.log" 2>/dev/null || { bad "$1: the script did not finish"; tail -20 "$TMP/gui-$1.out"; tail -20 "$TMP/gui-$1.log"; }
        srs_glib_check "$TMP/gui-$1.out" "$1" || fail=1   # (3.0 phase 12 triple check: tests/private-bus.sh)
    }
    sect() { awk -v n="$2" '/^> /{k++} k==n' "$1"; }   # the output of the script's n-th command
    # every dialog the scripts opened: the default button is Cancel (or Close)
    defaults_cancel() {
        local bad_d; bad_d=$(grep -A1 '^dialog: ' "$1" | grep '  default:' | grep -v -e '_Cancel' -e '_Close')
        [ -z "$bad_d" ] && ok "$2: every dialog's default button is Cancel / Close ($(grep -c '^dialog: [^n]' "$1") dialogs)" || bad "$2: a dialog with another default: $bad_d"
    }

    fixture -60 0 1250 304
    fake tuning || exit 1
    no_agree_file
    cat >"$TMP/script-unlock" <<EOF
dump
shot $SHOTS/burner-locked.png
click unlock
dialog
shot $SHOTS/burner-agreement.png
dialog-enter
dump
click unlock
dialog-tick 0
dialog-type 0 i accept
dialog
dialog-type 0 I ACCEPT
dialog
dialog-press Unlock GPU tuning
dump
quit
EOF
    gui unlock
    L=$TMP/gui-unlock.log
    has "$L" "tab: opened on quick" "the SRS Burner tab opens on Quick tune with an AMD card (its script then shows Try a setting)"
    sect "$L" 1 >"$TMP/u1"
    has "$TMP/u1" "locked: 1" "locked before the agreement"
    has "$TMP/u1" "tune: 0" "no setting rows before the agreement"
    has "$TMP/u1" "badge: MODIFIED FROM STOCK: voltage -60 mV [orange]" "the badge shows before the agreement too (orange)"
    sect "$L" 4 >"$TMP/u2"
    has "$TMP/u2" "dialog: Unlock GPU tuning" "Unlock GPU tuning... opens the agreement"
    has "$TMP/u2" "default: _Cancel" "its default button is Cancel"
    has "$TMP/u2" "focus: _Cancel" "and Cancel has the focus"
    has "$TMP/u2" "button: _Unlock GPU tuning (greyed)" "Unlock is greyed at first"
    has "$TMP/u2" "permanently damage the graphics card" "the agreement names damage"
    has "$TMP/u2" "Warranty." "warranty"
    has "$TMP/u2" "you alone are responsible" "responsibility"
    has "$TMP/u2" "Go back to factory settings" "how to undo"
    has "$TMP/u2" "until SRS has made a change there is nothing to go back to" "says \"how it was\" needs a change by SRS first"
    has "$TMP/u2" "cannot be put back" "and that a value outside SRS's limits cannot be put back"
    has "$TMP/u2" "While LACT runs, SRS's GPU service refuses both" "and that both are refused while LACT runs"
    sect "$L" 7 >"$TMP/u3"
    has "$TMP/u3" "locked: 1" "Enter = Cancel: still locked"
    has "$TMP/u3" "agreement: 0" "and nothing stored"
    sect "$L" 11 >"$TMP/u4"
    has "$TMP/u4" "button: _Unlock GPU tuning (greyed)" "ticked, but the wrong words typed: Unlock still greyed"
    sect "$L" 13 >"$TMP/u5"
    grep -q "button: _Unlock GPU tuning$" "$TMP/u5" && ok "ticked and I ACCEPT typed: Unlock can be pressed" || { bad "Unlock not enabled"; cat "$TMP/u5"; }
    sect "$L" 15 >"$TMP/u6"
    has "$TMP/u6" "tune: 1" "unlocked: the setting rows are shown"
    grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "the agreement is stored for this user" || bad "agreement not stored"
    defaults_cancel "$L" "unlock"
    nothing_sent "the whole unlock run"

    # U1 (the owner, on the RTM build): Enter in the I ACCEPT field used to close the dialog through its default (Cancel)
    # without a word. Now it unlocks when the tick and the words are right, and otherwise only says what is missing
    fixture -60 0 1250 304
    fake tuning || exit 1
    no_agree_file
    cat >"$TMP/script-unlock-enter" <<EOF
click unlock
dialog-focus 0
key Return
dialog
dialog-tick 0
dialog-type 0 accept
dialog-focus 0
key Return
dialog
dialog-type 0 I ACCEPT
dialog-focus 0
key Return
dump
quit
EOF
    gui unlock-enter
    L=$TMP/gui-unlock-enter.log
    [ "$(grep -c '^unlock: Enter in the field - not yet (nothing cancelled)' "$L")" = 2 ] &&
        ok "U1: Enter in the field with the box not ticked, then with \"accept\" typed: not yet, nothing cancelled (twice)" || bad "U1: Enter not yet: $(grep -E '^(unlock|key):' "$L")"
    sect "$L" 4 >"$TMP/ue4"
    has "$TMP/ue4" "dialog: Unlock GPU tuning" "U1: ... the agreement is still open after Enter"
    has "$TMP/ue4" "text: Not yet: tick the box above and type I ACCEPT exactly (capital letters), then press Enter or Unlock GPU tuning." "U1: ... and says what is missing"
    has "$TMP/ue4" "default: _Cancel" "U1: ... Cancel stays the default button"
    has "$TMP/ue4" "text: Type I ACCEPT (in capital letters) to unlock:" "U1: ... the dialog says capital letters"
    sect "$L" 9 >"$TMP/ue9"
    has "$TMP/ue9" "button: _Unlock GPU tuning (greyed)" "U1: lower-case \"accept\" is not the words: Unlock stays greyed (exact match)"
    has "$TMP/ue9" "Not yet: tick the box above" "U1: ... and Enter says so"
    sect "$L" 13 >"$TMP/ue13"
    has "$TMP/ue13" "tune: 1" "U1: ticked, I ACCEPT typed, Enter in the field: unlocked"
    grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "U1: ... and the agreement is stored" || bad "U1: agreement not stored after Enter"
    nothing_sent "the U1 unlock run"

    # owner F1 ("the gui needs to make it easier to override lact"): Limits and LACT... runs srs-burnerd --set-limit through
    # pkexec - here a logging stand-in (tests/fake-pkexec.sh) that runs nothing
    agree_file
    PKL=$TMP/pkexec.log; : >| "$PKL"
    printf '%s\n' dump "click limits" dialog "shot $SHOTS/burner-limits.png" "dialog-spin 0 -130" "dialog-press Next" dialog \
        "shot $SHOTS/burner-limits-warning.png" "dialog-tick 0" "dialog-type 0 i accept" \
        "dialog-focus 0" "key Return" dialog "dialog-press Cancel" dump quit >"$TMP/script-lim1"
    SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKL gui lim1
    L=$TMP/gui-lim1.log
    sect "$L" 1 >"$TMP/m1"
    has "$TMP/m1" "limits-button: 1" "F1: the Limits box has Limits and LACT... (with the test's pkexec)"
    ! grep -q "Changing a limit needs the administrator password" "$TMP/m1" && ok "F1: ... in place of the old hint" || bad "F1: the old hint is still shown"
    sect "$L" 3 >"$TMP/m3"
    has "$TMP/m3" "dialog: Limits and LACT" "F1: Limits and LACT... opens its dialog"
    has "$TMP/m3" "default: _Cancel" "F1: ... Cancel is the default"
    has "$TMP/m3" "text: Now (from " "F1: ... it shows the limits now and where they came from"
    has "$TMP/m3" "tick: _Allow testing while LACT runs (Test anyway)" "F1: ... with the LACT override as a tick box"
    sect "$L" 7 >"$TMP/m6"
    has "$TMP/m6" "You are removing a safety limit" "F1: floor -130 mV (past the default): the strong warning"
    has "$TMP/m6" "MOVE THE UNDERVOLT FLOOR TO -130 mV?  (default -110 mV)" "F1: ... in srs-burnerd's own words (one text, bp_limit_warning)"
    has "$TMP/m6" "button: _Change the limits (greyed)" "F1: ... Change the limits is greyed until the words are typed"
    has "$TMP/m6" "default: _Cancel" "F1: ... and Cancel is the default"
    grep -q "^limits: Enter in the field - not yet (nothing cancelled)" "$L" && ok "F1: Enter with lower-case words: not yet, nothing cancelled" || bad "F1: Enter: $(grep '^limits:' "$L")"
    sect "$L" 13 >"$TMP/m11"
    has "$TMP/m11" "Not yet: tick the box above and type I ACCEPT exactly (capital letters), then press Enter or Change the limits." "F1: ... and says what is missing"
    [ ! -s "$PKL" ] && ! grep -q "^limits: run" "$L" && ok "F1: loosening without the typed words (then Cancel): pkexec was never called" || bad "F1: pkexec was called: $(cat "$PKL")"

    printf '%s\n' "click limits" "dialog-spin 0 -130" "dialog-tick 0" "dialog-press Next" "dialog-tick 0" "dialog-type 0 I ACCEPT" \
        "dialog-press Change the limits" wait-dialog dialog "dialog-press Close" dump quit >"$TMP/script-lim2"
    : >| "$PKL"
    SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKL gui lim2
    L=$TMP/gui-lim2.log
    [ "$(cat "$PKL")" = "/usr/lib/srs/srs-burnerd --set-limit voltage-floor=-130 --i-accept-the-risk
/usr/lib/srs/srs-burnerd --set-limit allow-lact-override=1 --i-accept-the-risk" ] &&
        ok "F1: floor -130 mV and Test anyway, I ACCEPT typed: two calls, pkexec srs-burnerd --set-limit NAME=VALUE --i-accept-the-risk each" || bad "F1: pkexec calls: $(cat "$PKL")"
    sect "$L" 9 >"$TMP/n9"
    has "$TMP/n9" "The limits were changed" "F1: ... the result says so"
    has "$TMP/n9" "voltage-floor=-130: changed: srs-burnerd's limits (fake pkexec): voltage-floor=-130" "F1: ... with srs-burnerd's own line for each"

    printf '%s\n' "click limits" "dialog-spin 1 800" "dialog-press Next" dialog "dialog-press Change the limits" wait-dialog dialog "dialog-press Close" quit >"$TMP/script-lim3"
    : >| "$PKL"
    SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKL FAKE_PKEXEC_EXIT=127 gui lim3
    L=$TMP/gui-lim3.log
    sect "$L" 4 >"$TMP/o4"
    has "$TMP/o4" "Change these limits?" "F1: a stricter ceiling (+800 MHz): a normal confirmation"
    ! grep -q "tick: I have _read this" "$TMP/o4" && ok "F1: ... no typed words for a stricter limit" || bad "F1: a stricter limit asked for the typed words"
    [ "$(cat "$PKL")" = "/usr/lib/srs/srs-burnerd --set-limit sclk-ceiling=800" ] && ok "F1: ... one call, without --i-accept-the-risk" || bad "F1: pkexec calls: $(cat "$PKL")"
    sect "$L" 7 >"$TMP/o7"
    has "$TMP/o7" "sclk-ceiling=800: not changed: the administrator password was not given" "F1: pkexec cancelled (127): not changed: the administrator password was not given"

    printf '%s\n' "click limits" "dialog-spin 0 -130" "dialog-press Default" "dialog-press Next" wait-dialog dialog "dialog-press Close" quit >"$TMP/script-lim4"
    : >| "$PKL"
    SRS_TEST_PKEXEC=$HERE/fake-pkexec.sh FAKE_PKEXEC_LOG=$PKL gui lim4
    L=$TMP/gui-lim4.log
    sect "$L" 6 >"$TMP/p6"
    has "$TMP/p6" "Nothing changed" "F1: Default puts the floor back to -110 mV: nothing changed, nothing sent"
    [ ! -s "$PKL" ] && ok "F1: ... pkexec was not called" || bad "F1: pkexec calls: $(cat "$PKL")"

    printf '%s\n' dump quit >"$TMP/script-lim5"
    PK_KEEP=$SRS_TEST_PKEXEC; unset SRS_TEST_PKEXEC   # (F4 exports the test pkexec for the whole run)
    gui lim5
    export SRS_TEST_PKEXEC=$PK_KEEP
    has "$TMP/gui-lim5.log" "limits-button: 0" "F1: without srs-burnerd installed (and no test pkexec): Limits and LACT... is greyed"
    # (second Fable check L3) srs-burnerd "installed" in the made-up root, no test pkexec: under SRS_TESTING the real pkexec
    # is never run (as F4) - the window says none was found and sends nothing
    mkdir -p "$R/usr/lib/srs"; printf '#!/bin/sh\nexit 99\n' >"$R/usr/lib/srs/srs-burnerd"; chmod 755 "$R/usr/lib/srs/srs-burnerd"
    printf '%s\n' dump "click limits" "dialog-spin 1 800" "dialog-press Next" "dialog-press Change the limits" wait-dialog dialog "dialog-press Close" quit >"$TMP/script-lim6"
    : >| "$PKL"; unset SRS_TEST_PKEXEC
    gui lim6
    export SRS_TEST_PKEXEC=$PK_KEEP
    rm -rf "$R/usr/lib/srs"
    L=$TMP/gui-lim6.log
    has "$L" "limits-button: 1" "L3: srs-burnerd in the made-up root: Limits and LACT... can be pressed"
    has "$L" "pkexec (polkit) is not installed" "L3: ... with SRS_TESTING and no test pkexec, the real pkexec is never run: none found, nothing changed"
    [ ! -s "$PKL" ] && ! grep -q "^limits: run" "$L" && ok "L3: ... nothing was run" || bad "L3: a call: $(cat "$PKL"; grep '^limits: run' "$L")"
    defaults_cancel "$TMP/gui-lim1.log" "F1 lim1"; defaults_cancel "$TMP/gui-lim2.log" "F1 lim2"; defaults_cancel "$TMP/gui-lim3.log" "F1 lim3"
    nothing_sent "the F1 Limits and LACT runs"
    # (3.0, owner F4) the agreement names the programs that conflict with GPU tuning; their services go off only after I ACCEPT
    fixture -60 0 1250 304
    fake tuning || exit 1
    no_agree_file
    : >"$TMP/pkexec.log"
    printf 'click unlock\ndialog\ndialog-press Cancel\ndump\nquit\n' >"$TMP/script-f4none"
    gui f4none
    L=$TMP/gui-f4none.log
    hasnt "$L" "Programs that conflict with GPU tuning" "F4: nothing conflicts: the agreement has no such section"
    has "$L" "  conflicts: hidden" "F4: ... and the page shows no Switch them off..."
    tux_on; TFP=$(tuxfp)
    cat >"$TMP/script-f4" <<EOF
dump
click unlock
dialog
shot $SHOTS/burner-agreement-conflicts.png
dialog-press Cancel
click unlock
dialog-tick 0
dialog-type 0 I ACCEPT
dialog-press Unlock GPU tuning
wait-dialog
dialog
dialog-press Close
dump
quit
EOF
    : >"$TMP/pkexec.log"
    gui f4
    L=$TMP/gui-f4.log
    sect "$L" 1 >"$TMP/f4a"
    has "$TMP/f4a" "  conflicts: hidden" "F4 + L5: Tux Burner installed, the agreement not accepted yet: no Switch them off... on the page (Unlock GPU tuning... names it and switches it off after I ACCEPT)"
    sect "$L" 3 >"$TMP/f4b"
    has "$TMP/f4b" "text: Programs that conflict with GPU tuning" "F4: the agreement has the section"
    has "$TMP/f4b" "To tune your graphics card, SRS needs these programs switched off:" "F4: ... in plain words"
    has "$TMP/f4b" "Tux Burner (its service tux-burnerd.service is installed)" "F4: ... naming Tux Burner and how it was found"
    has "$TMP/f4b" "When you type I ACCEPT, SRS switches their services off (systemctl disable --now tux-burnerd.service)" "F4: ... and what I ACCEPT does"
    grep -q "^switch-off: argv" <(sect "$L" 5) && bad "F4: Cancel ran systemctl" || ok "F4: Cancel: no systemctl call"
    [ "$(grep -c '^switch-off: argv' "$L")" = 1 ] && grep -qx "switch-off: argv $HERE/fake-pkexec.sh $HERE/fake-systemctl.sh disable --now -- tux-burnerd.service" "$L" &&
        [ "$(wc -l <"$TMP/pkexec.log")" = 1 ] && ok "F4: tick + I ACCEPT: exactly one call, pkexec systemctl disable --now -- tux-burnerd.service (full paths, no shell)" || { bad "F4 GUI argv"; grep "switch-off" "$L"; cat "$TMP/pkexec.log"; }
    sect "$L" 11 >"$TMP/f4c"
    has "$TMP/f4c" "The agreement is saved." "F4: the result says the agreement is saved"
    has "$TMP/f4c" "tux-burnerd.service: switched off (not running, does not start with the PC)." "F4: ... and the result per unit"
    sect "$L" 13 >"$TMP/f4d"
    has "$TMP/f4d" "tune: 1" "F4: unlocked"
    has "$TMP/f4d" "  conflicts: hidden" "F4: ... and, Tux Burner's service off, no Switch them off... any more"
    [ "$(tuxfp)" = "$TFP" ] && ok "F4: Tux Burner's files are all still there" || bad "F4 GUI: a Tux Burner file changed or went"
    tux_on; no_agree_file; : >"$TMP/pkexec.log"
    cat >"$TMP/script-f4cancel" <<EOF
click unlock
dialog-tick 0
dialog-type 0 I ACCEPT
dialog-press Unlock GPU tuning
wait-dialog
dialog
dialog-press Close
dump
click conflicts-off
dialog
dialog-press Switch them off
wait-dialog
dialog
dialog-press Close
dump
quit
EOF
    FAKE_PKEXEC_EXIT=126 gui f4cancel
    L=$TMP/gui-f4cancel.log
    sect "$L" 6 >"$TMP/f4e"
    has "$TMP/f4e" "Not changed: the administrator password was not given" "F4: the password not given: said plainly"
    has "$TMP/f4e" "The agreement is saved." "F4: ... the agreement is still saved"
    has "$TMP/f4e" "refuses every change while they run" "F4: ... and changes stay refused until they are off"
    sect "$L" 8 >"$TMP/f4f"
    has "$TMP/f4f" "tune: 1" "F4: ... unlocked all the same"
    has "$TMP/f4f" "  conflicts: shown" "F4: ... Switch them off... offered on the page"
    sect "$L" 10 >"$TMP/f4g"
    has "$TMP/f4g" "dialog: Switch them off" "F4: Switch them off... asks first"
    has "$TMP/f4g" "default: _Cancel" "F4: ... Cancel is the default"
    [ "$(grep -c '^switch-off: argv' "$L")" = 2 ] && ok "F4: ... and tries the one call again (still no password: two calls in all)" || bad "F4 switch-off again: $(grep -c '^switch-off: argv' "$L") calls"
    grep -q "^GPU Tuning Agreement=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "F4: the agreement is stored" || bad "F4: agreement not stored after a cancelled pkexec"
    tux_off
    # (owner F4 + F6) the agreement's CoolerControl line takes the service's answer (only it can read CoolerControl's settings)
    mkdir -p "$R/proc/4344"; printf 'coolercontrold\n' >"$R/proc/4344/comm"; no_agree_file
    printf 'controls\namdgpu\n' >|"$LOG.cc"
    printf 'click unlock\ndialog\ndialog-press Cancel\nquit\n' >"$TMP/script-f4cc"
    gui f4cc
    sect "$TMP/gui-f4cc.log" 2 >"$TMP/f4h"
    has "$TMP/f4h" "CoolerControl runs: SRS works alongside it and never switches it off (it may drive your case fans). It controls a graphics card's fan (device settings for amdgpu): SRS leaves that fan to CoolerControl." \
        "F4 + F6: the service says CoolerControl's settings set a graphics card's fan: the agreement says SRS leaves that fan to CoolerControl"
    printf 'reads-only\n' >|"$LOG.cc"
    gui f4cc
    sect "$TMP/gui-f4cc.log" 2 >"$TMP/f4i"
    has "$TMP/f4i" "It does not control this card's fan (SRS's GPU service read its settings: it only reads the card's temperature)" \
        "F4 + F6: the service says CoolerControl only reads: the agreement says it does not control this card's fan"
    hasnt "$TMP/f4i" "SRS leaves that fan to CoolerControl" "F4 + F6: ... and not that SRS leaves the fan to it"
    rm -rf "$R/proc/4344" "$LOG.cc"

    agree_file
    cat >"$TMP/script-try" <<EOF
dump
click show
dialog
dialog-enter
set voltage -80
dump
shot-page $SHOTS/burner-try.png
click show
dialog
dialog-press Close
click apply
dialog
shot $SHOTS/burner-warning-voltage.png
dialog-enter
click apply
dialog-press Cancel
click apply
dialog-press Apply -80 mV
dialog
dialog-press Close
dump
report
set power 350
click apply
dialog
dialog-type 0 351
dialog
dialog-type 0 350
dialog
shot $SHOTS/burner-warning-power.png
dialog-press Apply 350 W
dialog-press Close
set clock 650
click apply
dialog
dialog-type 0 650
shot $SHOTS/burner-warning-clock.png
dialog-press Apply +650 MHz
dialog-press Close
dump
quit
EOF
    rm -rf "$XDG_STATE_HOME/srs"
    : >"$LOG"
    gui try
    L=$TMP/gui-try.log
    sect "$L" 1 >"$TMP/t1"
    has "$TMP/t1" "row voltage: ok=1 sensitive=1 range=-110..0 now -60 mV staged=0" "voltage row: from the floor (-110 mV) to 0, now -60 mV, nothing staged"
    has "$TMP/t1" "row power: ok=1 sensitive=1 range=212..374 now 304 W staged=0" "power row: ends at the card's own maximum (374 W)"
    has "$TMP/t1" "row clock: ok=1 sensitive=1 range=-500..1000" "clock row: up to the ceiling (+1000 MHz)"
    has "$TMP/t1" "pending: No change staged." "nothing staged at first"
    has "$TMP/t1" "apply=0" "Apply is greyed with nothing staged"
    sect "$L" 3 >"$TMP/t2"
    has "$TMP/t2" "Nothing would change" "Show what would change with nothing staged: nothing would change"
    sect "$L" 6 >"$TMP/t3"
    has "$TMP/t3" "row voltage: ok=1 sensitive=1 range=-110..0 now -60 mV staged=1 value=-80" "moving the voltage stages -80 mV"
    has "$TMP/t3" "pending: * 1 change not applied" "1 change not applied"
    sect "$L" 9 >"$TMP/t4"
    has "$TMP/t4" "nothing is written now" "Show what would change: the service's plan, nothing written"
    has "$TMP/t4" "vo -80" "with the write it would make"
    sect "$L" 12 >"$TMP/t5"
    has "$TMP/t5" "dialog: Apply" "Apply... opens the warning"
    has "$TMP/t5" "Lower the GPU voltage by 80 mV?" "its question"
    has "$TMP/t5" "results can be silently wrong" "what can go wrong"
    has "$TMP/t5" "damage of the graphics card or its power cables" "damage"
    has "$TMP/t5" "Warranty:" "warranty"
    has "$TMP/t5" "your decision and your responsibility" "responsibility"
    has "$TMP/t5" "hold the power button" "how to undo"
    has "$TMP/t5" "This value has not been checked on your card." "not checked"
    has "$TMP/t5" "default: _Cancel" "default button: Cancel"
    has "$TMP/t5" "button: _Apply -80 mV" "the Apply button names the value"
    # three changes were confirmed (voltage, power, clock); the Enter and the Cancel before them sent nothing
    python3 -I - "$L" "$LOG" <<'EOF' && ok "Enter and Cancel in the warning sent nothing; only the confirmed Apply did" || { bad "a change was sent before Apply was confirmed"; }
import json, sys
reqs = [json.loads(l) for l in open(sys.argv[2]) if l.strip()]
ch = [r for r in reqs if r["method"].startswith("gpu_apply") or r["method"] == "gpu_reset_defaults"]
sys.exit(0 if len(ch) == 3 and ch[0].get("voltage_offset_mv") == -80 and set(ch[0]) == {"method", "pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id", "voltage_offset_mv", "session"} else 1)
EOF
    # 3.0 phase 5: a tuning session is begun before the window's first change, every change names it, the end keeps the card
    python3 -I - "$LOG" <<'EOF' && ok "the window begins a tuning session before its first change, every change names it, and at its end the session ends with keep" || { bad "the window's tuning session"; grep -E "session" "$LOG" | head; }
import json, sys
reqs = [json.loads(l) for l in open(sys.argv[1]) if l.strip()]
m = [r["method"] for r in reqs if r["method"] not in ("status", "gpu_capabilities")]
b = [r for r in reqs if r["method"] == "tuning_session_begin"]
ch = [r for r in reqs if r["method"].startswith("gpu_apply") or r["method"] == "gpu_reset_defaults"]
end = [r for r in reqs if r["method"] == "tuning_session_end"]
sys.exit(0 if len(b) == 1 and m[0] == "tuning_session_begin" and ch and all("session" in c for c in ch) and len(end) == 1 and end[0]["restore"] == "keep" and m[-1] == "tuning_session_end" else 1)
EOF
    sect "$L" 19 >"$TMP/t6"
    has "$TMP/t6" "The change was made" "the answer: the change was made"
    has "$TMP/t6" "voltage offset -80 mV" "with what the card reads now"
    sect "$L" 21 >"$TMP/t7"
    has "$TMP/t7" "now -80 mV staged=0" "after Apply the card is read again: now -80 mV, nothing staged"
    sect "$L" 22 >"$TMP/t7b"
    has "$TMP/t7b" "report: Modified From Stock	MODIFIED FROM STOCK: voltage -80 mV" "and the report beside the page is drawn again (-60 -> -80 mV, the badge did not flip)"
    sect "$L" 25 >"$TMP/t8"
    has "$TMP/t8" "Raise the power limit to 350 W?" "power: the question"
    has "$TMP/t8" "(factory 304 W; this is 15 % above factory)" "how far above factory"
    has "$TMP/t8" "8-pin (6+2) cable is rated for 150 W, the slot for 75 W, a 12V-2x6 cable for 600 W" "the cable ratings"
    has "$TMP/t8" "power cables and connectors, and the power supply" "the damage named"
    has "$TMP/t8" "Type 350 to confirm" "the typed number is asked"
    has "$TMP/t8" "button: _Apply 350 W (greyed)" "Apply greyed until it is typed"
    sect "$L" 27 >"$TMP/t9"
    has "$TMP/t9" "button: _Apply 350 W (greyed)" "351 typed: still greyed"
    sect "$L" 29 >"$TMP/t10"
    grep -q "button: _Apply 350 W$" "$TMP/t10" && ok "350 typed: Apply can be pressed" || { bad "350 typed"; cat "$TMP/t10"; }
    has "$TMP/t10" "default: _Cancel" "still Cancel is the default"
    python3 -I - "$LOG" <<'EOF' && ok "the power request carries above_factory_power, the clock one past_suggested_cap" || bad "flags missing: $(grep gpu_apply "$LOG")"
import json, sys
ch = [json.loads(l) for l in open(sys.argv[1]) if '"gpu_apply' in l]
sys.exit(0 if ch[1].get("power_limit_w") == 350 and ch[1].get("above_factory_power") is True and ch[2].get("sclk_offset_mhz") == 650 and ch[2].get("past_suggested_cap") is True else 1)
EOF
    sect "$L" 35 >"$TMP/t11"
    has "$TMP/t11" "+650 MHz is above the suggested limit (+500 MHz)." "clock past the suggested cap: its own warning"
    has "$TMP/t11" "Type 650 to confirm" "and the typed number"
    sect "$L" 40 >"$TMP/t12"
    has "$TMP/t12" "badge: MODIFIED FROM STOCK: voltage -80 mV, clock +650 MHz, power 350 W (factory 304 W) [orange]" "the badge follows the card"
    defaults_cancel "$L" "try"

    # "Apply this value": a row stages the value the card's file shows (it may be staged by another program and never
    # committed), the request carries it, and the flags are worked out for it too (+650 MHz needs the typed number)
    cat >"$TMP/script-again" <<EOF
click include-voltage
dump
click apply
dialog
dialog-press Apply -80 mV
dialog
dialog-press Close
click include-clock
click apply
dialog
dialog-enter
dump
click include-clock
dump
quit
EOF
    : >"$LOG"
    gui again
    L=$TMP/gui-again.log
    sect "$L" 2 >"$TMP/g1"
    has "$TMP/g1" "row voltage: ok=1 sensitive=1 range=-110..0 now -80 mV staged=1 value=-80 include=x" "Apply this value at the card's value (-80 mV): staged"
    has "$TMP/g1" "row power: ok=1 sensitive=1 range=212..374 now 350 W staged=0 value=350 include=none" "the power row has no such box (an equal power limit is never sent)"
    has "$TMP/g1" "pending: * 1 change not applied" "1 change not applied"
    sect "$L" 4 >"$TMP/g2"
    has "$TMP/g2" "Lower the GPU voltage by 80 mV?" "the warning for the shown value"
    has "$TMP/g2" "it is sent and committed again" "says why it is sent again"
    sent 'd["voltage_offset_mv"] == -80 and set(d) == {"method", "pci", "vendor_id", "device_id", "subsystem_vendor_id", "subsystem_device_id", "voltage_offset_mv", "session"}' \
         "the window's request names the shown value (-80 mV) and nothing else (and its tuning session)"
    sect "$L" 6 >"$TMP/g2b"
    has "$TMP/g2b" "The change was made" "the answer: the change was made (the service staged and committed it)"
    sect "$L" 10 >"$TMP/g3"
    has "$TMP/g3" "+650 MHz is above the suggested limit (+500 MHz)." "the shown +650 MHz: still past the suggested cap"
    has "$TMP/g3" "Type 650 to confirm" "so the number is typed again"
    has "$TMP/g3" "button: _Apply +650 MHz (greyed)" "and Apply is greyed until it is"
    sect "$L" 12 >"$TMP/g4"
    has "$TMP/g4" "row clock: ok=1 sensitive=1 range=-500..1000 now +650 MHz staged=1 value=650 include=x" "Enter cancelled: still staged, nothing sent"
    sect "$L" 14 >"$TMP/g5"
    has "$TMP/g5" "row clock: ok=1 sensitive=1 range=-500..1000 now +650 MHz staged=0 value=650 include=-" "unticked: no change for the row"
    [ "$(changes)" = 1 ] && ok "only the confirmed Apply sent a request" || bad "again: $(changes) change requests"
    defaults_cancel "$L" "again"

    # refusals in plain words; go back; factory
    cat >"$TMP/script-refuse" <<EOF
set voltage -90
click apply
dialog-press Apply -90 mV
dialog
dialog-press Close
set voltage -90
click apply
dialog-press Apply -90 mV
dialog
shot $SHOTS/burner-refused.png
dialog-press Close
set voltage -90
click apply
dialog-press Apply -90 mV
dialog
dialog-press Close
set voltage -90
click apply
dialog-press Apply -90 mV
dialog
dialog-press Close
click start
dialog
shot $SHOTS/burner-start.png
dialog-press Apply
dialog-press Close
dump
click factory
dialog
shot $SHOTS/burner-factory.png
dialog-enter
click factory
dialog-press Go back to factory settings
dialog-press Close
dump
quit
EOF
    : >"$LOG"
    refuse_next out-of-range "voltage offset -90 mV is outside the driver's range for this card"
    refuse_next foreign-value "SRS did not commit: voltage offset -121 mV is below SRS's floor"
    refuse_next asleep "the card is asleep"
    refuse_next no-agreement "changes are locked: the agreement is not accepted"
    gui refuse
    L=$TMP/gui-refuse.log
    sect "$L" 4 >"$TMP/f1"; has "$TMP/f1" "outside what the card's driver accepts" "out-of-range: in plain words"; has "$TMP/f1" "The service said: voltage offset -90 mV is outside" "with the service's sentence"
    sect "$L" 9 >"$TMP/f2"; has "$TMP/f2" "another value in that table is outside SRS's limits" "foreign-value: in plain words"; has "$TMP/f2" "for example an undervolt below SRS's floor" "names LACT's undervolt as the usual cause"
    sect "$L" 15 >"$TMP/f3"; has "$TMP/f3" "The card is asleep (powered down by the kernel" "asleep: in plain words"
    sect "$L" 20 >"$TMP/f4"; has "$TMP/f4" "has not been accepted for the service itself" "no-agreement: in plain words"; has "$TMP/f4" "--accept-agreement=1" "with the command that fixes it"
    sect "$L" 23 >"$TMP/f5"; has "$TMP/f5" "dialog: Go back to how it was" "Go back to how it was: the warning dialog"
    sect "$L" 27 >"$TMP/f6"; has "$TMP/f6" "now -60 mV" "back at how it was (-60 mV)"
    sect "$L" 29 >"$TMP/f7"; has "$TMP/f7" "Go back to factory settings?" "factory: asks first"; has "$TMP/f7" "default: _Cancel" "default Cancel"
    sect "$L" 35 >"$TMP/f8"; has "$TMP/f8" "badge: Factory settings" "after factory settings the badge says so, in the normal colour"; has "$TMP/f8" "[normal]" "(not orange)"
    python3 -I - "$LOG" <<'EOF' && ok "factory: Enter sent nothing, the confirmed one sent gpu_reset_defaults" || bad "factory requests: $(grep -E 'gpu_(apply|reset)' "$LOG")"
import json, sys
ch = [json.loads(l) for l in open(sys.argv[1]) if '"gpu_apply' in l or '"gpu_reset' in l]
sys.exit(0 if [c["method"] for c in ch].count("gpu_reset_defaults") == 1 and ch[-1]["method"] == "gpu_reset_defaults" else 1)
EOF
    defaults_cancel "$L" "refuse"

    # the owner's card shape with LACT: -121 mV (below the floor), 374 W (the card's maximum), LACT running
    fixture -121 300 1375 374
    lact_on
    fake tuning || exit 1
    cat >"$TMP/script-lact" <<EOF
dump
shot $SHOTS/burner-lact-window.png
shot-page $SHOTS/burner-lact.png
click show
dialog
dialog-press Close
set power 300
click apply
dialog
dialog-press Cancel
click lact
dialog
dialog-press Go back to LACT
dialog
dialog-press Close
click fix-voltage
dump
click include-voltage
dump
quit
EOF
    gui lact
    L=$TMP/gui-lact.log
    sect "$L" 1 >"$TMP/l1"
    has "$TMP/l1" "row voltage: ok=1 sensitive=1 range=-110..0 now -121 mV (outside SRS's limits) staged=0" "-121 mV: shown as it is, outside SRS's limits, nothing staged"
    has "$TMP/l1" "below SRS's floor (-110 mV), set by another program" "with the reason"
    has "$TMP/l1" "row power: ok=1 sensitive=1 range=212..374 now 374 W staged=0" "374 W: the slider's top, nothing above it"
    has "$TMP/l1" "LACT: running, profile \"456\"" "LACT's line"
    has "$TMP/l1" "(set by LACT)" "the badge says LACT set it"
    has "$TMP/l1" "lact=shown" "Go back to LACT's settings is shown while LACT runs"
    sect "$L" 5 >"$TMP/l2"; has "$TMP/l2" "Nothing would change" "Show what would change for the current values: nothing (4-OWNER step 2)"
    sect "$L" 9 >"$TMP/l3"
    has "$TMP/l3" "Lower the power limit to 300 W?" "lowering the power limit: the short question"
    has "$TMP/l3" "This direction is safe" "says it is the safe direction"
    has "$TMP/l3" "LACT is running" "and the LACT paragraph"
    has "$TMP/l3" "switched off for this service" "\"Test anyway\" not allowed by the administrator: said so"
    has "$TMP/l3" "with Limits and LACT... on this page (Allow testing while LACT runs)" "(owner F3) ... and it points to Limits and LACT... as well as the command"
    has "$TMP/l3" "button: _Apply 300 W (greyed)" "so Apply cannot be pressed"
    sect "$L" 12 >"$TMP/l4"; has "$TMP/l4" "Go back to LACT's settings?" "LACT: asks first"; has "$TMP/l4" "default: _Cancel" "default Cancel"
    sect "$L" 14 >"$TMP/l5"; has "$TMP/l5" "LACT applied its settings again" "LACT's command ran"
    grep -qxF "fake lact: [cli] [profile] [set] [--] [456]" "$TMP/lact-run.log" && ok "the stand-in LACT command got: cli profile set -- 456" || bad "lact stand-in not run"
    sect "$L" 17 >"$TMP/l7"
    has "$TMP/l7" "row voltage: ok=1 sensitive=1 range=-110..0 now -121 mV (outside SRS's limits) staged=1 value=-110 include=x" "-121 mV on the card: \"Stage -110 mV (nearest allowed)\" stages the floor"
    sect "$L" 19 >"$TMP/l7b"
    has "$TMP/l7b" "row voltage: ok=1 sensitive=1 range=-110..0 now -121 mV (outside SRS's limits) staged=0 value=-110 include=-" "unticking Apply this value there: no change for the row again"
    nothing_sent "the LACT run"
    defaults_cancel "$L" "lact"
    lact_on "'456'" null
    printf 'dump\nclick lact\nquit\n' >"$TMP/script-lactnp"
    cp "$TMP/lact-run.log" "$TMP/lact-run.keep"
    gui lactnp
    has "$TMP/gui-lactnp.log" "lact=shown (greyed)" "LACT with no profile in force: Go back to LACT's settings is greyed"
    has "$TMP/gui-lactnp.log" "lact-why: Go back to LACT's settings is greyed: LACT has no profile selected" "with the reason beside it"
    has "$TMP/gui-lactnp.log" "click: lact is greyed or hidden" "and it cannot be pressed"
    cmp -s "$TMP/lact-run.log" "$TMP/lact-run.keep" && ok "LACT's command was not run" || bad "lact run without a profile"
    lact_on
    fake tuning FAKE_ALLOW_LACT=1 || exit 1
    cat >"$TMP/script-lact2" <<EOF
set power 300
click apply
dialog-tick 0
dialog
dialog-press Apply 300 W
dialog-press Close
quit
EOF
    # (RTM review M30: a power limit alone is refused while -121 mV is in the table, so this case runs with -60 mV there)
    sed -i 's/^-121mV$/-60mV/' "$D0/pp_od_clk_voltage"
    gui lact2
    sed -i 's/^-60mV$/-121mV/' "$D0/pp_od_clk_voltage"
    sect "$TMP/gui-lact2.log" 4 >"$TMP/l6"
    has "$TMP/l6" "tick: _Test anyway (this change only; LACT puts its own values back) [x]" "allowed: Test anyway, ticked by hand"
    sent 'd["power_limit_w"] == 300 and d["override_lact"] is True and "above_factory_power" not in d' "the request carries override_lact (and no above_factory_power: 300 W is below factory)"
    lact_off

    # the owner's card without LACT: a clock change with -121 mV in the table is refused by the service's own checks
    # BEFORE anything is sent (the window runs them first), and said in plain words
    fixture -121 300 1375 374
    fake tuning || exit 1
    cat >"$TMP/script-presend" <<EOF
set clock 250
click apply
dialog
shot $SHOTS/burner-presend.png
dialog-enter
dump
quit
EOF
    gui presend
    sect "$TMP/gui-presend.log" 3 >"$TMP/p1"
    has "$TMP/p1" "The GPU service would refuse this change, so nothing was sent" "-121 mV in the table, a clock change: refused before sending"
    has "$TMP/p1" "another value in that table is outside SRS's limits" "in plain words (foreign-value)"
    has "$TMP/p1" "The service said:" "with the service's own sentence"
    has "$TMP/p1" "default: _Close" "its default button is Close"
    nothing_sent "the refused clock change"

    # a service with changes locked, and a sleeping card: the page says why, in plain words
    fixture -60 0 1250 304
    fake locked || exit 1
    printf 'dump\nquit\n' >"$TMP/script-locked"
    gui locked
    has "$TMP/gui-locked.log" "has not been accepted for the service itself" "a locked service: the page says why (no-agreement), in plain words"
    has "$TMP/gui-locked.log" "apply=0" "and nothing can be applied"
    fake tuning || exit 1
    printf 'suspended\n' >"$D0/power/runtime_status"
    gui locked
    has "$TMP/gui-locked.log" "The card is asleep (powered down" "a sleeping card: said in plain words"
    svc_stop

    # 3.0 phase 5, the acceptance test: the window is KILLED in the middle of its tuning session; srs-burnerd's TEST build
    # (made-up driver, shorter waits: 7 s without a heartbeat - the window sends one every 5 s - and 1.5 s quiet) puts the
    # start values back by itself. And a
    # window that ends normally keeps the card as it is.
    if [ -n "$BD" ] && [ -x "$BD" ] && [ -n "$SHIM" ] && [ -f "$SHIM" ]; then
        printf 'active\n' >"$D0/power/runtime_status"
        fixture -60 0 1250 304
        CONF=$TMP/etc/srs-burnerd.conf; mkdir -p "$TMP/etc" "$TMP/state"; chmod 700 "$TMP/state"; : >"$TMP/uevents"
        printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
        WLOG=$TMP/writes.log; : >"$WLOG"
        svc_stop
        ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$TMP/state SRS_BURNERD_TEST_UEVENTS=$TMP/uevents \
            SRS_BURNERD_TEST_HEARTBEAT_MS=7000 SRS_BURNERD_TEST_QUIET_MS=1500 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >>"$TMP/burnerd.log" 2>&1 & DPID=$!
        for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
        sleep 1.6   # (a return waits the quiet time after the service's start)
        cat >"$TMP/script-kill" <<EOF
set voltage -80
click apply
dialog
dialog-press Apply -80 mV
dialog-press Close
dump
shot-page $SHOTS/burner-session.png
hold
EOF
        : >"$TMP/gui-kill.log"
        env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_BURNER_SCRIPT="$TMP/script-kill" SRS_TEST_BURNER_LOG="$TMP/gui-kill.log" \
            timeout 120 "$GUI" --gui-new --gui-open=gputune >"$TMP/gui-kill.out" 2>&1 & GPID=$!
        for i in $(seq 1 300); do grep -q "script: holding" "$TMP/gui-kill.log" 2>/dev/null && break; sleep 0.1; done
        has "$TMP/gui-kill.log" "session: open" "the window applied -80 mV in its tuning session"
        has "$TMP/gui-kill.log" "session-line: Tuning session: open. If this window closes unexpectedly" "and the page says what happens if it closes unexpectedly"
        [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -80|s 0|m 1 1250|c" ] && ok "the service wrote vo -80, c" || bad "kill test, first writes: $(cut -f2 "$WLOG" | paste -sd'|')"
        sleep 8   # the window's heartbeats (every 5 s) keep the session open past the service's 7 s
        S status --json >"$TMP/k1.json" 2>/dev/null
        python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["session"] and d["session"]["state"] == "open" and d["session"]["yours"] else 1)' "$TMP/k1.json" \
            && ok "burner status: the window's session is open" || { bad "session not open"; head -c 600 "$TMP/k1.json"; }
        kill -9 "$GPID" 2>/dev/null; wait "$GPID" 2>/dev/null; GPID=
        srs_glib_check "$TMP/gui-kill.out" "kill" || fail=1
        : >"$WLOG"
        # wait for the return's commit (vo -60, then c: up to 30 s on a busy PC), then a moment for any write that should not come
        for i in $(seq 1 300); do grep -q "vo -60" "$WLOG" && [ "$(sed -n '/vo -60/,$p' "$WLOG" | wc -l)" -ge 2 ] && break; sleep 0.1; done
        sleep 0.3
        [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -60|s 0|m 1 1250|c" ] && ok "the window was killed: the service put the start value back by itself (vo -60, c)" || bad "after the kill: $(cut -f2 "$WLOG" | paste -sd'|')"
        S status --json >"$TMP/k2.json" 2>/dev/null
        python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["session"] is None and d["last_return"]["ok"] is True and d["now"]["voltage_offset_mv"] == -60 else 1)' "$TMP/k2.json" \
            && ok "burner status: no session, the last return worked, the card reads -60 mV" || { bad "after the kill: status"; head -c 900 "$TMP/k2.json"; }
        S status >"$TMP/k3.txt" 2>/dev/null
        grep -q "Last Automatic Return.*the start values were put back" "$TMP/k3.txt" && ok "burner status (text) names the automatic return" || { bad "status text"; grep -i "return\|session" "$TMP/k3.txt"; }
        # a normal end (the script's quit): the session ends with keep, nothing is put back
        : >"$WLOG"
        printf 'set voltage -90\nclick apply\ndialog\ndialog-press Apply -90 mV\ndialog-press Close\nquit\n' >"$TMP/script-keep"
        gui keep
        S status --json >"$TMP/k4.json" 2>/dev/null
        python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); sys.exit(0 if d["session"] is None else 1)' "$TMP/k4.json" \
            && ok "right after the window ended normally its session is closed (ended with keep, not given up)" || { bad "session still open after a normal end"; head -c 600 "$TMP/k4.json"; }
        sleep 10   # longer than the heartbeat time + quiet wait: a wrongful return would have come by now
        [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -90|s 0|m 1 1250|c" ] && ok "a window that ends normally: its session ends with keep, the card stays at -90 mV" || bad "normal end: $(cut -f2 "$WLOG" | paste -sd'|')"
        # a reset reported by the kernel: the page says changes wait (the service again, with the real 15 s quiet wait)
        svc_stop; : >"$TMP/uevents"
        ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$TMP/state SRS_BURNERD_TEST_UEVENTS=$TMP/uevents \
            LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >>"$TMP/burnerd.log" 2>&1 & DPID=$!
        for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
        printf 'change@/devices/pci0000:00/%s/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/%s/drm/card0|SUBSYSTEM=drm|WEDGED=none\n' "$PCI" "$PCI" >>"$TMP/uevents"
        # until the service has read the reset (its status names the wait; up to 10 s on a busy PC - the wait is 15 s)
        for i in $(seq 1 100); do S status --json 2>/dev/null | python3 -I -c 'import json,sys; d=json.load(sys.stdin); sys.exit(0 if d["reset_watch"]["writes_wait_s"] > 0 else 1)' 2>/dev/null && break; sleep 0.1; done
        printf 'dump\nquit\n' >"$TMP/script-reset"
        gui reset
        has "$TMP/gui-reset.log" "The GPU was just reset" "a GPU reset a moment ago: the page says changes wait"
        # no automatic return possible (Fable review 2026-11-25): the floor is now above the card's -60 mV, so the service could
        # not put -60 mV back. The page says so before any change; the first Apply asks for NO RETURN typed, else nothing is sent
        svc_stop; : >"$TMP/uevents"; : >"$WLOG"
        printf 'voltage_floor_mv = -50\n' >| "$TMP/etc/limits.conf"; chmod 644 "$TMP/etc/limits.conf"
        ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$TMP/state SRS_BURNERD_TEST_UEVENTS=$TMP/uevents \
            SRS_BURNERD_TEST_HEARTBEAT_MS=7000 SRS_BURNERD_TEST_QUIET_MS=1500 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >>"$TMP/burnerd.log" 2>&1 & DPID=$!
        for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
        sleep 1.6
        printf 'dump\nset voltage -40\nclick apply\ndialog\ndialog-press Apply -40 mV\ndialog\ndialog-press Go on without automatic return\ndialog-press Cancel\ndump\nquit\n' >"$TMP/script-noret0"
        gui noret0
        has "$TMP/gui-noret0.log" "session-line: No automatic return for this card now" "no automatic return possible: the page says so before any change"
        has "$TMP/gui-noret0.log" "If this window stops answering, the card is NOT put back" "the first Apply opens the \"No automatic return\" question"
        has "$TMP/gui-noret0.log" "dialog-press: the button is greyed" "... its Go on button stays greyed until NO RETURN is typed"
        [ -z "$(cut -f2 "$WLOG" | paste -sd'|')" ] && S status --json 2>/dev/null | python3 -I -c 'import json,sys; sys.exit(0 if json.load(sys.stdin)["session"] is None else 1)' \
            && ok "... Cancel: no session begun, nothing written" || bad "cancelled no-return: $(cut -f2 "$WLOG" | paste -sd'|')"
        printf 'set voltage -40\nclick apply\ndialog\ndialog-press Apply -40 mV\ndialog-type 0 NO RETURN\ndialog-press Go on without automatic return\ndialog-press Close\ndump\nquit\n' >"$TMP/script-noret1"
        gui noret1
        has "$TMP/gui-noret1.log" "session-line: Tuning session: open WITHOUT an automatic return (you typed NO RETURN)" "typed NO RETURN: the session is begun without an automatic return, and the page says so plainly"
        [ "$(cut -f2 "$WLOG" | paste -sd'|')" = "vo -40|s 0|m 1 1250|c" ] && ok "... and the change was made (vo -40, c)" || bad "no-return change: $(cut -f2 "$WLOG" | paste -sd'|')"
        rm -f "$TMP/etc/limits.conf"
        grep -q BLOCKED "$WLOG" && bad "a real /sys path was opened for writing" || ok "no real /sys path was opened for writing"
        svc_stop
    else echo "  skip  the killed-window run (BURNERD_TEST_BIN and FAKE_SYSFS_SO not given)"; fi

    # RTM review M13: the card is not read again while the Apply dialog is up (here: a re-read asked for from outside, as
    # the window's Refresh or an ended search ask, while the card moved to another PCI address and the service now serves
    # a card there - as on a PC with two cards). The confirmed change goes to the card it was confirmed for - never to the
    # card the page would find now - and the re-read follows the dialog
    fixture -60 0 1250 304
    fake tuning || exit 1
    agree_file
    rm -f "$TMP/m13-moved"
    cat >"$TMP/script-m13" <<EOF
set voltage -80
click apply
dialog
wait-file $TMP/m13-moved
tool-refresh
dump
dialog-press Apply
dialog
dialog-press Close
dump
quit
EOF
    rm -f "$TMP/m13-dpid"
    (   # the card "moves" once the Apply dialog is up, and the stand-in service serves the card at the new address
        for i in $(seq 1 900); do
            if grep -q '^dialog: Apply' "$TMP/gui-m13.log" 2>/dev/null; then
                sed -i 's/^PCI_SLOT_NAME=.*/PCI_SLOT_NAME=0000:0d:00.0/' "$D0/uevent"
                { fake tuning FAKE_PCI=0000:0d:00.0; } 2>/dev/null && echo "$DPID" >"$TMP/m13-dpid"
                : >"$TMP/m13-moved"; break
            fi
            sleep 0.1
        done ) & CPID=$!
    gui m13
    kill "$CPID" 2>/dev/null; wait "$CPID" 2>/dev/null
    [ -s "$TMP/m13-dpid" ] && DPID=$(cat "$TMP/m13-dpid")   # (the stand-in the helper started: stopped by svc_stop as usual)
    L=$TMP/gui-m13.log
    has "$L" "refresh: waits until the dialog is closed" "M13: a re-read asked for under the Apply dialog waits until it is closed"
    sect "$L" 6 >"$TMP/m13a"
    has "$TMP/m13a" "card: Made-Up Radeon RX Test" "  ... meanwhile the page still shows the confirmed card"
    has "$TMP/m13a" "PCI 0000:0c:00.0" "  ... at its PCI address (0000:0c:00.0)"
    grep -E '"method":"(tuning_session_begin|gpu_apply_settings|gpu_reset_defaults)"' "$LOG" | grep -q '0000:0d:00.0' &&
        bad "  ... a session or change request named the card the page would find now (0000:0d:00.0): $(grep -m1 '0000:0d:00.0' "$LOG")" ||
        ok "  ... no session or change request named another card than the confirmed one (0000:0d:00.0 is not asked to change)"
    sect "$L" 10 >"$TMP/m13b"
    has "$TMP/m13b" "PCI 0000:0d:00.0" "  ... after the dialog the page is read again (the card at its new address)"
    fixture -60 0 1250 304

    # (RTM review L60 / L43: the test-script gate of the pages is checked without a window - tests/gui-hooks-test.sh)

    # inside a made-up Flatpak sandbox (the VM / sandbox notice): the page shows the card, says why nothing can be changed,
    # names the GPU service as out of reach, and sends nothing
    fake tuning || exit 1
    agree_file
    printf 'dump\nset voltage -90\nclick apply\ndialog\ndump\nquit\n' >"$TMP/script-sandbox"
    SRS_TEST_RUNENV_ROOT=$RE gui sandbox
    L=$TMP/gui-sandbox.log
    sect "$L" 1 >"$TMP/sbx1"
    has "$TMP/sbx1" "card: " "Flatpak: the page shows the card"
    has "$TMP/sbx1" "why: Nothing can be changed now: SRS runs inside the Flatpak sandbox" "Flatpak: the page says why nothing can be changed"
    has "$TMP/sbx1" "GPU service: out of reach inside the Flatpak sandbox" "Flatpak: the service line says it is out of reach"
    has "$TMP/sbx1" "apply=0" "Flatpak: Apply... is greyed"
    grep -q "script: end\|script: quit" "$L" && ok "Flatpak: the window ran its script to the end (no crash)" || bad "Flatpak: the window did not finish"
    nothing_sent "Flatpak: the page"
    [ ! -s "$LOG" ] && ok "Flatpak: the page did not even ask the GPU service" || { bad "Flatpak: the page asked the service"; head -5 "$LOG"; }
    # ... and for a first-time sandbox user (no agreement): the locked view says why, Unlock GPU tuning is greyed
    no_agree_file
    printf 'dump\nclick unlock\ndialog\nquit\n' >"$TMP/script-sandbox0"
    SRS_TEST_RUNENV_ROOT=$RE gui sandbox0
    L=$TMP/gui-sandbox0.log
    has "$L" "locked-text: Nothing can be changed here: SRS runs inside the Flatpak sandbox" "Flatpak, no agreement: the locked view says why nothing can be changed"
    has "$L" "unlock-sensitive: 0" "Flatpak, no agreement: Unlock GPU tuning... is greyed"
    has "$L" "click: unlock is greyed or hidden" "Flatpak, no agreement: the agreement cannot be opened"
    hasnt "$L" "dialog: Unlock GPU tuning" "Flatpak, no agreement: no agreement dialog"
    [ ! -s "$LOG" ] && ok "Flatpak, no agreement: the page did not ask the GPU service" || { bad "Flatpak no agreement: the page asked the service"; head -5 "$LOG"; }
    agree_file

    # the tab itself: the stack (Try a setting first), the report, the orange dot
    printf 'active\n' >"$D0/power/runtime_status"
    fake tuning || exit 1
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_TAB_DUMP="$TMP/tab.txt" timeout 60 "$GUI" --gui-new --gui-open=gputune >"$TMP/tab.out" 2>&1
    has "$TMP/tab.txt" "tab=SRS Burner (GPU Tuning)" "the tab is called SRS Burner (GPU Tuning)"
    has "$TMP/tab.txt" "after=Stress & Burnin" "right after Stress & Burnin"
    has "$TMP/tab.txt" "!burner-apply" "its buttons include Apply..."
    has "$TMP/tab.txt" "MODIFIED FROM STOCK" "the report has the badge line too"
    svc_stop
    kill "$XPID" 2>/dev/null; wait "$XPID" 2>/dev/null; XPID=   # (waited for: 3.0 triple check)
    # the screenshots: all there, drawn, from the made-up card, and no real computer name in them
    n=0; for f in burner-locked burner-agreement burner-try burner-warning-voltage burner-warning-power burner-warning-clock burner-refused \
                 burner-factory burner-start burner-lact burner-lact-window burner-presend ${BD:+burner-session}; do
        [ -s "$SHOTS/$f.png" ] && n=$((n + 1)) || bad "screenshot $f.png missing or empty"
    done
    want=12; [ -n "$BD" ] && want=13   # (burner-session.png comes from the run with srs-burnerd's test build)
    [ $n = $want ] && ok "$n screenshots drawn"
    if command -v tesseract >/dev/null; then
        tesseract "$SHOTS/burner-try.png" - 2>/dev/null | grep -q "Made-Up Radeon RX Test" && ok "the page screenshot shows the made-up card" || bad "the page screenshot does not show the made-up card"
        hn=$(hostname 2>/dev/null || cat /proc/sys/kernel/hostname)
        leak=$(for f in "$SHOTS"/*.png; do tesseract "$f" - 2>/dev/null | grep -qiw -- "$hn" && basename "$f"; done)
        [ -z "$leak" ] && ok "no screenshot shows this computer's name (OCR)" || bad "the computer's name is in: $leak"
    else echo "  skip  OCR of the screenshots (no tesseract)"; fi
    if [ -n "${SRS_SHOT_DIR:-}" ]; then cp "$SHOTS"/*.png "$SRS_SHOT_DIR"/ && ok "screenshots copied to $SRS_SHOT_DIR ($(command ls "$SHOTS" | wc -l))"; fi
else echo "  skip  GUI part (pass SRS-GUI; needs Xvfb)"; fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
