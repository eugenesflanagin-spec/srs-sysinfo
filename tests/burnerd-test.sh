#!/usr/bin/env bash
# tests/burnerd-test.sh - srs-burnerd, SRS Burner's GPU service (3.0): its socket, its allowed users, its three read
# requests, its refusals, --setup / --remove, and the systemd hand-over (socket activation, notify). Here the settings
# file has no agreement line, so the service only reads; its write path has its own test (tests/burnerd-write-test.sh).
#
#   tests/burnerd-test.sh SRS-BURNERD-TEST-BUILD [SRS-BURNERD-RELEASE-BUILD]     (make test-burnerd passes both)
#
# SAFETY: runs as the normal user. The service runs as its TEST build (-DSRS_BURNERD_TEST) with SRS_TESTING=1, on a
# made-up /sys, /proc and /run in a scratch folder, with its socket and settings file there too, and a stand-in for
# systemctl (tests/fake-systemctl.sh). Nothing real is read or written: not /sys, not /run/srs-burnerd.sock, not /etc,
# not systemd. The release build is only asked to show that it ignores the test switches and refuses to run as a
# normal user. The made-up tree is fingerprinted before and after. Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
REL=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD [SRS-BURNERD-RELEASE-BUILD]"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
[ -n "$REL" ] && REL=$(cd "$(dirname "$REL")" && pwd)/$(basename "$REL")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
# a short folder: a Unix socket path may be at most 107 bytes (sun_path), and a deep TMPDIR can pass that
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsb.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsb.XXXXXX) || exit 2; }
[ $(( ${#TMP} + 25 )) -lt 108 ] || { echo "FAIL  the scratch folder $TMP is too long for a Unix socket path (107 bytes)"; rm -rf "$TMP"; exit 2; }
chmod 700 "$TMP"
DPID= NPID=
cleanup() {
    [ -n "$DPID" ] && kill "$DPID" 2>/dev/null
    [ -n "$NPID" ] && kill "$NPID" 2>/dev/null
    rm -rf "$TMP"
}
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR   a Python expression over d (the file's first line as JSON); true = ok. The expressions are this
# test's own text (eval of trusted test code, never of the service's answer).
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1200 "$1"; echo; }; }
# RTM review L53: the test client itself reads the answer of a service that hung up before the request was sent
python3 -I "$HERE/burnerd-client-test.py" || fail=1

# ---------------------------------------------------------------- the made-up machine
R=$TMP/root
DRM=$R/sys/class/drm
mkcard() {   # mkcard N VENDOR DEVICE DRIVER PCI
    local d=$DRM/card$1/device
    mkdir -p "$d/power" "$DRM/card$1-DP-1"
    printf '%s\n' "$2" >"$d/vendor"; printf '%s\n' "$3" >"$d/device"; printf '0x1eae\n' >"$d/subsystem_vendor"; printf '0x8811\n' >"$d/subsystem_device"
    printf '0xc0\n' >"$d/revision"; printf 'DRIVER=%s\nPCI_SLOT_NAME=%s\n' "$4" "$5" >"$d/uevent"; printf 'active\n' >"$d/power/runtime_status"
}
mkcard 0 0x1002 0x7550 amdgpu 0000:03:00.0
printf 'OD_SCLK_OFFSET:\n300Mhz\nOD_MCLK:\n0: 676Mhz\n1: 1375MHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n-110mV\n' >"$DRM/card0/device/pp_od_clk_voltage"
H=$DRM/card0/device/hwmon/hwmon4
mkdir -p "$H"
printf '374000000\n' >"$H/power1_cap"; printf '212000000\n' >"$H/power1_cap_min"; printf '374000000\n' >"$H/power1_cap_max"; printf '304000000\n' >"$H/power1_cap_default"
printf '33000000\n' >"$H/power1_average"; printf 'edge\n' >"$H/temp1_label"; printf '27000\n' >"$H/temp1_input"; printf 'junction\n' >"$H/temp2_label"; printf '31000\n' >"$H/temp2_input"
printf '700\n' >"$H/in0_input"; printf '63000000\n' >"$H/freq1_input"; printf '589\n' >"$H/fan1_input"
mkcard 1 0x10de 0x2684 nvidia 0000:01:00.0
mkcard 2 0x1002 0x744c amdgpu 0000:0b:00.0      # RDNA 3, asleep: the service must not read it
printf 'suspended\n' >"$DRM/card2/device/power/runtime_status"
printf 'OD_SCLK:\n0: 500Mhz\n1: 2900Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1249MHz\nOD_VDDGFX_OFFSET:\n0mV\nOD_RANGE:\nSCLK:     500Mhz       5000Mhz\nVDDGFX_OFFSET:    -450mv          0mv\n' >"$DRM/card2/device/pp_od_clk_voltage"
mkdir -p "$DRM/card9/device"                    # a firmware framebuffer: no PCI device
mkdir -p "$R/proc/4242" "$R/run" "$TMP/etc" "$TMP/run"
fingerprint() { (cd "$R" && find . -type f -print0 | sort -z | xargs -0 sha256sum; find . | sort) | sha256sum; }
FP0=$(fingerprint)

SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
SCLOG=$TMP/systemctl.log
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$SCLOG FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
ME=$(id -u)
OTHER=$((ME == 4242 ? 4243 : 4242))
start() {   # start the test build on $SOCK; waits until it listens
    "$BIN" "$@" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
ask() { $CL ask "$SOCK" "$@"; }
allow() { mkdir -p "$(dirname "$CONF")"; printf '# test\nallowed_uids = %s\n' "$1" >| "$CONF"; chmod 644 "$CONF"; }

echo "== the release build ignores every test switch"
if [ -n "$REL" ] && [ -x "$REL" ]; then
    "$REL" --version | grep -q "agreement version 1" && ! "$REL" --version | grep -q TEST && ok "--version: a release build, agreement version 1" || bad "release --version"
    "$REL" --paths >"$TMP/rp" 2>&1
    grep -q "^socket    /run/srs-burnerd.sock$" "$TMP/rp" && grep -q "^settings  /etc/srs-burner/srs-burnerd.conf$" "$TMP/rp" && grep -q "^system    the real /sys$" "$TMP/rp" && grep -q "^build     release$" "$TMP/rp" \
        && ok "with SRS_TESTING=1 and every test variable set, it still names the real socket, settings file and /sys" || { bad "release --paths"; cat "$TMP/rp"; }
    if [ "$(id -u)" != 0 ]; then
        "$REL" >"$TMP/r1" 2>&1; rc=$?
        [ $rc = 2 ] && grep -q "must run as root" "$TMP/r1" && [ ! -e "$SOCK" ] && ok "run as a normal user: refuses at once (exit 2), no socket made" || { bad "release serve as user: exit $rc"; cat "$TMP/r1"; }
        "$REL" --setup --user "$(id -un)" >"$TMP/r2" 2>&1; rc=$?
        [ $rc = 2 ] && grep -q "must run as root" "$TMP/r2" && [ ! -e "$CONF" ] && [ ! -s "$SCLOG" ] && ok "--setup as a normal user: refuses before touching anything" || { bad "release --setup as user: exit $rc"; cat "$TMP/r2"; }
        "$REL" --remove >"$TMP/r3" 2>&1; rc=$?
        [ $rc = 2 ] && [ ! -s "$SCLOG" ] && ok "--remove as a normal user: refuses" || bad "release --remove as user: exit $rc"
    fi
    if command -v readelf >/dev/null; then
        readelf -d "$REL" 2>/dev/null | grep -q "BIND_NOW" && readelf -h "$REL" | grep -q "DYN" && readelf -lW "$REL" | grep -q GNU_RELRO \
            && ok "hardened: PIE, full RELRO (BIND_NOW)" || bad "release build is not PIE + full RELRO"
        readelf -sW "$REL" | grep -q "__stack_chk_fail" && ok "stack protector" || bad "no stack protector"
        readelf -sW "$REL" | grep -q "__.*_chk@" && ok "FORTIFY_SOURCE checks are in" || bad "no FORTIFY_SOURCE checks"
    fi
    # the test build's switches are compiled out of a release build: no feed of made-up kernel events, no shorter waits
    if grep -aq -e "SRS_BURNERD_TEST_UEVENTS" -e "a test feed of kernel device events" -e "SRS_BURNERD_TEST_HEARTBEAT_MS" -e "SRS_BURNERD_TEST_STALE_MS" "$REL"; then
        bad "the release build holds the test build's switches (test feed of device events, shorter waits)"
    else ok "the release build has no test feed of device events and no shorter session waits (compiled out)"; fi
else echo "  skip  (no release build named)"; fi

echo "== the test build refuses to run outside a test"
env -u SRS_TESTING "$BIN" >"$TMP/t1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "TEST build" "$TMP/t1" && ok "without SRS_TESTING=1: refuses (exit 2)" || { bad "test build without SRS_TESTING: exit $rc"; cat "$TMP/t1"; }
env -u SRS_TEST_SYSFS_ROOT "$BIN" >"$TMP/t2" 2>&1; rc=$?
[ $rc = 2 ] && ok "without a made-up /sys: refuses" || bad "test build without a root: exit $rc"
SRS_TEST_SYSFS_ROOT=/ "$BIN" >"$TMP/t3" 2>&1; rc=$?
[ $rc = 2 ] && ok "with / as the made-up /sys: refuses" || bad "test build with root /: exit $rc"
SRS_BURNERD_SOCKET=/run/srs-burnerd.sock "$BIN" >"$TMP/t4" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "never uses the real socket" "$TMP/t4" && ok "with the real socket path: refuses" || { bad "test build with the real socket: exit $rc"; cat "$TMP/t4"; }
"$BIN" --paths | grep -q "^build     TEST$" && ok "--paths says TEST" || bad "--paths of the test build"
[ ! -e "$SOCK" ] && ok "none of these made a socket" || bad "a socket was made"

echo "== --setup and --remove (a stand-in for systemctl)"
"$BIN" --setup --user "$(id -un)" >"$TMP/su" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "set up for user $(id -un)" "$TMP/su" && grep -q "CHANGES STAY LOCKED" "$TMP/su" && ok "--setup: exit 0, says changes stay locked (no agreement accepted)" || { bad "--setup: exit $rc"; cat "$TMP/su"; }
grep -Eq "^allowed_uids = $ME$" "$CONF" && ok "the settings file lists this user ($ME)" || { bad "settings file"; cat "$CONF"; }
[ "$(stat -c %a "$CONF")" = 644 ] && ok "the settings file is mode 644" || bad "settings file mode $(stat -c %a "$CONF")"
grep -qx "fake-systemctl.sh enable --now -- srs-burnerd.socket" "$SCLOG" && ok "it switched on srs-burnerd.socket (enable --now)" || { bad "systemctl call"; cat "$SCLOG"; }
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
[ "$(grep -c '^allowed_uids' "$CONF")" = 1 ] && grep -Eq "^allowed_uids = $ME$" "$CONF" && ok "a second --setup for the same user changes nothing" || bad "second --setup"
"$BIN" --setup --user root >"$TMP/su2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "root is allowed anyway" "$TMP/su2" && ok "--setup --user root: refused" || bad "--setup root: exit $rc"
"$BIN" --setup --user no-such-user-srs-test >/dev/null 2>&1; rc=$?
[ $rc = 2 ] && ok "--setup for a user that does not exist: refused" || bad "--setup unknown user: exit $rc"
env -u PKEXEC_UID -u SUDO_UID "$BIN" --setup >"$TMP/su3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q -- "--user NAME" "$TMP/su3" && ok "--setup without a user (no pkexec, no sudo): asks for --user" || bad "--setup no user: exit $rc"
mkdir -p "$R/run"; : >"$R/run/tux-burnerd.sock"
"$BIN" --setup --user "$(id -un)" >"$TMP/su4" 2>&1
grep -q "Tux Burner's service is running too" "$TMP/su4" && ok "--setup notices Tux Burner's service" || bad "Tux Burner note"
rm -f "$R/run/tux-burnerd.sock"
echo "== (3.0, owner F4) --setup --accept-agreement switches Tux Burner's service off - disable --now only, its files stay"
TBD=$TMP/tb-systemctl; mkdir -p "$TBD" "$R/var/opt/tux-burner/libexec" "$R/var/lib/tux-burner/profiles" "$R/etc/systemd/system"
printf 'tux-burnerd.service\n' >"$TBD/enabled"; printf 'tux-burnerd.service\n' >"$TBD/active"
printf 'x\n' >"$R/var/opt/tux-burner/libexec/tux-burnerd"; printf '{"name":"mine"}\n' >"$R/var/lib/tux-burner/profiles/mine.json"
printf '[Service]\nExecStart=/var/opt/tux-burner/libexec/tux-burnerd\n' >"$R/etc/systemd/system/tux-burnerd.service"
tbfp() { (cd "$R" && find var/opt/tux-burner var/lib/tux-burner etc/systemd/system -print0 | sort -z | xargs -0 sha256sum 2>/dev/null; find var/opt/tux-burner var/lib/tux-burner etc/systemd/system | sort) | sha256sum; }
TBFP=$(tbfp); : >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" >"$TMP/tb0" 2>&1; rc=$?
[ $rc = 0 ] && ! grep -q "disable --now -- tux" "$SCLOG" && grep -q "Note: Tux Burner's GPU service (tux-burnerd.service) is enabled or running" "$TMP/tb0" && grep -qx "tux-burnerd.service" "$TBD/enabled" &&
    ok "F4: --setup without the agreement: Tux Burner's service is only named (switched off when the agreement is accepted)" || { bad "F4 setup without agreement: exit $rc"; cat "$TMP/tb0" "$SCLOG"; }
: >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb1" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "Tux Burner's GPU service was switched off (systemctl disable --now tux-burnerd.service): SRS 3.0 replaces it. Tux Burner's files are kept." "$TMP/tb1" &&
    grep -qx "fake-systemctl.sh disable --now -- tux-burnerd.service" "$SCLOG" && [ "$(grep -c ' disable ' "$SCLOG")" = 1 ] && ! grep -q "tux-burnerd.service" "$TBD/enabled" &&
    ok "F4: --setup --accept-agreement=1: Tux Burner's service enabled and running is switched off (one disable --now) and says so in one line" || { bad "F4 setup: exit $rc"; cat "$TMP/tb1" "$SCLOG"; }
[ "$(tbfp)" = "$TBFP" ] && ok "F4: ... and every file of Tux Burner's (program, profiles, unit file) is still there, unchanged" || bad "F4: a Tux Burner file changed or went"
! grep -Eq " (mask|kill|reset-failed|lactd|coolercontrold)" "$SCLOG" && ok "F4: ... no other systemctl verb (no mask, no kill), and never LACT or CoolerControl" || { bad "F4 systemctl verbs"; cat "$SCLOG"; }
# (second Fable check M3) switched off, but Tux Burner is still there: never "was switched off" and then "is running too"
printf 'tux-burnerd.service\n' >"$TBD/enabled"; printf 'tux-burnerd.service\n' >"$TBD/active"; : >"$R/run/tux-burnerd.sock"; : >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb1b" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Tux Burner's GPU service (tux-burnerd.service) was told to switch off (systemctl disable --now tux-burnerd.service), but Tux Burner is not gone yet: its socket file /run/tux-burnerd.sock is left over, but no tux-burnerd process runs" "$TMP/tb1b" &&
    ! grep -q "was switched off\|is running too" "$TMP/tb1b" && [ -e "$R/run/tux-burnerd.sock" ] &&
    ok "M3: --setup, a leftover socket after the switch-off: said once, with how it goes; not \"was switched off\", not \"is running too\"" || { bad "M3 setup socket: exit $rc"; cat "$TMP/tb1b"; }
rm -f "$R/run/tux-burnerd.sock"; printf 'tux-burnerd\n' >"$R/proc/4242/comm"
printf 'tux-burnerd.service\n' >"$TBD/enabled"; printf 'tux-burnerd.service\n' >"$TBD/active"; : >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb1c" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "but Tux Burner still runs: a process named tux-burnerd still runs (started by hand or by another unit, so systemctl did not stop it). srs-burnerd refuses every change while it is there. Quit it: sudo pkill -x tux-burnerd" "$TMP/tb1c" &&
    ! grep -q "was switched off" "$TMP/tb1c" && ok "M3: --setup, a tux-burnerd process still running after the switch-off: said so, with what to do" || { bad "M3 setup process: exit $rc"; cat "$TMP/tb1c"; }
rm -f "$R/proc/4242/comm"
printf 'tux-burnerd.socket\ntux-burnerd.service\n' >"$TBD/enabled"; : >"$TBD/active"; : >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb2" 2>&1
grep -qx "fake-systemctl.sh disable --now -- tux-burnerd.socket tux-burnerd.service" "$SCLOG" &&
    grep -qx "Tux Burner's GPU service socket was switched off (systemctl disable --now tux-burnerd.socket): SRS 3.0 replaces it. Tux Burner's files are kept." "$TMP/tb2" &&
    grep -qx "Tux Burner's GPU service was switched off (systemctl disable --now tux-burnerd.service): SRS 3.0 replaces it. Tux Burner's files are kept." "$TMP/tb2" &&
    ok "F4: a socket unit too: both in one call, one line per unit" || { bad "F4 socket unit"; cat "$TMP/tb2" "$SCLOG"; }
: >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb3" 2>&1
! grep -q "disable --now -- tux" "$SCLOG" && ! grep -q "Tux Burner" "$TMP/tb3" && ok "F4: already off (neither enabled nor running): nothing is done or said" || { bad "F4 already off"; cat "$TMP/tb3"; }
printf 'tux-burnerd.service\n' >"$TBD/active"; : >"$TBD/fail-disable"
FAKE_SYSTEMCTL_DIR=$TBD "$BIN" --setup --user "$(id -un)" --accept-agreement=1 >"$TMP/tb4" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Tux Burner's GPU service (tux-burnerd.service) could not be switched off (systemctl disable --now tux-burnerd.service failed)" "$TMP/tb4" &&
    ok "F4: switching it off failed: said plainly, the set-up itself still done" || { bad "F4 disable failed: exit $rc"; cat "$TMP/tb4"; }
[ "$(tbfp)" = "$TBFP" ] && ok "F4: after every set-up, Tux Burner's files are all still there" || bad "F4: Tux Burner files changed"
rm -rf "$TBD" "$R/var" "$R/etc"; allow "$ME"   # (the agreement accepted above is not kept for the tests below)
FP0=$(fingerprint)
: >"$SCLOG"
BPS=$TMP/bp-state; mkdir -p "$BPS"; chmod 700 "$BPS"
printf 'uid = %s\npci = 0000:03:00.0\n' "$OTHER" >"$BPS/boot-profile"; printf 'boot = x\nclean = 0\n' >"$BPS/tuned"
allow "$ME, $OTHER"; SRS_BURNERD_STATE=$BPS "$BIN" --remove --user "$(id -un)" >/dev/null 2>&1
[ -e "$BPS/boot-profile" ] && ok "--remove --user: another user's start-up profile stays" || bad "--remove --user removed another user's start-up profile"
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1; : >"$SCLOG"
SRS_BURNERD_STATE=$BPS "$BIN" --remove >"$TMP/rm" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$CONF" ] && ok "--remove: exit 0, settings file gone" || { bad "--remove: exit $rc"; cat "$TMP/rm"; }
[ ! -e "$BPS/boot-profile" ] && [ ! -e "$BPS/tuned" ] && grep -q "start-up profile the service kept" "$TMP/rm" && ok "--remove: the start-up profile and the tuned note are gone too" || { bad "--remove start-up profile"; ls "$BPS"; cat "$TMP/rm"; }
if grep -q "WARNING: a tuning session" "$TMP/rm"; then bad "--remove without an open session warned of one"; else ok "--remove without an open session: no session warning"; fi
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1; : >"$SCLOG"   # RTM review L89: --remove with a tuning session open
printf '# srs-burnerd tuning session\nuid = %s\npci = 0000:03:00.0\n' "$ME" >"$BPS/session"; chmod 600 "$BPS/session"
SRS_BURNERD_STATE=$BPS "$BIN" --remove >"$TMP/rm2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "WARNING: a tuning session of SRS was open on the graphics card at PCI 0000:03:00.0" "$TMP/rm2" && grep -q "start values are NOT put back" "$TMP/rm2" \
    && grep -q "Restart the PC" "$TMP/rm2" && [ ! -e "$BPS/session" ] && grep -qx "fake-systemctl.sh stop -- srs-burnerd.service" "$SCLOG" \
    && ok "--remove with a tuning session open: said loudly (the card, start values not put back, restart the PC), the session's record removed after the stop" || { bad "--remove with a session: exit $rc"; cat "$TMP/rm2"; ls "$BPS"; }
grep -qx "fake-systemctl.sh disable --now -- srs-burnerd.socket" "$SCLOG" && grep -qx "fake-systemctl.sh stop -- srs-burnerd.service" "$SCLOG" && ok "it switched the socket off and stopped the service" || { bad "systemctl calls on --remove"; cat "$SCLOG"; }
allow "$ME, $OTHER"
"$BIN" --remove --user "$(id -un)" >/dev/null 2>&1
grep -Eq "^allowed_uids = $OTHER$" "$CONF" && ok "--remove --user: only that user is taken off the list" || { bad "--remove --user"; cat "$CONF"; }

echo "== the three read requests"
allow "$ME"
start || exit 1
[ "$(stat -c %a "$SOCK")" = 666 ] && ok "the socket is mode 666 (the gate is the caller's user id)" || bad "socket mode $(stat -c %a "$SOCK")"
ask '{"method":"status"}' >"$TMP/st.json"
# 3.0: the unit makes exactly three OverDrive fan files writable per card (fan_curve, fan_zero_rpm_enable,
# fan_zero_rpm_stop_temperature), so a fan change can work on a real install - and nothing else of gpu_od
python3 -I - "$HERE/../srs-burnerd.service.in" <<'PYU' && ok "the unit: the three fan files writable for cards 0 .. 15, no other file of gpu_od, all of /sys read-only first; of the ryzen_smu driver only smu_args and rsmu_cmd (3.2)" || bad "the unit's ReadWritePaths for the fan"
import re, sys
t = open(sys.argv[1]).read()
rw = [l for l in t.splitlines() if l.startswith("ReadWritePaths=")]
ro = [l for l in t.splitlines() if l.startswith("ReadOnlyPaths=")]
# 4.0 chain C: a second ReadWritePaths= line of its own (systemd merges them), with the ryzen_smu smn file only
assert len(rw) == 2 and rw[1] == "ReadWritePaths=-/sys/kernel/ryzen_smu_drv/smn", rw[1:]
rw = rw[:1]
assert len(rw) == 1 and len(ro) == 1 and "/sys " in ro[0] + " "
paths = rw[0].split("=", 1)[1].split()
fan = [p for p in paths if "gpu_od" in p]
want = {"-/sys/class/drm/card%d/device/gpu_od/fan_ctrl/%s" % (n, f) for n in range(16) for f in ("fan_curve", "fan_zero_rpm_enable", "fan_zero_rpm_stop_temperature")}
assert set(fan) == want and len(fan) == 48, (len(fan), set(fan) ^ want)
assert not any(re.search(r"pwm1|fan_minimum_pwm|fan_target_temperature|acoustic", p) for p in paths)
# 3.2 (cpu_co_read): of the ryzen_smu driver only its argument buffer and its RSMU command file; nothing else outside the cards
smu = [p for p in paths if "ryzen_smu" in p]
assert smu == ["-/sys/kernel/ryzen_smu_drv/smu_args", "-/sys/kernel/ryzen_smu_drv/rsmu_cmd"], smu
assert all(p.startswith("-/sys/class/drm/card") for p in paths if p not in smu)
PYU
jsok "$TMP/st.json" 'd["ok"] is True and d["result"]["service"] == "srs-burnerd" and d["result"]["protocol_major"] == 1 and d["result"]["protocol_minor"] >= 8 and d["result"]["mode"] == "read-only" and d["result"]["test_build"] is True' "status: srs-burnerd, protocol 1.8 or newer (contract: minor >= own), read-only (no agreement), test build"
jsok "$TMP/st.json" 'set(["srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1", "amd-tuning-v1", "amd-lact-gate-v1", "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1", "tuning-session-v1", "gpu-reset-events-v1", "start-values-v1", "boot-profile-v1", "fan-curve-v1", "nvidia-tuning-v1", "cpu-co-read-v1", "cpu-pm-read-v1", "umc-read-v1", "msr-read-v1", "ec-read-v1"]) <= set(d["result"]["capabilities"])' "status: (at least) the read abilities, the AMD tuning abilities, the session and reset watch, the start-up profile, the fan, NVIDIA (untested), the CPU's CO read (3.2), the PM table, UMC, MSR and EC reads (4.0)"
jsok "$TMP/st.json" 'd["result"]["writes_locked"]["code"] == "no-agreement"' "status: changes locked, no agreement"
jsok "$TMP/st.json" 'd["result"]["session"] is None and d["result"]["profile"] is None and d["result"]["boot_profile"] is None and d["result"]["unclean_shutdown"] is None and d["result"]["version"] == d["result"]["build"]' "status: no session, no profile, no start-up profile, no unclean shutdown seen"
ask '{"method":"gpu_capabilities"}' >"$TMP/c.json"
jsok "$TMP/c.json" 'd["ok"] and d["result"]["gpu_count"] == 3 and [g["card"] for g in d["result"]["gpus"]] == ["card0", "card1", "card2"] and d["result"]["lact_running"] is False' "gpu_capabilities: three cards (the framebuffer is not one), LACT not running"
jsok "$TMP/c.json" 'd["result"]["gpus"][0] == {"index": 0, "card": "card0", "pci": "0000:03:00.0", "vendor": "amd", "asleep": False, "vendor_id": "0x1002", "device_id": "0x7550", "subsystem_vendor_id": "0x1eae", "subsystem_device_id": "0x8811", "revision": "0xc0", "driver": "amdgpu", "overdrive": "offsets", "tuning": "read-only", "can_change": ["voltage_offset", "sclk_offset", "mclk_max", "power_limit", "factory_reset"], "voltage_offset": {"current_mv": -110, "range_mv": [-200, 0]}, "sclk_offset": {"current_mhz": 300, "range_mhz": [-500, 1000]}, "sclk_max": {"current_mhz": None, "range_mhz": None}, "mclk_max": {"current_mhz": 1375, "range_mhz": [97, 1500]}, "power_limit": {"current_w": 374, "range_w": [212, 374], "default_w": 304}, "limits": {"voltage_floor_mv": -110, "voltage_floor_source": "default", "suggested_floor_mv": -110, "sclk_ceiling_mhz": 1000, "sclk_ceiling_source": "default", "sclk_suggested_cap_mhz": 500, "power_ceiling": "the card'"'"'s maximum (power1_cap_max)", "allow_lact_override": False}, "auto_return": "yes", "auto_return_why": None, "start_values": None, "session": "none", "reset_wait_s": 0}' "gpu_capabilities: the AMD card, its ranges and the default limits (-110 / -110 mV, +1000 / +500 MHz, power never above the card's maximum)"
jsok "$TMP/c.json" 'd["result"]["gpus"][1]["vendor"] == "nvidia" and d["result"]["gpus"][1]["limits"] is None and d["result"]["gpus"][1]["overdrive"] == "none"' "the NVIDIA card: listed, no limits (none for NVIDIA yet)"
jsok "$TMP/c.json" 'd["result"]["gpus"][2]["asleep"] is True and d["result"]["gpus"][2]["overdrive"] == "not-read" and d["result"]["gpus"][2]["voltage_offset"]["current_mv"] is None' "a sleeping card is not read (that would wake it)"
ask '{"method":"gpu_capabilities","pci":"0000:0B:00.0","wake":true}' >"$TMP/c2.json"
jsok "$TMP/c2.json" 'len(d["result"]["gpus"]) == 1 and d["result"]["gpus"][0]["asleep"] is False and d["result"]["gpus"][0]["sclk_max"] == {"current_mhz": 2900, "range_mhz": [500, 5000]} and d["result"]["gpus"][0]["voltage_offset"]["range_mv"] == [-450, 0]' "pci + wake: that one card, read (an RDNA 3 table)"
ask '{"method":"gpu_capabilities","pci":"0000:7f:00.0"}' >"$TMP/c3.json"
jsok "$TMP/c3.json" 'd["ok"] is False and d["code"] == "no-card" and "0000:7f:00.0" in d["error"]' "a PCI address with no card: no-card"
ask '{"method":"gpu_telemetry","pci":"0000:03:00.0"}' >"$TMP/t.json"
jsok "$TMP/t.json" 'd["ok"] and d["result"]["gpus"] == [{"index": 0, "card": "card0", "pci": "0000:03:00.0", "vendor": "amd", "asleep": False, "edge_c": 27.0, "junction_c": 31.0, "power_w": 33.0, "clock_mhz": 63.0, "vddgfx_mv": 700.0, "fan_rpm": 589.0}]' "gpu_telemetry: the live readings"
ask '{"method":"gpu_telemetry"}' >"$TMP/t2.json"
jsok "$TMP/t2.json" 'd["result"]["gpus"][2]["asleep"] is True and d["result"]["gpus"][2]["edge_c"] is None' "gpu_telemetry: a sleeping card's sensors are not read"
printf 'lact\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"
ask '{"method":"gpu_capabilities"}' >"$TMP/c4.json"
jsok "$TMP/c4.json" 'd["result"]["lact_running"] is True' "LACT running: seen"
rm -f "$R/proc/4242/comm" "$R/run/lactd.sock"
"$BIN" >"$TMP/second.log" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "already listens on" "$TMP/second.log" && ok "a second srs-burnerd on the same socket refuses to start" || { bad "second instance: exit $rc"; cat "$TMP/second.log"; }
ask '{"method":"status"}' | grep -q '"ok":true' && ok "and the first one still answers on its socket" || bad "the first instance lost its socket"
ask '{"method":"status"}' '{"method":"gpu_telemetry"}' '{"method":"status"}' >"$TMP/many"
[ "$(grep -c '"ok":true' "$TMP/many")" = 3 ] && ok "three requests on one connection, three answers" || { bad "several requests"; cat "$TMP/many"; }

echo "== refusals: what is asked"
for w in apply_profile stop_profile replay_boot_profile gpu_restore_start \
         gpu_apply_vf_offsets set_amd_vddgfx_floor set_amd_sclk_ceiling apply_runtime_spec; do
    ask "{\"method\":\"$w\",\"gpu_index\":0}" >"$TMP/w.json"
    js "$TMP/w.json" 'd["ok"] is False and d["code"] == "bad-request" and d["error"].startswith("unknown method")' || { bad "$w was not refused as an unknown method"; cat "$TMP/w.json"; }
done
ok "every write method of the design not built (8; the NVIDIA curve write gpu_apply_vf_offsets among them) is an unknown method (set_boot_profile / clear_boot_profile are built: tests/burner-profile-test.sh; the fan methods: tests/burner-fan-test.sh; the NVIDIA clock lock: tests/burnerd-nvidia-test.sh)"
ID='"pci":"0000:03:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
for w in 'gpu_apply_voltage_offset|"voltage_offset_mv":-100' 'gpu_apply_clock_offsets|"sclk_offset_mhz":100' 'gpu_apply_memory_clock|"mclk_max_mhz":1400' \
         'gpu_apply_power_limit|"power_limit_w":300' 'gpu_apply_settings|"voltage_offset_mv":-100' 'gpu_reset_defaults|"override_lact":true'; do
    ask "{\"method\":\"${w%%|*}\",$ID,${w#*|}}" >"$TMP/w.json"
    js "$TMP/w.json" 'd["ok"] is False and d["code"] == "no-agreement"' || { bad "${w%%|*} was not refused (no agreement)"; cat "$TMP/w.json"; }
done
ok "the six write requests of phase 3: refused while the agreement is not accepted (no-agreement)"
ask '{"method":"status","argv":"--x"}' >"$TMP/u.json"
jsok "$TMP/u.json" 'd["ok"] is False and d["error"] == "unknown request field: argv"' "an unknown field: refused, named"
ask '{"method":"gpu_capabilities","gpu_index":0}' >"$TMP/u2.json"
jsok "$TMP/u2.json" 'd["ok"] is False and "unknown request field: gpu_index" in d["error"]' "Tux Burner's gpu_index field: unknown here"
ask 'not json' '{"method":"status"}' >"$TMP/u3"
head -1 "$TMP/u3" | grep -q '"ok":false' && tail -1 "$TMP/u3" | grep -q '"ok":true' && ok "a broken line is refused, the connection goes on" || { bad "broken line"; cat "$TMP/u3"; }
python3 -I -c 'import sys; sys.stdout.write("{\"method\":\"status\"}" + " " * (65536 - 19) + "\n{\"method\":\"status\"}\n")' >| "$TMP/exact"
$CL raw "$SOCK" "$TMP/exact" >"$TMP/u4"
[ "$(grep -c '"ok":true' "$TMP/u4")" = 2 ] && ok "a line of exactly 64 KB is accepted" || { bad "64 KB line"; head -c 300 "$TMP/u4"; }
python3 -I -c 'import sys; sys.stdout.write("{\"method\":\"status\"}" + " " * (65537 - 19) + "\n")' >| "$TMP/over"
$CL raw "$SOCK" "$TMP/over" >"$TMP/u5"
grep -q 'longer than 65536 bytes' "$TMP/u5" && grep -q '^CLOSED$' "$TMP/u5" && ! grep -q '"ok":true' "$TMP/u5" && ok "one byte over 64 KB: refused and the connection closed" || { bad "oversized line"; head -c 300 "$TMP/u5"; }
head -c 300000 /dev/zero | tr '\0' 'a' >| "$TMP/flood"
$CL raw "$SOCK" "$TMP/flood" >"$TMP/u6"
grep -q 'longer than 65536 bytes' "$TMP/u6" && ok "300 KB with no end of line: refused, not stored" || { bad "300 KB line"; head -c 300 "$TMP/u6"; }
kill -0 "$DPID" 2>/dev/null && ok "the service is still running after all of that" || bad "the service died"

echo "== refusals: who is asking"
allow "$OTHER"
ask '{"method":"status"}' >"$TMP/d1.json"
jsok "$TMP/d1.json" 'd["ok"] is False and d["code"] == "not-allowed" and "not allowed" in d["error"] and "--setup" in d["error"]' "another user on the list: this one is refused (not-allowed), with the fix"
printf '# nobody\nallowed_uids =\n' >| "$CONF"
ask '{"method":"status"}' >"$TMP/d2.json"
jsok "$TMP/d2.json" 'd["ok"] is False and d["code"] == "not-set-up" and "nobody is allowed" in d["error"]' "an empty list: everybody is refused (not-set-up)"
rm -f "$CONF"
ask '{"method":"status"}' >"$TMP/d3.json"
jsok "$TMP/d3.json" 'd["ok"] is False and d["code"] == "not-set-up"' "no settings file: everybody is refused"
allow "$ME"; chmod 664 "$CONF"
ask '{"method":"status"}' >"$TMP/d4.json"
jsok "$TMP/d4.json" 'd["ok"] is False and d["code"] == "bad-settings"' "a settings file others may change: everybody is refused (bad-settings)"
chmod 644 "$CONF"; printf 'allowed_uids = %s\nallow_everybody = yes\n' "$ME" >| "$CONF"
ask '{"method":"status"}' >"$TMP/d5.json"
jsok "$TMP/d5.json" 'd["ok"] is False and d["code"] == "bad-settings"' "a line the service does not know: everybody is refused"
printf 'allowed_uids = %s, -1\n' "$ME" >| "$CONF"
ask '{"method":"status"}' >"$TMP/d6.json"
jsok "$TMP/d6.json" 'd["ok"] is False and d["code"] == "bad-settings"' "a user number that is not one: everybody is refused"
allow "$ME"; mv "$CONF" "$CONF.real"; ln -s "$CONF.real" "$CONF"
ask '{"method":"status"}' >"$TMP/d7.json"
jsok "$TMP/d7.json" 'd["ok"] is False and d["code"] == "bad-settings"' "a settings file that is a symbolic link: everybody is refused"
rm -f "$CONF"; mv "$CONF.real" "$CONF"
allow "$OTHER, $ME"
ask '{"method":"status"}' >"$TMP/d8.json"
jsok "$TMP/d8.json" 'd["ok"] is True' "this user second on the list: allowed"
grep -q "refused a connection of user id $ME (not-allowed)" "$TMP/daemon.log" && ok "refusals are logged with the user id" || bad "no refusal in the log"

echo "== connections: idle time, how many at once"
stop
python3 -I -c 'import socket,sys; s=socket.socket(socket.AF_UNIX); s.bind(sys.argv[1])' "$SOCK"   # a socket file left behind, nobody listening
[ -S "$SOCK" ] || bad "could not make a stale socket"
SRS_BURNERD_TEST_IDLE_MS=1500 start || exit 1
ask '{"method":"status"}' | grep -q '"ok":true' && ok "a socket file left behind by an earlier run is replaced" || bad "stale socket not replaced"
t=$($CL idle "$SOCK")
python3 -I -c "import sys; sys.exit(0 if 1.0 <= $t <= 4.0 else 1)" && ok "a connection that sends nothing is closed after the idle time (${t} s)" || bad "idle connection closed after ${t} s"
t=$($CL keepalive "$SOCK" 6)
python3 -I -c "import sys; sys.exit(0 if 1.0 <= $t <= 3.0 else 1)" && ok "empty lines do not keep a connection open (closed after ${t} s of only empty lines)" || bad "empty lines kept the connection for ${t} s"
$CL flood "$SOCK" 3 >"$TMP/fl3"
grep -q '"ok":true' "$TMP/fl3" && ok "3 connections of one user held: a 4th is served" || { bad "4th connection"; cat "$TMP/fl3"; }
sleep 2
$CL flood "$SOCK" 4 >"$TMP/fl"
grep -q '"code":"busy"' "$TMP/fl" && ok "4 connections of one user at once: the 5th is told the service is busy" || { bad "5th connection"; cat "$TMP/fl"; }
sleep 2
ask '{"method":"status"}' | grep -q '"ok":true' && ok "and after they went away, it answers again" || bad "no answer after the flood"
$CL change "$SOCK" "$CONF" "allowed_uids = $OTHER
" >"$TMP/chg"
head -1 "$TMP/chg" | grep -q '"ok":true' && tail -1 "$TMP/chg" | grep -q '"code":"not-allowed"' && ok "the list is checked again before every answer: taken off it mid-connection, the next request is refused" || { bad "list change mid-connection"; cat "$TMP/chg"; }
lines0=$(wc -l <"$TMP/daemon.log")
r=$($CL storm "$SOCK" 300)
lines1=$(wc -l <"$TMP/daemon.log")
[ "$r" = "not-allowed=300" ] && ok "300 connections of a user not on the list: all refused at the door, none told 'busy'" || bad "storm: $r"
[ $((lines1 - lines0)) -le 2 ] && ok "and the log got $((lines1 - lines0)) line(s) for them, not 300" || bad "the storm wrote $((lines1 - lines0)) log lines"
allow "$ME"
ask '{"method":"status"}' | grep -q '"ok":true' && ok "this user, back on the list, is answered at once" || bad "no answer after the storm"
sleep 1; $CL idle "$SOCK" >/dev/null & IPID=$!
sleep 0.3
t0=$(date +%s.%N); kill "$DPID"; wait "$DPID" 2>/dev/null; t1=$(date +%s.%N); DPID=
python3 -I -c "import sys; sys.exit(0 if $t1 - $t0 < 2.5 else 1)" && ok "SIGTERM with a connection open: it ends within $(python3 -I -c "print(round($t1 - $t0, 1))") s" || bad "SIGTERM took $(python3 -I -c "print(round($t1 - $t0, 1))") s"
wait "$IPID" 2>/dev/null
[ ! -e "$SOCK" ] && ok "SIGTERM: it stops and removes its socket" || bad "socket left behind"

echo "== root, strangers and owners (the test build makes the service see another caller or owner)"
# A normal user cannot connect as another user, so SRS_BURNERD_TEST_PEER_UID (test build only) makes the service see
# the caller as user 0 (root) or as a stranger. The code path is the same as for a real other user: the kernel's
# answer (SO_PEERCRED) is replaced, nothing after it changes.
allow "$OTHER"
SRS_BURNERD_TEST_PEER_UID=0 start || exit 1
ask '{"method":"status"}' >"$TMP/r0.json"
jsok "$TMP/r0.json" 'd["ok"] is True' "root, with one user on the list: allowed"
printf 'allowed_uids =\n' >| "$CONF"
ask '{"method":"status"}' >"$TMP/r1.json"
jsok "$TMP/r1.json" 'd["ok"] is False and d["code"] == "not-set-up"' "root, with an empty list: refused"
stop
allow "$ME"
SRS_BURNERD_TEST_PEER_UID=$OTHER start || exit 1
ask '{"method":"status"}' >"$TMP/r2.json"
jsok "$TMP/r2.json" 'd["ok"] is False and d["code"] == "not-allowed" and "user id '"$OTHER"'" in d["error"]' "a caller of another user id ($OTHER) while only this user is listed: refused"
stop
SRS_BURNERD_TEST_OWNER_UID=$OTHER start || exit 1
ask '{"method":"status"}' >"$TMP/r3.json"
jsok "$TMP/r3.json" 'd["ok"] is False and d["code"] == "bad-settings" and "must belong to root" in d["error"]' "a settings file not owned by root (here: by another user than the owner the service wants): everybody refused"
stop
start || exit 1
chmod 775 "$(dirname "$CONF")"
ask '{"method":"status"}' >"$TMP/r4.json"
jsok "$TMP/r4.json" 'd["ok"] is False and d["code"] == "bad-settings" and "folder" in d["error"]' "a settings folder others may write in: everybody refused"
"$BIN" --setup --user "$(id -un)" >"$TMP/r5" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "folder" "$TMP/r5" && ok "and --setup will not write the list into such a folder" || { bad "--setup into a group-writable folder: exit $rc"; cat "$TMP/r5"; }
chmod 755 "$(dirname "$CONF")"
ask '{"method":"status"}' | grep -q '"ok":true' && ok "folder fixed: answered again" || bad "no answer after the folder was fixed"
stop

echo "== systemd: socket activation and notifications"
NS=$TMP/notify.sock
$CL notify "$NS" "$TMP/notify.log" >"$TMP/notify.out" 2>&1 & NPID=$!
for i in $(seq 1 50); do grep -q ready "$TMP/notify.out" 2>/dev/null && break; sleep 0.05; done
AS=$TMP/run/activated.sock
DPID=$(NOTIFY_SOCKET=$NS WATCHDOG_USEC=400000 $CL activate "$AS" -- "$BIN" 2>"$TMP/activated.log")
for i in $(seq 1 60); do grep -q WATCHDOG "$TMP/notify.log" 2>/dev/null && break; sleep 0.05; done
grep -q "^READY=1|STATUS=serving" "$TMP/notify.log" && ok "it tells systemd READY=1" || { bad "no READY=1"; cat "$TMP/notify.log" 2>/dev/null; }
grep -q "^WATCHDOG=1" "$TMP/notify.log" && ok "and pings the watchdog" || bad "no WATCHDOG=1"
$CL ask "$AS" '{"method":"status"}' | grep -q '"ok":true' && ok "it serves on the socket systemd handed over" || bad "no answer on the handed-over socket"
[ ! -e "$SOCK" ] && ok "and makes no socket of its own" || bad "it made its own socket too"
kill "$DPID" 2>/dev/null; for i in $(seq 1 40); do kill -0 "$DPID" 2>/dev/null || break; sleep 0.05; done; DPID=
grep -q "^STOPPING=1" "$TMP/notify.log" && ok "STOPPING=1 when it ends" || bad "no STOPPING=1"
kill "$NPID" 2>/dev/null; NPID=

echo "== nothing was written"
[ "$(fingerprint)" = "$FP0" ] && ok "the made-up /sys, /proc and /run are byte for byte as before" || bad "the service changed the made-up tree"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
