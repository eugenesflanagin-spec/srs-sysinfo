# tests/nvidia-test-lib.sh - sourced by srs-burnerd's NVIDIA tests (SRS 3.0; NVIDIA support is UNTESTED on real cards):
# tests/burnerd-nvidia-test.sh and tests/burnerd-nvidia-scenarios-test.sh. The scratch folder, the made-up /sys with an
# AMD and an NVIDIA card, the scripted stand-in NVML / NVAPI (tests/nvml_stub.c) and the helpers both use.
#
#   BIN=... SHIM=... CLI=... REL=...; HERE=<the tests folder>; TMPTAG=srsnv; . "$HERE/nvidia-test-lib.sh"
#
# SAFETY: runs as the normal user; the service is its TEST build on a made-up /sys, /proc and /run in a scratch folder,
# with the write shim preloaded (a write-open of a REAL /sys, /proc/sys or /dev path is refused and logged as BLOCKED: the
# tests fail on it). NVML is ONLY the stand-in built here, named by an absolute path; no real libnvidia-ml, libnvidia-api
# or libcuda is ever loaded (nv_maps_check looks at the service's memory map for the REAL files, symbolic links
# resolved), no /dev/nvidia* is opened, nothing is installed. Helper processes are ended by their own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/${TMPTAG:-srsnv}.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d "/tmp/${TMPTAG:-srsnv}.XXXXXX") || exit 2; }
chmod 700 "$TMP"
DPID= HPID=
cleanup() { [ -n "$HPID" ] && kill -9 "$HPID" 2>/dev/null; [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
# js FILE EXPR: a Python expression over d (the answer); the expressions are this test's own text (eval of trusted test code,
# never of the service's answer)
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

CC=${CC:-/usr/bin/gcc}
STUB=$TMP/libnvml_stub.so
"$CC" -std=c11 -Wall -Wextra -Wno-format-truncation -Werror -shared -fPIC -O1 -o "$STUB" "$HERE/nvml_stub.c" -pthread || { echo "FAIL: build the NVML stand-in"; exit 1; }
chmod 755 "$STUB"   # (the service trusts only a library file and folder its owner alone may change)

R=$TMP/root
DRM=$R/sys/class/drm
LOG=$TMP/writes.log
NV=$TMP/nvml.state
NV2=$TMP/nvml2.state
NVLOG=$TMP/nvml.log
mkcard() {   # mkcard N VENDOR DEVICE DRIVER PCI [SUBVENDOR SUBDEVICE]
    local d=$DRM/card$1/device
    mkdir -p "$d/power"
    printf '%s\n' "$2" >"$d/vendor"; printf '%s\n' "$3" >"$d/device"; printf '%s\n' "${6:-0x1eae}" >"$d/subsystem_vendor"; printf '%s\n' "${7:-0x8811}" >"$d/subsystem_device"
    printf '0xa1\n' >"$d/revision"; printf 'DRIVER=%s\nPCI_SLOT_NAME=%s\n' "$4" "$5" >"$d/uevent"; printf 'active\n' >"$d/power/runtime_status"
}
nvdefaults() {
    printf 'pci_device_id = 0x268410de\npci_subsys_id = 0x88111eae\nname = NVIDIA GeForce RTX 4090 (stub)\n'
    printf 'core_off = 0\ncore_min = -1000\ncore_max = 1000\nmem_off = 0\nmem_min = -2000\nmem_max = 3000\n'
    printf 'power_mw = 450000\npower_min_mw = 150000\npower_max_mw = 600000\npower_default_mw = 450000\n'
    printf 'graphics_clocks = 210,1000,2000,2520,3105\nmax_graphics_mhz = 3105\nlocked = none\nmem_locked = none\ncurve = flat\ncurve_points = 12\n'
}
nvstate() {   # nvstate [KEY=VALUE...]   the stand-in's card: defaults, then the given lines
    { printf 'pci = 0000:01:00.0\n'; nvdefaults; for kv in "$@"; do printf '%s = %s\n' "${kv%%=*}" "${kv#*=}"; done; } >| "$NV"
    rm -f "$NV".at*
}
nvstate2() {   # nvstate2 [KEY=VALUE...]   a SECOND stand-in card (its own file; default PCI 0000:02:00.0, its own UUID)
    { printf 'pci = 0000:02:00.0\nuuid = GPU-22222222-1111-2222-3333-444444444444\n'; nvdefaults; for kv in "$@"; do printf '%s = %s\n' "${kv%%=*}" "${kv#*=}"; done; } >| "$NV2"
}
nvget() { sed -n "s/^$1 = //p" "$NV" | tail -1; }
nvget2() { sed -n "s/^$1 = //p" "$NV2" | tail -1; }
nvset() { local kv; for kv in "$@"; do { grep -v "^${kv%%=*} = " "$NV"; printf '%s = %s\n' "${kv%%=*}" "${kv#*=}"; } >"$NV.n"; mv "$NV.n" "$NV"; done; }
fixture() {
    rm -rf "$R"
    mkcard 0 0x1002 0x7550 amdgpu 0000:03:00.0
    mkcard 1 0x10de 0x2684 nvidia 0000:01:00.0
    mkdir -p "$R/proc/4242" "$R/run" "$R/proc/sys/kernel/random" "$R/sys/module/nvidia"
    printf '11111111-2222-3333-4444-555555555555\n' >"$R/proc/sys/kernel/random/boot_id"
    printf '999.99\n' >"$R/sys/module/nvidia/version"   # the stand-in's driver version: NVML must be the loaded driver's own
    nvstate "$@"
    rm -f "$NV2"
    : >"$NVLOG"
    [ -f "$LOG" ] && cat "$LOG" >>"$TMP/all-writes.log"
    : >"$LOG"
}
SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
LIM=$TMP/etc/srs-burner/limits.conf
STATE=$TMP/state
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$STATE"; chmod 755 "$TMP/etc/srs-burner"; chmod 700 "$STATE"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
export NVML_STUB_STATE=$NV NVML_STUB_LOG=$NVLOG FAKE_SYSFS_ROOT=$R
ME=$(id -u)
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >| "$CONF"; chmod 644 "$CONF"
start() {   # start [ENV=VALUE...]   the test build, the stand-in NVML and NVAPI named (unless ENV says otherwise)
    stop
    env SRS_BURNERD_TEST_NVML_LIB="$STUB" SRS_BURNERD_TEST_NVAPI_LIB="$STUB" "$@" LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$LOG" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
ask() { $CL ask "$SOCK" "$@"; }
IDN='"pci":"0000:01:00.0","vendor_id":"0x10de","device_id":"0x2684","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
IDN2='"pci":"0000:02:00.0","vendor_id":"0x10de","device_id":"0x2684","subsystem_vendor_id":"0x1eae","subsystem_device_id":"0x8811"'
w() { ask "{\"method\":\"$1\",$IDN${2:+,$2}}" >"$TMP/a.json"; }   # w METHOD 'FIELDS'   one request for the NVIDIA card
sets() { grep -E '^nvmlDeviceSet|^nvmlDeviceReset' "$NVLOG" | sed 's/ -> .*//' | paste -sd'|'; }   # the changes asked of NVML, in order
nsets() { grep -cE '^nvmlDeviceSet|^nvmlDeviceReset' "$NVLOG"; }
mark() { : >"$NVLOG"; }
refused() {   # refused CODE TEXT WHAT   the last answer is that refusal and NVML was asked for no change
    if js "$TMP/a.json" "d['ok'] is False and d.get('code') == '$1' and '''$2''' in d['error']" && [ "$(nsets)" = 0 ]; then ok "$3"
    else bad "$3"; head -c 1200 "$TMP/a.json"; echo; grep -E 'Set|Reset' "$NVLOG"; fi
}
did() {   # did 'CALLS' WHAT   the last answer is ok and exactly these NVML changes were made, in order
    if js "$TMP/a.json" "d['ok'] is True" && [ "$(sets)" = "$1" ]; then ok "$2"
    else bad "$2 (calls: $(sets); wanted: $1)"; head -c 1200 "$TMP/a.json"; echo; fi
}
caps() { ask '{"method":"gpu_capabilities","pci":"0000:01:00.0"}' >"$TMP/c.json"; }
NVQ='d["result"]["gpus"][0]["nvidia"]'

. "$HERE/nvidia-maps.sh"   # nv_maps_check: no real NVIDIA / CUDA library in a process's memory map
