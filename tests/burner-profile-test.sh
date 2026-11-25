#!/usr/bin/env bash
# tests/burner-profile-test.sh - SRS Burner's profiles (SRS 3.0): "burner profile list / show / save / import-result /
# apply / rename / tier / delete / save-for-lact / import-tux-burner" and the start-up profile ("burner startup on / off
# / status / run") with srs-burnerd's TEST build on a made-up card: the guards of the start-up profile (once per boot,
# LACT running or set to start, a PC that went down without shutting down, an apply that never ended, another card),
# service restarts (a clean stop, a kill), and that nothing reaches the card before a confirmation.
#
#   tests/burner-profile-test.sh SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO
#
# SAFETY: no GPU, no real service, no LACT, no real Tux Burner folder. A made-up /sys, /proc, /run and /etc
# (SRS_TEST_SYSFS_ROOT) with one made-up card (PCI 0000:0c:00.0, ids 1002:7550 / 1234:5678); srs-burnerd's TEST build on a
# socket, settings file and state folder in this test's scratch folder, its writes caught by the preloaded made-up driver
# (tests/fake_sysfs.c) that records every write; the kernel's device events are a text file. LACT is made up (a
# settings file and a socket file under the made-up root; its program is never run here). Tux Burner's profiles are
# files this test writes in the throw-away HOME, in the shape Tux Burner writes them (made-up ids and names).
# Throw-away HOME and XDG folders; the autostart entry SRS writes lands there. Helper processes are ended by PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; BD=${2:-${BURNERD_TEST_BIN:-}}; SHIM=${3:-${FAKE_SYSFS_SO:-}}
[ -x "$BIN" ] && [ -x "$BD" ] && [ -f "$SHIM" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-BURNERD-TEST-BUILD FAKE-SYSFS.SO"; exit 2; }
abs() { echo "$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"; }
BIN=$(abs "$BIN"); BD=$(abs "$BD"); SHIM=$(abs "$SHIM")
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsp.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsp.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() { [ -n "${KEEP_TMP:-}" ] && { echo "kept $TMP"; return; }; [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export XDG_RUNTIME_DIR=$TMP/runtime
mkdir -p "$HOME" "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/srs"; chmod 700 "$XDG_RUNTIME_DIR"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
hasnt() { grep -qF -- "$2" "$1" && bad "$3 (found '$2')" || ok "$3"; }
js() {   # js FILE PYTHON-EXPR: eval of this test's own expression over the file's JSON (never of text from the file)
    python3 -I -c 'import json,sys
d = json.load(open(sys.argv[1])); sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2"; }

R=$TMP/root
D0=$R/sys/class/drm/card0/device
H0=$D0/hwmon/hwmon3
SOCK=$TMP/bd.sock
PCI=0000:0c:00.0
BOOT1=0123abcd-0000-4000-8000-000000000001
boot() { printf '%s\n' "$1" >"$R/proc/sys/kernel/random/boot_id"; }
fixture() {   # fixture VO SCLK MCLK POWER_W
    rm -rf "$R"
    mkdir -p "$D0/power" "$H0" "$R/proc/77" "$R/run" "$R/usr/share/libdrm" "$R/etc" "$R/proc/sys/kernel/random"
    printf '0x1002\n' >"$D0/vendor"; printf '0x7550\n' >"$D0/device"; printf '0x1234\n' >"$D0/subsystem_vendor"; printf '0x5678\n' >"$D0/subsystem_device"
    printf '0xc0\n' >"$D0/revision"; printf 'DRIVER=amdgpu\nPCI_SLOT_NAME=%s\n' "$PCI" >"$D0/uevent"; printf 'active\n' >"$D0/power/runtime_status"
    printf 'OD_SCLK_OFFSET:\n%sMhz\nOD_MCLK:\n0: 97Mhz\n1: %sMHz\nOD_RANGE:\nSCLK_OFFSET:    -500Mhz       1000Mhz\nMCLK:      97Mhz       1500Mhz\nVDDGFX_OFFSET:    -200mv          0mv\nOD_VDDGFX_OFFSET:\n%smV\n' "$2" "$3" "$1" >"$D0/pp_od_clk_voltage"
    printf 'OD_SCLK_OFFSET:\n0Mhz\nOD_MCLK:\n0: 97Mhz\n1: 1258MHz\nOD_VDDGFX_OFFSET:\n0mV\n' >"$D0/pp_od_clk_voltage.factory"
    printf 'amdgpu\n' >"$H0/name"
    printf '%s000000\n' "$4" >"$H0/power1_cap"; printf '212000000\n' >"$H0/power1_cap_min"; printf '374000000\n' >"$H0/power1_cap_max"; printf '304000000\n' >"$H0/power1_cap_default"
    printf 'edge\n' >"$H0/temp1_label"; printf '41000\n' >"$H0/temp1_input"; printf '58000000\n' >"$H0/power1_average"; printf '812\n' >"$H0/in0_input"
    printf 'bash\n' >"$R/proc/77/comm"
    printf '# List of AMDGPU IDs\n1.0.0\n7550,\tC0,\tMade-Up Radeon RX Test\n' >"$R/usr/share/libdrm/amdgpu.ids"
    boot "$BOOT1"
}
lact_cfg() {   # LACT's settings file only (LACT not running): a profile "Game" for this card
    mkdir -p "$R/etc/lact"
    printf 'version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-%s:\n    power_cap: 304.0\nprofiles:\n  Game:\n    gpus:\n      1002:7550-1234:5678-%s:\n        power_cap: 290.0\n  '"'"'srs-quoted'"'"':\n    gpus: {}\ncurrent_profile: null\n' "$PCI" "$PCI" >"$R/etc/lact/config.yaml"
}
lact_run() { mkdir -p "$R/proc/4242"; printf 'lactd\n' >"$R/proc/4242/comm"; : >"$R/run/lactd.sock"; }
lact_stop() { rm -rf "$R/proc/4242" "$R/run/lactd.sock"; }
export SRS_TEST_SYSFS_ROOT=$R SRS_TESTING=1 SRS_BURNERD_SOCKET=$SOCK
CONF=$TMP/etc/srs-burnerd.conf; STATE=$TMP/state; WLOG=$TMP/writes.log
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"; : >"$TMP/uevents"
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >"$CONF"; chmod 644 "$CONF"
svc_start() {   # svc_start [ENV=V...]: the service's test build (extra variables: the made-up driver's faults)
    : >"$WLOG"
    rm -f "$SOCK"
    env "$@" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$TMP/uevents \
        SRS_BURNERD_TEST_QUIET_MS=200 LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >>"$TMP/burnerd.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
    [ -S "$SOCK" ] || { bad "the service's test build did not start"; tail -5 "$TMP/burnerd.log"; }
}
svc_stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }          # SIGTERM: a clean stop
svc_kill() { [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; rm -f "$SOCK"; }   # no clean stop
writes() { cut -f2 "$WLOG" | paste -sd'|'; }
S() { "$BIN" burner "$@"; }
printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
P=$XDG_CONFIG_HOME/srs/gpu-profiles

fixture 0 0 1250 304
svc_start

echo "== profiles: list, save, show (the user's own files; nothing reaches the card)"
S profile list >"$TMP/l0" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "No SRS Burner profiles yet" "$TMP/l0" && ok "no profiles yet: says so, how to make one" || { bad "list empty: exit $rc"; cat "$TMP/l0"; }
S profile save "card now" --from-card </dev/null >"$TMP/s0" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "pass --yes" "$TMP/s0" && [ ! -e "$P/card-now.json" ] && ok "save without a terminal and without --yes: nothing written (exit 2)" || { bad "save no tty: exit $rc"; cat "$TMP/s0"; }
S profile save "card now" --from-card --yes >"$TMP/s1" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$P/card-now.json" ] && [ "$(stat -c %a "$P/card-now.json")" = 600 ] && [ "$(stat -c %a "$P")" = 700 ] \
    && ok "save --from-card: written (file 0600, folder 0700)" || { bad "save from card: exit $rc"; cat "$TMP/s1"; }
js "$P/card-now.json" 'd["format"] == "srs-burner-profile" and d["format_version"] == 1 and d["values"] == {"voltage_offset_mv":0,"sclk_offset_mhz":0,"mclk_max_mhz":1250,"power_limit_w":304} and d["checked"] is False and d["card"]["pci"] == "0000:0c:00.0" and d["card"]["subsystem_device_id"] == "0x5678" and d["source"] == "card"' \
    && ok "  ... the card's four values, its PCI address and ids, not checked" || { bad "  ... profile file"; cat "$P/card-now.json"; }
[ -z "$(writes)" ] && ok "  ... nothing was written to the card" || bad "  ... a write reached the card: $(writes)"
S profile save "card now" --from-card --yes >"$TMP/s2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "exists already" "$TMP/s2" && ok "the same name again: refused (exit 1)" || { bad "duplicate: exit $rc"; cat "$TMP/s2"; }
S profile save "CARD NOW" --voltage-offset -10 --yes >"$TMP/s2b" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "exists already" "$TMP/s2b" && ok "a name that differs only in case is the same profile: refused" || { bad "case duplicate: exit $rc"; cat "$TMP/s2b"; }
for n in "a/b" "" " lead" "x;rm" "$(printf 'a%.0s' $(seq 1 49))"; do
    S profile save "$n" --voltage-offset -10 --yes >"$TMP/s3" 2>&1; rc=$?
    [ $rc = 2 ] || bad "name '$n': exit $rc"
done
ok "bad names (a slash, empty, a leading space, a semicolon, 49 characters): refused (exit 2)"
S profile save "typed 250W" --voltage-offset -70 --power-limit 250 --tier efficiency --yes >"$TMP/s4" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/typed-250w.json" 'd["values"] == {"voltage_offset_mv":-70,"power_limit_w":250} and d["tier"] == "efficiency" and d["source"] == "typed" and d["checked"] is False' \
    && ok "save typed values: only the named ones, tier efficiency, not checked" || { bad "save typed: exit $rc"; cat "$TMP/s4"; }
S profile save x --from-card --voltage-offset -10 --yes >"$TMP/s5" 2>&1; rc=$?
[ $rc = 2 ] && ok "--from-card and typed values together: refused" || bad "from-card+typed: exit $rc"
S profile list >"$TMP/l1" 2>&1
grep -q "card now" "$TMP/l1" && grep -q "typed 250W" "$TMP/l1" && grep -q "Efficiency" "$TMP/l1" && ok "list: both profiles, the tier" || { bad "list"; cat "$TMP/l1"; }
S profile list --json >"$TMP/l1.json" 2>&1
js "$TMP/l1.json" 'len(d["profiles"]) == 2 and d["profiles"][0]["name"] == "card now" and d["profiles"][1]["values"]["power_limit_w"] == 250 and d["profiles"][1]["startup"] is None' \
    && ok "list --json: sorted by name, values, start-up null" || { bad "list json"; cat "$TMP/l1.json"; }
S profile show "typed 250W" >"$TMP/sh" 2>&1
has "$TMP/sh" "voltage offset -70 mV, power limit 250 W" "show: the values in words"
has "$TMP/sh" "not checked (typed by hand)" "show: not checked, typed by hand"
printf '{"format":"srs-burner-profile"' >"$P/broken.json"
S profile list >"$TMP/l2" 2>&1
has "$TMP/l2" "could not be read as a profile" "a broken file in the folder: listed as unreadable, left out"
rm -f "$P/broken.json"

echo "== a search result becomes a profile: ONLY the value the search found"
RD=$XDG_DATA_HOME/srs/burner-results; mkdir -p "$RD"
result() {   # result FILE VALUE CHECKED
    printf '{"format":"srs-burner-result","format_version":1,"kind":"undervolt","run":"undervolt-20261125-101010-x","created":"2026-11-25T10:20:00+0000","srs_version":"2.99.0","card":{"pci":"%s","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678","name":"Made-Up Radeon RX Test"},"values":{"voltage_offset_mv":%s},"other_values_during_search":{"sclk_offset_mhz":0,"mclk_max_mhz":1250,"power_limit_w":374},"tier":null,"checked":%s,"checked_by":{"test":"SRS GPU Burnin (vulkan)","seconds_per_step":60,"step":10,"margin":20,"final_check_s":600,"final_check":"passed (600 s)"},"last_good":-80,"first_fail":-90,"run_record":"x"}\n' "$PCI" "$2" "$3" >"$RD/$1.json"
}
result undervolt-20261125-101010-x -60 true
S profile import-result undervolt-20261125-101010-x --name "uv found" </dev/null >"$TMP/r0" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "ONLY the value the search found" "$TMP/r0" && grep -q "voltage offset -60 mV" "$TMP/r0" && [ ! -e "$P/uv-found.json" ] \
    && ok "import-result shows exactly what will be set and asks (no terminal, no --yes: nothing written)" || { bad "import-result ask: exit $rc"; cat "$TMP/r0"; }
S profile import-result undervolt-20261125-101010-x --name "uv found" --yes >"$TMP/r1" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/uv-found.json" 'd["values"] == {"voltage_offset_mv":-60} and d["checked"] is True and "final check 10 min" in d["checked_by"] and d["source"] == "search" and d["origin"].endswith("undervolt-20261125-101010-x.json")' \
    && ok "  ... saved: voltage -60 mV only (the 374 W the card had during the search is NOT in it), checked, how" || { bad "import-result: exit $rc"; cat "$TMP/r1"; cat "$P/uv-found.json"; }
result bad-deep -130 true
S profile import-result bad-deep --yes >"$TMP/r2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "not one SRS's search suggests" "$TMP/r2" && ok "a result deeper than -110 mV (not SRS's): refused" || { bad "deep result: exit $rc"; cat "$TMP/r2"; }
result unchecked -50 false
S profile import-result unchecked --name "uv unchecked" --yes >"$TMP/r3" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/uv-unchecked.json" 'd["checked"] is False and d["checked_by"].startswith("not checked")' && ok "a result without a passed final check: not checked" || { bad "unchecked result: exit $rc"; cat "$TMP/r3"; }
S profile import-result ../../etc/passwd --yes >"$TMP/r4" 2>&1; rc=$?
[ $rc = 2 ] && ok "a run name with a path in it: not read as a run (exit 2)" || bad "run name with path: exit $rc"

echo "== apply: the warnings and one request to the service (as burner apply)"
: >"$WLOG"
S profile apply "uv found" </dev/null >"$TMP/a0" 2>&1; rc=$?
[ $rc = 2 ] && [ -z "$(writes)" ] && ok "apply without a terminal and without --yes: nothing sent" || { bad "apply no tty: exit $rc, writes $(writes)"; cat "$TMP/a0"; }
S profile apply "uv found" --yes >"$TMP/a1" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(writes)" = "vo -60|c" ] && grep -q "Lower the GPU voltage" "$TMP/a1" && ok "apply \"uv found\": the voltage warning, then the service wrote vo -60, c" || { bad "apply: exit $rc, writes $(writes)"; cat "$TMP/a1"; }
: >"$WLOG"
S profile apply "typed 250W" --yes >"$TMP/a2" 2>&1; rc=$?
[ $rc = 0 ] && writes | grep -q "vo -70|c|250000000" && ok "apply \"typed 250W\": voltage and the lower power limit (no typed number needed below factory)" || { bad "apply typed: exit $rc, writes $(writes)"; cat "$TMP/a2"; }
S profile save "power 330" --power-limit 330 --yes >/dev/null 2>&1
: >"$WLOG"
S profile apply "power 330" --yes </dev/null >"$TMP/a3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "needs --confirm power=330" "$TMP/a3" && [ -z "$(writes)" ] && ok "a power limit above factory: needs --confirm power=330, nothing sent" || { bad "apply 330: exit $rc"; cat "$TMP/a3"; }
S profile apply "power 330" --yes --confirm power=330 >"$TMP/a4" 2>&1; rc=$?
[ $rc = 0 ] && writes | grep -q 330000000 && ok "  ... with --confirm power=330: written" || { bad "apply 330 confirmed: exit $rc"; cat "$TMP/a4"; }
python3 -I - "$P/typed-250w.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1])); d["name"] = "other card"; d["card"]["subsystem_device_id"] = "0x9999"
json.dump(d, open(sys.argv[1].replace("typed-250w", "other-card"), "w"))
EOF
chmod 600 "$P/other-card.json"
: >"$WLOG"
S profile apply "other card" --yes >"$TMP/a5" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "SRS never applies a profile to another card" "$TMP/a5" && [ -z "$(writes)" ] && ok "a profile of another card (other ids at that address): refused, nothing sent" || { bad "other card: exit $rc"; cat "$TMP/a5"; }
S profile apply "uv found" --pci 0000:0c:00.0 --yes >"$TMP/a6" 2>&1; rc=$?
[ $rc = 2 ] && ok "--pci with a profile: refused (a profile names its own card)" || bad "apply --pci: exit $rc"

echo "== rename, tier, delete"
S profile rename "card now" "card at start" >"$TMP/n1" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$P/card-at-start.json" ] && [ ! -e "$P/card-now.json" ] && js "$P/card-at-start.json" 'd["name"] == "card at start"' && ok "rename: new file and name, old file gone" || { bad "rename: exit $rc"; cat "$TMP/n1"; }
S profile rename "card at start" "typed 250W" >"$TMP/n2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "exists already" "$TMP/n2" && ok "rename onto an existing name: refused" || { bad "rename clash: exit $rc"; cat "$TMP/n2"; }
S profile rename "card at start" "Card At Start" >/dev/null 2>&1 && js "$P/card-at-start.json" 'd["name"] == "Card At Start"' && ok "rename that changes only the spelling: the same file" || bad "rename spelling"
S profile tier "Card At Start" balanced >/dev/null 2>&1 && js "$P/card-at-start.json" 'd["tier"] == "balanced"' && ok "tier balanced" || bad "tier"
S profile tier "Card At Start" none >/dev/null 2>&1 && js "$P/card-at-start.json" 'd["tier"] is None' && ok "tier none" || bad "tier none"
S profile tier "Card At Start" turbo >/dev/null 2>&1; [ $? = 2 ] && ok "tier turbo: refused" || bad "tier turbo"
S profile delete "Card At Start" </dev/null >"$TMP/d0" 2>&1; rc=$?
[ $rc = 2 ] && [ -f "$P/card-at-start.json" ] && ok "delete without --yes and no terminal: kept" || bad "delete no tty: exit $rc"
S profile delete "Card At Start" --yes >"$TMP/d1" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$P/card-at-start.json" ] && ok "delete --yes: the file is gone" || { bad "delete: exit $rc"; cat "$TMP/d1"; }

echo "== Save for LACT: a NEW file of SRS's own; LACT's settings file is only read"
LX=$XDG_DATA_HOME/srs/lact-export
S profile save-for-lact "uv found" --lact-name uv-test </dev/null >"$TMP/x0" 2>&1; rc=$?
[ $rc = 2 ] && [ ! -e "$LX/uv-test.yaml" ] && grep -q "does not change LACT's settings file" "$TMP/x0" && ok "it shows the file and asks (no terminal, no --yes: nothing written)" || { bad "lact ask: exit $rc"; cat "$TMP/x0"; }
S profile save-for-lact "uv found" --lact-name uv-test --yes >"$TMP/x1" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$LX/uv-test.yaml" ] && grep -q '^  uv-test:$' "$LX/uv-test.yaml" && grep -q '^      1002:7550-1234:5678-0000:0c:00.0:$' "$LX/uv-test.yaml" \
    && grep -q '^        voltage_offset: -60$' "$LX/uv-test.yaml" && ! grep -q 'power_cap\|fan_control' "$LX/uv-test.yaml" \
    && ok "no LACT file: written, LACT's key for the card, only the profile's value (no power limit, no fan setting)" || { bad "lact write: exit $rc"; cat "$TMP/x1"; cat "$LX/uv-test.yaml"; }
python3 -I -c 'import sys
t = open(sys.argv[1]).read(); body = "\n".join(l for l in t.splitlines() if not l.startswith("#"))
assert body.startswith("profiles:\n  uv-test:\n    gpus:\n") ' "$LX/uv-test.yaml" 2>/dev/null && ok "  ... the entry is a \"profiles:\" block under comments" || bad "  ... shape"
S profile save-for-lact "uv found" --lact-name uv-test --yes >"$TMP/x2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "exists already" "$TMP/x2" && ok "the same file name again: refused, the first file kept" || { bad "lact twice: exit $rc"; cat "$TMP/x2"; }
lact_cfg; cp "$R/etc/lact/config.yaml" "$TMP/lact.keep"
for n in Game srs-quoted; do
    S profile save-for-lact "uv found" --lact-name $n --yes >"$TMP/x3" 2>&1; rc=$?
    [ $rc = 1 ] && grep -q "LACT already has a profile named \"$n\"" "$TMP/x3" && [ ! -e "$LX/$n.yaml" ] && ok "a name LACT's file has ($n): refused, nothing written" || { bad "lact name $n: exit $rc"; cat "$TMP/x3"; }
done
S profile save-for-lact "typed 250W" --yes >"$TMP/x4" 2>&1; rc=$?
f=$(ls "$LX" | grep '^srs-typed-250w-' | head -1)
[ $rc = 0 ] && [ -n "$f" ] && grep -q '^      1002:7550-1234:5678-0000:0c:00.0:$' "$LX/$f" && grep -q '^        power_cap: 250.0$' "$LX/$f" \
    && ok "the default name srs-<profile>-<date>; the card's key as LACT's file has it; the lower power limit" || { bad "lact default name: exit $rc"; ls "$LX"; cat "$TMP/x4"; }
cmp -s "$R/etc/lact/config.yaml" "$TMP/lact.keep" && ok "LACT's settings file is unchanged" || bad "LACT's file changed"
ls "$XDG_DATA_HOME/srs/lact-backups"/config-*.yaml >/dev/null 2>&1 && ok "a copy of LACT's file was kept first (the LACT fingerprint)" || bad "no LACT backup"
S profile save "too deep" --voltage-offset -150 --yes >/dev/null 2>&1
S profile save-for-lact "too deep" --lact-name deep --yes >"$TMP/x5" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "would refuse these values" "$TMP/x5" && [ ! -e "$LX/deep.yaml" ] && ok "a value SRS's limits refuse (-150 mV, floor -110): not handed to LACT either" || { bad "lact deep: exit $rc"; cat "$TMP/x5"; }
S profile save-for-lact "uv found" --lact-name 'bad name' --yes >/dev/null 2>&1; [ $? = 2 ] && ok "a LACT name with a space: refused" || bad "lact bad name"
chmod 000 "$R/etc/lact/config.yaml"
S profile save-for-lact "uv found" --lact-name unread --yes >"$TMP/x6" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "cannot be read" "$TMP/x6" && [ ! -e "$LX/unread.yaml" ] && ok "LACT's file there but unreadable: refused (SRS cannot check the name)" || { bad "lact unreadable: exit $rc"; cat "$TMP/x6"; }
chmod 644 "$R/etc/lact/config.yaml"

echo "== import from Tux Burner (read only; made-up files in Tux Burner's shape)"
TB=$HOME/.config/TuxBurner/auto-uv-profiles; mkdir -p "$TB"
cat >"$TB/auto-uv-profile-amd-ladder-balanced.json" <<EOF
{"format_version": 1, "profile_id": "amd-ladder-balanced", "candidate_id": "amd-ladder-balanced", "display_name": "ladder-balanced - VDDGFX -70 mV",
 "profile_source": "auto-uv-final", "profile_created_at": "2026-11-20T10:00:00+00:00",
 "gpu_identity": {"name": "Made-Up Radeon RX Test", "uuid": "made-up-uuid-0000", "pci_bus_id": "00000000:0C:00.0", "pci_device_id": "0x7550", "index_at_verification": 0},
 "lock_clock_mhz": 3000, "candidate_voltage_mv": 0, "points": [], "plan": [], "memory_offset_mhz": null, "power_limit_w": 374,
 "amd": {"voltage_offset_mv": -70, "sclk_offset_mhz": 0}, "amd_fan_curve": null, "final_verified": true, "requires_verification": false,
 "verification_status": "verified (OpenCL ladder only)", "profile_tier": "balanced",
 "verification": {"method": "amd-vddgfx-ladder", "verified_by": "srs-gpu-burn, 60 s per step"}}
EOF
cat >"$TB/auto-uv-profile-amd-other.json" <<EOF
{"format_version": 1, "profile_id": "amd-other", "profile_source": "amd-manual", "gpu_identity": {"pci_bus_id": "0000:44:00.0"}, "amd": {"voltage_offset_mv": -40, "sclk_offset_mhz": 100}, "power_limit_w": null}
EOF
cat >"$TB/auto-uv-profile-nv.json" <<EOF
{"format_version": 1, "profile_id": "20261101-nv", "profile_source": "auto-uv-final", "points": [[800, 1800]], "candidate_voltage_mv": 850, "lock_clock_mhz": 2500, "final_verified": true}
EOF
printf '{"profile_id": "broken"' >"$TB/auto-uv-profile-broken.json"
mkdir -p "$R/etc/tux-burner"; printf -- '-130\n' >"$R/etc/tux-burner/amd-vddgfx-floor-mv"
sha_before=$(cd "$HOME/.config/TuxBurner" && find . -type f -exec sha256sum {} + | sort | sha256sum)
S import-tux-burner </dev/null >"$TMP/t0" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "1 profile would be imported" "$TMP/t0" && [ ! -e "$P/tb-amd-ladder-balanced.json" ] && ok "import-tux-burner shows what it would import and asks (nothing written without --yes)" || { bad "tb ask: exit $rc"; cat "$TMP/t0"; }
has "$TMP/t0" "NVIDIA voltage/clock curve profile: SRS cannot import those yet" "  ... the NVIDIA curve profile: cannot be imported yet"
has "$TMP/t0" "its card (PCI 0000:44:00.0) is not in this PC" "  ... a profile of a card that is not here: skipped"
has "$TMP/t0" "not a JSON file - skipped" "  ... a broken file: skipped"
has "$TMP/t0" "Tux Burner's limit /etc/tux-burner/amd-vddgfx-floor-mv is \"-130\". SRS does not take it over" "  ... Tux Burner's floor is shown, not taken over"
S profile import-tux-burner --yes >"$TMP/t1" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/tb-amd-ladder-balanced.json" 'd["values"] == {"voltage_offset_mv":-70} and d["checked"] is False and d["tier"] == "balanced" and d["source"] == "tux-burner" and "374 W (not taken over" in d["note"] and "OpenCL ladder" not in d["checked_by"] or "srs-gpu-burn" in d["checked_by"]' \
    && js "$P/tb-amd-ladder-balanced.json" 'd["card"]["pci"] == "0000:0c:00.0" and d["card"]["subsystem_device_id"] == "0x5678" and d["checked_by"].startswith("not checked by SRS")' \
    && ok "imported: -70 mV only (its 374 W only in the note), NOT checked, tier balanced, bound to the card at its PCI address" || { bad "tb import: exit $rc"; cat "$TMP/t1"; cat "$P/tb-amd-ladder-balanced.json"; }
sha_after=$(cd "$HOME/.config/TuxBurner" && find . -type f -exec sha256sum {} + | sort | sha256sum)
[ "$sha_before" = "$sha_after" ] && ok "Tux Burner's folder is unchanged" || bad "Tux Burner's folder changed"
S profile import-tux-burner --yes >"$TMP/t2" 2>&1
has "$TMP/t2" "imported before" "a second import: imported before, skipped"
mkdir -p "$TMP/tbd"; cp "$TB/auto-uv-profile-amd-other.json" "$TMP/tbd/"
S profile import-tux-burner --dir "$TMP/tbd" --yes >"$TMP/t3" 2>&1
has "$TMP/t3" "Folder $TMP/tbd" "--dir: reads that folder"

echo "== the start-up profile: choosing it"
: >"$WLOG"
AS=$XDG_CONFIG_HOME/autostart/srs-burner-startup.desktop
S startup status >"$TMP/u0" 2>&1
has "$TMP/u0" "Start-up profile: none" "status: none chosen"
S startup on "typed 250W" --yes >"$TMP/u1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "is not checked" "$TMP/u1" && [ ! -e "$AS" ] && ok "an unchecked profile cannot be a start-up profile (exit 2, nothing kept)" || { bad "startup unchecked: exit $rc"; cat "$TMP/u1"; }
S startup on "tb amd-ladder-balanced" --yes >"$TMP/u1b" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "is not checked" "$TMP/u1b" && ok "an imported Tux Burner profile cannot either (not checked by SRS)" || { bad "startup tb: exit $rc"; cat "$TMP/u1b"; }
python3 -I - "$P/uv-found.json" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1])); d["name"] = "checked 330"; d["values"] = {"power_limit_w": 330}
json.dump(d, open(sys.argv[1].replace("uv-found", "checked-330"), "w"))
EOF
chmod 600 "$P/checked-330.json"
S startup on "checked 330" --yes >"$TMP/u1c" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "past a rated limit" "$TMP/u1c" && ok "a power limit above factory cannot be a start-up value (even checked)" || { bad "startup 330: exit $rc"; cat "$TMP/u1c"; }
python3 -I - "$SOCK" <<'EOF' >"$TMP/u1d" 2>&1
import json, socket, sys
def ask(req):
    s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.sendall((json.dumps(req) + "\n").encode())
    b = b""
    while not b.endswith(b"\n"):
        c = s.recv(65536)
        if not c: break
        b += c
    return json.loads(b)
ids = {"pci": "0000:0c:00.0", "vendor_id": "0x1002", "device_id": "0x7550", "subsystem_vendor_id": "0x1234", "subsystem_device_id": "0x5678"}
a = ask(dict(method="set_boot_profile", name="p330", power_limit_w=330, **ids)); print("330", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="deep", voltage_offset_mv=-120, **ids)); print("deep", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="clk", sclk_offset_mhz=600, **ids)); print("clk", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="flag", voltage_offset_mv=-50, override_lact=True, **ids)); print("flag", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="bad/name", voltage_offset_mv=-50, **ids)); print("name", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="nov", **ids)); print("novalue", a["ok"], a.get("code"))
a = ask(dict(method="apply_boot_profile", pci="0000:0c:00.0")); print("applyfield", a["ok"], a.get("code"))
EOF
grep -qx "330 False above-factory-power\|330 False needs-confirmation\|330 False .*" "$TMP/u1d" && ! grep -q "^330 True" "$TMP/u1d" && ok "the service itself refuses a start-up power limit above factory ($(grep '^330' "$TMP/u1d"))" || { bad "svc 330"; cat "$TMP/u1d"; }
grep -qx "deep False below-suggested-floor" "$TMP/u1d" && ok "  ... and a voltage offset deeper than -110 mV (below-suggested-floor)" || { bad "svc deep"; cat "$TMP/u1d"; }
! grep -q "^clk True" "$TMP/u1d" && ok "  ... and a clock offset above the suggested cap ($(grep '^clk' "$TMP/u1d"))" || { bad "svc clk"; cat "$TMP/u1d"; }
grep -qx "flag False bad-request" "$TMP/u1d" && grep -qx "name False bad-request" "$TMP/u1d" && grep -qx "novalue False bad-request" "$TMP/u1d" && grep -qx "applyfield False bad-request" "$TMP/u1d" \
    && ok "  ... no confirmation flag, a safe name, at least one value, apply names nothing (bad-request)" || { bad "svc field checks"; cat "$TMP/u1d"; }
[ ! -e "$STATE/boot-profile" ] && ok "  ... nothing was kept" || bad "  ... a refused start-up profile was kept"
S startup on "uv found" </dev/null >"$TMP/u2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "USE A PROFILE AT START-UP" "$TMP/u2" && grep -q "Warranty" "$TMP/u2" && grep -q "How to undo" "$TMP/u2" && [ ! -e "$STATE/boot-profile" ] \
    && ok "on: the warning (damage, warranty, how to undo) and a question: no terminal, no --yes = nothing kept" || { bad "startup ask: exit $rc"; cat "$TMP/u2"; }
S startup on "uv found" --yes >"$TMP/u3" 2>&1; rc=$?
[ $rc = 0 ] && [ -f "$STATE/boot-profile" ] && [ "$(stat -c %a "$STATE/boot-profile")" = 600 ] && [ -f "$AS" ] && grep -q "^Exec=$BIN burner startup run --delay 30$" "$AS" && [ -z "$(writes)" ] \
    && ok "on --yes: the service keeps it (0600), the autostart entry is written, nothing written to the card now" || { bad "startup on: exit $rc"; cat "$TMP/u3"; ls -l "$STATE"; cat "$AS"; }
grep -q '^vo = -60$' "$STATE/boot-profile" && grep -q '^power = -$' "$STATE/boot-profile" && grep -q "^done_boot = $BOOT1$" "$STATE/boot-profile" && ok "  ... the record: resolved numbers, marked as done in this boot (it applies from the next start on)" || { bad "record"; cat "$STATE/boot-profile"; }
S profile list >"$TMP/u4" 2>&1
grep "uv found" "$TMP/u4" -A1 | grep -q "\[START-UP\]" && ok "profile list marks it [START-UP]" || { bad "list start-up mark"; cat "$TMP/u4"; }
S startup run --delay 0 >"$TMP/u5" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "already" "$TMP/u5" && [ -z "$(writes)" ] && ok "run in the same boot: already (at most once per boot), nothing written" || { bad "run same boot: exit $rc"; cat "$TMP/u5"; }

echo "== the start-up profile: the next boot (a clean shutdown), LACT, once per boot"
fixture 0 0 1250 304; svc_stop; boot 0123abcd-0000-4000-8000-000000000002
grep -q "clean = 1" "$STATE/tuned" 2>/dev/null && ok "a clean stop of the service is noted (tuned: clean = 1)" || { bad "no clean note"; cat "$STATE/tuned" 2>/dev/null; }
svc_start
S startup run --delay 0 >"$TMP/b1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "applied" "$TMP/b1" && [ "$(writes)" = "vo -60|c" ] && ok "after a clean shutdown and a new boot: applied (vo -60, c)" || { bad "boot apply: exit $rc, writes $(writes)"; cat "$TMP/b1"; tail -3 "$TMP/burnerd.log"; }
: >"$WLOG"
S startup run --delay 0 >"$TMP/b2" 2>&1
grep -q "already" "$TMP/b2" && [ -z "$(writes)" ] && ok "a second login in the same boot: not again" || { bad "second run"; cat "$TMP/b2"; }
svc_stop; boot 0123abcd-0000-4000-8000-000000000003; svc_start
lact_run
S startup run --delay 0 >"$TMP/b3" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "lact-skipped" "$TMP/b3" && [ -z "$(writes)" ] && ok "LACT running: skipped (lact-skipped), nothing written, never \"test anyway\"" || { bad "lact skip: exit $rc, writes $(writes)"; cat "$TMP/b3"; }
lact_stop; mkdir -p "$R/etc/systemd/system/multi-user.target.wants"; ln -s /nonexistent/lactd.service "$R/etc/systemd/system/multi-user.target.wants/lactd.service"
S startup run --delay 0 >"$TMP/b4" 2>&1
grep -q "lact-skipped" "$TMP/b4" && [ -z "$(writes)" ] && ok "LACT not running yet but set to start (enabled): skipped too" || { bad "lact enabled skip"; cat "$TMP/b4"; }
rm -rf "$R/etc/systemd"
S startup status >"$TMP/b5" 2>&1
has "$TMP/b5" "State      ON" "  ... a skip does not turn it off"
S startup run --delay 0 >"$TMP/b6" 2>&1
grep -q "applied" "$TMP/b6" && [ "$(writes)" = "vo -60|c" ] && ok "LACT gone: applied at the next login of this boot" || { bad "after lact"; cat "$TMP/b6"; }

echo "== the start-up profile: a PC that went down without shutting down turns it off"
svc_kill; boot 0123abcd-0000-4000-8000-000000000004; svc_start
S startup status >"$TMP/c1" 2>&1
has "$TMP/c1" "TURNED OFF" "after a kill of the service (no clean stop) and a new boot: turned off"
has "$TMP/c1" "went down without shutting down" "  ... and why"
has "$TMP/c1" "found that the PC went down without shutting down" "  ... the status notes the unclean shutdown"
: >"$WLOG"
S startup run --delay 0 >"$TMP/c2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: off" "$TMP/c2" && [ -z "$(writes)" ] && ok "run: off, nothing written - until the user turns it on again" || { bad "run off: exit $rc"; cat "$TMP/c2"; }
grep -q "turned OFF until its user turns it on again" "$TMP/burnerd.log" && ok "  ... said loudly in the service's log" || bad "  ... no log line"
S startup on "uv found" --yes >/dev/null 2>&1 && grep -q '^state = on$' "$STATE/boot-profile" && ok "turned on again by the user" || bad "re-enable"

echo "== an apply that never ended, another card"
svc_stop; boot 0123abcd-0000-4000-8000-000000000005
sed -i 's/^applying = .*/applying = 0123abcd-0000-4000-8000-000000000005/' "$STATE/boot-profile"
svc_start
S startup status >"$TMP/e1" 2>&1
has "$TMP/e1" "began and never ended" "a record whose apply began and never ended: turned off at the service's start"
S startup on "uv found" --yes >/dev/null 2>&1
svc_stop; boot 0123abcd-0000-4000-8000-000000000006; printf '0x9999\n' >"$D0/subsystem_device"; svc_start
: >"$WLOG"
S startup run --delay 0 >"$TMP/e2" 2>&1
grep -q "off" "$TMP/e2" && grep -q "another card" "$TMP/e2" && [ -z "$(writes)" ] && ok "another card at the address: not written, turned off" || { bad "other card"; cat "$TMP/e2"; }
printf '0x5678\n' >"$D0/subsystem_device"
python3 -I -c 'import os; os.rename("'"$STATE"'/boot-profile", "'"$STATE"'/boot-profile.x")'
printf 'uid = 1\nnonsense\n' >"$STATE/boot-profile"; chmod 600 "$STATE/boot-profile"
svc_stop; svc_start
[ ! -e "$STATE/boot-profile" ] && grep -q "start-up profile record cannot be used" "$TMP/burnerd.log" && ok "a record that is not well formed: removed loudly, never trusted" || bad "bad record kept"
rm -f "$STATE/boot-profile.x"

echo "== how an apply ends: a refusal that passes (skipped), a failed write and a refusal that would not pass (turned off), a kill in the middle"
nb=10
newboot() { svc_stop; nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"; svc_start "$@"; }   # a clean shutdown, a new boot
bootstate() { grep '^state = ' "$STATE/boot-profile" | cut -d' ' -f3; }
S startup on "uv found" --yes >/dev/null 2>&1
newboot
printf 'suspended\n' >"$D0/power/runtime_status"
S startup run --delay 0 >"$TMP/h1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: skipped: " "$TMP/h1" && [ -z "$(writes)" ] && [ "$(bootstate)" = on ] && ok "the card asleep: skipped (it is not woken), nothing written, still on" || { bad "asleep: exit $rc"; cat "$TMP/h1"; }
printf 'active\n' >"$D0/power/runtime_status"
python3 -I - "$SOCK" >"$TMP/h2s" 2>&1 <<'PYEOF' &
import json, socket, sys, time
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
ids = {"pci": "0000:0c:00.0", "vendor_id": "0x1002", "device_id": "0x7550", "subsystem_vendor_id": "0x1234", "subsystem_device_id": "0x5678"}
s.sendall((json.dumps(dict(method="tuning_session_begin", **ids)) + "\n").encode())
a = json.loads(s.makefile().readline()); print("begin", a["ok"]); sys.stdout.flush()
tok = a["result"]["session"]
time.sleep(3)
s2 = socket.socket(socket.AF_UNIX); s2.connect(sys.argv[1])
s2.sendall((json.dumps({"method": "tuning_session_end", "session": tok, "restore": "keep"}) + "\n").encode())
print("end", json.loads(s2.makefile().readline())["ok"])
PYEOF
HP=$!
for i in $(seq 1 40); do grep -q "^begin True" "$TMP/h2s" 2>/dev/null && break; sleep 0.05; done
S startup run --delay 0 >"$TMP/h2" 2>&1
wait $HP
grep -q "^burner startup run: skipped: " "$TMP/h2" && grep -q "session" "$TMP/h2" && [ -z "$(writes)" ] && ok "a tuning session holds the card: skipped (the session's gate), nothing written" || { bad "session open"; cat "$TMP/h2" "$TMP/h2s"; }
S startup run --delay 0 >"$TMP/h3" 2>&1
grep -q "^burner startup run: applied" "$TMP/h3" && [ "$(writes)" = "vo -60|c" ] && ok "  ... then, at the next login of the same boot: applied" || { bad "after skips"; cat "$TMP/h3"; }
newboot FAKE_SYSFS_FAULT=reject-commit
S startup run --delay 0 >"$TMP/h4" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "^burner startup run: failed: the start-up apply failed (write-failed)" "$TMP/h4" && [ "$(bootstate)" = off ] && ok "a commit the driver rejects (writes began): failed, turned off - never recorded as applied" || { bad "reject-commit: exit $rc"; cat "$TMP/h4"; cat "$STATE/boot-profile"; }
grep -q '^applying = -$' "$STATE/boot-profile" && grep -q '^last = .*failed' "$STATE/boot-profile" && ok "  ... the record says so (no \"applying\" left behind)" || { bad "record after failure"; cat "$STATE/boot-profile"; }
S startup on "uv found" --yes >/dev/null 2>&1
newboot
fixture 0 1100 1250 304   # a core clock offset another program left in the table, outside the driver's range
S startup run --delay 0 >"$TMP/h5" 2>&1
grep -q "^burner startup run: off: the start-up apply was refused (foreign-value)" "$TMP/h5" && [ -z "$(writes)" ] && [ "$(bootstate)" = off ] && ok "a value another program left in the card's table (foreign-value, before any write): turned off, nothing written" || { bad "foreign"; cat "$TMP/h5"; }
fixture 0 0 1250 304
S startup on "uv found" --yes >/dev/null 2>&1
newboot FAKE_SYSFS_DELAY_MS=4000
S startup run --delay 0 >"$TMP/h6" 2>&1 & HP=$!
for i in $(seq 1 100); do grep -q "^applying = 0123" "$STATE/boot-profile" 2>/dev/null && break; sleep 0.05; done
grep -q "^applying = 0123" "$STATE/boot-profile" && ok "\"applying\" is on disk before the first write" || bad "no applying note"
svc_kill; wait $HP
nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"; svc_start
S startup status >"$TMP/h7" 2>&1
has "$TMP/h7" "began and never ended" "the service killed in the middle of a start-up apply, then a new boot: turned off (an apply that never ended)"
S startup run --delay 0 >"$TMP/h8" 2>&1
grep -q "^burner startup run: off" "$TMP/h8" && [ -z "$(writes)" ] && ok "  ... nothing applied until it is turned on again" || { bad "after kill"; cat "$TMP/h8"; }

echo "== turning it off, deleting it"
S startup on "uv found" --yes >/dev/null 2>&1
S startup off >"$TMP/o1" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && ok "off: the service forgets it, the autostart entry is gone" || { bad "off: exit $rc"; cat "$TMP/o1"; }
S startup run --delay 0 >"$TMP/o2" 2>&1
grep -q "no start-up profile is kept" "$TMP/o2" && ok "run with none: nothing to do" || { bad "run none"; cat "$TMP/o2"; }
APPIMAGE=$TMP/srs.AppImage S startup on "uv found" --yes >"$TMP/o2b" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "AppImage" "$TMP/o2b" && [ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && ok "from an AppImage (a temporary program path): refused, the service told to forget it again" || { bad "appimage: exit $rc"; cat "$TMP/o2b"; }
S startup on "uv found" --yes >/dev/null 2>&1
S profile delete "uv found" --yes >"$TMP/o3" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "was your start-up profile: it is turned off now" "$TMP/o3" && [ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && ok "deleting the start-up profile turns the start-up profile off first" || { bad "delete start-up: exit $rc"; cat "$TMP/o3"; }

echo "== inside a sandbox: the sandbox reason first (made-up Flatpak)"
RE=$TMP/runenv-flatpak; mkdir -p "$RE"; printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\n' >"$RE/.flatpak-info"; : >"$RE/environ"
S profile import-result undervolt-20261125-101010-x --name "uv again" --yes >/dev/null 2>&1
: >"$WLOG"
sbx() {   # sbx WHAT ARGS...: the command inside the made-up Flatpak must give the sandbox reason, exit 2
    local what=$1; shift
    SRS_TEST_RUNENV_ROOT=$RE S "$@" </dev/null >"$TMP/sb" 2>&1; rc=$?
    [ $rc = 2 ] && grep -q "Flatpak sandbox" "$TMP/sb" && ok "Flatpak: burner $what gives the sandbox reason (exit 2)" || { bad "Flatpak $what: exit $rc"; cat "$TMP/sb"; }
}
sbx "profile apply" profile apply "uv again" --yes
sbx "startup on" startup on "uv again" --yes
sbx "startup off" startup off
SRS_TEST_RUNENV_ROOT=$RE S startup run --delay 0 </dev/null >"$TMP/sb2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "nothing is asked" "$TMP/sb2" && ok "Flatpak: startup run asks nothing (exit 0)" || { bad "Flatpak run: exit $rc"; cat "$TMP/sb2"; }
[ -z "$(writes)" ] && ok "Flatpak: nothing reached the card" || bad "Flatpak: writes $(writes)"

svc_stop
grep -q "AddressSanitizer\|runtime error" "$TMP/burnerd.log" && { bad "the service's test build reported a sanitizer error"; grep -m3 "AddressSanitizer\|runtime error" "$TMP/burnerd.log"; } || ok "no sanitizer report from the service"
[ $fail = 0 ] && echo "burner-profile-test: ALL OK" || echo "burner-profile-test: SOME FAILED"
exit $fail
