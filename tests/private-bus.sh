# tests/private-bus.sh - sourced first by every test that starts srs-gui (2.6.0). It runs the test again on a PRIVATE
# D-Bus session bus, so no SRS a test starts can reach the real desktop: no tray icons or menus in the desktop's tray,
# no notifications, no portals. Everything the test starts (Xvfb, xvfb-run, srs-gui, helpers) inherits that bus.
# Without dbus-run-session the test still runs, with the bus address pointed at a path that does not exist.
# Never just unset DBUS_SESSION_BUS_ADDRESS (here or in a test's env -u): GLib then falls back to
# $XDG_RUNTIME_DIR/bus, which is the REAL desktop bus.
#   . "$(dirname "$0")/private-bus.sh"
# 2.6.0: the same for the GPU service socket the GPU Tuning tab reads (3.0: SRS's own srs-burnerd): a test that does not
# name its own service gets a path that does not exist. (SRS also refuses the real socket whenever SRS_TEST_PRIVATE_BUS
# is set.)
# 3.0: the private bus gets a PRIVATE runtime folder too (mode 700, removed afterwards). The bus daemon starts the
# services it activates (gvfs, portals, at-spi) with ITS environment, which is fixed before the test sets its own
# folders: with the real /run/user/UID a service activated there could mount or unmount FUSE file systems in the real
# runtime folder (gvfs, the document portal), or open the real home folder or desktop (a portal back end or a secret
# service started there would get the real HOME and Wayland display). So the bus starts with a scratch
# XDG_RUNTIME_DIR and HOME, no DISPLAY / WAYLAND_DISPLAY, and with a configuration that activates no service at all
# (a test run showed the document portal mounting itself in the scratch runtime folder); the test gets its own HOME and
# display back. The test keeps the scratch runtime folder (it is not handed back), the folder is removed only when
# nothing is mounted inside it any more (never rm -rf through a live FUSE mount), and a test refuses to run on the
# private bus with the real runtime folder (the VM / sandbox notice branch, first written for 2.7.1, which was not
# released: the same story - a document portal on a private bus took the REAL /run/user/UID/doc away when the test
# ended). Never start "flatpak run" from such a test.
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
# 3.0 phase 11 triple check: a window's start-up GPU back-end probe must never load the system's libcuda (ZLUDA's on an
# AMD PC), HIP, NVRTC or cuBLAS: paths that do not exist, unless the test names its own stand-ins (SRS also loads only
# the named ones when SRS_TESTING=1); and the system bus is a path that does not exist (no real systemd, no polkit)
export SRS_CUDA_LIB=${SRS_CUDA_LIB:-/nonexistent/srs-test-no-libcuda.so} SRS_HIP_LIB=${SRS_HIP_LIB:-/nonexistent/srs-test-no-libamdhip64.so}
export SRS_CUDA_RTC=${SRS_CUDA_RTC:-/nonexistent/srs-test-no-libnvrtc.so} SRS_HIP_RTC=${SRS_HIP_RTC:-/nonexistent/srs-test-no-libhiprtc.so}
export SRS_CUDA_BLAS=${SRS_CUDA_BLAS:-/nonexistent/srs-test-no-libcublas.so} SRS_HIP_BLAS=${SRS_HIP_BLAS:-/nonexistent/srs-test-no-libhipblas.so}
export DBUS_SYSTEM_BUS_ADDRESS=unix:path=/nonexistent/srs-test-no-system-bus
if [ -z "${SRS_TEST_PRIVATE_BUS:-}" ]; then
    export SRS_TEST_PRIVATE_BUS=1
    export GTK_USE_PORTAL=0 GIO_USE_VFS=local GVFS_DISABLE_FUSE=1 NO_AT_BRIDGE=1 GTK_A11Y=none
    if command -v dbus-run-session >/dev/null; then
        srs_bus_rt=$(mktemp -d "${TMPDIR:-/tmp}/srs-bus-rt.XXXXXX") || exit 2
        chmod 700 "$srs_bus_rt"
        [ "$srs_bus_rt" = "/run/user/$(id -u)" ] && { echo "ABORT: the private runtime folder would be the real one"; exit 2; }
        # the bus daemon (and every service it activates) gets a scratch home and no display; the test itself gets its
        # own values back (a variable that was not set stays unset)
        mkdir -p "$srs_bus_rt/home/.config" "$srs_bus_rt/home/.local/share" "$srs_bus_rt/home/.cache"
        srs_unset=() srs_set=()
        for srs_v in HOME XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME DISPLAY WAYLAND_DISPLAY; do
            if [ -n "${!srs_v+x}" ]; then srs_set+=("$srs_v=${!srs_v}"); else srs_unset+=(-u "$srs_v"); fi
        done
        # a bus that ACTIVATES NOTHING: no service folders in its configuration, so no portal, document portal, gvfs,
        # secret service or accessibility bus is ever started by a test (a call to one fails at once)
        cat >"$srs_bus_rt/bus.conf" <<SRSBUSEOF
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:dir=$srs_bus_rt</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
SRSBUSEOF
        env -u DBUS_SESSION_BUS_ADDRESS -u DISPLAY -u WAYLAND_DISPLAY XDG_RUNTIME_DIR="$srs_bus_rt" HOME="$srs_bus_rt/home" \
            XDG_CONFIG_HOME="$srs_bus_rt/home/.config" XDG_DATA_HOME="$srs_bus_rt/home/.local/share" XDG_CACHE_HOME="$srs_bus_rt/home/.cache" \
            dbus-run-session --config-file="$srs_bus_rt/bus.conf" -- env "${srs_unset[@]}" "${srs_set[@]}" bash "$0" "$@"
        srs_bus_rc=$?
        if grep -qF " $srs_bus_rt/" /proc/self/mountinfo 2>/dev/null; then
            echo "private-bus.sh: something is still mounted under $srs_bus_rt - left in place" >&2
        else rm -rf "$srs_bus_rt"; fi
        exit $srs_bus_rc
    fi
    # no dbus-run-session: no bus at all, and a scratch runtime folder all the same
    srs_bus_rt=$(mktemp -d "${TMPDIR:-/tmp}/srs-bus-rt.XXXXXX") || exit 2
    chmod 700 "$srs_bus_rt"
    export XDG_RUNTIME_DIR=$srs_bus_rt
    srs_bus_cleanup() {
        if grep -qF " $srs_bus_rt/" /proc/self/mountinfo 2>/dev/null; then
            echo "private-bus.sh: something is still mounted under $srs_bus_rt - left in place" >&2
        else rm -rf "$srs_bus_rt"; fi
    }
    trap srs_bus_cleanup EXIT
    export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/srs-test-no-session-bus
fi
# on the private bus: the real runtime folder must not be in use (also when a caller set SRS_TEST_PRIVATE_BUS itself)
if [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ] || [ -z "${XDG_RUNTIME_DIR:-}" ]; then
    echo "private-bus.sh: XDG_RUNTIME_DIR is '${XDG_RUNTIME_DIR:-}' - refusing to run a test on a private bus with the real (or no) runtime folder" >&2
    exit 2
fi
# 3.0 phase 12 triple check: srs_glib_check FILE WHAT - a window's standard error must hold no GLib / GTK "CRITICAL" or
# "WARNING" line (a use-after-free at every close of the SRS Burner tab showed only there, and the tests had not looked).
# One line is known and allowed: libayatana-appindicator's own notice that it is deprecated (printed by the library when
# SRS loads it for the tray, not by SRS). 3.1.1: also allowed - "Error loading .desktop file at ..." for a broken menu file
# of ANOTHER package on the test machine (printed by libcloudproviders, which GTK 3 loads, while it lists the installed apps;
# it says nothing about SRS). A menu file whose path contains "srs" is never excused. Prints ok / FAIL; returns 1 on a hit.
srs_glib_check() {
    local f=$1 what=$2 hits
    [ -f "$f" ] || { printf '  FAIL  %s: no standard error file %s\n' "$what" "$f"; return 1; }
    hits=$(grep -E '(CRITICAL|WARNING) \*\*' "$f" | grep -vE 'libayatana-appindicator-WARNING \*\*: [0-9:.]+: libayatana-appindicator is deprecated\. Please use libayatana-appindicator-glib in newly written code\.$' \
        | grep -vE '^\*\* \([^)]*\): WARNING \*\*: [0-9:.]+: Error loading \.desktop file at /[^ ]+\.desktop: ' ; \
        grep -E '(CRITICAL|WARNING) \*\*' "$f" | grep -E 'Error loading \.desktop file at /[^ ]*srs[^ ]*\.desktop: ')
    if [ -n "$hits" ]; then printf '  FAIL  %s: GLib / GTK CRITICAL or WARNING in the window'"'"'s standard error:\n' "$what"; printf '%s\n' "$hits" | head -6 | sed 's/^/        /'; return 1; fi
    printf '  ok    %s: no GLib / GTK CRITICAL or WARNING in the window'"'"'s standard error\n' "$what"
}
