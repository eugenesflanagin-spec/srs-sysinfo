#!/usr/bin/env bash
# tests/burner-expert-test.sh - SRS Burner's expert pages on the command line (SRS 3.0), on a made-up "/" only
# (tests/expert-fixture.sh): "burner vrm" prints its large warning FIRST, every time (also when the expert pages are off
# and it then refuses, and before --json), "burner expert status / on / off", and what the three pages detect from the
# fixture files - the firmware version and file date, the fact table, the firmware's I2C buses by name, the board's VRM
# sensors, a patched kernel (the debug folder read now, srs-root's list, root only), the driver's power details, a
# sleeping card never read. Every page command runs under strace: NO /dev/i2c* path is ever named (the fixture has bait
# files there), no module call, no program but sysreport-search itself, no file opened for writing, no socket. A positive
# control proves the check catches an open of the bait.
#
#   tests/burner-expert-test.sh SYSREPORT-SEARCH
#
# SAFETY: throw-away HOME and XDG folders, a private runtime folder, SRS_TESTING=1 with the made-up "/", no GPU service
# (a socket path that does not exist), no window. Never the real /sys, /dev or any device; nothing is run as root.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}
[ -x "$SRS" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
command -v strace >/dev/null || { echo "  skip  no strace"; exit 0; }
SRS=$(cd "$(dirname "$SRS")" && pwd)/$(basename "$SRS")
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srse.XXXXXX") || exit 2
chmod 700 "$TMP"
cleanup() { chmod -R u+rwX "$TMP" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qF -- "$2" "$1" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
# the same on the text joined into one line (the command line wraps its paragraphs at 100 columns)
hasj() { tr '\n' ' ' <"$1" | tr -s ' ' | grep -qF -- "$2" && ok "$3" || { bad "$3 (no '$2')"; sed 's/^/        /' "$1" | head -40; }; }
hasnt() { grep -qF -- "$2" "$1" && { bad "$3 ('$2' is there)"; grep -nF -- "$2" "$1" | head -5 | sed 's/^/        /'; } || ok "$3"; }

export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
mkdir -p "$XDG_CONFIG_HOME/srs"
. "$HERE/private-runtime.sh" "$TMP"
. "$HERE/expert-fixture.sh"
R=$TMP/root
ini_on()  { printf '[SRSDEF]\nTheme=Light\nExpert GPU Pages=1, 2026-11-27\nGPU Tuning Agreement=1, 2026-11-25\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
ini_off() { printf '[SRSDEF]\nTheme=Light\nGPU Tuning Agreement=1, 2026-11-25\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R
B() { "$SRS" burner "$@"; }
# T NAME ARGS...: the command under strace (its environment is strace's: only sysreport-search is started)
T() { local n=$1; shift; strace -f -qq -o "$TMP/st-$n.txt" -e trace=%file,%process,%network,init_module,finit_module,delete_module "$SRS" burner "$@"; }
# the no-I2C proof of one trace; $3 = a fixture file it must have read (so the trace is real)
proof() {
    local t=$TMP/st-$1.txt what=$2 must=$3 n
    [ -s "$t" ] || { bad "$what: strace wrote nothing (the check would prove nothing)"; return; }
    if [ -n "$must" ]; then grep -qF "$must" "$t" && ok "$what: strace saw it read ${must#"$R"} (the trace is real)" || bad "$what: no read of $must in the trace"; fi
    grep -E '"[^"]*/dev/i2c' "$t" >"$TMP/hits" && bad "$what: a /dev/i2c* path was used: $(head -2 "$TMP/hits")" || ok "$what: no call named a /dev/i2c* path (the bait $R/dev/i2c-4 is there)"
    grep -E '(^|[ )])(init_module|finit_module|delete_module)\(' "$t" >"$TMP/hits" && bad "$what: a module call: $(head -2 "$TMP/hits")" || ok "$what: no module load or unload call"
    n=$(grep -cE 'execve(at)?\(' "$t")
    if [ "$n" -ge 1 ] && ! grep -E 'execve(at)?\(' "$t" | grep -vqF "execve(\"$SRS\""; then ok "$what: no program started (every execve is sysreport-search itself: $n)"
    else bad "$what: another program was started: $(grep -E 'execve' "$t" | grep -vF "execve(\"$SRS\"" | head -3)"; fi
    grep -E 'open(at|at2)?\(.*O_(WRONLY|RDWR|CREAT|TRUNC)' "$t" >"$TMP/hits" && bad "$what: a file opened for writing: $(head -2 "$TMP/hits")" || ok "$what: no file opened for writing"
    grep -E '(^|[ )])(connect|socket)\(' "$t" | grep -v '= -1 E' >"$TMP/hits" && [ -s "$TMP/hits" ] && bad "$what: a socket: $(head -2 "$TMP/hits")" || ok "$what: no socket (SRS's GPU service is not asked)"
}

echo "== the no-I2C check catches what it must (positive control)"
ex_fixture "$R" "$HOME"
strace -f -qq -o "$TMP/st-control.txt" -e trace=%file,%process sh -c ': < "$1"; /usr/bin/true' sh "$R/dev/i2c-4"
grep -qE '"[^"]*/dev/i2c' "$TMP/st-control.txt" && ok "an open of the bait $R/dev/i2c-4 is seen by the check" || bad "the check does not see an open of the bait"
[ "$(grep -cE 'execve(at)?\(' "$TMP/st-control.txt")" -ge 2 ] && ok "a second program is seen by the check" || bad "the check does not see a second program"

echo "== burner vrm with the expert pages OFF: the warning first, then a refusal"
ini_off
B vrm >"$TMP/o1" 2>"$TMP/e1"; rc=$?
[ $rc = 2 ] && ok "exit 2 (the expert pages are off)" || bad "exit $rc"
[ "$(head -1 "$TMP/o1")" = "==== Power stages (VRM): read this first ====" ] && ok "the very first line printed is the warning's title" || bad "first line: $(head -1 "$TMP/o1")"
has "$TMP/o1" "SRS never talks to the VRM" "  ... the warning in full"
has "$TMP/e1" "the expert GPU pages are off" "  ... then: off, how to turn them on"
hasnt "$TMP/o1" "detection only" "  ... and no page"
B expert clock-limits >"$TMP/o2" 2>"$TMP/e2"; rc=$?
[ $rc = 2 ] && grep -q "expert GPU pages are off" "$TMP/e2" && ok "burner expert clock-limits, off: refused (exit 2)" || bad "clock-limits off: exit $rc"
B expert power-details >/dev/null 2>&1; [ $? = 2 ] && ok "burner expert power-details, off: refused (exit 2)" || bad "power-details off"
B expert >"$TMP/o3" 2>&1; has "$TMP/o3" "The expert GPU pages are OFF for you" "burner expert (status): off"

echo "== burner expert on / off (a terminal and I ACCEPT)"
B expert on </dev/null >"$TMP/o4" 2>&1; rc=$?
[ $rc = 2 ] && has "$TMP/o4" "needs a terminal" "on without a terminal: exit 2, needs a terminal" || bad "on, no terminal: exit $rc"
has "$TMP/o4" "GPU tuning is at your own risk" "  ... shows the agreement again"
has "$TMP/o4" "The expert pages." "  ... with one more paragraph"
tty() { script -qec "$(printf '%q ' "$SRS" burner "$@")" /dev/null <<<"$TTYIN" >"$TMP/tty.out" 2>&1; }
TTYIN="i accept" tty expert on; rc=$?
[ $rc = 1 ] && grep -q "Not accepted" "$TMP/tty.out" && ok "other words typed (i accept): not accepted (exit 1)" || { bad "wrong words: exit $rc"; cat "$TMP/tty.out"; }
grep -q "Expert GPU Pages" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && bad "the setting was stored" || ok "  ... nothing stored"
TTYIN="I ACCEPT" tty expert on; rc=$?
[ $rc = 0 ] && grep -q "^Expert GPU Pages=1, 20" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q "^GPU Tuning Agreement=1, 2026-11-25" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q "^Theme=Light" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "I ACCEPT typed: on (SRSDEF.ini \"Expert GPU Pages=1, <date>\"), the other settings kept" || { bad "on: exit $rc"; cat "$TMP/tty.out" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
B expert >"$TMP/o5" 2>&1; has "$TMP/o5" "The expert GPU pages are ON for you" "burner expert (status): on"
B expert off >/dev/null 2>&1 && ! grep -q "Expert GPU Pages" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q "^GPU Tuning Agreement=1" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "burner expert off: the setting removed, the agreement kept" || bad "expert off"
printf '[SRSDEF]\nExpert GPU Pages=7, 2026-11-27\n' >| "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
B expert clock-limits >/dev/null 2>&1; [ $? = 2 ] && ok "an unknown version of the setting counts as off" || bad "version 7 counted as on"

echo "== burner vrm with the expert pages ON: the warning first, then the page (RDNA 4 card, firmware after the change)"
ini_on
T vrm1 vrm >"$TMP/v1" 2>"$TMP/ve1"; rc=$?
[ $rc = 0 ] && ok "exit 0" || { bad "exit $rc"; cat "$TMP/ve1"; }
[ "$(head -1 "$TMP/v1")" = "==== Power stages (VRM): read this first ====" ] && ok "the very first line is the warning's title" || bad "first line: $(head -1 "$TMP/v1")"
wl=$(grep -n "^==== end of the warning ====" "$TMP/v1" | cut -d: -f1); pl=$(grep -n "^Power stages (VRM) - detection only" "$TMP/v1" | cut -d: -f1)
[ -n "$wl" ] && [ -n "$pl" ] && [ "$wl" -lt "$pl" ] && ok "the whole warning (line 1 to $wl) comes before the page (line $pl)" || bad "warning end $wl, page $pl"
for w in "What the VRM is." "SRS never talks to the VRM" "controller: this page sends nothing over I2C or SMBus" "Why other tools that do talk to it are dangerous." \
         "damage it for good" "Warranty." "Your responsibility." "This warning is shown every time you open this page."; do
    sed -n "1,${wl:-999}p" "$TMP/v1" | tr '\n' ' ' | tr -s ' ' | grep -qF -- "$w" || bad "the warning lacks '$w'"
done; ok "  ... the warning: what the VRM is, never talks to it, no I2C / SMBus, other tools' risk, damage, warranty, responsibility, every time"
has "$TMP/v1" "Radeon RX 9070 / 9070 XT / 9070 GRE (Navi 48, RDNA 4), ids 1002:7550 rev c0" "the card's name (the PCI ids list's)"
has "$TMP/v1" "Firmware block (SMU)            14.0.3" "the power-management block's IP version"
has "$TMP/v1" "Running firmware                104.80.0 (0x00685000)" "the running firmware, decoded"
has "$TMP/v1" "amdgpu/smu_14_0_3.bin - found at /lib/firmware/amdgpu/smu_14_0_3.bin.zst, dated 2026-10-22" "the firmware file and its date (stat only)"
has "$TMP/v1" "graphics 30 C, SoC 31 C, memory 31 C" "the regulators' temperatures from gpu_metrics"
has "$TMP/v1" "AMDGPU SMU 0 (i2c-4), AMDGPU SMU 1 (i2c-5) - the driver lists them; SRS never opens them" "the firmware's I2C buses: names only, in order"
hasnt "$TMP/v1" "PIIX4" "  ... not the board's own SMBus adapter"
hasj "$TMP/v1" "closed the path to the regulator chips since late 2025. Your firmware file is dated 2026-10-22, after that change, which suggests that the firmware on this system has the change too" "the plain-words verdict (suggests, not claims)"
hasj "$TMP/v1" "A file's date is when it was packaged or copied, not how old the firmware inside it is" "  ... with the file date's caveat"
hasj "$TMP/v1" "SRS cannot confirm it without asking the chip, which it never does" "  ... and that SRS cannot confirm it"
hasj "$TMP/v1" "smu_14_0_2.bin got the same update, which was not separately confirmed" "  ... 14.0.2 hedged"
hasj "$TMP/v1" "b8ee4087" "  ... the facts, with their source (the linux-firmware commit)"
hasj "$TMP/v1" "issue 4735" "  ... the bug report"
hasj "$TMP/v1" "MP2868A" "  ... the controller fpsflow's notes expect"
has "$TMP/v1" "not known to SRS (finding out would mean asking the chip, which SRS never does)" "the card's controller: not known"
has "$TMP/v1" "Radeon RX 7900 XT / 7900 XTX / 7900 GRE (Navi 31, RDNA 3)" "the sleeping RDNA 3 card"
has "$TMP/v1" "the card is powered down to save energy: nothing more of it is read" "  ... asleep: nothing beyond its ids read"
hasj "$TMP/v1" "The card is asleep (powered down to save energy), so SRS read nothing of it beyond its ids" "  ... said plainly, no facts claimed"
has "$TMP/v1" "NVIDIA graphics card, ids 10de:2684" "the NVIDIA card"
hasj "$TMP/v1" "SRS has no facts about this card's regulator chips" "  ... no facts"
has "$TMP/v1" "Made-Up Boards Inc. MU-X870 TEST" "the board (DMI)"
has "$TMP/v1" "VRM sensor: VRM                 45.0 C (asusec, read only)" "the board's VRM temperature (hwmon)"
has "$TMP/v1" "VRM sensor: VRM HS              1200 RPM (asusec, read only)" "  ... and its VRM fan"
hasnt "$TMP/v1" "Composite" "  ... only sensors labelled VRM"
hasnt "$TMP/v1" "CPU   " "  ... not the CPU sensor"
hasj "$TMP/v1" "SRS contains no code that writes to a regulator" "the method explained, and why SRS does not offer it"
grep -iE "(path|bus|chips?) (is|are) (open|reachable)|can reach the regulator chips through" "$TMP/v1" | grep -viE "no program can reach|whether the path is open" >"$TMP/claims"
[ -s "$TMP/claims" ] && bad "a claim that the path is open: $(head -2 "$TMP/claims")" || ok "nothing ever says the path is open or reachable"
proof vrm1 "burner vrm" "$R/sys/class/drm/card0/device/fw_version/smc_fw_version"
grep -E "$R/sys/class/drm/card1/device/(gpu_metrics|fw_version|ip_discovery|hwmon|i2c)" "$TMP/st-vrm1.txt" >"$TMP/hits" && bad "a file of the sleeping card was opened: $(head -1 "$TMP/hits")" || ok "the sleeping card: none of its gpu_metrics, fw_version, ip_discovery or hwmon files was opened (only its ids)"
grep -F "$R/lib/firmware/amdgpu/smu_14_0_3.bin.zst" "$TMP/st-vrm1.txt" | grep -qE 'open(at)?\(' && bad "a firmware file was opened" || ok "the firmware file was only looked at (stat), never opened"

echo "== variants: firmware before the change, an override in updates/, firmware_class.path, no file"
EX_FW=old ex_fixture "$R" "$HOME"; B vrm >"$TMP/v2" 2>&1
hasj "$TMP/v2" "dated 2025-11-11, before the November 2025 change. SRS does not test whether the path is open" "old firmware: said, and SRS does not test it"
EX_FW=updates ex_fixture "$R" "$HOME"; B vrm >"$TMP/v3" 2>&1
has "$TMP/v3" "found at /lib/firmware/updates/amdgpu/smu_14_0_3.bin, dated 2025-06-20" "an override in /lib/firmware/updates wins (the kernel's order)"
EX_FW=custom ex_fixture "$R" "$HOME"; B vrm >"$TMP/v4" 2>&1
has "$TMP/v4" "found at /opt/fw/amdgpu/smu_14_0_3.bin.xz, dated 2025-01-02" "firmware_class.path's folder first, a .xz file"
EX_KICKER=1 ex_fixture "$R" "$HOME"; B vrm >"$TMP/vk" 2>&1
has "$TMP/vk" "Radeon AI PRO R9700 (Navi 48, RDNA 4), ids 1002:7551 rev c8" "a 0x7551 rev c8 card (the PCI ids list's name)"
has "$TMP/vk" "amdgpu/smu_14_0_3_kicker.bin - found at /lib/firmware/amdgpu/smu_14_0_3_kicker.bin.zst" "  ... its firmware: the kicker file"
hasj "$TMP/vk" "That file did not get the November 2025 change" "  ... which did not get the November 2025 change"
hasj "$TMP/vk" "So SRS does not know whether the path is closed on this card" "  ... so: not known"
sed -n '/^Graphics card card0/,/^Graphics card card1/p' "$TMP/vk" | grep -q "In plain words" && bad "  ... a verdict was given for the kicker card" || ok "  ... no closed / open verdict for it"
EX_FW=none ex_fixture "$R" "$HOME"; B vrm >"$TMP/v5" 2>&1
has "$TMP/v5" "amdgpu/smu_14_0_3.bin - not found under /lib/firmware" "no file: not found"
hasj "$TMP/v5" "SRS could not find the firmware file to date it" "  ... said plainly"

echo "== burner vrm --json: the warning on standard error first, and the object's first member"
ex_fixture "$R" "$HOME"
T json vrm --json >"$TMP/j1" 2>"$TMP/je1"; rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc"
[ "$(head -1 "$TMP/je1")" = "==== Power stages (VRM): read this first ====" ] && ok "standard error starts with the warning" || bad "stderr: $(head -1 "$TMP/je1")"
python3 -I -c '
import json, sys
t = open(sys.argv[1]).read()
d = json.loads(t)
assert t.startswith("{\"warning\":"), "warning first"
assert "SRS never talks to the VRM controller" in d["warning"]
assert d["read_only"] is True and d["i2c_traffic"] == "none" and d["expert_pages"] is True
c = d["cards"][0]
assert c["firmware_running"] == "104.80.0" and c["firmware_block"] == "14.0.3" and c["facts"] == "rdna4" and c["firmware_after_nov_2025"] is True
assert [b["name"] for b in c["firmware_i2c_buses"]] == ["AMDGPU SMU 0", "AMDGPU SMU 1"] and all(b["opened"] is False for b in c["firmware_i2c_buses"])
assert d["cards"][1]["asleep"] is True and d["cards"][1]["facts"] == "asleep" and d["cards"][1]["firmware_running"] is None
assert d["board"]["sensors"][0]["label"] in ("VRM", "VRM HS")
' "$TMP/j1" && ok "the JSON: warning first, read only, no I2C traffic, the card, its buses (never opened), the sleeping card, the board" || { bad "json"; head -c 600 "$TMP/j1"; }
proof json "burner vrm --json" "$R/sys/class/drm/card0/device/fw_version/smc_fw_version"
B expert vrm >"$TMP/v6" 2>&1; [ "$(head -1 "$TMP/v6")" = "==== Power stages (VRM): read this first ====" ] && ok "burner expert vrm: the same, the warning first" || bad "expert vrm first line"
B vrm --help >"$TMP/v7" 2>&1; has "$TMP/v7" "It ALWAYS prints its large warning first" "burner vrm --help says the warning comes first"
B vrm --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "a wrong option: exit 2" || bad "wrong option"

echo "== burner expert clock-limits: the patched kernel's two files"
EX_DBG=closed ex_fixture "$R" "$HOME"
T clk1 expert clock-limits >"$TMP/c1" 2>&1
has "$TMP/c1" "Debug folder                    only root can open it" "root-only debug folder: said"
has "$TMP/c1" "card0 (PCI 0000:03:00.0)        not known (only root can look)" "  ... the card: not known"
hasj "$TMP/c1" "Not known? the kernel's debug folder can be read only by root. Run as root (in the menu, one password) lets SRS look once" "  ... Run as root lets SRS look; the page never asks for root itself"
has "$TMP/c1" "not an AMD card: the patch is for the amdgpu driver" "  ... the NVIDIA card: not for it"
hasj "$TMP/c1" "raises the driver's own highest clock level to 160 %" "the patch's side effect is said"
has "$TMP/c1" "Kernel                          7.4.0-made-up" "the kernel's release"
proof clk1 "clock-limits" "$R/proc/sys/kernel/osrelease"
EX_DBG=patched ex_fixture "$R" "$HOME"; T clk2 expert clock-limits >"$TMP/c2" 2>&1
has "$TMP/c2" "patched kernel: amdgpu_soft_min_sclk and amdgpu_soft_min_max_sclk are there (looked now)" "an open debug folder with both files: patched (looked now)"
grep -E 'open(at)?\(.*amdgpu_soft_min' "$TMP/st-clk2.txt" >"$TMP/hits" && bad "a patch file was opened: $(head -1 "$TMP/hits")" || ok "  ... the two files were never opened (stat only; they are mode 000 here)"
proof clk2 "clock-limits (patched)" "$R/sys/kernel/debug/dri/0/name"
EX_DBG=stock ex_fixture "$R" "$HOME"; B expert clock-limits >"$TMP/c3" 2>&1
has "$TMP/c3" "not patched: neither file is there (looked now)" "an open debug folder without them: not patched"
EX_DBG=closed EX_ROOTDATA=1 ex_fixture "$R" "$HOME"; B expert clock-limits >"$TMP/c4" 2>&1
has "$TMP/c4" "patched kernel: amdgpu_soft_min_max_sclk is there (from the last Run as root)" "srs-root's list: patched, from the last Run as root"
has "$TMP/c4" "there (from the last Run as root: Thu Nov 26 10:00:00 UTC 2026) - from before this start of the PC: a kernel installed since then may differ" "  ... with its date, and that it is from before this start of the PC"
has "$TMP/c4" "card1 (PCI 0000:0b:00.0)        not patched: neither file is there (from the last Run as root)" "  ... the other card: not patched"
B expert clock-limits --json >"$TMP/c5" 2>&1
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
c = d["cards"]
assert d["debug_folder"] == "root only" and d["root_data"] is True and d["root_data_before_this_boot"] is True
assert c[0]["looked"] == "root data" and c[0]["amdgpu_soft_min_max_sclk"] is True and c[0]["amdgpu_soft_min_sclk"] is False and c[0]["patched"] is True
assert c[2]["amd"] is False and c[2]["patched"] is None
' "$TMP/c5" && ok "clock-limits --json" || { bad "clock-limits json"; cat "$TMP/c5"; }
EX_DBG=closed EX_ROOTDATA=1 EX_BTIME=1700000000 ex_fixture "$R" "$HOME"; B expert clock-limits >"$TMP/c7" 2>&1
hasnt "$TMP/c7" "from before this start of the PC" "a list from after this start of the PC: no such note"
EX_DBG=none ex_fixture "$R" "$HOME"; B expert clock-limits >"$TMP/c6" 2>&1
has "$TMP/c6" "not there (debugfs is not mounted)" "no debug folder at all: said"

echo "== burner expert power-details: what limits the card, the limits, never a sleeping card"
ex_fixture "$R" "$HOME"
T pwr1 expert power-details >"$TMP/p1" 2>&1; rc=$?
[ $rc = 0 ] && ok "exit 0" || bad "exit $rc"
has "$TMP/p1" "Limited by now                  nothing holds it back" "limited by (the firmware's bits)"
has "$TMP/p1" "Power PPT                       draws 27 W now; limit 374 W (factory 304 W; the driver allows 212 W .. 374 W)" "the power limit, factory, range, draw"
has "$TMP/p1" "Temperature junction            29 C now; critical mark 110 C; emergency mark 115 C" "the temperatures and their marks"
has "$TMP/p1" "Power profile                   3D_FULL_SCREEN" "the active power profile"
has "$TMP/p1" "Core clock level now            1: 836Mhz *" "the active clock level"
has "$TMP/p1" "temperature_vrgfx           : 30 C" "the full gpu_metrics"
has "$TMP/p1" "the card is powered down to save energy: not read, so it stays asleep" "the sleeping card: not read"
has "$TMP/p1" "shown for AMD cards in this version" "the NVIDIA card: not in this version"
proof pwr1 "power-details" "$R/sys/class/drm/card0/device/gpu_metrics"
grep -E "$R/sys/class/drm/card1/device/(gpu_metrics|hwmon|pp_)" "$TMP/st-pwr1.txt" >"$TMP/hits" && bad "the sleeping card's files were read: $(head -1 "$TMP/hits")" || ok "  ... none of the sleeping card's sensor or power files was touched"
B expert power-details --pci 0000:03:00.0 --json >"$TMP/p2" 2>&1
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
assert len(d["cards"]) == 1
c = d["cards"][0]
assert c["pci"] == "0000:03:00.0" and c["read"] is True and c["limited_by"] == "nothing holds it back"
assert c["power"][0]["label"] == "PPT" and abs(c["power"][0]["limit_w"] - 374) < 1 and abs(c["power"][0]["factory_w"] - 304) < 1
assert c["power_profile"] == "3D_FULL_SCREEN" and "temperature_vrgfx" in c["gpu_metrics"]
' "$TMP/p2" && ok "power-details --pci --json: only that card, its values" || { bad "power json"; head -c 800 "$TMP/p2"; }
B expert power-details --pci 0000:99:00.0 >/dev/null 2>&1; [ $? = 2 ] && ok "--pci with no such card: exit 2" || bad "--pci unknown"
B expert power-details --pci nonsense >/dev/null 2>&1; [ $? = 2 ] && ok "--pci with a bad address: exit 2" || bad "--pci bad"

echo "== srs-root's list for the clock floor / ceiling page: names only"
blk=$(sed -n '/BEGIN dri-debugfs/,/END dri-debugfs/p' "$HERE/../srs-root.sh")
[ -n "$blk" ] && ok "srs-root.sh has the block that lists the two names" || bad "no dri-debugfs block in srs-root.sh"
printf '%s\n' "$blk" | grep -qE '(cat|dd|od|head|tail|tee|printf|echo [^"]*>) *"\$d/\$n"|> *"\$d|modprobe|i2c' && bad "the block reads, writes or loads something" || ok "  ... it only tests (-e) the two names in the debug folder: no read, no write, no module"
bash -n "$HERE/../srs-root.sh" && ok "srs-root.sh still parses (bash -n)" || bad "srs-root.sh does not parse"
# the block itself, run as this user on the made-up debug folder (its paths pointed into the made-up root), then read back
EX_DBG=patched ex_fixture "$R" "$HOME"
mkdir -p "$HOME/.cache/srs/root"
{ echo 'set -u'; echo 'log() { echo "srs-root: $*"; }'
  printf '%s\n' "$blk" | sed -e "s|/sys/kernel/debug/dri|$R/sys/kernel/debug/dri|g" -e "s|/sys/class/drm/|$R/sys/class/drm/|g"; } >"$TMP/blk.sh"
( cd "$HOME/.cache/srs/root" && strace -f -qq -o "$TMP/st-blk.txt" -e trace=%file,%process bash "$TMP/blk.sh" ) >"$TMP/blk.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "srs-root: dri-debugfs" "$TMP/blk.out" && ok "the srs-root block ran (set -u, as this user, on the made-up debug folder)" || { bad "the block: exit $rc"; cat "$TMP/blk.out"; }
grep -qx "0000:03:00.0 amdgpu_soft_min_sclk" "$HOME/.cache/srs/root/dri-debugfs.txt" && grep -qx "0000:03:00.0 amdgpu_soft_min_max_sclk" "$HOME/.cache/srs/root/dri-debugfs.txt" \
    && ok "  ... its list names both files for the card (from the name file's dev=)" || { bad "  ... its list"; cat "$HOME/.cache/srs/root/dri-debugfs.txt"; }
grep -E 'open(at)?\(.*amdgpu_soft_min' "$TMP/st-blk.txt" >"$TMP/hits" && bad "  ... the block opened a patch file: $(head -1 "$TMP/hits")" || ok "  ... it never opened the two files (test -e only; they are mode 000 here)"
grep -E 'execve\("[^"]*/(modprobe|insmod|i2c[a-z]*)"' "$TMP/st-blk.txt" >"$TMP/hits" && bad "  ... a module or i2c tool: $(head -1 "$TMP/hits")" || ok "  ... no module or i2c tool started"
printf 'Fri Nov 27 09:00:00 UTC 2026\n' >"$HOME/.cache/srs/root/collected.txt"
chmod 000 "$R/sys/kernel/debug"
B expert clock-limits >"$TMP/c8" 2>&1
has "$TMP/c8" "patched kernel: amdgpu_soft_min_sclk and amdgpu_soft_min_max_sclk are there (from the last Run as root)" "the page reads the list the block wrote: patched (from the last Run as root)"
EX_DBG=stock ex_fixture "$R" "$HOME"; mkdir -p "$HOME/.cache/srs/root"
( cd "$HOME/.cache/srs/root" && bash "$TMP/blk.sh" ) >/dev/null 2>&1
grep -qx "0000:03:00.0 -" "$HOME/.cache/srs/root/dri-debugfs.txt" && ok "  ... on a stock kernel the block writes \"PCI -\"" || { bad "  ... stock list"; cat "$HOME/.cache/srs/root/dri-debugfs.txt"; }
chmod 000 "$R/sys/kernel/debug"
B expert clock-limits >"$TMP/c9" 2>&1
has "$TMP/c9" "not patched: neither file is there (from the last Run as root)" "  ... and the page says not patched (from the last Run as root)"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
