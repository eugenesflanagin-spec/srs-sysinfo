#!/usr/bin/env bash
# tests/burner-profile-test.sh - SRS Burner's profiles (SRS 3.0): "burner profile list / show / save / import-result /
# apply / rename / tier / delete / save-for-lact / import-tux-burner" and the start-up profile ("burner startup on / off
# / status / run") with srs-burnerd's TEST build on a made-up card: the guards of the start-up profile (once per boot,
# LACT running or set to start, a PC that went down without shutting down (skipped once, stays on), an apply that never ended, another card),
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
# Throw-away HOME and XDG folders (the autostart entry SRS writes lands there), and a private runtime folder (tests/private-runtime.sh). Helper processes are ended by PID only.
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
. "$(dirname "$0")/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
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
mkdir -p "$TMP/runenv-host"; export SRS_TEST_RUNENV_ROOT=$TMP/runenv-host   # an empty made-up "/": the VM / sandbox check reads nothing of this PC (not its DMI names)
CONF=$TMP/etc/srs-burnerd.conf; STATE=$TMP/state; WLOG=$TMP/writes.log
mkdir -p "$TMP/etc" "$STATE"; chmod 700 "$STATE"; : >"$TMP/uevents"
printf 'allowed_uids = %s\nagreement = 1\n' "$(id -u)" >"$CONF"; chmod 644 "$CONF"
svc_start() {   # svc_start [ENV=V...]: the service's test build (extra variables: the made-up driver's faults)
    : >"$WLOG"
    rm -f "$SOCK"
    env "$@" ASAN_OPTIONS=verify_asan_link_order=0:detect_leaks=0 SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_TEST_UEVENTS=$TMP/uevents \
        SRS_BURNERD_TEST_QUIET_MS=${BD_QUIET_MS:-200} LD_PRELOAD="$SHIM" FAKE_SYSFS_ROOT="$R" FAKE_SYSFS_LOG="$WLOG" "$BD" >>"$TMP/burnerd.log" 2>&1 & DPID=$!
    for i in $(seq 1 100); do [ -S "$SOCK" ] && break; sleep 0.05; done
    [ -S "$SOCK" ] || { bad "the service's test build did not start"; tail -5 "$TMP/burnerd.log"; }
}
svc_stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }          # SIGTERM: a clean stop
svc_kill() { [ -n "$DPID" ] && { kill -9 "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; rm -f "$SOCK"; }   # no clean stop
writes() { cut -f2 "$WLOG" | paste -sd'|'; }
# a voltage offset alone: "vo X", the card's other lines staged again as they are (the core clock offset 0, the memory clock
# at the fixture's value), then "c" - since the 4.2.1 review's finding 1 every commit carries the whole table
vo_only() { [[ "$(writes)" =~ ^vo\ $1\|s\ 0\|m\ 1\ [0-9]+\|c$ ]]; }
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
result() {   # result FILE VALUE CHECKED [POWER-DURING-THE-SEARCH (default 304, the card's own)] - the memory clock during the
             # search is the made-up card's factory 1258 MHz (its table starts at 1250: lower, the safe side)
    printf '{"format":"srs-burner-result","format_version":1,"kind":"undervolt","run":"undervolt-20261125-101010-x","created":"2026-11-25T10:20:00+0000","srs_version":"2.99.0","card":{"pci":"%s","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678","name":"Made-Up Radeon RX Test"},"values":{"voltage_offset_mv":%s},"other_values_during_search":{"sclk_offset_mhz":0,"mclk_max_mhz":1258,"power_limit_w":%s},"tier":null,"checked":%s,"checked_by":{"test":"SRS GPU Burnin (vulkan)","seconds_per_step":60,"step":10,"margin":20,"final_check_s":600,"final_check":"passed (600 s)"},"last_good":-80,"first_fail":-90,"run_record":"x"}\n' "$PCI" "$2" "${4:-304}" "$3" >"$RD/$1.json"
}
result undervolt-20261125-101010-x -60 true
S profile import-result undervolt-20261125-101010-x --name "uv found" </dev/null >"$TMP/r0" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "ONLY the value the search found" "$TMP/r0" && grep -q "voltage offset -60 mV" "$TMP/r0" && [ ! -e "$P/uv-found.json" ] \
    && ok "import-result shows exactly what will be set and asks (no terminal, no --yes: nothing written)" || { bad "import-result ask: exit $rc"; cat "$TMP/r0"; }
S profile import-result undervolt-20261125-101010-x --name "uv found" --yes >"$TMP/r1" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/uv-found.json" 'd["values"] == {"voltage_offset_mv":-60} and d["checked"] is True and "final check 10 min" in d["checked_by"] and d["source"] == "search" and d["origin"].endswith("undervolt-20261125-101010-x.json") and d["checked_with"] == {"sclk_offset_mhz":0,"mclk_max_mhz":1258,"power_limit_w":304}' \
    && ok "  ... saved: voltage -60 mV only, checked, how - and CHECKED WITH the card's other values during the search (not values of the profile)" || { bad "import-result: exit $rc"; cat "$TMP/r1"; cat "$P/uv-found.json"; }
grep -q 'kept as what it was "checked with"' "$TMP/r1" && grep -q "Checked with core clock offset +0 MHz, memory clock 1258 MHz, power limit 304 W" "$TMP/r1" \
    && ok "  ... the import says so, and shows what it was checked with" || { bad "  ... checked-with text"; cat "$TMP/r1"; }
echo "== triple check: \"checked\" holds only for the values the card had during the search (profiles that stack)"
result uv374 -60 true 374
S profile import-result uv374 --name "uv at 374" --yes >"$TMP/r5" 2>&1; rc=$?
[ $rc = 0 ] && js "$P/uv-at-374.json" 'd["values"] == {"voltage_offset_mv":-60} and d["checked"] is True and d["checked_with"]["power_limit_w"] == 374' \
    && ok "a result found while the card ran 374 W: the profile sets -60 mV only (the 374 W is NOT in it), checked with 374 W" || { bad "uv374 import: exit $rc"; cat "$TMP/r5"; }
S startup on "uv at 374" --yes >"$TMP/r6" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "cannot be a start-up profile: at start-up the card's power limit is 304 W" "$TMP/r6" && grep -q "374 W" "$TMP/r6" && [ ! -e "$STATE/boot-profile" ] \
    && ok "  ... it cannot be a start-up profile: at start-up the card has its factory 304 W, not the 374 W its search had" || { bad "  ... startup uv374: exit $rc"; cat "$TMP/r6"; }
S profile apply "uv at 374" --yes >"$TMP/r7" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "NOTE: this apply counts as NOT CHECKED: the card's power limit is 304 W" "$TMP/r7" && grep -q "NOT checked for this apply" "$TMP/r7" && ! grep -q "From a checked profile. Checked:" "$TMP/r7" \
    && ok "  ... applied on the card at 304 W: said plainly, and the warning calls it NOT checked for this apply (the apply itself goes ahead)" || { bad "  ... apply uv374: exit $rc"; cat "$TMP/r7"; }
S restore stock --yes >/dev/null 2>&1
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
[ $rc = 0 ] && vo_only -60 && grep -q "Lower the GPU voltage" "$TMP/a1" && ok "apply \"uv found\": the voltage warning, then the service wrote vo -60, c" || { bad "apply: exit $rc, writes $(writes)"; cat "$TMP/a1"; }
: >"$WLOG"
S profile apply "typed 250W" --yes >"$TMP/a2" 2>&1; rc=$?
[ $rc = 0 ] && writes | grep -q "^vo -70|.*250000000|c$" && ok "apply \"typed 250W\": voltage and the lower power limit, the power limit before the commit (4.2.1; no typed number needed below factory)" || { bad "apply typed: exit $rc, writes $(writes)"; cat "$TMP/a2"; }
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
[ $rc = 0 ] && [ -f "$LX/uv-test.yaml" ] && grep -q "^  'uv-test':\$" "$LX/uv-test.yaml" && grep -q '^      1002:7550-1234:5678-0000:0c:00.0:$' "$LX/uv-test.yaml" \
    && grep -q '^        voltage_offset: -60$' "$LX/uv-test.yaml" && ! grep -v '^#' "$LX/uv-test.yaml" | grep -q 'power_cap\|fan_control' \
    && ok "no LACT file: written, LACT's key for the card, only the profile's value (no power limit, no fan setting)" || { bad "lact write: exit $rc"; cat "$TMP/x1"; cat "$LX/uv-test.yaml"; }
grep -q "^# Passed SRS's final check: .*final check 10 min.* - only together with: core clock offset +0 MHz, memory clock 1258 MHz, power limit 304 W; with other values it is not checked\$" "$LX/uv-test.yaml" \
    && ok "  ... \"passed SRS's final check\" only together with the values it was checked with (RTM review M21)" || { bad "  ... the checked line"; grep -n "final check" "$LX/uv-test.yaml"; }
grep -q "While this profile is chosen LACT uses ONLY these" "$LX/uv-test.yaml" && grep -q "it is chosen LACT does not control the fan" "$LX/uv-test.yaml" && grep -q "^Fan: LACT's main settings have none for this card" "$TMP/x1" && ! grep -q "everything else stays as LACT has it" "$LX/uv-test.yaml" \
    && ok "  ... it no longer promises that LACT keeps its other settings beside the entry (RTM review M22)" || { bad "  ... the LACT wording"; grep -n "^#" "$LX/uv-test.yaml"; }
python3 -I -c 'import sys
t = open(sys.argv[1]).read(); body = "\n".join(l for l in t.splitlines() if not l.startswith("#"))
assert body.startswith("profiles:\n  \x27uv-test\x27:\n    gpus:\n") ' "$LX/uv-test.yaml" 2>/dev/null && ok "  ... the entry is a \"profiles:\" block under comments" || bad "  ... shape"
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
[ $rc = 1 ] && grep -q "SRS does not write these values into a LACT entry (below-floor)" "$TMP/x5" && [ ! -e "$LX/deep.yaml" ] && ok "a value SRS's limits refuse (-150 mV, floor -110): not handed to LACT either" || { bad "lact deep: exit $rc"; cat "$TMP/x5"; }
S profile save-for-lact "uv found" --lact-name 'bad name' --yes >/dev/null 2>&1; [ $? = 2 ] && ok "a LACT name with a space: refused" || bad "lact bad name"
chmod 000 "$R/etc/lact/config.yaml"
S profile save-for-lact "uv found" --lact-name unread --yes >"$TMP/x6" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "cannot be read" "$TMP/x6" && [ ! -e "$LX/unread.yaml" ] && ok "LACT's file there but unreadable: refused (SRS cannot check the name)" || { bad "lact unreadable: exit $rc"; cat "$TMP/x6"; }
chmod 644 "$R/etc/lact/config.yaml"
# RTM review L74: LACT never removes an entry - an earlier card of another model in the same slot, listed after this card's
printf 'version: 5\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-%s:\n    power_cap: 304.0\n  1002:744C-1234:5678-%s:\n    fan_control_enabled: true\n    fan_control_settings:\n      mode: static\n    power_cap: 300.0\nprofiles:\n  Game:\n    gpus: {}\n' "$PCI" "$PCI" >"$R/etc/lact/config.yaml"
S profile save-for-lact "uv found" --lact-name stale-key --yes >"$TMP/x7" 2>&1; rc=$?
[ $rc = 0 ] && grep -q '^      1002:7550-1234:5678-0000:0c:00.0:$' "$LX/stale-key.yaml" && ! grep -q '744C' "$LX/stale-key.yaml" && grep -q "LACT's settings file also has an entry for ANOTHER card at PCI $PCI" "$TMP/x7" \
    && ok "LACT's file also keeps another card's key at the same address (listed last): the entry uses THIS card's key, and says so (RTM review L74)" || { bad "lact stale key: exit $rc"; cat "$TMP/x7"; }
! grep -v '^#' "$LX/stale-key.yaml" | grep -q 'fan_control\|mode: static' && grep -q "^Fan: LACT's main settings have none for this card" "$TMP/x7" \
    && ok "  ... the other card's fan settings are not copied; this card's entry has none, and that is said (the owner's decision 2026-11-28)" || { bad "  ... fan of another card"; cat "$LX/stale-key.yaml"; }
# the owner's decision of 2026-11-28: the fan block of LACT's main settings for this card is copied unchanged
printf 'version: 7\ndaemon:\n  log_level: info\ngpus:\n  1002:7550-1234:5678-%s:\n    fan_control_enabled: true\n    fan_control_settings:\n      mode: curve\n      static_speed: 1.0\n      temperature_key: junction\n      interval_ms: 750\n      curve:\n        30: 0.2\n        60: 0.55\n        85: 1.0\n      spindown_delay_ms: 3500\n      change_threshold: 3\n    pmfw_options:\n      acoustic_target: 1800\n      minimum_pwm: 20\n      zero_rpm: true\n      zero_rpm_threshold: 40\n    power_cap: 374.0\n    voltage_offset: -130\nprofiles:\n  Game:\n    gpus: {}\n' "$PCI" >"$R/etc/lact/config.yaml"
S profile save-for-lact "uv found" --lact-name with-fan --yes >"$TMP/x8" 2>&1; rc=$?
python3 -I - "$LX/with-fan.yaml" "$R/etc/lact/config.yaml" <<'PYEOF' && [ $rc = 0 ] && grep -q "^Fan: the fan settings of LACT's main settings for this card (fan_control_enabled, fan_control_settings, pmfw_options) are" "$TMP/x8" \
    && ok "LACT's main settings have a fan block for this card: copied unchanged into the entry (curve, mode, zero-RPM), nothing else of LACT's, and said" || { bad "lact fan copy: exit $rc"; cat "$TMP/x8"; }
import sys
e = [l for l in open(sys.argv[1]).read().splitlines() if not l.startswith("#")]
m = open(sys.argv[2]).read().splitlines()
fan = m[m.index("    fan_control_enabled: true"):m.index("    power_cap: 374.0")]
i = e.index("        fan_control_enabled: true")
assert e[i:i + len(fan)] == ["    " + l for l in fan], e
assert e[i + len(fan):] == ["        voltage_offset: -60"], e   # the profile's value after it; not LACT's power limit or voltage
PYEOF
lact_cfg
lact_cfg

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
mkdir -p "$TMP/tbm"; for i in $(seq 100 302); do printf '{"profile_id":' >"$TMP/tbm/auto-uv-profile-x$i.json"; done
S profile import-tux-burner --dir "$TMP/tbm" </dev/null >"$TMP/t4" 2>&1
grep -q "3 more .json files in this folder were not read: SRS reads at most 200 (the first by name)" "$TMP/t4" && grep -q "auto-uv-profile-x299.json" "$TMP/t4" && ! grep -q "auto-uv-profile-x300.json" "$TMP/t4" \
    && ok "a folder with 203 files: the first 200 by name are read, and it says that 3 more were not (RTM review L76)" || { bad "tux 203 files"; tail -5 "$TMP/t4"; }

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
# 3.0, "follow the moved floor": with the administrator's floor at -150 mV the service's suggested floor is -150 mV, so a
# start-up profile may hold down to -150 mV and nothing deeper; back at the default floor, -110 mV again
LIMF=$TMP/etc/limits.conf
printf 'voltage_floor_mv = -150\n' >| "$LIMF"; chmod 644 "$LIMF"
python3 -I - "$SOCK" <<'EOF2' >"$TMP/u1f" 2>&1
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
c = ask({"method": "gpu_capabilities", "pci": "0000:0c:00.0"}); print("sfl", c["result"]["gpus"][0]["limits"]["suggested_floor_mv"])
a = ask(dict(method="set_boot_profile", name="deep160", voltage_offset_mv=-160, **ids)); print("d160", a["ok"], a.get("code"))
a = ask(dict(method="set_boot_profile", name="deep150", voltage_offset_mv=-150, **ids)); print("d150", a["ok"], a.get("code"))
a = ask({"method": "clear_boot_profile"}); print("clear", a["ok"])
EOF2
grep -qx "sfl -150" "$TMP/u1f" && grep -qx "d160 False below-suggested-floor" "$TMP/u1f" && grep -qx "d150 True None" "$TMP/u1f" && grep -qx "clear True" "$TMP/u1f" &&
    ok "floor moved to -150 mV: the service reports the suggested floor -150, keeps a start-up profile at -150 mV and refuses -160 mV" || { bad "moved floor start-up"; cat "$TMP/u1f"; }
rm -f "$LIMF"
python3 -I - "$SOCK" <<'EOF2' >"$TMP/u1g" 2>&1
import json, socket, sys
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
s.sendall(b'{"method":"set_boot_profile","pci":"0000:0c:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678","name":"deep120","voltage_offset_mv":-120}\n')
b = b""
while not b.endswith(b"\n"):
    c = s.recv(65536)
    if not c: break
    b += c
a = json.loads(b); print("d120", a["ok"], a.get("code"))
EOF2
grep -qx "d120 False below-suggested-floor" "$TMP/u1g" && [ ! -e "$STATE/boot-profile" ] && ok "  ... the floor back at its default: -120 mV is refused again (below-suggested-floor), nothing kept" || { bad "default floor again"; cat "$TMP/u1g"; ls "$STATE"; }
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
[ $rc = 0 ] && grep -q "applied" "$TMP/b1" && vo_only -60 && ok "after a clean shutdown and a new boot: applied (vo -60, c)" || { bad "boot apply: exit $rc, writes $(writes)"; cat "$TMP/b1"; tail -3 "$TMP/burnerd.log"; }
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
grep -q "applied" "$TMP/b6" && vo_only -60 && ok "LACT gone: applied at the next login of this boot" || { bad "after lact"; cat "$TMP/b6"; }

echo "== the start-up profile: a PC that went down without shutting down SKIPS it once; it stays on (owner's decision 2026-11-28)"
B3=0123abcd-0000-4000-8000-000000000003 B4=0123abcd-0000-4000-8000-000000000004
st_json() {   # st_json FILE: the service's status answer
    python3 -I - "$SOCK" >"$1" 2>&1 <<'PYEOF'
import json, socket, sys
s = socket.socket(socket.AF_UNIX); s.settimeout(30); s.connect(sys.argv[1]); s.sendall(b'{"method":"status"}\n')
print(json.dumps(json.loads(s.makefile().readline())["result"]))
PYEOF
}
svc_kill; boot "$B4"; svc_start
S startup status >"$TMP/c1" 2>&1
has "$TMP/c1" "State      ON" "after a kill of the service (no clean stop) and a new boot: still ON (not turned off)"
has "$TMP/c1" "SKIPPED once" "  ... this boot: skipped once, and why"
has "$TMP/c1" "found that the PC went down without shutting down" "  ... the status notes the unclean shutdown"
hasnt "$TMP/c1" "$B3" "  ... no boot id (a UUID) in the status text (RTM review L77 / L87)"
grep -q "^skip_boot = $B4$" "$STATE/boot-profile" && grep -q '^state = on$' "$STATE/boot-profile" && grep -q '^why = -$' "$STATE/boot-profile" && ! grep "^last = " "$STATE/boot-profile" | grep -q "$B3" \
    && ok "  ... the record: on, the skip of this boot kept (skip_boot), no reason to be off" || { bad "skip record"; cat "$STATE/boot-profile"; }
[ ! -e "$STATE/tuned" ] && ok "  ... the earlier boot's note is gone once the skip is on disk" || { bad "the tuned note stays"; cat "$STATE/tuned"; }
st_json "$TMP/c1.json"
js "$TMP/c1.json" 'd["unclean_shutdown"] == {} and d["boot_profile"]["state"] == "on" and d["boot_profile"]["skipped_this_boot"] is True and d["boot_profile"]["done_this_boot"] is False and d["boot_profile"]["why_off"] == ""' \
    && ok "  ... the status answer: unclean_shutdown {} (no boot id), skipped_this_boot true, still on" || { bad "status JSON after an unclean shutdown"; cat "$TMP/c1.json"; }
grep -q "the PC went down without a clean stop of this service" "$TMP/burnerd.log" && ! grep -q "$B3" "$TMP/burnerd.log" && grep -q "is SKIPPED in this start of the PC (it stays on)" "$TMP/burnerd.log" \
    && ok "  ... said in the service's log, without the boot id" || { bad "log lines"; grep -n "clean stop\|SKIPPED\|$B3" "$TMP/burnerd.log" | tail -5; }
: >"$WLOG"
S startup run --delay 0 >"$TMP/c2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: skipped: not applied in this start of the PC" "$TMP/c2" && grep -q "stays on" "$TMP/c2" && [ -z "$(writes)" ] \
    && ok "run: skipped (unclean-shutdown), nothing written, it stays on" || { bad "run skipped: exit $rc, writes $(writes)"; cat "$TMP/c2"; }
svc_stop; svc_start; : >"$WLOG"   # a restart of the service inside the skipped boot
S startup run --delay 0 >"$TMP/c3" 2>&1
grep -q "^burner startup run: skipped" "$TMP/c3" && [ -z "$(writes)" ] && ok "  ... a restart of the service in that boot: still skipped (the skip is on disk)" || { bad "restart in the skipped boot: writes $(writes)"; cat "$TMP/c3"; }
svc_stop; boot 0123abcd-0000-4000-8000-0000000000a1; svc_start; : >"$WLOG"   # a clean shutdown, a new boot
S startup run --delay 0 >"$TMP/c4" 2>&1
grep -q "^burner startup run: applied" "$TMP/c4" && vo_only -60 && ok "the next start after a clean shutdown: applied again (vo -60, c)" || { bad "after the skip: writes $(writes)"; cat "$TMP/c4"; }
svc_kill; boot 0123abcd-0000-4000-8000-0000000000a2; svc_start; : >"$WLOG"
S startup run --delay 0 >"$TMP/c5" 2>&1
grep -q "^burner startup run: skipped" "$TMP/c5" && [ -z "$(writes)" ] && [ "$(grep '^state = ' "$STATE/boot-profile")" = "state = on" ] && ok "unclean again: skipped again, still on" || { bad "second unclean: writes $(writes)"; cat "$TMP/c5"; }
S apply --voltage-offset -20 --yes >/dev/null 2>&1   # a change by hand in the skipped boot, then the PC goes down again
svc_kill; boot 0123abcd-0000-4000-8000-0000000000a3; svc_start; : >"$WLOG"
S startup run --delay 0 >"$TMP/c6" 2>&1
grep -q "^burner startup run: skipped" "$TMP/c6" && [ -z "$(writes)" ] && ok "  ... a change by hand in the skipped boot and another unclean end: skipped once more (never turned off by it)" || { bad "third unclean: writes $(writes)"; cat "$TMP/c6"; }
svc_kill; boot 0123abcd-0000-4000-8000-0000000000a4; svc_start; : >"$WLOG"
S startup run --delay 0 >"$TMP/c7" 2>&1
grep -q "^burner startup run: applied" "$TMP/c7" && vo_only -60 && ok "  ... an unclean end of a boot in which SRS changed nothing: not counted, applied (as before)" || { bad "unclean without a change: writes $(writes)"; cat "$TMP/c7"; }
S startup on "uv found" --yes >/dev/null 2>&1 && grep -q '^state = on$' "$STATE/boot-profile" && ok "choosing it again keeps it on" || bad "re-choose"

echo "== an apply that never ended, another card"
svc_stop; boot 0123abcd-0000-4000-8000-000000000005
sed -i 's/^applying = .*/applying = 0123abcd-0000-4000-8000-000000000005/' "$STATE/boot-profile"
svc_start
S startup status >"$TMP/e1" 2>&1
has "$TMP/e1" "began and never ended" "a record whose apply began and never ended: turned off at the service's start"
S startup on "uv found" --yes >/dev/null 2>&1
svc_stop; boot 0123abcd-0000-4000-8000-000000000006; printf '0x9999\n' >"$D0/subsystem_device"; svc_start
: >"$WLOG"
S startup run --delay 0 >"$TMP/e2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "off" "$TMP/e2" && grep -q "another card" "$TMP/e2" && [ -z "$(writes)" ] && ok "another card at the address: not written, turned off (exit 1: turned off by this run, RTM review M23)" || { bad "other card"; cat "$TMP/e2"; }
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
grep -q "^burner startup run: applied" "$TMP/h3" && vo_only -60 && ok "  ... then, at the next login of the same boot: applied" || { bad "after skips"; cat "$TMP/h3"; }
newboot FAKE_SYSFS_FAULT=reject-commit
S startup run --delay 0 >"$TMP/h4" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "^burner startup run: failed: the start-up apply failed (write-failed)" "$TMP/h4" && [ "$(bootstate)" = off ] && ok "a commit the driver rejects (writes began): failed, turned off - never recorded as applied" || { bad "reject-commit: exit $rc"; cat "$TMP/h4"; cat "$STATE/boot-profile"; }
grep -q '^applying = -$' "$STATE/boot-profile" && grep -q '^last = .*failed' "$STATE/boot-profile" && ok "  ... the record says so (no \"applying\" left behind)" || { bad "record after failure"; cat "$STATE/boot-profile"; }
S startup status >"$TMP/h4s" 2>&1
grep -q "Why off    the start-up apply failed (write-failed); the earlier values were NOT (fully) put back: use Go back to factory settings" "$TMP/h4s" \
    && ok "  ... status says what became of the card (every commit refused: the earlier values NOT put back, what to do), not only \"failed\" (RTM review M23)" || { bad "  ... status after a rejected commit"; cat "$TMP/h4s"; }
grep -q "start-up profile \"uv found\" (user $(id -u)) FAILED and is turned off: user $(id -u): gpu_apply_settings on card0 (PCI $PCI) FAILED: .*; writes: .*; set back: " "$TMP/burnerd.log" \
    && ok "  ... and the service's log has the change's own line: what was written and what was set back" || { bad "  ... the log line"; grep -n "start-up profile" "$TMP/burnerd.log" | tail -3; }
S startup on "uv found" --yes >/dev/null 2>&1
newboot FAKE_SYSFS_FAULT=commit-then-fails-once
S startup run --delay 0 >"$TMP/h4b" 2>&1; rc=$?
S startup status >"$TMP/h4bs" 2>&1
[ $rc = 1 ] && grep -q "Why off    the start-up apply failed (write-failed); the earlier values were put back (and read back)" "$TMP/h4bs" \
    && ok "a commit that reached the card and then failed (put back with a second commit): status says the earlier values were put back" || { bad "commit-then-fails-once: exit $rc"; cat "$TMP/h4b" "$TMP/h4bs"; }
# RTM fix F1 M1: that commit also moved the power limit (to the factory value, here made 290 W) and it cannot be written back: the
# record never says "put back"
S startup on "uv found" --yes >/dev/null 2>&1
printf '290000000\n' >"$H0/power1_cap_default"
newboot FAKE_SYSFS_FAULT=commit-then-fails-once,commit-resets-cap,reject-cap
S startup run --delay 0 >"$TMP/h4p" 2>&1; rc=$?
S startup status >"$TMP/h4ps" 2>&1
[ $rc = 1 ] && grep -q "Why off    the start-up apply failed (write-failed); the earlier values were NOT (fully) put back" "$TMP/h4ps" && ! grep -q "were put back (and read back)" "$TMP/h4ps" \
    && ok "RTM fix F1 M1: the commit also moved the power limit and it cannot be written back: the start-up record says NOT (fully) put back" || { bad "F1 M1 start-up record: exit $rc"; cat "$TMP/h4p" "$TMP/h4ps"; }
printf '304000000\n' >"$H0/power1_cap"; printf '304000000\n' >"$H0/power1_cap_default"
S startup on "uv found" --yes >/dev/null 2>&1
newboot FAKE_SYSFS_FAULT=commit-then-fails
S startup run --delay 0 >"$TMP/h4c" 2>&1; rc=$?
S startup status >"$TMP/h4cs" 2>&1
[ $rc = 1 ] && grep -q "Why off    the start-up apply failed (write-failed); the earlier values were NOT (fully) put back: use Go back to factory settings" "$TMP/h4cs" \
    && ok "  ... and when putting them back failed too: status says they were NOT put back, and what to do" || { bad "commit-then-fails: exit $rc"; cat "$TMP/h4c" "$TMP/h4cs"; }
S startup on "uv found" --yes >/dev/null 2>&1
newboot
fixture 0 1100 1250 304   # a core clock offset another program left in the table, outside the driver's range
S startup run --delay 0 >"$TMP/h5" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "^burner startup run: off: the start-up apply was refused (foreign-value)" "$TMP/h5" && [ -z "$(writes)" ] && [ "$(bootstate)" = off ] && ok "a value another program left in the card's table (foreign-value, before any write): turned off, nothing written" || { bad "foreign"; cat "$TMP/h5"; }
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
S startup run --delay 0 >"$TMP/h8" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: off" "$TMP/h8" && [ -z "$(writes)" ] && ok "  ... nothing applied until it is turned on again (off already: exit 0)" || { bad "after kill"; cat "$TMP/h8"; }

echo "== triple check: at login \"checked\" must hold for the card as it is then (startup run asks the service only then)"
fixture 0 0 1250 304
S startup on "uv found" --yes >/dev/null 2>&1
newboot
fixture 0 100 1250 304   # +100 MHz (inside every limit) set by another program; "uv found" was checked at +0 MHz
: >"$WLOG"
S startup run --delay 0 >"$TMP/k1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q '^burner startup run: skipped: "uv found" counts as not checked now: the card.s core clock offset is +100 MHz, but the search that checked this profile ran at +0 MHz' "$TMP/k1" \
    && [ -z "$(writes)" ] && [ "$(bootstate)" = on ] && ok "a clock offset above the search's on the card at login: skipped (said, exit 0), nothing sent, the start-up profile stays on" || { bad "login skip: exit $rc"; cat "$TMP/k1"; }
fixture 0 0 1250 304; : >"$WLOG"
mv "$P/uv-found.json" "$TMP/uv-found.keep"
S startup run --delay 0 >"$TMP/k2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q '^burner startup run: skipped: the start-up profile "uv found" is not among your profiles any more' "$TMP/k2" && [ -z "$(writes)" ] && [ "$(bootstate)" = on ] \
    && ok "  ... the profile file gone: skipped too (SRS cannot check what it was checked with)" || { bad "  ... file gone: exit $rc"; cat "$TMP/k2"; }
mv "$TMP/uv-found.keep" "$P/uv-found.json"
S startup run --delay 0 >"$TMP/k3" 2>&1
grep -q "^burner startup run: applied" "$TMP/k3" && vo_only -60 && ok "  ... back as it was searched: applied in the same boot (the skips did not use the boot up)" || { bad "  ... apply after the skips"; cat "$TMP/k3"; }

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

# ---------------------------------------------------------------------------------------------------------------------
# The phase 7 triple check (design 7.n): what three reviewers found without a test.
: >"$WLOG"
HERE=$(cd "$(dirname "$0")" && pwd)
UEV=$TMP/uevents
# a kernel device event, as the kernel sends it after amdgpu recovered a card (NUL written as |)
reset_ev() { printf 'change@/devices/pci0000:00/0000:00:01.1/%s/drm/card0|ACTION=change|DEVPATH=/devices/pci0000:00/0000:00:01.1/%s/drm/card0|SUBSYSTEM=drm|WEDGED=%s|PID=4242|TASK=kwin_wayland\n' "${1:-$PCI}" "${1:-$PCI}" "${2:-none}" >>"$UEV"; }
newboot() { svc_stop; : >"$UEV"; nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"; svc_start "$@"; }   # a clean shutdown, a new boot (no old events)
waitstate() { for i in $(seq 1 60); do [ "$(bootstate)" = "$1" ] && return 0; sleep 0.05; done; return 1; }
raw() {   # raw REQUEST-JSON...: one line per answer: "ok CODE-or-OUTCOME"
    python3 -I - "$SOCK" "$@" <<'PYEOF'
import json, socket, sys
for req in sys.argv[2:]:
    s = socket.socket(socket.AF_UNIX); s.settimeout(30); s.connect(sys.argv[1]); s.sendall((req + "\n").encode())
    b = b""
    while not b.endswith(b"\n"):
        c = s.recv(65536)
        if not c: break
        b += c
    a = json.loads(b)
    r = a.get("result") or {}
    bp = r.get("boot_profile", "absent")
    print(a["ok"], a.get("code") or r.get("outcome"), "bp=" + ("null" if bp is None else "absent" if bp == "absent" else "%s yours=%s" % (bp["name"], bp["yours"])))
PYEOF
}
IDS='"pci":"0000:0c:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678"'

echo "== triple check: a GPU reset the kernel reports after the start-up apply turns the start-up profile off"
fixture 0 0 1250 304
newboot   # (a boot in which no start-up apply wrote to the card: RTM review L78 counts one before it was chosen again)
S startup on "uv again" --yes >/dev/null 2>&1
reset_ev "$PCI"; sleep 0.4
[ "$(bootstate)" = on ] && ok "a reset in the boot it was only CHOSEN in (not applied): it stays on" || bad "reset after choosing turned it off"
newboot
S startup run --delay 0 >"$TMP/g1" 2>&1
grep -q "^burner startup run: applied" "$TMP/g1" && vo_only -60 && grep -q "^applied_boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/boot-profile" \
    && ok "applied; the record notes the boot it was applied in" || { bad "apply before the reset"; cat "$TMP/g1" "$STATE/boot-profile"; }
reset_ev 0000:44:00.0; sleep 0.4
[ "$(bootstate)" = on ] && ok "a reset of ANOTHER card: it stays on" || bad "another card's reset turned it off"
reset_ev "$PCI"
waitstate off && ok "the kernel reports a reset of ITS card after the apply: TURNED OFF" || { bad "the reset did not turn it off"; cat "$STATE/boot-profile"; }
S startup status >"$TMP/g2" 2>&1
has "$TMP/g2" "TURNED OFF" "  ... status says so"
has "$TMP/g2" "the kernel reported a reset of the graphics card" "  ... and why"
newboot; : >"$WLOG"
S startup run --delay 0 >"$TMP/g3" 2>&1
grep -q "^burner startup run: off" "$TMP/g3" && [ -z "$(writes)" ] && ok "after a CLEAN shutdown and a new boot: still off, nothing written (before: applied again at every boot)" || { bad "next boot after a reset"; cat "$TMP/g3"; }
echo "== RTM review L78: chosen again in the boot it was applied in (Stop using / Use at start-up, a rename): a later reset still turns it off"
S startup on "uv again" --yes >/dev/null 2>&1
newboot; S startup run --delay 0 >"$TMP/l78a" 2>&1
grep -q "^burner startup run: applied" "$TMP/l78a" || { bad "L78: the apply"; cat "$TMP/l78a"; }
S startup off >/dev/null 2>&1; S startup on "uv again" --yes >/dev/null 2>&1
grep -q "^applied_boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/boot-profile" && [ "$(bootstate)" = on ] \
    && ok "off and on again after the apply in this boot: the new record knows the card was applied to in this boot" || { bad "L78 record"; cat "$STATE/boot-profile"; }
sleep 0.5; reset_ev "$PCI"
waitstate off && ok "  ... a GPU reset later in that boot: TURNED OFF (before: the guard was blind for the rest of the boot)" || { bad "L78: the reset did not turn it off"; cat "$STATE/boot-profile"; }
sleep 0.5
S startup on "uv again" --yes >/dev/null 2>&1
newboot; S startup run --delay 0 >"$TMP/l78b" 2>&1
grep -q "^burner startup run: applied" "$TMP/l78b" || { bad "L78 restart: the apply"; cat "$TMP/l78b"; }
grep -q "^boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/applied-card" && [ "$(stat -c %a "$STATE/applied-card")" = 600 ] \
    && ok "the start-up apply notes the card in the state folder (applied-card, 0600, with this boot's id)" || { bad "L78 note file"; ls -l "$STATE"; cat "$STATE/applied-card"; }
S startup off >/dev/null 2>&1
svc_stop; : >"$UEV"; svc_start   # a restart of the service in the same boot, after the record was cleared
S startup on "uv again" --yes >/dev/null 2>&1
grep -q "^applied_boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/boot-profile" && ok "  ... cleared, the service restarted in that boot, chosen again: the guard still knows the apply" || { bad "L78 after a restart"; cat "$STATE/boot-profile"; }
sleep 0.5; reset_ev "$PCI"
waitstate off && ok "  ... and a GPU reset then turns it off (the owner's call 2026-11-28: kept across a restart of the service)" || { bad "L78: reset after a restart"; cat "$STATE/boot-profile"; }
# the boot id (a UUID) of the applied-card note stays in the root-only state folder: never in the service's log, the
# status answer, burner status or burner startup status (the owner's rule; RTM review L77 / L87 / L78)
S startup status >"$TMP/l78s" 2>&1; S status >"$TMP/l78t" 2>&1; S status --json >"$TMP/l78j" 2>&1; S events --json >"$TMP/l78e" 2>&1
python3 -I "$HERE/burnerd-client.py" ask "$SOCK" '{"method":"status"}' >"$TMP/l78a.json" 2>&1
[ -s "$TMP/burnerd.log" ] && [ -s "$TMP/l78s" ] && [ -s "$TMP/l78t" ] && [ -s "$TMP/l78j" ] && grep -q '"ok":true' "$TMP/l78a.json" && grep -q "0123abcd-0000-4000-8000" "$STATE/applied-card" \
    && ! grep -q "0123abcd-0000-4000-8000" "$TMP/burnerd.log" "$TMP/l78s" "$TMP/l78t" "$TMP/l78j" "$TMP/l78e" "$TMP/l78a.json" \
    && ok "  ... no boot id in the service's log, the status answer, burner status (text and JSON), burner events or startup status" || { bad "L78: a boot id is shown"; grep -l "0123abcd-0000-4000-8000" "$TMP/burnerd.log" "$TMP/l78s" "$TMP/l78t" "$TMP/l78j" "$TMP/l78a.json"; }
sleep 0.5
S startup on "uv again" </dev/null >"$TMP/g4" 2>&1
has "$TMP/g4" "TURNED the start-up profile \"uv again\" OFF: the kernel reported a reset" "turning it on again shows first why the service turned it off"
S startup on "uv again" --yes >/dev/null 2>&1
newboot; S startup run --delay 0 >/dev/null 2>&1
svc_stop; : >"$UEV"; svc_start   # the service restarted inside the boot: it still knows the profile was applied in it
reset_ev "$PCI" rebind
waitstate off && ok "after a restart of the service in that boot, a GPU that needs recovery (WEDGED=rebind): turned off too" || { bad "wedged after a restart"; cat "$STATE/boot-profile"; }
sleep 0.5   # (the service writes nothing, and SRS asks for nothing, for a moment after a reset: 200 ms in this test)
S startup on "uv again" --yes >"$TMP/g5" 2>&1 || { bad "turning it on again after the reset"; cat "$TMP/g5"; }

newboot; S startup run --delay 0 >/dev/null 2>&1
printf 'LOST\n' >>"$UEV"
printf 'remove@/devices/pci0000:00/0000:00:01.1/%s/drm/card0|ACTION=remove|DEVPATH=/devices/pci0000:00/0000:00:01.1/%s/drm/card0|SUBSYSTEM=drm\n' "$PCI" "$PCI" >>"$UEV"
for i in $(seq 1 60); do grep -q "could not deliver some device events" "$TMP/burnerd.log" && grep -q "the removal of the graphics card at PCI $PCI" "$TMP/burnerd.log" && break; sleep 0.05; done
grep -q "could not deliver some device events" "$TMP/burnerd.log" && grep -q "the removal of the graphics card at PCI $PCI" "$TMP/burnerd.log" && sleep 0.3 && [ "$(bootstate)" = on ] \
    && ok "lost device events and a removed card after an apply (both seen by the service): the start-up profile stays ON (only a reported reset turns it off)" || { bad "lost events / a removed card"; cat "$STATE/boot-profile"; tail -4 "$TMP/burnerd.log"; }
sleep 0.5
newboot FAKE_SYSFS_DELAY_MS=2500
S startup run --delay 0 >"$TMP/g6" 2>&1 & HP=$!
for i in $(seq 1 100); do grep -q "^applying = 0123" "$STATE/boot-profile" 2>/dev/null && break; sleep 0.05; done
reset_ev "$PCI"   # the kernel reports a reset of the card WHILE the start-up apply writes
wait $HP
waitstate off && grep -q '^applying = -$' "$STATE/boot-profile" && grep -q "reset" "$STATE/boot-profile" \
    && ok "a reset reported DURING the start-up apply: the profile ends turned off, whatever the apply answered ($(sed -n 's/^burner startup run: \([a-z-]*\).*/\1/p' "$TMP/g6" | head -1))" || { bad "a reset during the apply"; cat "$TMP/g6" "$STATE/boot-profile"; }
sleep 0.5
newboot; : >"$WLOG"
S startup run --delay 0 >"$TMP/g7" 2>&1
grep -q "^burner startup run: off" "$TMP/g7" && [ -z "$(writes)" ] && ok "  ... and the next boot writes nothing" || { bad "next boot after a reset during the apply: writes $(writes)"; cat "$TMP/g7"; }
S startup on "uv again" --yes >/dev/null 2>&1
# (F3 Q1) the reset ends the write itself: with a 5 s quiet wait the commit after the reset is refused ("not written: the
#  kernel reported a GPU reset"), so the apply fails - its reason must still be the reset, never only "write-failed"
BD_QUIET_MS=5000 newboot FAKE_SYSFS_DELAY_MS=1500
S startup run --delay 0 >"$TMP/g8" 2>&1 & HP=$!
for i in $(seq 1 100); do grep -q "^applying = 0123" "$STATE/boot-profile" 2>/dev/null && break; sleep 0.05; done
reset_ev "$PCI"
wait $HP
waitstate off && grep -q "^burner startup run: failed" "$TMP/g8" && grep -q '^why = the kernel reported a reset of the graphics card while the start-up profile was being applied' "$STATE/boot-profile" \
    && ok "a reset that ends the start-up apply's write: failed, turned off, and the reason recorded is the reset (not only the write's error)" || { bad "a reset that ends the write"; cat "$TMP/g8" "$STATE/boot-profile"; }
sleep 0.5
newboot
S startup on "uv again" --yes >/dev/null 2>&1

echo "== triple check: two start-up requests at once, SIGTERM during an apply, a restart inside a boot"
newboot FAKE_SYSFS_DELAY_MS=1500
( raw '{"method":"apply_boot_profile"}' >"$TMP/k1" 2>&1 ) & K1=$!
sleep 0.4
raw '{"method":"apply_boot_profile"}' '{"method":"clear_boot_profile"}' "{\"method\":\"set_boot_profile\",$IDS,\"name\":\"x\",\"voltage_offset_mv\":-50}" >"$TMP/k2" 2>&1
wait $K1
# (the made-up driver holds its lock while it "writes", so a request may also be let in only after the apply: then it is
#  answered "already" / done in order. Never a second "applied", never a second set of writes)
grep -q "^True applied" "$TMP/k1" && sed -n 1p "$TMP/k2" | grep -q "^False busy\|^True already" && ! grep -q "applied" "$TMP/k2" && vo_only -60 \
    && ok "two applies at once: one is answered \"applied\", the other \"busy\" (or \"already\"); exactly one vo -60, c" || { bad "concurrent requests: writes $(writes)"; cat "$TMP/k1" "$TMP/k2"; }
raw '{"method":"status"}' >"$TMP/k3" 2>&1
python3 -I - "$SOCK" >"$TMP/k4" 2>&1 <<'PYEOF'
import json, socket, sys
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1]); s.sendall(b'{"method":"clear_boot_profile"}\n')
a = json.loads(s.makefile().readline()); print(a["ok"], a["result"]["outcome"])
s = socket.socket(socket.AF_UNIX); s.connect(sys.argv[1])
s.sendall(b'{"method":"set_boot_profile","pci":"0000:0c:00.0","vendor_id":"0x1002","device_id":"0x7550","subsystem_vendor_id":"0x1234","subsystem_device_id":"0x5678","name":"uv again","voltage_offset_mv":-60}\n')
a = json.loads(s.makefile().readline()); print(a["ok"], a["result"]["outcome"], a["result"]["boot_profile"]["yours"])
PYEOF
grep -qx "True cleared" "$TMP/k4" && grep -qx "True set True" "$TMP/k4" && ok "the answer of set_boot_profile says the record is the asker's (\"yours\": true)" || { bad "set answer"; cat "$TMP/k4"; }
newboot FAKE_SYSFS_DELAY_MS=4000
S startup run --delay 0 >"$TMP/k5" 2>&1 & HP=$!
for i in $(seq 1 100); do grep -q "^applying = 0123" "$STATE/boot-profile" 2>/dev/null && break; sleep 0.05; done
kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=; wait $HP
grep -q "^burner startup run: applied" "$TMP/k5" && grep -q '^applying = -$' "$STATE/boot-profile" && grep -q "clean = 1" "$STATE/tuned" && vo_only -60 \
    && ok "SIGTERM during an apply: the change is finished and answered, \"applying\" is cleared, the stop is noted as clean" || { bad "SIGTERM during an apply: writes $(writes)"; cat "$TMP/k5" "$STATE/boot-profile" "$STATE/tuned"; }
: >"$UEV"; svc_start   # the same boot: a restart of the service
S startup run --delay 0 >"$TMP/k6" 2>&1
grep -q "already" "$TMP/k6" && grep -q "clean = 0" "$STATE/tuned" && [ -z "$(writes)" ] && ok "a restart inside the boot: \"already\", and the note says not clean again (clean = 0)" || { bad "restart inside a boot"; cat "$TMP/k6" "$STATE/tuned"; }

echo "== triple check: a state folder that cannot be written (the unclean-shutdown guard would be blind)"
newboot
chmod 500 "$STATE"
S startup run --delay 0 >"$TMP/w1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: skipped" "$TMP/w1" && grep -q "state-unwritable\|state folder" "$TMP/w1" && [ -z "$(writes)" ] && ok "the start-up apply: skipped (the state folder cannot be written), nothing written" || { bad "run with a read-only state: exit $rc, writes $(writes)"; cat "$TMP/w1"; }
S apply --voltage-offset -20 --yes >"$TMP/w2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "state folder" "$TMP/w2" && [ -z "$(writes)" ] && [ ! -e "$STATE/tuned" ] && ok "a change by hand while a start-up profile is ON: refused (state-unwritable), nothing written (before: written, guard blind)" || { bad "apply with a read-only state: exit $rc, writes $(writes)"; cat "$TMP/w2"; }
S restore stock --yes >"$TMP/w3" 2>&1; rc=$?
[ $rc = 0 ] && writes | grep -q "^r|c" && ok "  ... \"Go back to factory settings\" still works" || { bad "restore stock with a read-only state: exit $rc, writes $(writes)"; cat "$TMP/w3"; }
chmod 700 "$STATE"; : >"$WLOG"
S startup off >/dev/null 2>&1
rm -f "$STATE/tuned"; chmod 500 "$STATE"
S apply --voltage-offset -20 --yes >"$TMP/w4" 2>&1; rc=$?
[ $rc = 0 ] && vo_only -20 && ok "  ... with NO start-up profile kept there is nothing to guard: the change goes ahead as before" || { bad "apply without a start-up profile: exit $rc, writes $(writes)"; cat "$TMP/w4"; }
chmod 700 "$STATE"
fixture 0 0 1250 304
S startup on "uv again" --yes >/dev/null 2>&1
newboot; S startup run --delay 0 >/dev/null 2>&1; svc_kill   # applied, then the PC "went down without shutting down"
nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"; : >"$UEV"
chmod 500 "$STATE"; svc_start; : >"$WLOG"
S startup run --delay 0 >"$TMP/w5" 2>&1
[ -z "$(writes)" ] && ! grep -q "^burner startup run: applied" "$TMP/w5" && ok "an unclean shutdown found while the state folder cannot be written: nothing is applied in that start" || { bad "unclean + read-only state: writes $(writes)"; cat "$TMP/w5"; }
grep -q "^burner startup run: skipped" "$TMP/w5" && [ "$(bootstate)" = on ] && ! grep -q "^skip_boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/boot-profile" \
    && ok "  ... skipped in memory (the record could not be written; it says on and has no skip)" || { bad "unclean + read-only state: the skip"; cat "$TMP/w5" "$STATE/boot-profile"; }
svc_stop; svc_start; : >"$WLOG"   # a restart while the folder still cannot be written (the skip is not on disk)
S startup run --delay 0 >"$TMP/w5b" 2>&1
grep -q "^burner startup run: skipped" "$TMP/w5b" && [ -z "$(writes)" ] && grep -q "clean = 0" "$STATE/tuned" && ok "  ... a restart of the service in that boot: the kept note of the earlier boot skips it again" || { bad "restart, skip lost: writes $(writes)"; cat "$TMP/w5b" "$STATE/tuned"; }
chmod 700 "$STATE"   # the folder takes writes again while the service still runs; then a change in this boot
S restore stock --yes >"$TMP/w6" 2>&1; rc=$?
[ $rc = 0 ] && [ "$(bootstate)" = on ] && grep -q "^skip_boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/boot-profile" && grep -q "^boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$STATE/tuned" \
    && ok "  ... the skip is written as soon as the folder takes it (at the next request), before this boot's own note replaces the earlier one" || { bad "the skip was not written: exit $rc"; cat "$TMP/w6" "$STATE/boot-profile" "$STATE/tuned"; }
newboot; : >"$WLOG"
S startup run --delay 0 >"$TMP/w7" 2>&1
[ "$(bootstate)" = on ] && grep -q "^burner startup run: applied" "$TMP/w7" && vo_only -60 && ok "  ... so after a change, a CLEAN stop and a new boot it is applied again (skipped only once)" || { bad "after the skip with a read-only folder: writes $(writes)"; cat "$TMP/w7" "$STATE/boot-profile"; ls -l "$STATE"; tail -5 "$TMP/burnerd.log"; }
S startup on "uv again" --yes >/dev/null 2>&1
chmod 500 "$STATE"
S startup off >"$TMP/w8" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "could not be removed from the GPU service's state folder" "$TMP/w8" && [ ! -e "$AS" ] && ok "Stop using at start-up while the record cannot be removed: said (exit 1), turned off in the service, the autostart entry removed" || { bad "startup off with a read-only state: exit $rc"; cat "$TMP/w8"; }
S startup run --delay 0 >"$TMP/w9" 2>&1
grep -q "^burner startup run: off" "$TMP/w9" && ok "  ... nothing is applied meanwhile (off)" || { bad "run after a clear that could not be written"; cat "$TMP/w9"; }
chmod 700 "$STATE"
S startup status >/dev/null 2>&1
[ "$(bootstate)" = off ] && ok "  ... and the record on disk says off as soon as the folder takes it (before: gone from memory, \"on\" on disk for the next restart)" || { bad "the cleared record is still on on disk"; cat "$STATE/boot-profile"; }
S startup off >/dev/null 2>&1; [ ! -e "$STATE/boot-profile" ] && ok "  ... asked again: removed" || bad "the record could not be removed afterwards"

echo "== triple check: a record below the suggested floor is never applied (tested again at the apply)"
S startup on "uv again" --yes >/dev/null 2>&1
newboot; svc_stop
sed -i 's/^vo = .*/vo = -120/' "$STATE/boot-profile"
svc_start
raw '{"method":"apply_boot_profile"}' >"$TMP/f1" 2>&1
grep -q "^True off" "$TMP/f1" && [ -z "$(writes)" ] && [ "$(bootstate)" = off ] && grep -q "not one a start-up profile may hold" "$STATE/boot-profile" && ok "a record with -120 mV (root's file, edited): off, nothing written" || { bad "record below the floor: writes $(writes)"; cat "$TMP/f1" "$STATE/boot-profile"; }
S startup off >/dev/null 2>&1

echo "== triple check: another user's start-up profile; srs-burnerd --remove --user while the service runs"
svc_stop; ME=$(id -u)
printf 'allowed_uids = %s, 4242\nagreement = 1\n' "$ME" >"$CONF"
rec() { printf '# x\nuid = %s\npci = %s\nids = 1002 7550 1234 5678\nname = mine\nvo = -60\nsclk = -\nmclk = -\npower = -\nstate = on\nwhy = -\ndone_boot = -\napplied_boot = -\napplying = -\nlast = -\nset_at = 1764000000\n' "$ME" "$PCI" >"$STATE/boot-profile"; chmod 600 "$STATE/boot-profile"; }
rec
: >"$UEV"; svc_start SRS_BURNERD_TEST_PEER_UID=4242
raw '{"method":"status"}' "{\"method\":\"set_boot_profile\",$IDS,\"name\":\"theirs\",\"voltage_offset_mv\":-50}" '{"method":"clear_boot_profile"}' '{"method":"apply_boot_profile"}' >"$TMP/v1" 2>&1
[ "$(grep -c '^False not-yours' "$TMP/v1")" = 3 ] && [ -z "$(writes)" ] && grep -q "^vo = -60$" "$STATE/boot-profile" && ok "another allowed user cannot replace, remove or trigger it (not-yours three times), nothing written" || { bad "another user's record"; cat "$TMP/v1"; }
SRS_BURNERD_CONFIG=$CONF SRS_BURNERD_STATE=$STATE SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/sc.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent \
    "$BD" --remove --user "$(id -un)" >"$TMP/v2" 2>&1; rc=$?
[ $rc = 0 ] && [ ! -e "$STATE/boot-profile" ] && grep -q "^allowed_uids = 4242" "$CONF" && ok "--remove --user: the user is off the list and their record file is gone" || { bad "--remove --user: exit $rc"; cat "$TMP/v2" "$CONF"; }
raw '{"method":"status"}' "{\"method\":\"set_boot_profile\",$IDS,\"name\":\"theirs\",\"voltage_offset_mv\":-50}" >"$TMP/v3" 2>&1
sed -n 1p "$TMP/v3" | grep -q "bp=null" && sed -n 2p "$TMP/v3" | grep -q "^True set bp=theirs yours=True" && grep -q "^uid = 4242$" "$STATE/boot-profile" \
    && ok "the RUNNING service has dropped it too: status shows none, and the other user can choose their own (before: not-yours until a restart)" || { bad "the running service kept the removed record"; cat "$TMP/v3"; }
raw '{"method":"clear_boot_profile"}' >/dev/null 2>&1
svc_stop; printf 'allowed_uids = %s, 4242\nagreement = 1\n' "$ME" >"$CONF"; rec; : >"$UEV"; svc_start SRS_BURNERD_TEST_PEER_UID=4242
printf 'allowed_uids = 4242\nagreement = 1\n' >"$CONF"   # the user taken off the list by hand: the record file is still there
raw '{"method":"status"}' >"$TMP/v4" 2>&1
grep -q "bp=null" "$TMP/v4" && [ ! -e "$STATE/boot-profile" ] && grep -q "may no longer use this service" "$TMP/burnerd.log" && ok "a record whose user is no longer on the list is nobody's: dropped (memory and file), said in the log" || { bad "orphan record"; cat "$TMP/v4"; }
svc_stop; printf 'allowed_uids = %s, 4242\nagreement = 1\n' "$ME" >"$CONF"; rec
sed -i "s/^applied_boot = .*/applied_boot = $(cat "$R/proc/sys/kernel/random/boot_id")/" "$STATE/boot-profile"   # applied in this boot
: >"$UEV"; svc_start SRS_BURNERD_TEST_PEER_UID=4242
printf 'allowed_uids = 4242\nagreement = 1\n' >"$CONF"; rm -f "$STATE/boot-profile"   # what --remove --user does
reset_ev "$PCI"
for i in $(seq 1 60); do grep -c "reports a GPU reset of the graphics card at PCI $PCI" "$TMP/burnerd.log" | grep -qv '^0$' && break; sleep 0.05; done; sleep 0.4
[ ! -e "$STATE/boot-profile" ] && ok "a GPU reset after --remove --user: the removed record is NOT written back by the turn-off" || { bad "the reset wrote the removed record back"; cat "$STATE/boot-profile"; }
svc_stop
printf 'allowed_uids = %s\nagreement = 1\n' "$ME" >"$CONF"
newboot

echo "== triple check: the [START-UP] mark compares the values; --replace and rename of the start-up profile"
S startup on "uv again" --yes >/dev/null 2>&1
S profile rename "uv again" "typed 250W" >"$TMP/m1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "exists already" "$TMP/m1" && [ "$(bootstate)" = on ] && [ -f "$AS" ] && ok "a rename onto a name that exists: refused BEFORE the start-up profile is turned off (it stays on)" || { bad "rename clash: exit $rc"; cat "$TMP/m1"; }
S profile rename "uv again" "uv renamed" >"$TMP/m2" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "was your start-up profile: it is turned off now" "$TMP/m2" && [ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && [ -f "$P/uv-renamed.json" ] \
    && ok "renaming the start-up profile on the command line: turned off first (no record, no autostart entry)" || { bad "rename of the start-up profile: exit $rc"; cat "$TMP/m2"; }
S profile rename "uv renamed" "uv again" >/dev/null 2>&1
S startup on "uv again" --yes >/dev/null 2>&1
S profile save "uv again" --replace --voltage-offset -100 --yes >"$TMP/m3" 2>&1; rc=$?
S profile list >"$TMP/m4" 2>&1
[ $rc = 0 ] && grep -q "was your start-up profile: it is turned off now" "$TMP/m3" && [ ! -e "$STATE/boot-profile" ] && [ ! -e "$AS" ] && ! grep -q "START-UP" "$TMP/m4" \
    && ok "save --replace over the start-up profile: start-up is turned off first (before: [START-UP] beside values the service does not apply)" || { bad "--replace of the start-up profile: exit $rc"; cat "$TMP/m3" "$TMP/m4"; }
S profile delete "uv again" --yes >/dev/null 2>&1
S profile import-result undervolt-20261125-101010-x --name "uv again" --yes >/dev/null 2>&1
S startup on "uv again" --yes >/dev/null 2>&1
python3 -I - "$P/uv-again.json" <<'PYEOF'
import json, sys
d = json.load(open(sys.argv[1])); d["values"] = {"voltage_offset_mv": -50}; json.dump(d, open(sys.argv[1], "w"))
PYEOF
S profile list >"$TMP/m5" 2>&1; S profile show "uv again" --json >"$TMP/m6" 2>&1
grep -A1 "^uv again" "$TMP/m5" | grep -q "START-UP profile of this name has OTHER values" && ! grep -q "\[START-UP\]" "$TMP/m5" && js "$TMP/m6" 'd["startup"].startswith("no - but") and "-60 mV" in d["startup"]' \
    && ok "a file edited by hand after it was chosen: NOT marked [START-UP]; it says the service keeps other values (-60 mV)" || { bad "the mark by values"; cat "$TMP/m5" "$TMP/m6"; }
S profile delete "uv again" --yes >"$TMP/m7" 2>&1
grep -q "was your start-up profile" "$TMP/m7" && [ ! -e "$STATE/boot-profile" ] && ok "  ... deleting it still turns the start-up profile off (matched by name, not by the values)" || { bad "delete after a hand edit"; cat "$TMP/m7"; }
S profile import-result undervolt-20261125-101010-x --name "uv again" --yes >/dev/null 2>&1

echo "== triple check: burner startup run asks again while the service is not there yet"
svc_stop
t0=$(date +%s)
SRS_TEST_STARTUP_WAIT_S=2 S startup run --delay 0 >"$TMP/q1" 2>&1; rc=$?
t1=$(date +%s)
[ $rc = 1 ] && grep -q "also after asking again for about 2 s" "$TMP/q1" && [ $((t1 - t0)) -ge 2 ] && ok "no service at all: asked again for the whole wait, then exit 1 with the reason (before: one read of 0.8 s)" || { bad "run without a service: exit $rc after $((t1 - t0)) s"; cat "$TMP/q1"; }
python3 -I - "$SOCK" <<'PYEOF' &
import os, socket, sys, time
try: os.unlink(sys.argv[1])
except OSError: pass
s = socket.socket(socket.AF_UNIX); s.bind(sys.argv[1]); s.listen(8); s.settimeout(6)
end = time.time() + 5
keep = []
while time.time() < end:
    try: keep.append(s.accept()[0])     # accepts and never answers
    except OSError: break
PYEOF
LP=$!
for i in $(seq 1 40); do [ -S "$SOCK" ] && break; sleep 0.05; done
t0=$(date +%s)
SRS_TEST_STARTUP_WAIT_S=3 S startup run --delay 0 >"$TMP/q2" 2>&1; rc=$?
t1=$(date +%s)
kill $LP 2>/dev/null; wait $LP 2>/dev/null; rm -f "$SOCK"
[ $rc = 1 ] && grep -q "asking again" "$TMP/q2" && [ $((t1 - t0)) -ge 3 ] && ok "a socket that accepts but does not answer: asked again, then exit 1" || { bad "run against a silent socket: exit $rc after $((t1 - t0)) s"; cat "$TMP/q2"; }
S startup on "uv again" --yes >/dev/null 2>&1 && bad "startup on worked without a service" || true
nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"; : >"$UEV"; svc_start
S startup on "uv again" --yes >/dev/null 2>&1
svc_stop; nb=$((nb + 1)); boot "0123abcd-0000-4000-8000-0000000000$nb"
SRS_TEST_STARTUP_WAIT_S=20 S startup run --delay 0 >"$TMP/q3" 2>&1 & HP=$!
sleep 1.2
svc_start   # the service comes up late (a slow socket start at login)
wait $HP; rc=$?
[ $rc = 0 ] && grep -q "^burner startup run: applied" "$TMP/q3" && vo_only -60 && ok "a service that comes up 1.2 s late: asked again, applied (before: silently not applied until the next login)" || { bad "late service: exit $rc, writes $(writes)"; cat "$TMP/q3"; }

echo "== triple check: on a PC where LACT runs or is set to start, the start-up profile is skipped every time - said"
mkdir -p "$R/etc/systemd/system/multi-user.target.wants"; ln -s /nonexistent/lactd.service "$R/etc/systemd/system/multi-user.target.wants/lactd.service"
S startup on "uv again" --yes >"$TMP/y1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^BUT: LACT is set to start with the system on this PC: SRS's GPU service SKIPS the start-up profile every time" "$TMP/y1" && ok "startup on with LACT set to start: done, BUT it says it is skipped every time (and to use Save for LACT)" || { bad "LACT note after Done: exit $rc"; cat "$TMP/y1"; }
S startup status >"$TMP/y2" 2>&1
has "$TMP/y2" "Note       LACT is set to start" "  ... status says so too"
has "$TMP/y2" "skipped while LACT runs or is set to start" "  ... the short line names both (runs, or is set to start)"
lact_cfg; rm -rf "$XDG_DATA_HOME/srs/lact-backups"
newboot
S startup run --delay 0 >"$TMP/y4" 2>&1
grep -q "lact-skipped" "$TMP/y4" && [ ! -e "$XDG_DATA_HOME/srs/lact-backups/last" ] && ok "a run that is skipped for LACT keeps no copy of LACT's file (no change is noted for a boot without one)" || { bad "a LACT copy was kept for a skipped run"; cat "$TMP/y4"; ls "$XDG_DATA_HOME/srs/lact-backups" 2>&1; }
rm -rf "$R/etc/systemd"
S startup run --delay 0 >"$TMP/y5" 2>&1
grep -q "^burner startup run: applied" "$TMP/y5" && grep -q "^boot = 0123abcd-0000-4000-8000-0000000000$nb$" "$XDG_DATA_HOME/srs/lact-backups/last" && ok "  ... the run that applies keeps the copy first, as before every change" || { bad "no LACT copy before the apply"; cat "$TMP/y5"; ls "$XDG_DATA_HOME/srs/lact-backups" 2>&1; }
rm -rf "$R/etc/lact"; : >"$WLOG"
S startup on "uv again" --yes >"$TMP/y3" 2>&1
hasnt "$TMP/y3" "BUT: LACT" "without LACT: no such note"

echo "== triple check: a checked profile's warning says how it was checked, not \"not checked\""
S profile apply "uv again" </dev/null >"$TMP/z1" 2>&1
has "$TMP/z1" "From a checked profile. Checked: SRS GPU Burnin (vulkan)" "profile apply of a checked profile: the warning says how it was checked"
hasnt "$TMP/z1" "has not been checked on your card" "  ... and no longer \"This value has not been checked on your card\""
S profile apply "typed 250W" </dev/null >"$TMP/z2" 2>&1
has "$TMP/z2" "has not been checked on your card" "an unchecked profile: still \"not checked\""
S apply --sclk-offset 100 </dev/null 2>&1 | tr -s '\n ' ' ' >"$TMP/z3"
has "$TMP/z3" "the card then starts at factory settings, unless you chose a start-up profile (it is applied again after login)" "a warning's \"To undo\" names the start-up profile (a power-off does not undo it)"
tr -s '\n ' ' ' <"$TMP/z1" >"$TMP/z4"
has "$TMP/z4" "(a start-up profile, if you chose one, is turned off after that)" "  ... and the voltage warning's too (hold the power button)"

echo "== triple check: Save for LACT tests every value as if LACT did not run - also while LACT runs"
fixture 0 0 1250 304; lact_cfg; lact_run
rm -rf "$LX"
S profile save-for-lact "uv again" --lact-name run-ok --yes >"$TMP/L1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "^        voltage_offset: -60$" "$LX/run-ok.yaml" && ok "LACT running, a good profile (-60 mV): written" || { bad "export while LACT runs: exit $rc"; cat "$TMP/L1"; }
grep -q "SRS tested these values against this card's ranges and SRS's own limits" "$LX/run-ok.yaml" && ! grep -q "allow these values" "$LX/run-ok.yaml" && grep -q "Not yet tried with a real LACT" "$LX/run-ok.yaml" \
    && ok "  ... the file's comment says what was tested (and that a real LACT was not tried)" || { bad "the file's comment"; cat "$LX/run-ok.yaml"; }
S profile save "deep 300" --voltage-offset -300 --yes >/dev/null 2>&1
S profile save "over 50" --voltage-offset -10 --yes >/dev/null 2>&1
python3 -I - "$P/over-50.json" <<'PYEOF'
import json, sys
d = json.load(open(sys.argv[1])); d["values"] = {"voltage_offset_mv": 50}; json.dump(d, open(sys.argv[1], "w"))
PYEOF
S profile save "watts 100000" --power-limit 100000 --yes >/dev/null 2>&1
S profile save "clock 600" --sclk-offset 600 --yes >/dev/null 2>&1
S profile save "clock 400" --sclk-offset 400 --yes >/dev/null 2>&1
lx() {   # lx PROFILE CODE WHAT: with made-up LACT running, the export must be refused with that code and write nothing
    S profile save-for-lact "$1" --lact-name "x-$2" --yes >"$TMP/Lx" 2>&1; rc=$?
    [ $rc = 1 ] && grep -q "SRS does not write these values into a LACT entry ($2)" "$TMP/Lx" && [ ! -e "$LX/x-$2.yaml" ] && ok "LACT running, $3: refused ($2), nothing written" || { bad "export of $1: exit $rc"; cat "$TMP/Lx"; }
}
lx "deep 300" out-of-range "-300 mV (outside the card's range)"
lx "too deep" below-floor "-150 mV (below SRS's floor; before: written, with \"SRS's limits allow these values\")"
lx "over 50" out-of-range "+50 mV (a raised voltage)"
lx "watts 100000" out-of-range "100000 W"
lx "power 330" needs-confirmation "330 W (above the 304 W factory limit: never more power; before: written after a plain yes)"
has "$TMP/Lx" "SRS never hands another program more power than" "  ... and it says why"
lx "clock 600" needs-confirmation "+600 MHz (above the suggested limit of +500)"
S profile save-for-lact "clock 400" --lact-name clk-ok --yes >/dev/null 2>&1 && grep -q "^          0: 400$" "$LX/clk-ok.yaml" && ok "  ... +400 MHz (at or below the suggested limit): written" || bad "export of +400 MHz"
printf 'suspended\n' >"$D0/power/runtime_status"
lx "uv again" asleep "the card asleep (its ranges cannot be read)"
printf 'active\n' >"$D0/power/runtime_status"
fixture 0 1100 1250 304; lact_cfg; lact_run   # a core clock offset outside the range sits in the card's table (LACT's, say)
S profile save-for-lact "uv again" --lact-name foreign --yes >"$TMP/L2" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "SRS does not write these values into a LACT entry (foreign-value)" "$TMP/L2" && grep -q "SRS does not know whether the card keeps that value beside the profile's own when LACT switches to it" "$TMP/L2" && [ ! -e "$LX/foreign.yaml" ] \
    && ok "a value outside SRS's limits that the profile does not name sits in the card's table: refused too (foreign-value), with the way out" || { bad "export with a foreign value: exit $rc"; cat "$TMP/L2"; }
fixture 0 0 1250 304; lact_cfg
for n in true null 456; do
    S profile save-for-lact "uv again" --lact-name $n --yes >/dev/null 2>&1; rc=$?
    [ $rc = 0 ] && grep -q "^  '$n':\$" "$LX/$n.yaml" || bad "LACT name $n: exit $rc"
done
ok "LACT names YAML would read as true, null or a number are written in quotes"
python3 -I -c 'import sys
n = "n" * 64
open(sys.argv[1], "a").write("".join("  p%03d:\n    gpus: {}\n" % i for i in range(150)).join(["profiles:\n", "  %s:\n    gpus: {}\n" % n]))' "$TMP/many.yaml"
{ printf 'version: 5\ndaemon:\n  log_level: info\n'; cat "$TMP/many.yaml"; } >"$R/etc/lact/config.yaml"
for n in p149 $(printf 'n%.0s' $(seq 1 64)); do
    S profile save-for-lact "uv again" --lact-name $n --yes >"$TMP/L3" 2>&1; rc=$?
    [ $rc = 1 ] && grep -q "LACT already has a profile named" "$TMP/L3" || { bad "LACT's ${#n}-character name $n not found: exit $rc"; cat "$TMP/L3"; }
done
ok "LACT's 150th profile name and a 64-character name are found: refused (before: only the first 64 names, cut to 63 characters)"
printf 'version: 5\r\ndaemon:\r\n  x: 1\r\nprofiles:\r\n  Game:\r\n    gpus: {}\r\n' >"$R/etc/lact/config.yaml"
S profile save-for-lact "uv again" --lact-name Game --yes >"$TMP/L4" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "not written the way LACT writes" "$TMP/L4" && [ ! -e "$LX/Game.yaml" ] && ok "LACT's file with Windows line ends: SRS cannot tell the names - refused, nothing written (before: \"Game\" written despite the clash)" || { bad "CRLF: exit $rc"; cat "$TMP/L4"; }
printf 'version: 5\ndaemon:\n  x: 1\nprofiles: {Game: {gpus: {}}}\n' >"$R/etc/lact/config.yaml"
S profile save-for-lact "uv again" --lact-name Game --yes >"$TMP/L5" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "not written the way LACT writes" "$TMP/L5" && [ ! -e "$LX/Game.yaml" ] && ok "LACT's file with flow-style profiles: refused too" || { bad "flow style: exit $rc"; cat "$TMP/L5"; }
rm -rf "$R/etc/lact"; lact_stop
ln -s "$TMP/elsewhere.yaml" "$LX/link.yaml"
S profile save-for-lact "uv again" --lact-name link --yes >"$TMP/L6" 2>&1; rc=$?
[ $rc = 1 ] && [ ! -e "$TMP/elsewhere.yaml" ] && ok "a symbolic link where the new file would go: refused, nothing written through it" || { bad "symlink as the export file: exit $rc"; cat "$TMP/L6"; }
rm -f "$LX/link.yaml"

echo "== triple check: Tux Burner profiles of another card model, with a raised voltage, with fractions"
TB2=$TMP/tb2; mkdir -p "$TB2"
tbf() { printf '{"format_version": 1, "profile_id": "%s", "profile_source": "auto-uv-final", "gpu_identity": {"name": "%s", "pci_bus_id": "0000:0c:00.0"%s}, "amd": {"voltage_offset_mv": %s, "sclk_offset_mhz": 0}}\n' "$1" "$2" "$3" "$4" >"$TB2/auto-uv-profile-$1.json"; }
tbf othermodel "Radeon RX 7900 XTX" ', "pci_device_id": "0x744c1002"' -100
tbf othershort "Radeon RX 7900 XTX" ', "pci_device_id": "0x744c"' -100
tbf noid "Made-Up" '' -40
tbf positive "Made-Up" ', "pci_device_id": "0x75501002"' 50
tbf fraction "AMD Navi 48 [Radeon RX 9070/9070 XT/9070 GRE]" ', "pci_device_id": "0x75501002"' -50.9
S profile import-tux-burner --dir "$TB2" --yes >"$TMP/T1" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "Imported 1 profile" "$TMP/T1" && [ ! -e "$P/tb-othermodel.json" ] && [ ! -e "$P/tb-othershort.json" ] && [ ! -e "$P/tb-noid.json" ] && [ ! -e "$P/tb-positive.json" ] \
    && ok "only the profile made for this card model is imported" || { bad "tux import of other models: exit $rc"; cat "$TMP/T1"; ls "$P"; }
has "$TMP/T1" "auto-uv-profile-othermodel.json: it was made for another card model (\"Radeon RX 7900 XTX\", PCI id 1002:744c; the card at that address now is 1002:7550) - skipped" "  ... another model at the card's address: skipped, with both ids (before: bound to the present card)"
has "$TMP/T1" "auto-uv-profile-noid.json: it does not say which card model it was made for" "  ... a file that does not name its card model: skipped"
has "$TMP/T1" "auto-uv-profile-positive.json: its voltage offset is positive (+50 mV, a raised voltage)" "  ... a raised voltage: skipped (before: it became a profile)"
js "$P/tb-fraction.json" 'd["values"] == {"voltage_offset_mv": -50} and d["card"]["device_id"] == "0x7550" and d["card"]["subsystem_device_id"] == "0x5678"' \
    && ok "  ... -50.9 mV is cut toward 0 to -50 (before: rounded deeper, to -51); the card's name differing from SRS's does not matter" || { bad "fraction"; cat "$P/tb-fraction.json"; }

echo "== triple check: folders that cannot be written, symbolic links, more than 200 profiles, odd files"
S startup off >/dev/null 2>&1
mkdir -p "$XDG_CONFIG_HOME/autostart"; chmod 500 "$XDG_CONFIG_HOME/autostart"
S startup on "uv again" --yes >"$TMP/A1" 2>&1; rc=$?
[ $rc = 1 ] && grep -q "autostart entry could not be written" "$TMP/A1" && [ ! -e "$STATE/boot-profile" ] && ok "an autostart folder that cannot be written: exit 1, and the service was told to forget the profile again" || { bad "read-only autostart folder: exit $rc"; cat "$TMP/A1"; }
chmod 700 "$XDG_CONFIG_HOME/autostart"
ln -s "$TMP/elsewhere.desktop" "$AS"
S startup on "uv again" --yes >"$TMP/A2" 2>&1; rc=$?
[ $rc = 1 ] && [ ! -e "$TMP/elsewhere.desktop" ] && [ ! -e "$STATE/boot-profile" ] && ok "a symbolic link as the autostart entry: not written through, nothing kept" || { bad "symlink as the autostart entry: exit $rc"; cat "$TMP/A2"; }
rm -f "$AS"
S startup on "uv again" --yes >/dev/null 2>&1
grep -q "^Exec=.* burner startup run --delay 30$" "$AS" && ! grep -q "X-GNOME-Autostart-Delay" "$AS" && ok "the autostart entry has ONE delay (run --delay 30), no second one for GNOME" || { bad "the autostart entry's delay"; cat "$AS"; }
S startup off >/dev/null 2>&1
# the odd files first, on their own: with the 203 bulk files as well, which 200 are read depends on the folder's order
# (4.2.1: a fresh Ubuntu container listed them after the first 200, and they were not looked at)
ln -s "$P/uv-again.json" "$P/alink.json"; mkfifo "$P/afifo.json"; cp "$P/uv-again.json" "$P/wrong-name.json"
timeout 20 "$BIN" burner profile list >"$TMP/B0" 2>"$TMP/B1e"
grep -q "could not be read as a profile" "$TMP/B1e" && ok "a symbolic link, a FIFO and a copied file under another name in the folder: no hang, counted as not readable" || { bad "odd files"; cat "$TMP/B1e"; }
python3 -I - "$P" <<'PYEOF'
import json, os, sys
d = json.load(open(os.path.join(sys.argv[1], "uv-again.json")))
for i in range(203):
    d["name"] = "bulk %03d" % i
    f = os.path.join(sys.argv[1], "bulk-%03d.json" % i)
    json.dump(d, open(f, "w")); os.chmod(f, 0o600)
PYEOF
timeout 20 "$BIN" burner profile list >"$TMP/B1" 2>"$TMP/B1e"; rc=$?
[ $rc = 0 ] && grep -q "more profile files\? in that folder w\(as\|ere\) not read: SRS lists at most 200 profiles" "$TMP/B1e" && ok "more than 200 profile files: the first 200 are listed and it SAYS how many were not read (before: silently left out)" || { bad "list of many: exit $rc"; cat "$TMP/B1e"; }
rm -f "$P"/bulk-*.json "$P/alink.json" "$P/afifo.json" "$P/wrong-name.json"

svc_stop
grep -q "AddressSanitizer\|runtime error" "$TMP/burnerd.log" && { bad "the service's test build reported a sanitizer error"; grep -m3 "AddressSanitizer\|runtime error" "$TMP/burnerd.log"; } || ok "no sanitizer report from the service"
srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "burner-profile-test: ALL OK" || echo "burner-profile-test: SOME FAILED"
exit $fail
