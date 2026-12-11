#!/usr/bin/env bash
# tests/report-clinfo-test.sh - the report's OpenCL and DirectX pages on a PC with an RDNA4 card (4.0, release check F3):
# plain clinfo creates OpenCL contexts on every platform, ROCm's too, and ROCm compute has hung RDNA4 cards, so there the
# report runs only the cross-vendor clinfo's names-only list (clinfo -l) and says why; with no RDNA4 card nothing changes.
#
#   tests/report-clinfo-test.sh SYSREPORT-SEARCH      (make test-reports passes the path)
#
# SAFETY: the real clinfo is never run. sysreport-search runs with SRS_TESTING=1, a made-up /sys (SRS_TEST_SYSFS_ROOT: one AMD
# display controller, GC 12 = RDNA4 or GC 11 = RDNA3) and SRS_TEST_CLINFO = a stand-in script that records its arguments and
# prints made-up output; in the test mode sec_gpu.c runs nothing else as clinfo. As a second line a "clinfo" first in PATH
# fails the test if anything ever looked clinfo up by name. The DirectX page's vulkaninfo / glxinfo / eglinfo are not started on a
# made-up root (plat_run_capture), and stand-ins wait first in PATH all the same, so no GPU runtime starts. No GPU, no service, no root.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

mksys() {   # mksys DIR GC_MAJOR
    local d="$1/sys/bus/pci/devices/0000:03:00.0"
    mkdir -p "$d/ip_discovery/die/0/GC/0"; echo 0x1002 >"$d/vendor"; echo 0x030000 >"$d/class"; echo "$2" >"$d/ip_discovery/die/0/GC/0/major"
}
mksys "$TMP/sys-rdna4" 12; mksys "$TMP/sys-rdna3" 11

# the stand-in clinfo (the cross-vendor one: its help says "only list the platforms and devices by name"); STANDIN_LOG gets one line per run: its arguments
mkdir -p "$TMP/sb" "$TMP/path"
cat >"$TMP/sb/clinfo" <<'SH'
#!/bin/sh
# made-up clinfo for tests/report-clinfo-test.sh (the cross-vendor clinfo's help: --list, -l  only list the platforms and devices by name)
echo "args:$*" >>"$STANDIN_LOG"
if [ "${1:-}" = -l ]; then
    printf 'Platform #0: AMD Accelerated Parallel Processing\n `-- Device #0: gfx1201\nPlatform #1: rusticl\n `-- Device #0: AMD Radeon RX 9070 XT (radeonsi, gfx1201, LLVM 21.1.6, DRM 3.64, 7.4.0)\n'
else
    # (the "Key:  value" layout, which both pages read; the DirectX page's version needs the colon)
    printf 'Number of platforms:\t\t\t\t 1\n  Platform Version:\t\t\t\t OpenCL 3.0 TEST\n  Platform Name:\t\t\t\t Made-up Full Platform\n  Platform Vendor:\t\t\t\t Test\n\n\n  Platform Name:\t\t\t\t Made-up Full Platform\nNumber of devices:\t\t\t\t 1\n  Device Type:\t\t\t\t\t CL_DEVICE_TYPE_GPU\n  Name:\t\t\t\t\t\t made-up device\n'
fi
SH
# the same, but a clinfo without --list (as ROCm's own /opt/rocm/bin/clinfo): never run on an RDNA4 PC
sed 's/only list the platforms and devices by name/(no list option)/' "$TMP/sb/clinfo" >"$TMP/sb/clinfo-rocm"
grep -q "only list the platforms" "$TMP/sb/clinfo-rocm" && { echo "the second stand-in still has the help sentence"; exit 1; }
# a clinfo that only has a look-alike option (--list-devices) but not the real help sentence: not the cross-vendor one either
sed 's/only list the platforms and devices by name/(options: --list-devices)/' "$TMP/sb/clinfo" >"$TMP/sb/clinfo-lookalike"
for t in clinfo vulkaninfo glxinfo eglinfo; do printf '#!/bin/sh\necho "%s looked up by name" >>"%s"\n' "$t" "$TMP/path-$t.log" >"$TMP/path/$t"; done
chmod +x "$TMP/sb/clinfo" "$TMP/sb/clinfo-rocm" "$TMP/sb/clinfo-lookalike" "$TMP/path/"*
export STANDIN_LOG=$TMP/standin.log

# page ITEM SYS [CLINFO]   sets OUT (the saved page) and ARGS (what the stand-in was run with, one line per run)
page() {
    rm -f "$STANDIN_LOG"
    OUT=$(env -u SRS_TEST_CLINFO PATH="$TMP/path:$PATH" SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$2" ${3:+SRS_TEST_CLINFO="$3"} \
          SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock VK_DRIVER_FILES=/nonexistent VK_ICD_FILENAMES=/nonexistent \
          timeout 60 "$BIN" "-save=[$1]=STDOUT" --no-redact 2>/dev/null)
    ARGS=$(cat "$STANDIN_LOG" 2>/dev/null)
}

echo "== an RDNA4 card (GC 12): clinfo -l only, and the page says why"
page opencl "$TMP/sys-rdna4" "$TMP/sb/clinfo"
if [ "$ARGS" = "args:-l" ]; then ok "the OpenCL page ran the stand-in once, with -l only (names only, no full clinfo)"; else bad "OpenCL page, RDNA4: the stand-in ran with [$ARGS]"; fi
if grep -q "AMD Accelerated Parallel Processing" <<<"$OUT" && grep -q "gfx1201" <<<"$OUT" && grep -q "rusticl" <<<"$OUT" && grep -q "Platforms.*2" <<<"$OUT"; then
    ok "  ... the platform and device names are listed (2 platforms)"; else bad "  ... names missing: $OUT"; fi
if grep -q "ROCm on RDNA4: the full clinfo output is not read here, because clinfo creates OpenCL contexts and ROCm compute has hung RDNA4 cards; run clinfo yourself to see it" <<<"$OUT" \
   && grep -q "names only (clinfo -l)" <<<"$OUT"; then ok "  ... and the page says in one line why, and that it shows names only"; else bad "  ... the note is missing: $OUT"; fi
page directx "$TMP/sys-rdna4" "$TMP/sb/clinfo"
if [ -z "$ARGS" ] && grep -q "version not read here (ROCm on RDNA4: see the OpenCL page)" <<<"$OUT"; then ok "the DirectX page runs no clinfo there and says so"; else bad "DirectX page, RDNA4: [$ARGS] $OUT"; fi

echo "== an RDNA4 card, and the clinfo there has no names-only list (as ROCm's own clinfo)"
page opencl "$TMP/sys-rdna4" "$TMP/sb/clinfo-rocm"
if [ -z "$ARGS" ] && grep -q "not run: /usr/bin/clinfo is not the cross-vendor clinfo (it has no names-only -l)" <<<"$OUT" \
   && ! grep -q "is not installed" <<<"$OUT" && grep -q "ROCm on RDNA4: the full clinfo output is not read here" <<<"$OUT"; then ok "clinfo is not run at all, and the page says it is not the cross-vendor one, and why"; else bad "RDNA4, no -l: [$ARGS] $OUT"; fi
page opencl "$TMP/sys-rdna4" "$TMP/sb/clinfo-lookalike"
if [ -z "$ARGS" ] && grep -q "is not the cross-vendor clinfo" <<<"$OUT"; then ok "a look-alike option (--list-devices) is not taken for the names-only list"; else bad "look-alike: [$ARGS] $OUT"; fi
page opencl "$TMP/sys-rdna4" "$TMP/sb/none-such"
if [ -z "$ARGS" ] && grep -q "not run: /usr/bin/clinfo, the cross-vendor clinfo whose -l lists names only, is not installed" <<<"$OUT"; then ok "no clinfo file at all: the page says it is not installed"; else bad "RDNA4, missing: [$ARGS] $OUT"; fi
printf '#!/bin/sh\nexit 127\n# only list the platforms and devices by name\n' >"$TMP/sb/clinfo-broken"; chmod +x "$TMP/sb/clinfo-broken"
page opencl "$TMP/sys-rdna4" "$TMP/sb/clinfo-broken"
if grep -q "clinfo -l could not be run" <<<"$OUT" && grep -q "ROCm on RDNA4: the full clinfo output is not read here" <<<"$OUT" && ! grep -q "not installed" <<<"$OUT"; then ok "the names-only run itself failing: \"could not be run\", with the RDNA4 note"; else bad "RDNA4, run fails: $OUT"; fi

echo "== no RDNA4 card (GC 11): plain clinfo, as before"
page opencl "$TMP/sys-rdna3" "$TMP/sb/clinfo"
if [ "$ARGS" = "args:" ] && grep -q "Made-up Full Platform" <<<"$OUT" && grep -q "made-up device" <<<"$OUT" && ! grep -q "ROCm on RDNA4" <<<"$OUT"; then
    ok "the OpenCL page ran plain clinfo (no -l) and shows its full output, no RDNA4 note"; else bad "OpenCL page, RDNA3: [$ARGS] $OUT"; fi
page directx "$TMP/sys-rdna3" "$TMP/sb/clinfo"
if [ "$ARGS" = "args:" ] && grep -q "OpenCL 3.0 TEST" <<<"$OUT"; then ok "the DirectX page shows the OpenCL platform version, as before"; else bad "DirectX page, RDNA3: [$ARGS] $OUT"; fi

echo "== the test mode without a stand-in runs no clinfo"
page opencl "$TMP/sys-rdna3"
if [ -z "$ARGS" ] && grep -q "not installed" <<<"$OUT"; then ok "SRS_TESTING=1 and no SRS_TEST_CLINFO: \"not installed\", nothing run"; else bad "no stand-in: [$ARGS] $OUT"; fi

if [ -s "$TMP/path-clinfo.log" ]; then bad "clinfo was looked up by name in PATH (the real one would have run)"; else ok "nothing looked clinfo up by name (vulkaninfo, glxinfo and eglinfo start nothing on a made-up root; stand-ins wait first in PATH all the same)"; fi
exit $fail
