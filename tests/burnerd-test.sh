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

echo "== (3.3, Task 6) the CPU agreement, cpu.conf (its own file) and the cpu-co-floor limit"
CD=$(dirname "$CONF"); CPUC=$CD/cpu.conf; LIMF=$CD/limits.conf
SRCD=$(cd "$HERE/.." && pwd)
V=$("$BIN" --cpu-agreement-version)
[ -n "$V" ] && [ "$V" = "$(sed -n 's/^#define CPU_AGREEMENT_VERSION \([0-9][0-9]*\).*/\1/p' "$SRCD/cpu_agree.h")" ] \
    && ok "cpu-agreement-version: srs-burnerd --cpu-agreement-version prints the number in cpu_agree.h ($V); every test below reads it from there" || bad "--cpu-agreement-version: '$V'"
"$BIN" --cpu-agreement >"$TMP/ca" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "SRS CPU agreement, version $V" "$TMP/ca" && grep -q "Changing the CPU's settings is at your own risk" "$TMP/ca" && grep -q "The CO Search changes the Curve Optimizer" "$TMP/ca" && ! grep -q "DRAFT" "$TMP/ca" && grep -q "How to undo" "$TMP/ca" && grep -q "Tested on one PC" "$TMP/ca" \
    && grep -q -- "--setup --accept-cpu-agreement=$V" "$TMP/ca" && ok "--cpu-agreement prints the approved text (no DRAFT marker) and how to accept it, with the build's version" || { bad "--cpu-agreement: exit $rc"; cat "$TMP/ca"; }
[ "$(grep -c '==== chain D:' "$SRCD/srs_burnerd.c")" = 3 ] && ok "anchors-present: the three chain D anchors are in srs_burnerd.c" || bad "chain D anchors: $(grep -c '==== chain D:' "$SRCD/srs_burnerd.c")"
[ "$(grep -c 'cpu-co-floor' "$SRCD/burner_plan.c")" = 0 ] && ! grep -q 'cpu-co-floor\|cpu_co_floor' "$SRCD/gpu_tune_gui.c" "$SRCD/gpu_tune.c" \
    && ok "gpu-limits-dialog-unchanged (static part): burner_plan.c and the GPU window's code never name cpu-co-floor (the dialog's three rows come from bp_limit_names, which the unit checks)" || bad "cpu-co-floor leaked into the GPU limits code"

# -- set-cpu-floor-leaves-limits
allow "$ME"; rm -f "$CPUC"
printf 'voltage_floor_mv = -120\n' >| "$LIMF"; chmod 644 "$LIMF"; cp "$LIMF" "$TMP/limits.keep"
"$BIN" --set-limit cpu-co-floor=-35 >"$TMP/cf1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "MOVE THE CPU CURVE OPTIMIZER FLOOR TO -35" "$TMP/cf1" && grep -q "i-accept-the-risk" "$TMP/cf1" && [ ! -e "$CPUC" ] \
    && ok "cpu-co-floor=-35 without --i-accept-the-risk: the strong warning, refused, nothing written" || { bad "floor -35 without the flag: exit $rc"; cat "$TMP/cf1"; }
"$BIN" --set-limit cpu-co-floor=-25 >"$TMP/cf2" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "cpu_co_floor = -25" "$CPUC" && ! grep -q "MOVE THE CPU" "$TMP/cf2" && [ "$(stat -c %a "$CPUC")" = 644 ] \
    && ok "cpu-co-floor=-25 (stricter) without the flag: accepted at once, no warning, cpu.conf mode 644" || { bad "floor -25: exit $rc"; cat "$TMP/cf2" "$CPUC"; }
"$BIN" --set-limit cpu-co-floor=-40 --i-accept-the-risk >"$TMP/cf3" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "cpu_co_floor = -40" "$CPUC" && [ "$(grep -c '^cpu_co_floor' "$CPUC")" = 1 ] && grep -q "pkexec .* --set-limit cpu-co-floor=default" "$TMP/cf3" \
    && ok "set-cpu-floor: cpu-co-floor=-40 --i-accept-the-risk: cpu.conf holds cpu_co_floor = -40 (once), the warning names the way back" || { bad "floor -40 with the flag: exit $rc"; cat "$TMP/cf3" "$CPUC"; }
cmp -s "$LIMF" "$TMP/limits.keep" && ok "set-cpu-floor-leaves-limits: limits.conf is byte-identical (cmp)" || bad "limits.conf changed by --set-limit cpu-co-floor"
! grep -q 'cpu' "$CONF" && ok "... and the settings file srs-burnerd.conf holds no CPU key (3.2 services keep trusting it)" || bad "a cpu key in srs-burnerd.conf"
"$BIN" --limits >"$TMP/cl" 2>&1
grep -q "cpu-co-floor *-40 *(file)" "$TMP/cl" && grep -q "voltage-floor *-120 mV *(file)" "$TMP/cl" && grep -q "CPU agreement *the CPU agreement is not accepted" "$TMP/cl" \
    && ok "--limits lists cpu-co-floor and its source (file), the GPU limits as before, and that the CPU agreement is not accepted" || { bad "--limits"; cat "$TMP/cl"; }
for bad_v in -51 1 abc "" 5; do
    "$BIN" --set-limit "cpu-co-floor=$bad_v" --i-accept-the-risk >/dev/null 2>&1; rc=$?
    [ $rc = 2 ] || bad "cpu-co-floor=$bad_v was not refused with exit 2 (exit $rc)"
done
grep -qx "cpu_co_floor = -40" "$CPUC" && ok "cpu-co-floor out of -50 .. 0, a word, or nothing: refused (exit 2), the file as it was" || bad "a bad cpu-co-floor changed the file"
"$BIN" --set-limit cpu-co-floor=-50 --i-accept-the-risk >/dev/null 2>&1; grep -qx "cpu_co_floor = -50" "$CPUC" && ok "cpu-co-floor=-50 (the lowest) is accepted with the flag" || bad "floor -50"
"$BIN" --set-limit cpu-co-floor=0 >/dev/null 2>&1; grep -qx "cpu_co_floor = 0" "$CPUC" && ok "cpu-co-floor=0 (no undervolt at all) is accepted without the flag" || bad "floor 0"
"$BIN" --set-limit cpu-co-floor=default >"$TMP/cf4" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$CPUC" ] && ok "cpu-co-floor=default with nothing else in the file: the line goes and so does the file" || { bad "floor default: exit $rc"; cat "$TMP/cf4"; ls "$CD"; }
"$BIN" --set-limit cpu-co-floor=-30 >/dev/null 2>&1; [ ! -e "$CPUC" ] && ok "cpu-co-floor=-30 is the default: no line is kept" || bad "floor -30 left a line"
# (Task 7, M2 of the Task 6 review) an administrator's cpu.conf that holds only comments is not removed when nothing was taken out of it
printf '# my own note about the CPU file\n' >| "$CPUC"; chmod 644 "$CPUC"; cp "$CPUC" "$TMP/cpu.m2"
"$BIN" --set-limit cpu-co-floor=default >"$TMP/m2" 2>&1; rc=$?
[ $rc = 0 ] && cmp -s "$CPUC" "$TMP/cpu.m2" && ok "M2: cpu-co-floor=default on a comment-only cpu.conf: nothing to take out, the file stays byte for byte" || { bad "M2: exit $rc"; ls -l "$CD"; cat "$TMP/m2"; }
"$BIN" --set-limit cpu-co-floor=-25 >/dev/null 2>&1; "$BIN" --set-limit cpu-co-floor=default >/dev/null 2>&1
[ -e "$CPUC" ] && grep -q "my own note" "$CPUC" && ! grep -q cpu_co_floor "$CPUC" && ok "... a line taken out again leaves the comment (and the file) as the administrator wrote it" || { bad "M2: comment lost"; ls -l "$CD"; }
rm -f "$CPUC"
# (Task 7, M4) one writer of cpu.conf at a time: the settings folder is locked (flock) around the read, the edit and the rename
python3 -I -c 'import fcntl,os,sys,time
d = os.open(sys.argv[1], os.O_RDONLY | os.O_DIRECTORY); fcntl.flock(d, fcntl.LOCK_EX); open(sys.argv[2], "w").write("held"); time.sleep(1.5)' "$CD" "$TMP/m4.held" &
M4P=$!
for i in $(seq 1 100); do [ -f "$TMP/m4.held" ] && break; sleep 0.02; done
t0=$(date +%s%N)
"$BIN" --set-limit cpu-co-floor=-25 >"$TMP/m4" 2>&1; rc=$?
t1=$(date +%s%N)
wait "$M4P" 2>/dev/null
[ $rc = 0 ] && grep -qx "cpu_co_floor = -25" "$CPUC" && [ $(( (t1 - t0) / 1000000 )) -ge 1000 ] \
    && ok "M4: --set-limit cpu-co-floor waits while another writer holds the settings folder's lock, then writes ($(( (t1 - t0) / 1000000 )) ms)" \
    || { bad "M4: exit $rc after $(( (t1 - t0) / 1000000 )) ms"; cat "$TMP/m4"; }
rm -f "$CPUC"
cmp -s "$LIMF" "$TMP/limits.keep" && ok "... limits.conf still byte-identical" || bad "limits.conf changed"
"$BIN" --set-limit voltage-floor=-90 >/dev/null 2>&1; [ ! -e "$CPUC" ] && grep -qx "voltage_floor_mv = -90" "$LIMF" && ok "a GPU limit still goes to limits.conf and never makes a cpu.conf" || bad "GPU --set-limit"
rm -f "$LIMF"

# -- the trust checks of cpu.conf: the same ones as load_limits (each one a test)
printf 'cpu_co_floor = -40\n' >| "$CPUC"; chmod 644 "$CPUC"
"$BIN" --limits >"$TMP/t0" 2>&1; grep -q "cpu-co-floor *-40" "$TMP/t0" && ok "a root-owned, plain, 644 cpu.conf with a known key is trusted" || { bad "trusted cpu.conf"; cat "$TMP/t0"; }
cpu_untrusted() {   # cpu_untrusted WORDS LABEL: --limits says the CPU file cannot be used, with the words; --set-limit leaves it alone
    "$BIN" --limits >"$TMP/t1" 2>&1
    grep -q "The CPU file cannot be used" "$TMP/t1" && grep -q -- "$1" "$TMP/t1" && ok "cpu.conf: $2" || { bad "cpu.conf: $2"; cat "$TMP/t1"; }
    "$BIN" --set-limit cpu-co-floor=-25 >"$TMP/t2" 2>&1; rc=$?
    [ $rc = 1 ] && grep -q "It is not changed" "$TMP/t2" && ok "... and --set-limit cpu-co-floor leaves it as it is (exit 1)" || { bad "set-limit on an untrusted cpu.conf: exit $rc"; cat "$TMP/t2"; }
}
chmod 664 "$CPUC"; cpu_untrusted "writable by root only" "writable by others: not trusted"
chmod 646 "$CPUC"; cpu_untrusted "writable by root only" "writable by anybody (o+w): not trusted"
chmod 644 "$CPUC"
SRS_BURNERD_TEST_OWNER_UID=$OTHER "$BIN" --limits >"$TMP/t3" 2>&1
grep -q "must belong to root" "$TMP/t3" && ok "cpu.conf (and its folder) not owned by root: not trusted" || { bad "owner check"; cat "$TMP/t3"; }
mv "$CPUC" "$CPUC.x"; ln -s "$CPUC.x" "$CPUC"; cpu_untrusted "symbolic link" "a symbolic link: not trusted"; rm -f "$CPUC" "$CPUC.x"
mkdir "$CPUC"; cpu_untrusted "not a plain file" "a directory (not a regular file): not trusted"; rmdir "$CPUC"
printf 'cpu_co_floor = -4\0-0\n' >| "$CPUC"; chmod 644 "$CPUC"; cpu_untrusted "NUL byte" "a NUL byte: not trusted"
python3 -I -c "print('# ' + 'x' * 5000 + '\ncpu_co_floor = -40')" >| "$CPUC"; cpu_untrusted "too long" "over the size bound (4096 bytes): not trusted"
printf 'cpu_co_floor = -40\ncpu_foo = 1\n' >| "$CPUC"; cpu_untrusted "does not know" "an unknown key: not trusted"
printf 'cpu_co_floor = -40\ncpu_co_floor = -40\n' >| "$CPUC"; cpu_untrusted "once" "a duplicate key: not trusted"
printf 'cpu_co_floor = -60\n' >| "$CPUC"; cpu_untrusted "from -50 to 0" "a floor out of range: not trusted"
"$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >/dev/null 2>&1; rc=$?
[ $rc = 1 ] && grep -qx "cpu_co_floor = -60" "$CPUC" && ok "--setup --accept-cpu-agreement on an untrusted cpu.conf: refused (exit 1), the file not touched" || bad "setup on an untrusted cpu.conf: exit $rc"
# (Task 7, M3 of the Task 6 review) never half applied: the CPU file is checked BEFORE srs-burnerd.conf is written
cp "$CONF" "$TMP/conf.m3"
"$BIN" --setup --user "$(id -un)" --accept-agreement=1 --accept-cpu-agreement=$V >"$TMP/m3" 2>&1; rc=$?
[ $rc = 1 ] && cmp -s "$CONF" "$TMP/conf.m3" && grep -qx "cpu_co_floor = -60" "$CPUC" && grep -q "Nothing was changed" "$TMP/m3" \
    && ok "M3: --setup --accept-agreement --accept-cpu-agreement on an untrusted cpu.conf: refused before anything is written (srs-burnerd.conf byte-identical)" \
    || { bad "M3: setup half applied: exit $rc"; cat "$TMP/m3"; diff "$TMP/conf.m3" "$CONF"; }
rm -f "$CPUC"

# -- the version is checked against this build's, and a different one is refused at set-up
"$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$((V + 1)) >"$TMP/sv" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "CPU CO agreement version $V, not $((V + 1))" "$TMP/sv" && [ ! -e "$CPUC" ] && ok "--accept-cpu-agreement with another version than this build's: refused (exit 2), nothing written" || { bad "other version: exit $rc"; cat "$TMP/sv"; }
"$BIN" --accept-cpu-agreement=$V --limits >/dev/null 2>&1; [ $? = 2 ] && ok "--accept-cpu-agreement without --setup: refused" || bad "--accept-cpu-agreement without --setup"

# -- setup-cpu-only (F13)
TBD2=$TMP/tb2-systemctl; mkdir -p "$TBD2"; printf 'tux-burnerd.service\n' >"$TBD2/enabled"; printf 'tux-burnerd.service\n' >"$TBD2/active"
rm -f "$CONF" "$CPUC"; : >"$SCLOG"
FAKE_SYSTEMCTL_DIR=$TBD2 "$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >"$TMP/sc" 2>&1; rc=$?
[ $rc = 0 ] && grep -Eq "^allowed_uids = $ME$" "$CONF" && grep -qx "cpu_agreement = $V" "$CPUC" && [ "$(stat -c %a "$CPUC")" = 644 ] \
    && ok "setup-cpu-only: allows the user, writes cpu.conf (cpu_agreement = $V, mode 644)" || { bad "setup-cpu-only: exit $rc"; cat "$TMP/sc" "$CONF"; }
grep -q "The CPU CO agreement (version $V) is accepted; GPU tuning stays as it was" "$TMP/sc" && ! grep -q "CHANGES STAY LOCKED" "$TMP/sc" && ! grep -q "GPU TUNING IS AT YOUR OWN RISK" "$TMP/sc" \
    && ! grep -q "Tux Burner" "$TMP/sc" && ok "... prints that the CPU agreement is accepted and GPU tuning stays as it was; no GPU text, no lock notice, no Tux Burner note" || { bad "setup-cpu-only text"; cat "$TMP/sc"; }
[ "$(cat "$SCLOG")" = "fake-systemctl.sh enable --now -- srs-burnerd.socket" ] && grep -qx "tux-burnerd.service" "$TBD2/enabled" \
    && ok "... the fake systemctl log shows only the socket enable: no disable, no is-enabled probe, Tux Burner untouched" || { bad "setup-cpu-only systemctl calls"; cat "$SCLOG"; }
! grep -q cpu "$CONF" && ok "... srs-burnerd.conf holds no CPU key" || bad "cpu key in srs-burnerd.conf"
# with --accept-agreement too: both texts, both files
rm -f "$CONF" "$CPUC"; : >"$SCLOG"
"$BIN" --setup --user "$(id -un)" --accept-agreement=1 --accept-cpu-agreement=$V >"$TMP/sb" 2>&1; rc=$?
[ $rc = 0 ] && grep -qx "agreement = 1" "$CONF" && grep -qx "cpu_agreement = $V" "$CPUC" && grep -q "CPU CO agreement (version $V) is accepted too" "$TMP/sb" \
    && ok "both agreements in one set-up: each in its own file" || { bad "both agreements: exit $rc"; cat "$TMP/sb"; }
# a set-up without it leaves cpu.conf alone, an existing floor and the agreement stay
printf 'cpu_agreement = %s\ncpu_co_floor = -35\n' "$V" >| "$CPUC"; cp "$CPUC" "$TMP/cpu.keep"
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
cmp -s "$CPUC" "$TMP/cpu.keep" && ok "a plain --setup leaves cpu.conf byte for byte" || bad "plain --setup changed cpu.conf"
"$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >/dev/null 2>&1
cmp -s "$CPUC" "$TMP/cpu.keep" && ok "--setup --accept-cpu-agreement again: the floor stays and nothing else changes" || { bad "setup again"; cat "$CPUC"; }

# -- 3.2 compatibility: the two old files never got a CPU key through any of it
rm -f "$CONF" "$CPUC" "$LIMF"
"$BIN" --setup --user "$(id -un)" --accept-agreement=1 --accept-cpu-agreement=$V >/dev/null 2>&1
"$BIN" --set-limit cpu-co-floor=-45 --i-accept-the-risk >/dev/null 2>&1
"$BIN" --set-limit sclk-ceiling=900 >/dev/null 2>&1
! grep -q 'cpu' "$CONF" "$LIMF" && grep -qx "sclk_ceiling_mhz = 900" "$LIMF" && grep -qx "cpu_co_floor = -45" "$CPUC" \
    && ok "3.2 downgrade: after set-up, both agreements and both kinds of limit, srs-burnerd.conf and limits.conf hold no CPU key; cpu.conf holds them" || { bad "old files carry a CPU key"; cat "$CONF" "$LIMF"; }
rm -f "$LIMF"

# -- conf-keeps-d-lines (IR-3 a, d)
printf 'cpu_agreement = %s\ncpu_co_floor = -30\ncpu_ppt_max = 150\ncpu_tdc_max = 100\ncpu_edc_max = 150\ncpu_tctl_max = 85\n' "$V" >| "$CPUC"
dlines() { grep -E '^cpu_(ppt|tdc|edc|tctl)_max = ' "$CPUC"; }
dlines >"$TMP/d.keep"
[ "$(wc -l <"$TMP/d.keep")" = 4 ] || bad "the D lines fixture"
"$BIN" --set-limit cpu-co-floor=-35 --i-accept-the-risk >/dev/null 2>&1
dlines >"$TMP/d.1"; cmp -s "$TMP/d.keep" "$TMP/d.1" && grep -qx "cpu_co_floor = -35" "$CPUC" && ok "conf-keeps-d-lines: after --set-limit cpu-co-floor=-35, chain D's four lines are byte-identical (150 / 100 / 150 / 85)" || { bad "D lines after --set-limit"; cat "$CPUC"; }
"$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >/dev/null 2>&1
dlines >"$TMP/d.2"; cmp -s "$TMP/d.keep" "$TMP/d.2" && ok "... and after --setup --accept-cpu-agreement" || { bad "D lines after --setup"; cat "$CPUC"; }
"$BIN" --set-limit cpu-co-floor=default >/dev/null 2>&1
dlines >"$TMP/d.2b"; cmp -s "$TMP/d.keep" "$TMP/d.2b" && ! grep -q cpu_co_floor "$CPUC" && ok "... and after cpu-co-floor=default (the floor's line goes, D's stay)" || { bad "D lines after default"; cat "$CPUC"; }
"$BIN" --set-limit cpu-co-floor=-35 --i-accept-the-risk >/dev/null 2>&1
"$BIN" --remove >"$TMP/dr" 2>&1; rc=$?
dlines >"$TMP/d.3"; cmp -s "$TMP/d.keep" "$TMP/d.3" && grep -qx "cpu_co_floor = -35" "$CPUC" && ! grep -q cpu_agreement "$CPUC" && grep -q "kept" "$TMP/dr" \
    && ok "... and after --remove: cpu_agreement is gone, the floor and D's lines stay, and --remove says what it kept" || { bad "D lines after --remove: exit $rc"; cat "$TMP/dr" "$CPUC"; }

# -- remove-cpu (F13)
BPC=$TMP/bp-cpu; mkdir -p "$BPC"; chmod 700 "$BPC"
printf 'cpu_agreement = %s\ncpu_co_floor = -35\n' "$V" >| "$CPUC"
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1; : >"$SCLOG"
SRS_BURNERD_STATE=$BPC "$BIN" --remove >"$TMP/rc1" 2>&1; rc=$?
[ $rc = 0 ] && ! grep -q cpu_agreement "$CPUC" && grep -qx "cpu_co_floor = -35" "$CPUC" && grep -q "CPU CO agreement is removed" "$TMP/rc1" && grep -q "is kept" "$TMP/rc1" \
    && ! grep -q "CPU session is open" "$TMP/rc1" && ok "remove-cpu: --remove takes cpu_agreement out of cpu.conf and keeps cpu_co_floor, and says so; no session, no session warning" || { bad "remove-cpu: exit $rc"; cat "$TMP/rc1" "$CPUC"; }
printf 'cpu_agreement = %s\ncpu_co_floor = -35\n' "$V" >| "$CPUC"
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
printf 'core = 2\n' >"$BPC/cpu-co-session"; printf 'prev = 0\n' >"$BPC/cpu-co-prev"; printf 'bad = 0\n' >"$BPC/cpu-co-bad"; chmod 600 "$BPC/cpu-co-session" "$BPC/cpu-co-prev" "$BPC/cpu-co-bad"
SRS_BURNERD_STATE=$BPC "$BIN" --remove >"$TMP/rc2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "a CPU session is open; restart the PC to be sure the BIOS values are back" "$TMP/rc2" && ! grep -qi "CO session" "$TMP/rc2" && [ ! -e "$BPC/cpu-co-session" ] && [ ! -e "$BPC/cpu-co-prev" ] && [ ! -e "$BPC/cpu-co-bad" ] \
    && grep -qE "CPU session records the service kept \(cpu-co-session(, cpu-co-prev)?, cpu-co-bad\) are removed" "$TMP/rc2" \
    && ok "remove-cpu: with an open CPU session it warns (\"a CPU session is open; restart the PC ...\") and drops cpu-co-session, cpu-co-prev and (Task 8) cpu-co-bad, naming the records it removed (review M-d: an unusable cpu-co-prev is first moved to cpu-co-bad by the load)" || { bad "remove-cpu with a session: exit $rc"; cat "$TMP/rc2"; ls "$BPC"; }
printf 'cpu_agreement = %s\ncpu_co_floor = -35\n' "$V" >| "$CPUC"
"$BIN" --setup --user "$(id -un)" >/dev/null 2>&1
printf 'uid = 0\n' >"$BPC/cpu-limits-prev"; printf 'uid = 0\n' >"$BPC/cpu-boost-prev"; chmod 600 "$BPC/cpu-limits-prev" "$BPC/cpu-boost-prev"
SRS_BURNERD_STATE=$BPC "$BIN" --remove >"$TMP/rc3" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$BPC/cpu-limits-prev" ] && [ ! -e "$BPC/cpu-boost-prev" ] && grep -q "CPU session records the service kept (cpu-limits-prev, cpu-boost-prev) are removed" "$TMP/rc3" \
    && ok "(review M-d) remove-cpu: the limits and boost evidence (cpu-limits-prev, cpu-boost-prev) go too, named" || { bad "remove-cpu, D's evidence: exit $rc"; cat "$TMP/rc3"; ls "$BPC"; }
rm -f "$CPUC"; "$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >/dev/null 2>&1
"$BIN" --remove >/dev/null 2>&1; [ ! -e "$CPUC" ] && ok "remove-cpu: a cpu.conf that held only the agreement goes with it" || bad "cpu.conf left with nothing in it"
rm -rf "$BPC" "$TBD2" "$CPUC" "$LIMF" "$CONF"; allow "$ME"
FP0=$(fingerprint)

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
ro = [l for l in t.splitlines() if l.startswith("ReadOnlyPaths=") and l != "ReadOnlyPaths=/dev"]   # (4.2.2, the author's decision of 2026-12-18: the separate ReadOnlyPaths=/dev line is checked by tests/burnerd-unit-test.sh)
# 4.0: chain C's and chain D's own ReadWritePaths= lines (systemd merges them); A's line stays the first, then C's, then D's (contract order)
# chain C: its line holds the ryzen_smu smn file only
assert len(rw) == 3 and rw[1] == "ReadWritePaths=-/sys/kernel/ryzen_smu_drv/smn", rw[1:]
rw = [rw[0], rw[2]]   # RQ-D5: chain D's cpufreq line is checked below as the second line
assert len(rw) == 2 and len(ro) == 1 and "/sys " in ro[0] + " "
paths = rw[0].split("=", 1)[1].split()
# RQ-D5 (chain D): the second line holds exactly D's 33 cpufreq files (boost, policy0..15 EPP and scaling_max_freq) and nothing else
dwant = {"-/sys/devices/system/cpu/cpufreq/boost"} | {"-/sys/devices/system/cpu/cpufreq/policy%d/%s" % (n, f) for n in range(16) for f in ("energy_performance_preference", "scaling_max_freq")}
dpaths = rw[1].split("=", 1)[1].split()
assert set(dpaths) == dwant and len(dpaths) == 33, (len(dpaths), set(dpaths) ^ dwant)
fan = [p for p in paths if "gpu_od" in p]
want = {"-/sys/class/drm/card%d/device/gpu_od/fan_ctrl/%s" % (n, f) for n in range(16) for f in ("fan_curve", "fan_zero_rpm_enable", "fan_zero_rpm_stop_temperature")}
assert set(fan) == want and len(fan) == 48, (len(fan), set(fan) ^ want)
assert not any(re.search(r"pwm1|fan_minimum_pwm|fan_target_temperature|acoustic", p) for p in paths)
# 3.2 (cpu_co_read): of the ryzen_smu driver only its argument buffer and its RSMU command file; nothing else outside the cards
smu = [p for p in paths if "ryzen_smu" in p]
assert smu == ["-/sys/kernel/ryzen_smu_drv/smu_args", "-/sys/kernel/ryzen_smu_drv/rsmu_cmd"], smu
assert all(p.startswith("-/sys/class/drm/card") for p in paths if p not in smu)
PYU
# RQ-D5 self-test: the REAL check above (cut out of this file), run on a scratch copy with ONE extra path (policy0/scaling_min_freq) on
# D's line, must fail with an AssertionError (any other Python error, or a pass, is a failure of this self-test)
sed -n '/^python3 -I - "\$HERE\/..\/srs-burnerd.service.in" <<.PYU. /,/^PYU$/p' "$0" | sed '1d;$d' >"$TMP/unit-check.py"
sed 's|^ReadWritePaths=-/sys/devices/system/cpu/cpufreq/boost |ReadWritePaths=-/sys/devices/system/cpu/cpufreq/boost -/sys/devices/system/cpu/cpufreq/policy0/scaling_min_freq |' "$HERE/../srs-burnerd.service.in" >"$TMP/unit-planted.in"
if python3 -I "$TMP/unit-check.py" "$HERE/../srs-burnerd.service.in" >/dev/null 2>&1 && ! python3 -I "$TMP/unit-check.py" "$TMP/unit-planted.in" >/dev/null 2>"$TMP/unit-planted.err" && grep -q AssertionError "$TMP/unit-planted.err" && ! grep -qE 'SyntaxError|NameError|ImportError|IndexError|KeyError' "$TMP/unit-planted.err"; then
    ok "RQ-D5 self-test: the unit check passes the real unit and fails (AssertionError) on a planted extra path (policy0/scaling_min_freq)"
else
    bad "RQ-D5 self-test: the unit check did not behave (real unit must pass, planted path must fail with an AssertionError)"
fi
jsok "$TMP/st.json" 'd["ok"] is True and d["result"]["service"] == "srs-burnerd" and d["result"]["protocol_major"] == 1 and d["result"]["protocol_minor"] >= 9 and d["result"]["mode"] == "read-only" and d["result"]["test_build"] is True' "status: srs-burnerd, protocol 1.9 or newer (contract: minor >= own; chain D sets 9), read-only (no agreement), test build"
jsok "$TMP/st.json" '["srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1", "amd-tuning-v1", "amd-lact-gate-v1", "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1", "tuning-session-v1", "gpu-reset-events-v1", "start-values-v1", "boot-profile-v1", "fan-curve-v1", "nvidia-tuning-v1", "cpu-co-read-v1", "cpu-co-tune-v1"][:16] == d["result"]["capabilities"][:16]' "status: the read abilities, the AMD tuning abilities, the session and reset watch, the start-up profile, the fan, NVIDIA (untested), the CPU's CO read (3.2), the CPU CO session (4.0; later chains append theirs)"
jsok "$TMP/st.json" 'set(["srs-burnerd-v1", "gpu-capabilities-v1", "gpu-telemetry-v1", "amd-tuning-v1", "amd-lact-gate-v1", "amd-sclk-ceiling-v1", "amd-limits-file-v1", "gpu-reset-defaults-v1", "tuning-session-v1", "gpu-reset-events-v1", "start-values-v1", "boot-profile-v1", "fan-curve-v1", "nvidia-tuning-v1", "cpu-co-read-v1", "cpu-co-tune-v1", "cpu-pm-read-v1", "umc-read-v1", "msr-read-v1", "ec-read-v1", "cpu-boost-tune-v1"]) <= set(d["result"]["capabilities"])' "status: (at least) the read abilities, the AMD tuning abilities, the session and reset watch, the start-up profile, the fan, NVIDIA (untested), the CPU's CO read (3.2), the CPU CO session, the PM table, UMC, MSR and EC reads, the CPU boost session (4.0)"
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

rm -rf "$CPUC" "$LIMF"; allow "$ME"
echo "== (4.0 chain D, Task 5) CPU agreement 2 and the PBO limit keys of cpu.conf"
[ "$V" = 2 ] && ok "agreement version is 2 (CPU_AGREEMENT_VERSION = BD_CPU_AGREEMENT_VERSION)" || bad "the CPU agreement version is '$V', not 2"
"$BIN" --cpu-agreement 2>&1 | tr '\n' ' ' | sed -E 's/ +/ /g' >"$TMP/ca2"   # (the text is wrapped at 112 columns: one line for the greps)
grep -q "tested on one PC (Ryzen 7 7800X3D)" "$TMP/ca2" \
    && grep -qF "What was tested. These controls were tested on one PC (Ryzen 7 7800X3D): the Curve Optimizer, lowering the limits, boost and the highest clock, and applying a profile from the command line. The energy preference, raising a limit and the window's Profiles tab were tested only on made-up hardware. Another processor may behave differently, and SRS shows the ones it does not know how to write to as read-only." "$TMP/ca2" \
    && grep -q "never raises a voltage, a boost clock or the scalar" "$TMP/ca2" && grep -q "only when you press Apply" "$TMP/ca2" \
    && grep -q "After a full restart of the PC" "$TMP/ca2" && grep -q "kexec or a soft reboot" "$TMP/ca2" && grep -q "if a value cannot be put back, SRS says so" "$TMP/ca2" && grep -q "Boost, the energy preference and the highest clock are kept by Linux" "$TMP/ca2" && ! grep -qi "fan" "$TMP/ca2" && ok "agreement 2 text: widened, one tested PC (what ran there, what only on made-up hardware: owner 2026-12-11), no fan paragraph" || { bad "agreement 2 text"; cat "$TMP/ca2"; }
dline() { grep -E "^cpu_$1_max = " "$CPUC"; }
# -- agreement-v1-not-enough
printf 'cpu_agreement = 1\n' >| "$CPUC"; chmod 644 "$CPUC"
"$BIN" --limits >"$TMP/v1" 2>&1
grep -q "CPU agreement .*not accepted (version 1; this build needs $V)" "$TMP/v1" && grep -q "you accepted an older text (version 1); accept the new one" "$TMP/v1" \
    && ok "agreement-v1-not-enough: a cpu.conf with version 1 is 'not accepted (version 1; this build needs $V)', the older text named" || { bad "agreement-v1-not-enough"; cat "$TMP/v1"; }
printf 'cpu_agreement = %s\n' "$V" >| "$CPUC"
"$BIN" --limits >"$TMP/v2" 2>&1
grep -q "CPU agreement .*accepted (version $V)" "$TMP/v2" && ! grep -q "older text" "$TMP/v2" && ok "... and version $V is accepted" || { bad "version $V accepted"; cat "$TMP/v2"; }
# -- set-ppt-max
rm -f "$CPUC"; printf 'voltage_floor_mv = -120\n' >| "$LIMF"; chmod 644 "$LIMF"; cp "$LIMF" "$TMP/limits.keep2"
"$BIN" --set-limit cpu-ppt-max=150 >"$TMP/p1" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(dline ppt)" = "cpu_ppt_max = 150" ] && ! grep -q "RAISE" "$TMP/p1" && ok "set-ppt-max: =150 (tighter) is accepted at once, no warning" || { bad "ppt 150: exit $rc"; cat "$TMP/p1" "$CPUC"; }
"$BIN" --set-limit cpu-ppt-max=1200 --i-accept-the-risk >"$TMP/p2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "must be 10 .. 1000 W, and not below 40 W" "$TMP/p2" && [ "$(dline ppt)" = "cpu_ppt_max = 150" ] && ok "=1200: out of range even with the risk flag (cs_lim_arg's top is 1000 W), exit 2, the line as it was" || { bad "ppt 1200: exit $rc"; cat "$TMP/p2"; }
"$BIN" --set-limit cpu-tdc-max=800 >"$TMP/t1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "RAISE THE CPU'S TDC LIMIT ABOVE ITS DEFAULT" "$TMP/t1" && grep -q "i-accept-the-risk" "$TMP/t1" && [ -z "$(dline tdc)" ] \
    && ok "cpu-tdc-max=800 (above the default 500 A) without --i-accept-the-risk: the warning, refused, nothing written" || { bad "tdc 800 without the flag: exit $rc"; cat "$TMP/t1" "$CPUC"; }
"$BIN" --set-limit cpu-tdc-max=800 --i-accept-the-risk >"$TMP/t2" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(dline tdc)" = "cpu_tdc_max = 800" ] && grep -q "RAISE THE CPU'S TDC" "$TMP/t2" && ok "... accepted with it (the warning shown)" || { bad "tdc 800 with the flag: exit $rc"; cat "$TMP/t2"; }
"$BIN" --set-limit cpu-tdc-max=500 >/dev/null 2>&1; [ -z "$(dline tdc)" ] && ok "cpu-tdc-max=500 is the default: no line is kept" || bad "tdc 500 left a line"
"$BIN" --set-limit cpu-edc-max=700 --i-accept-the-risk >/dev/null 2>&1; "$BIN" --set-limit cpu-edc-max=default >"$TMP/e1" 2>&1; rc=$?
[ $rc = 0 ] && [ -z "$(dline edc)" ] && ok "=default removes the line" || { bad "edc default: exit $rc"; cat "$TMP/e1" "$CPUC"; }
"$BIN" --set-limit cpu-ppt-max=30 >"$TMP/p3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "lowest 40 W" "$TMP/p3" && [ "$(dline ppt)" = "cpu_ppt_max = 150" ] && ok "=30: refused, \"lowest 40 W\" (exit 2), the line as it was" || { bad "ppt 30: exit $rc"; cat "$TMP/p3"; }
"$BIN" --set-limit cpu-tdc-max=29 >"$TMP/p4" 2>&1; rc=$?; "$BIN" --set-limit cpu-edc-max=39 >"$TMP/p5" 2>&1; rc2=$?
[ $rc = 2 ] && [ $rc2 = 2 ] && grep -q "lowest 30 A" "$TMP/p4" && grep -q "lowest 40 A" "$TMP/p5" && ok "tdc 29 and edc 39: refused with their floors (30 A, 40 A)" || { bad "tdc/edc floors: $rc $rc2"; cat "$TMP/p4" "$TMP/p5"; }
for w in abc "" 1x; do "$BIN" --set-limit "cpu-ppt-max=$w" >/dev/null 2>&1; [ $? = 2 ] || bad "cpu-ppt-max=$w was not refused with exit 2"; done
cmp -s "$LIMF" "$TMP/limits.keep2" && ok "limits.conf stays byte-identical (cmp)" || bad "limits.conf changed by --set-limit cpu-*-max"
! grep -q 'cpu' "$CONF" && ok "... and srs-burnerd.conf holds no CPU key" || bad "a cpu key in srs-burnerd.conf"
# -- set-tctl-parse-bound (H2)
rm -f "$CPUC"
"$BIN" --set-limit cpu-tctl-max=90 >"$TMP/c1" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(dline tctl)" = "cpu_tctl_max = 90" ] && grep -q "only lower than its value when the session begins (SRS reads no fused maximum)" "$TMP/c1" && ! grep -q "RAISE\|i-accept" "$TMP/c1" \
    && ok "set-tctl-parse-bound: cpu-tctl-max=90 is accepted without the risk flag and says a session sets Tctl only lower than its start value (no fused maximum is read; Task 11)" || { bad "tctl 90: exit $rc"; cat "$TMP/c1" "$CPUC"; }
"$BIN" --set-limit cpu-tctl-max=115 >/dev/null 2>&1; rc=$?
[ $rc = 0 ] && [ "$(dline tctl)" = "cpu_tctl_max = 115" ] && ok "=115 (the parse bound) is accepted" || bad "tctl 115: exit $rc"
"$BIN" --set-limit cpu-tctl-max=90 >/dev/null 2>&1
"$BIN" --set-limit cpu-tctl-max=116 >"$TMP/c2" 2>&1; rc=$?; "$BIN" --set-limit cpu-tctl-max=59 >"$TMP/c3" 2>&1; rc2=$?
[ $rc = 2 ] && [ $rc2 = 2 ] && grep -q "must be 10 .. 115 C, and not below 60 C" "$TMP/c2" && grep -q "lowest 60 C" "$TMP/c3" && [ "$(dline tctl)" = "cpu_tctl_max = 90" ] && ok "=116 and =59: refused (exit 2), the line as it was" || { bad "tctl 116 / 59: $rc $rc2"; cat "$TMP/c2" "$TMP/c3"; }
# H2 (runtime): --set-limit and --limits under fake-sysfs.so on a made-up ryzen_smu tree: the made-up SMU log stays EMPTY
SHIM=$SRCD/dist/test/fake-sysfs.so
if [ -f "$SHIM" ]; then
    DR=$TMP/droot; DL=$TMP/dsmu.log; rm -rf "$DR"; mkdir -p "$DR/sys/kernel/ryzen_smu_drv" "$DR/proc/sys/kernel/random" "$DR/run/lock" "$DR/var/run"
    echo 20 >"$DR/sys/kernel/ryzen_smu_drv/codename"; head -c 24 /dev/zero >"$DR/sys/kernel/ryzen_smu_drv/smu_args"; head -c 4 /dev/zero >"$DR/sys/kernel/ryzen_smu_drv/rsmu_cmd"
    head -c 64 /dev/zero >"$DR/sys/kernel/ryzen_smu_drv/pm_table"; echo "0123abcd-4567-89ab-cdef-0123456789ab" >"$DR/proc/sys/kernel/random/boot_id"
    printf 'processor\t: 0\nvendor_id\t: AuthenticAMD\nmodel name\t: AMD Ryzen 7 7800X3D 8-Core Processor\n\n' >"$DR/proc/cpuinfo"
    dsmu() { : >"$DL"; env SRS_TEST_SYSFS_ROOT="$DR" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$DR" FAKE_SYSFS_LOG="$DL" "$BIN" "$@"; }
    # a control: the shim does log an SMU touch (a CPU read through the service's own reader), so an empty log means something
    dsmu --paths >/dev/null 2>&1
    rm -f "$CPUC"
    dsmu --set-limit cpu-ppt-max=150 >"$TMP/h2a" 2>&1; rc1=$?; c1=$(wc -c <"$DL"); l1=$(cat "$DL")
    dsmu --set-limit cpu-tctl-max=90 >"$TMP/h2b" 2>&1; rc2=$?; l2=$(cat "$DL")
    dsmu --limits >"$TMP/h2c" 2>&1; rc3=$?; l3=$(cat "$DL")
    if [ $rc1 = 0 ] && [ $rc2 = 0 ] && [ $rc3 = 0 ] && ! printf '%s\n%s\n%s\n' "$l1" "$l2" "$l3" | grep -qE 'ryzen_smu|rsmu_cmd|smu_args|pm_table|mp1_smu|BLOCKED|FORBIDDEN'; then
        ok "H2 at run time: --set-limit cpu-ppt-max, --set-limit cpu-tctl-max and --limits under fake-sysfs.so on a made-up ryzen_smu tree: no SMU file was opened (log has no ryzen_smu line)"
    else bad "H2: an SMU file was touched by --set-limit / --limits (rc $rc1 $rc2 $rc3)"; printf '%s\n%s\n%s\n' "$l1" "$l2" "$l3" | head; fi
    # the control: the same shim DOES log an SMU access when something reads the driver (proves the log can fail). The read is of the REAL path
    # on purpose (the shim BLOCKS and logs it), so it runs without FAKE_SYSFS_ALERT_LOG: the gate's alert list must stay for unplanned opens only
    : >"$DL"; env -u FAKE_SYSFS_ALERT_LOG LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$DR" FAKE_SYSFS_LOG="$DL" SRS_TEST_SYSFS_ROOT="$DR" cat /sys/kernel/ryzen_smu_drv/codename >/dev/null 2>&1
    [ -s "$DL" ] && grep -q 'ryzen_smu' "$DL" && ok "... control: the shim's log does record an open of the made-up ryzen_smu files" || bad "H2 control: the shim logged nothing for an SMU open"
    # (D Task 11, the Task 5 obligation) a second control on a ROOT-PREFIXED path, as the service and --set-limit spell them: a planted write
    # to the made-up smu_args under the same shim IS logged, so "no ryzen_smu line" above cannot pass because such paths go unlogged
    : >"$DL"; env LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$DR" FAKE_SYSFS_LOG="$DL" SRS_TEST_SYSFS_ROOT="$DR" python3 -I -c 'import os, sys
fd = os.open(sys.argv[1], os.O_WRONLY); os.write(fd, bytes(24)); os.close(fd)' "$DR/sys/kernel/ryzen_smu_drv/smu_args" >/dev/null 2>&1
    grep -q 'ryzen_smu_drv/smu_args' "$DL" && ok "... control: a planted write to the root-prefixed smu_args IS in the shim's log" || bad "H2 control: a planted root-prefixed SMU write was not logged"
    rm -f "$CPUC"
else bad "H2: $SHIM is missing (make test-burnerd builds it)"; fi
# H2 (static, wider): no function that --set-limit / --limits runs reaches an SMU, PM-table or tool-lock call; and the writes are switched on only after them
h2grep() { sed -n '/^static _Thread_local struct { int valid; bd_cpu_lim l; } d_cur;/,/^static int load_cpu_conf/p;/^static int d_lim_which/,/^static int do_set_limit/p;/^static int do_limits/,/^}/p;/^int bd_cpu_conf_put/,/^}/p;/^static int cpu_conf_put_locked/,/^}/p' "$1" | grep -nE 'cs_smu|cs_read|cs_co_read|cs_write|cs_tool|cs_precheck|cpm_|cpw_pm|rsmu|smu_args|pm_table|d_cpu_lim_load.*cs_'; }
if [ -z "$(h2grep "$SRCD/srs_burnerd.c")" ] && [ -n "$(sed -n '/^static int d_lim_which/,/^static int do_set_limit/p' "$SRCD/srs_burnerd.c")" ]; then ok "H2 (static): D's helpers, do_limits and the cpu.conf writer contain no cs_smu / cs_read / cs_write / cs_tool / cpm_ / cpw_pm / rsmu / pm_table call"; else bad "H2 (static): an SMU-like call in the --set-limit / --limits path"; h2grep "$SRCD/srs_burnerd.c"; fi
cp "$SRCD/srs_burnerd.c" "$TMP/planted.c"; sed -i 's|^static int d_lim_which(const char \*name, size_t len)$|static int d_lim_which(const char *name, size_t len) /* PLANT cs_smu_send( */|' "$TMP/planted.c"
sed -i '/^static int d_lim_which/,/^}/s|    int i;|    int i; cs_smu_send(0, 0, 0, 0, 0, 0, 0, 0, 0);|' "$TMP/planted.c"
[ -n "$(h2grep "$TMP/planted.c")" ] && ok "H2 (static) self-test: the same grep finds a planted cs_smu_send call in d_lim_which" || bad "H2 (static) self-test: the grep did not find a planted SMU call"
W=$(grep -n 'cs_smu_writes_enable()' "$SRCD/srs_burnerd.c" | tail -1 | cut -d: -f1); SL=$(grep -n 'return do_set_limit' "$SRCD/srs_burnerd.c" | head -1 | cut -d: -f1)
[ -n "$W" ] && [ -n "$SL" ] && [ "$SL" -lt "$W" ] && ok "H2 (structure): main returns from do_set_limit before cs_smu_writes_enable() (line $SL < $W)" || bad "H2 structure: do_set_limit at '$SL', cs_smu_writes_enable at '$W'"
# -- limits-listing
printf 'cpu_ppt_max = 150\ncpu_tctl_max = 85\n' >| "$CPUC"
"$BIN" --limits >"$TMP/ll" 2>&1
grep -q "cpu-ppt-max *150 W *(file)" "$TMP/ll" && grep -q "cpu-tdc-max *500 A *(default)" "$TMP/ll" && grep -q "cpu-edc-max *500 A *(default)" "$TMP/ll" && grep -q "cpu-tctl-max *85 C *(file)" "$TMP/ll" \
    && grep -q "cpu-co-floor" "$TMP/ll" && grep -q "co-ceiling *0 (fixed)" "$TMP/ll" && grep -q "only lower than its value when a CPU session begins (SRS reads no fused maximum)" "$TMP/ll" \
    && ok "limits-listing: --limits lists the four keys with their sources, cpu-co-floor and \"co-ceiling 0 (fixed)\"; Tctl says it is only lowered from its start value (Task 11)" || { bad "limits-listing"; cat "$TMP/ll"; }
rm -f "$CPUC"; "$BIN" --limits >"$TMP/ll2" 2>&1
grep -q "cpu-tctl-max *no line *(default).*only lower than its value when a CPU session begins" "$TMP/ll2" && ok "... Tctl with no line: \"only lower than its value when a CPU session begins\"" || { bad "tctl no line"; cat "$TMP/ll2"; }
# a cpu_*_max below its floor in the file: the file is not trusted (every CPU write refused), --limits says why
printf 'cpu_agreement = %s\ncpu_ppt_max = 30\n' "$V" >| "$CPUC"
"$BIN" --limits >"$TMP/lf" 2>&1
grep -q "The CPU file cannot be used" "$TMP/lf" && grep -q "lowest 40 W" "$TMP/lf" && ok "a cpu_ppt_max below its floor in cpu.conf: the file is not trusted, the reason names the floor" || { bad "below floor"; cat "$TMP/lf"; }
"$BIN" --set-limit cpu-tdc-max=100 >/dev/null 2>&1; [ $? = 1 ] && grep -q "cpu_ppt_max = 30" "$CPUC" && ok "... and --set-limit leaves that file as it is (exit 1)" || bad "set-limit on a below-floor cpu.conf"
# -- setup-keeps-d-keys (IR-3)
printf 'cpu_agreement = %s\ncpu_ppt_max = 150\ncpu_tdc_max = 100\ncpu_edc_max = 150\ncpu_tctl_max = 85\n' "$V" >| "$CPUC"
grep -E '^cpu_(ppt|tdc|edc|tctl)_max = ' "$CPUC" >"$TMP/dk.keep"
"$BIN" --setup --user "$(id -un)" --accept-cpu-agreement=$V >/dev/null 2>&1
"$BIN" --set-limit cpu-co-floor=-35 --i-accept-the-risk >/dev/null 2>&1
grep -E '^cpu_(ppt|tdc|edc|tctl)_max = ' "$CPUC" >"$TMP/dk.1"
cmp -s "$TMP/dk.keep" "$TMP/dk.1" && grep -qx "cpu_co_floor = -35" "$CPUC" && ok "setup-keeps-d-keys: --setup --accept-cpu-agreement=$V and --set-limit cpu-co-floor=-35 keep the four D lines byte for byte" || { bad "setup-keeps-d-keys"; cat "$CPUC"; }
# -- remove-keeps-d-keys (IR-3, L13)
"$BIN" --remove >"$TMP/rk" 2>&1
grep -E '^cpu_(ppt|tdc|edc|tctl)_max = ' "$CPUC" >"$TMP/dk.2"
cmp -s "$TMP/dk.keep" "$TMP/dk.2" && grep -qx "cpu_co_floor = -35" "$CPUC" && ! grep -q cpu_agreement "$CPUC" && grep -q "other limit lines) is kept" "$TMP/rk" \
    && ok "remove-keeps-d-keys: --remove takes out cpu_agreement, keeps cpu_co_floor and the four D lines, and says so" || { bad "remove-keeps-d-keys"; cat "$TMP/rk" "$CPUC"; }
# -- gpu-limits-dialog-unchanged: the GPU limits code and window never name D's four keys (the dialog's three rows are bp_limit_names, BP_LIM_N == 3: the unit)
! grep -qE 'cpu[-_](ppt|tdc|edc|tctl)[-_]max' "$SRCD/burner_plan.c" "$SRCD/gpu_tune.c" "$SRCD/gpu_tune_gui.c" 2>/dev/null && [ "$(sed -n 's/.*enum { BP_LIM_FLOOR, BP_LIM_CEILING, BP_LIM_LACT, BP_LIM_N };.*/3/p' "$SRCD/burner_plan.h")" = 3 ] \
    && ok "gpu-limits-dialog-unchanged: burner_plan.c, gpu_tune.c and gpu_tune_gui.c never name cpu-*-max; the GPU limits are still the three (BP_LIM_N)" || bad "D's limit names reached the GPU limits code"
# -- older, newer and different agreement texts; signs and leading zeros
printf 'cpu_agreement = %s\n' "$((V + 1))" >| "$CPUC"; chmod 644 "$CPUC"
"$BIN" --limits >"$TMP/vn" 2>&1
grep -q "a different text version ($((V + 1)), from a later SRS)" "$TMP/vn" && ! grep -q "older text" "$TMP/vn" && ok "a NEWER version in cpu.conf: 'a different text version', never 'an older text'" || { bad "newer version text"; cat "$TMP/vn"; }
rm -f "$CPUC"
for sv in +150 0150 " 150" 1e2 0x96; do "$BIN" --set-limit "cpu-ppt-max=$sv" >/dev/null 2>&1; [ $? = 2 ] || bad "cpu-ppt-max='$sv' was not refused with exit 2"; done
[ ! -e "$CPUC" ] && ok "--set-limit refuses a leading +, a leading 0, a blank, an exponent and hex (exit 2), nothing written" || bad "a malformed value wrote cpu.conf"
printf 'cpu_ppt_max = +150\n' >| "$CPUC"; "$BIN" --limits >"$TMP/sg" 2>&1; grep -q "The CPU file cannot be used" "$TMP/sg" && ok "a cpu.conf line with +150 or a leading 0 is not trusted" || bad "+150 in cpu.conf"
rm -f "$CPUC"
# -- the service (I-1, I-4): the gates read cpu.conf once; a v1 file never unlocks; a bad limit line locks every CPU request
ask_cpu() { ask '{"method":"cpu_co_session_begin"}' >"$TMP/cb.json"; }
rm -rf "$CPUC" "$LIMF"; allow "$ME"
printf 'cpu_agreement = 1\n' >| "$CPUC"; chmod 644 "$CPUC"
start && {
    ask '{"method":"status"}' >"$TMP/cs.json"; ask_cpu
    jsok "$TMP/cs.json" 'd["ok"] is True and d["result"]["cpu"]["agreement"] == 1' "agreement-v1-not-enough: status shows cpu agreement 1 for a cpu.conf with version 1"
    jsok "$TMP/cb.json" 'd["ok"] is False and d["code"] == "no-cpu-agreement" and "version 1; this build needs '"$V"'" in d["error"]' "... and a CPU session begin is refused no-cpu-agreement (version 1; this build needs $V)"
    printf 'cpu_agreement = %s\ncpu_ppt_max = 30\n' "$V" >| "$CPUC"
    ask '{"method":"status"}' >"$TMP/cs2.json"; ask_cpu
    jsok "$TMP/cb.json" 'd["ok"] is False and d["code"] == "cpu-conf-bad" and "lowest 40" in d["error"]' "I-1: a limit line below its floor in an otherwise accepted cpu.conf: conf not ok, begin refused cpu-conf-bad, no write allowed"
    printf 'cpu_agreement = %s\ncpu_tdc_max = 0150\n' "$V" >| "$CPUC"; ask_cpu
    jsok "$TMP/cb.json" 'd["ok"] is False and d["code"] == "cpu-conf-bad"' "I-1: a malformed limit line (leading 0): cpu-conf-bad as well, never the loose defaults"
    printf 'cpu_agreement = %s\ncpu_ppt_max = 150\n' "$V" >| "$CPUC"; ask_cpu
    jsok "$TMP/cb.json" 'not (d["ok"] is False and d["code"] in ("cpu-conf-bad", "no-cpu-agreement"))' "... and a good limit line with the accepted version passes the gates (the begin goes on to the hardware: here it has no CPU, so it fails there)"
    stop
}
rm -f "$CPUC"
rm -rf "$CPUC" "$LIMF"; allow "$ME"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
