# tests/private-bus.sh - sourced first by every test that starts srs-gui (2.6.0). It runs the test again on a PRIVATE
# D-Bus session bus, so no SRS a test starts can reach the real desktop: no tray icons or menus in the desktop's tray,
# no notifications, no portals. Everything the test starts (Xvfb, xvfb-run, srs-gui, helpers) inherits that bus.
# Without dbus-run-session the test still runs, with the bus address pointed at a path that does not exist.
# Never just unset DBUS_SESSION_BUS_ADDRESS (here or in a test's env -u): GLib then falls back to
# $XDG_RUNTIME_DIR/bus, which is the REAL desktop bus.
#   . "$(dirname "$0")/private-bus.sh"
# 2.6.0: the same for Tux Burner's service socket (the GPU Tuning tab reads it): a test that does not name its own fake
# service gets a path that does not exist. (SRS also refuses the real socket whenever SRS_TEST_PRIVATE_BUS is set.)
export SRS_TUX_BURNER_SOCKET=${SRS_TUX_BURNER_SOCKET:-/nonexistent/srs-test-no-tux-burner.sock}
# 2.7.1: a private XDG_RUNTIME_DIR too. On the private bus GTK / GLib can start a second desktop portal, document
# portal or gvfs; with the real runtime dir those mount over /run/user/UID/doc and gvfs and take the REAL mounts away
# when the test ends (Flatpak apps then fail to start until xdg-document-portal is restarted - it happened). So the
# runtime dir, config, cache and data folders are throw-away ones, the portals and gvfs are switched off
# (GTK_USE_PORTAL=0, GIO_USE_VFS=local), and a test refuses to run on the private bus with the real runtime dir.
# A test may still set its own HOME / XDG_CONFIG_HOME ... afterwards. Never start "flatpak run" from such a test.
if [ -z "${SRS_TEST_PRIVATE_BUS:-}" ]; then
    export SRS_TEST_PRIVATE_BUS=1
    SRS_TEST_PRIVATE_DIR=$(mktemp -d "${TMPDIR:-/tmp}/srs-test-private.XXXXXX") || exit 2
    export SRS_TEST_PRIVATE_DIR
    mkdir -m 700 "$SRS_TEST_PRIVATE_DIR/runtime" "$SRS_TEST_PRIVATE_DIR/config" "$SRS_TEST_PRIVATE_DIR/cache" "$SRS_TEST_PRIVATE_DIR/data" || exit 2
    export XDG_RUNTIME_DIR=$SRS_TEST_PRIVATE_DIR/runtime XDG_CONFIG_HOME=$SRS_TEST_PRIVATE_DIR/config
    export XDG_CACHE_HOME=$SRS_TEST_PRIVATE_DIR/cache XDG_DATA_HOME=$SRS_TEST_PRIVATE_DIR/data
    export GTK_USE_PORTAL=0 GIO_USE_VFS=local
    srs_private_cleanup() {   # only when nothing is mounted inside any more: never rm -rf through a live FUSE mount
        if grep -qF " $SRS_TEST_PRIVATE_DIR/" /proc/self/mountinfo 2>/dev/null; then
            echo "private-bus.sh: something is still mounted under $SRS_TEST_PRIVATE_DIR - left in place" >&2
        else rm -rf "$SRS_TEST_PRIVATE_DIR"; fi
    }
    if command -v dbus-run-session >/dev/null; then
        # not exec: this shell stays to remove the private folder when the test has ended
        trap srs_private_cleanup EXIT
        env -u DBUS_SESSION_BUS_ADDRESS dbus-run-session -- bash "$0" "$@"
        exit $?
    fi
    trap srs_private_cleanup EXIT
    export DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/srs-test-no-session-bus
fi
# on the private bus: the real runtime dir must not be in use (also when a caller set SRS_TEST_PRIVATE_BUS itself)
if [ "${XDG_RUNTIME_DIR:-}" = "/run/user/$(id -u)" ] || [ -z "${XDG_RUNTIME_DIR:-}" ]; then
    echo "private-bus.sh: XDG_RUNTIME_DIR is '${XDG_RUNTIME_DIR:-}' - refusing to run a test on a private bus with the real (or no) runtime dir" >&2
    exit 2
fi
