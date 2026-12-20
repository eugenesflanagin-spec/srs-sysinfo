#!/bin/bash
# The checks of .github/workflows/ci.yml (4.2.1): every push and pull request builds SRS and runs the tests that need no
# real hardware and no graphics card. The workflow only calls this script, so the same run works on your own PC (in a
# fresh container, see packaging/README.md "Checks on every push (CI)"):
#
#   packaging/ci.sh deps        install the build and test tools (Ubuntu 24.04 / Debian; uses sudo when not root)
#   packaging/ci.sh build       make -B native CFLAGS="-O2 -Werror": no compiler warning is allowed
#   packaging/ci.sh gates       the headless tests (list below), then the metainfo check; all run, then it fails if any did
#                               (a gate that printed "  skip  ..." is named as SKIPPED, not counted as passed)
#   packaging/ci.sh asan        the AddressSanitizer + UBSan build and its tests (make test-asan)
#   packaging/ci.sh all         deps, build, gates
#
# The tests run on made-up hardware (fake-sysfs.so, made-up /sys folders, stand-in programs), with SRS_TESTING=1, on a
# private D-Bus bus and Xvfb. The only Vulkan driver is lavapipe (Mesa's CPU driver, package mesa-vulkan-drivers): a CI
# runner has no graphics card, and the tests that start a Vulkan program want a driver that is there. Left out on
# purpose: tests that need a real CPU, GPU, a desktop or a window manager (perf-view's xdotool step), and the long load tests.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
# files the tests make must not be group-writable: SRS's GPU service (its test build) refuses a settings file that another
# user could change, and some tests write one while they run. A GitHub runner uses 022; a login shell with user-private
# groups (Debian / Ubuntu "su") uses 002, and test-search then fails
umask 022

# the headless gates, in this order (each is a make target; see the Makefile for what each one runs)
GATES=(check-licence check-items check-guide test-power test-packaging test-reports cpu-cli test-cpu-see test-search
       test-bootcheck test-bootend test-busy test-bench-cmp)   # 4.3: Boot Check, the last start-up, busy PC, vs last / best
GATES+=(test-x3d)   # 4.3 F: the X3D V-Cache panel, where interrupts land, AOD detection
GATES+=(test-bench-colour)   # 4.3: a benchmark result keeps its colours in the window
METAINFO=packaging/appimage/io.github.eugenesflanagin_spec.srs_sysinfo.metainfo.xml

as_root() { if [ "$(id -u)" = 0 ]; then "$@"; else sudo "$@"; fi; }

deps() {
    export DEBIAN_FRONTEND=noninteractive
    as_root apt-get update -qq
    # build: gcc, make, pkg-config, GTK 3, SQLite (packaging/debian/control Build-Depends);
    # tests: python3, Xvfb + xauth, dbus-run-session, lavapipe and the Vulkan loader, appstreamcli, desktop-file-validate, file;
    # the SVG loader and icon themes GTK draws its own symbolic icons with (without them every window warns)
    as_root apt-get install -y -q --no-install-recommends \
        build-essential pkgconf libgtk-3-dev libsqlite3-dev \
        python3 xvfb xauth dbus dbus-x11 at-spi2-core \
        mesa-vulkan-drivers libvulkan1 \
        librsvg2-common adwaita-icon-theme hicolor-icon-theme \
        appstream desktop-file-utils file git ca-certificates procps
}

build() {
    make -B native CFLAGS="-O2 -Werror"
}

# every gate runs even when an earlier one fails, so one run lists every problem; the job fails at the end if any did.
# 4.3 final review (M6): a test that cannot run prints a line "  skip  <why>" and ends well (bench-colour-gui-test.sh without
# xvfb-run skips everything). Such a gate is not called passed: it is counted and named as SKIPPED in the summary, and a
# skip in test-bench-colour - a whole gate that did not run - fails the run. Each gate's output still goes to the terminal
# as it comes (tee); the copy is read only for the skip lines.
gates() {
    local t n why log total failed=() skipped=() notrun=""
    unset VK_LOADER_DRIVERS_DISABLE VK_ICD_FILENAMES VK_DRIVER_FILES
    log=$(mktemp)
    for t in "${GATES[@]}"; do
        echo "::group::make $t"
        if ! make "$t" 2>&1 | tee "$log"; then failed+=("make $t")
        elif n=$(grep -c '^  skip  ' "$log") && [ "$n" -gt 0 ]; then
            why=$(grep -m1 '^  skip  ' "$log" | sed 's/^  skip  //' | cut -c1-100)
            skipped+=("make $t ($n skipped: $why)")
            [ "$t" != test-bench-colour ] || notrun="make $t"
        fi
        echo "::endgroup::"
    done
    rm -f "$log"
    echo "::group::appstreamcli validate --no-net"
    if ! appstreamcli validate --no-net "$METAINFO"; then failed+=("appstreamcli validate"); fi
    echo "::endgroup::"
    total=$(( ${#GATES[@]} + 1 ))
    if [ ${#skipped[@]} -gt 0 ]; then
        for t in "${skipped[@]}"; do echo "::warning::SKIPPED: $t"; done
    fi
    if [ ${#failed[@]} -gt 0 ]; then
        for t in "${failed[@]}"; do echo "::error::FAILED: $t"; done
        echo "${#failed[@]} of $total gates FAILED: ${failed[*]}" >&2
        return 1
    fi
    if [ ${#skipped[@]} -gt 0 ]; then
        why=$(printf '%s; ' "${skipped[@]}")
        echo "$(( total - ${#skipped[@]} )) gates passed, ${#skipped[@]} skipped: ${why%; }"
        if [ -n "$notrun" ]; then
            echo "::error::NOT RUN: $notrun (install xvfb-run: packaging/ci.sh deps)"
            echo "$notrun did not run: the gates are not passed" >&2
            return 1
        fi
        return 0
    fi
    echo "all $total gates passed"
}

asan() {
    unset VK_LOADER_DRIVERS_DISABLE VK_ICD_FILENAMES VK_DRIVER_FILES
    make test-asan
}

case ${1:-} in
    deps) deps ;;
    build) build ;;
    gates) gates ;;
    asan) asan ;;
    all) deps; build; gates ;;
    *) echo "usage: $0 deps|build|gates|asan|all" >&2; exit 2 ;;
esac
