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
# display back.
export SRS_BURNERD_SOCKET=${SRS_BURNERD_SOCKET:-/nonexistent/srs-test-no-srs-burnerd.sock}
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
        rm -rf "$srs_bus_rt"
        exit $srs_bus_rc
    fi
    export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/srs-test-no-session-bus
fi
