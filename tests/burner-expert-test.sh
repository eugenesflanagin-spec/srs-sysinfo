#!/usr/bin/env bash
# tests/burner-expert-test.sh - SRS Burner's expert pages on the command line (SRS 3.0), on a made-up "/" only
# (tests/expert-fixture.sh): "burner vrm" prints its large warning FIRST, every time (also when the expert pages are off
# and it then refuses, and before --json), "burner expert status / on / off", and what the three pages detect from the
# fixture files - the firmware version and file date, the fact table, the firmware's I2C buses by name, the board's VRM
# sensors, a patched kernel (the debug folder read now, srs-root's list, root only), the driver's power details, a
# sleeping card never read. Every page command runs under strace: NO /dev/i2c* path is ever named (the fixture has bait
# files there), no module call, no program but sysreport-search itself, no file opened for writing, no socket. A positive
# control proves the check catches an open of the bait.
# 3.0 phase 12 triple check: the warning first also before --help, a wrong option, an extra word and a bad --pci; exit 3
# when the output cannot be written (and then nothing more); a JSON error object with the pages off; an I2C-attached
# regulator controller (mp2975) and a chip on the card's own bus never read; the verdict's dates (the undo window, the
# clock's zero, the future, before 2025), 14.0.2's own words, the page-wide line only with an RX 9070 series card;
# srs-root's list as a link to the bait never followed; the debug folder named by its folders only (its "name" files
# never opened; srs-root's block too: hex addresses, each card once); a card that falls asleep between the list and its
# readings (an LD_PRELOAD stand-in flips its runtime_status) is not read; a symlinked SRSDEF.ini is never replaced; a
# strict version; kernel text made valid UTF-8 without C0 / C1 controls.
#
#   tests/burner-expert-test.sh SYSREPORT-SEARCH
#
# SAFETY: throw-away HOME and XDG folders, a private runtime folder, SRS_TESTING=1 with the made-up "/", no GPU service
# (a socket path that does not exist), no window. Never the real /sys, /dev or any device; nothing is run as root.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
export SHELL=/bin/sh   # "script" starts the login shell, and some (fish) write files into the made-up home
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
hasj "$TMP/v1" "On RX 9070 series cards (firmware block 14.0.3), linux-firmware's change of November 2025 (put back on 2025-12-01) is reported to close the path to the regulator chips. Your firmware file is dated 2026-10-22, after that, which suggests that the firmware on this system has the change too" "the plain-words verdict (reported, suggests - not claims)"
hasj "$TMP/v1" "The running firmware is 104.80.0; SRS knows no checked version number for the change, so that number cannot settle it." "  ... the running firmware named, and that it cannot settle it"
hasj "$TMP/v1" "A file's date is when it was packaged or copied, not how old the firmware inside it is" "  ... with the file date's caveat"
hasj "$TMP/v1" "SRS cannot confirm it without asking the chip, which it never does" "  ... and that SRS cannot confirm it"
hasj "$TMP/v1" "smu_14_0_2.bin was updated in the same batch (commit 4a2eda3f), but that it closes the path too was not separately confirmed" "  ... 14.0.2 hedged"
hasj "$TMP/v1" "on RX 9070 series cards firmware from late 2025 on is reported to have closed the path" "the page-wide line: only RX 9070 series, and hedged"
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
hasj "$TMP/v2" "Your firmware file is dated 2025-11-11, before it. SRS does not test whether the path is open" "old firmware: said, and SRS does not test it"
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
hasnt "$TMP/vk" "reported to have closed the path" "  ... and no page-wide line about closed firmware (no RX 9070 series card)"
EX_FW=none ex_fixture "$R" "$HOME"; B vrm >"$TMP/v5" 2>&1
has "$TMP/v5" "amdgpu/smu_14_0_3.bin - not found under /lib/firmware" "no file: not found"
hasj "$TMP/v5" "SRS could not find the firmware file to date it, so it cannot say whether this system's firmware has the change" "  ... said plainly, hedged (no closed / open claim)"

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
proof clk2 "clock-limits (patched)" "$R/sys/kernel/debug/dri/0/amdgpu_soft_min_sclk"
grep -F "$R/sys/kernel/debug/dri/" "$TMP/st-clk2.txt" | grep -E 'open(at)?\(' | grep -v 'O_DIRECTORY' >"$TMP/hits" && [ -s "$TMP/hits" ] && bad "  ... a file in the debug folder was opened: $(head -1 "$TMP/hits")" || ok "  ... nothing inside the debug folder was opened, not even its name file (the card is told by the folder's name)"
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
printf '%s\n' "$blk" | grep -qE '(cat|dd|od|head|tail|tee|sed|grep|awk|read|printf|echo [^"]*>) *[^|]*"\$d/|> *"\$d|modprobe|i2c' && bad "the block reads, writes or loads something" || ok "  ... it only tests (-e) the two names in the debug folder: no read (not even the name file), no write, no module"
bash -n "$HERE/../srs-root.sh" && ok "srs-root.sh still parses (bash -n)" || bad "srs-root.sh does not parse"
# the block itself, run as this user on the made-up debug folder (its paths pointed into the made-up root), then read back
EX_DBG=patched ex_fixture "$R" "$HOME"
mkdir -p "$HOME/.cache/srs/root"
{ echo 'set -u'; echo 'log() { echo "srs-root: $*"; }'
  printf '%s\n' "$blk" | sed -e "s|/sys/kernel/debug/dri|$R/sys/kernel/debug/dri|g" -e "s|/sys/class/drm/|$R/sys/class/drm/|g"; } >"$TMP/blk.sh"
( cd "$HOME/.cache/srs/root" && strace -f -qq -o "$TMP/st-blk.txt" -e trace=%file,%process bash "$TMP/blk.sh" ) >"$TMP/blk.out" 2>&1; rc=$?
[ $rc = 0 ] && grep -q "srs-root: dri-debugfs" "$TMP/blk.out" && ok "the srs-root block ran (set -u, as this user, on the made-up debug folder)" || { bad "the block: exit $rc"; cat "$TMP/blk.out"; }
grep -qx "0000:03:00.0 amdgpu_soft_min_sclk" "$HOME/.cache/srs/root/dri-debugfs.txt" && grep -qx "0000:03:00.0 amdgpu_soft_min_max_sclk" "$HOME/.cache/srs/root/dri-debugfs.txt" \
    && ok "  ... its list names both files for the card (its folder 0 = card0, through /sys/class/drm)" || { bad "  ... its list"; cat "$HOME/.cache/srs/root/dri-debugfs.txt"; }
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

echo "== (phase 12 triple check) the warning first, every time: also before --help, a wrong option, an extra word, a bad --pci"
ex_fixture "$R" "$HOME"
W1="==== Power stages (VRM): read this first ===="
for args in "vrm --help" "vrm -h" "vrm --bogus" "vrm extra" "vrm --pci 0000:03:00.0" "expert vrm --help" "expert vrm --bogus" "vrm --json --bogus"; do
    for st in on off; do
        [ $st = on ] && ini_on || ini_off
        # shellcheck disable=SC2086
        B $args >"$TMP/w.out" 2>"$TMP/w.err"; rc=$?
        case $args in *--json*) f=$TMP/w.err ;; *) f=$TMP/w.out ;; esac
        [ "$(head -1 "$f")" = "$W1" ] && grep -q "^==== end of the warning ====" "$f" || { bad "burner $args (pages $st): the warning is not first ($(head -1 "$f"))"; continue; }
        case $args in *--help*|*-h) [ $rc = 0 ] && grep -q "^usage: sysreport-search burner expert" "$TMP/w.out" || bad "burner $args: usage after the warning (exit $rc)" ;;
                      *) [ $rc = 2 ] && grep -q "unknown option" "$TMP/w.err" || bad "burner $args: refused after the warning (exit $rc)" ;; esac
        grep -q "^Power stages (VRM) - detection only" "$TMP/w.out" && bad "burner $args (pages $st): a page was shown"
    done
done
ok "burner vrm --help / -h / --bogus / extra / --pci, burner expert vrm --help / --bogus, --json --bogus: the warning is printed first (pages on and off), then the usage or the refusal"
[ ! -s "$TMP/w.out" ] && ok "  ... with --json the warning went to standard error and standard output stayed empty" || bad "  ... --json --bogus wrote to stdout"
B expert --help >"$TMP/w.out" 2>&1; head -1 "$TMP/w.out" | grep -q "^usage:" && ok "burner expert --help (not the VRM page): no warning, the usage" || bad "burner expert --help: $(head -1 "$TMP/w.out")"
B expert clock-limits --bogus >"$TMP/w.out" 2>&1; grep -q "$W1" "$TMP/w.out" && bad "clock-limits printed the VRM warning" || ok "burner expert clock-limits --bogus: no VRM warning (only that page has it)"

echo "== (phase 12 triple check) output that cannot be written: exit 3, and the page is not shown"
ini_on
if [ -w /dev/full ]; then
    B vrm >/dev/full 2>"$TMP/f.err"; rc=$?; [ $rc = 3 ] && ok "burner vrm >/dev/full: exit 3 (the warning could not be written)" || bad "burner vrm >/dev/full: exit $rc"
    B vrm --json >"$TMP/f.out" 2>/dev/full; rc=$?; [ $rc = 3 ] && [ ! -s "$TMP/f.out" ] && ok "burner vrm --json 2>/dev/full: exit 3 and no page (the warning on standard error failed first)" || bad "--json 2>/dev/full: exit $rc, stdout $(wc -c <"$TMP/f.out") bytes"
    B vrm --json >/dev/full 2>/dev/null; rc=$?; [ $rc = 3 ] && ok "burner vrm --json >/dev/full: exit 3" || bad "--json >/dev/full: exit $rc"
    B expert clock-limits >/dev/full 2>/dev/null; rc=$?; [ $rc = 3 ] && ok "burner expert clock-limits >/dev/full: exit 3" || bad "clock-limits >/dev/full: exit $rc"
    B expert >/dev/full 2>/dev/null; rc=$?; [ $rc = 3 ] && ok "burner expert (status) >/dev/full: exit 3" || bad "status >/dev/full: exit $rc"
else echo "  skip  /dev/full not writable"; fi
B vrm >&- 2>"$TMP/f.err"; rc=$?; [ $rc = 3 ] && ok "burner vrm >&- (standard output closed): exit 3" || bad "burner vrm >&-: exit $rc"
B vrm --json 2>&- >"$TMP/f.out"; rc=$?; [ $rc = 3 ] && [ ! -s "$TMP/f.out" ] && ok "burner vrm --json 2>&- (standard error closed): exit 3, no page" || bad "--json 2>&-: exit $rc"
find "$HOME" -type f -newer "$TMP/f.err" -exec grep -l "detection only\|read this first" {} + 2>/dev/null | grep -q . && bad "  ... the page's text went into a file" || ok "  ... and no file got the page's text (a closed output is not reused)"

echo "== (phase 12 triple check) the expert pages off and --json: one JSON object on standard output"
ini_off
for pg in vrm "expert clock-limits" "expert power-details"; do
    # shellcheck disable=SC2086
    B $pg --json >"$TMP/jo.out" 2>"$TMP/jo.err"; rc=$?
    python3 -I -c '
import json, sys
t = open(sys.argv[1]).read()
d = json.loads(t)
assert d["error"] == "expert-pages-off" and d["expert_pages"] is False, d
if sys.argv[2] == "vrm":
    assert t.startswith("{\"warning\":") and "SRS never talks to the VRM controller" in d["warning"]
' "$TMP/jo.out" "${pg##* }" && [ $rc = 2 ] && ok "burner $pg --json, pages off: exit 2, {\"error\": \"expert-pages-off\"}$([ "$pg" = vrm ] && echo ', the warning its first member')" || { bad "burner $pg --json off (exit $rc)"; head -c 300 "$TMP/jo.out"; }
done

echo "== (phase 12 triple check) a VRM-labelled chip on an I2C bus, and one on the card's own bus: never read"
ini_on
EX_I2CHW=1 ex_fixture "$R" "$HOME"
T i2c vrm >"$TMP/i1" 2>&1
has "$TMP/i1" "mp2975 (hwmon9, on an I2C bus: i2c-0)" "the mp2975 regulator controller on i2c-0 is listed as not read"
has "$TMP/i1" "ir35217 (hwmon10, on an I2C bus: i2c-4)" "  ... and the chip on the card's own I2C adapter"
hasj "$TMP/i1" "this page reads nothing of them: reading their sensors would make their drivers talk over the bus they are on" "  ... with the reason"
hasnt "$TMP/i1" "VRM temp" "  ... its labels are not shown (not read)"
hasnt "$TMP/i1" "VRM gfx" "  ... nor the card bus chip's"
hasnt "$TMP/i1" "hwmon3" "  ... the card's own sensors (amdgpu) are the card's part: not listed"
hasnt "$TMP/i1" "hwmon12" "  ... a hwmon link whose device is gone: left alone, not listed (RTM review M8: no stale or uninitialised entry)"
has "$TMP/i1" "VRM sensor: VRM                 45.0 C (asusec, read only)" "  ... the board's EC sensor is still read"
grep -E '(0-0040|4-0020)/[^"]*"' "$TMP/st-i2c.txt" | grep -E 'open(at)?\(' >"$TMP/hits" && [ -s "$TMP/hits" ] && bad "  ... a file of an I2C chip was opened: $(head -1 "$TMP/hits")" || ok "  ... strace: no file of either chip was opened (not its name, labels or readings)"
grep -E '"[^"]*(hwmon9|hwmon10|hwmon3)/[^"]+"' "$TMP/st-i2c.txt" | grep -E 'open(at)?\(' >"$TMP/hits" && [ -s "$TMP/hits" ] && bad "  ... a file under hwmon9 / hwmon10 / hwmon3 was opened: $(head -1 "$TMP/hits")" || ok "  ... nor through /sys/class/hwmon"
proof i2c "burner vrm (I2C chips)" "$R/sys/class/hwmon/hwmon7/temp1_input"
B vrm --json >"$TMP/i2.json" 2>/dev/null
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
n = d["board"]["not_read"]
assert [(x["hwmon"], x["driver"], x["device"], x["bus"], x["why"]) for x in n] == [("hwmon9", "mp2975", "0-0040", "i2c-0", "on an I2C bus"), ("hwmon10", "ir35217", "4-0020", "i2c-4", "on an I2C bus")], n   # exactly these two (M8: none of the dangling links)
assert all("VRM temp" != s["label"] and "VRM gfx" != s["label"] for s in d["board"]["sensors"])
' "$TMP/i2.json" && ok "  ... the JSON: board.not_read lists both, with driver, device, bus and why" || { bad "  ... the JSON not_read"; head -c 600 "$TMP/i2.json"; }

echo "== (RTM review L45, the owner's call 2026-11-28) a chip on USB - a power supply's, another USB device's: listed, NEVER read"
EX_PSU=1 ex_fixture "$R" "$HOME"
T usb vrm >"$TMP/p1" 2>&1
hasj "$TMP/p1" "corsair-psu (hwmon13, on USB - not read (detection only))" "the power supply on USB (corsair-psu) is listed as not read"
hasj "$TMP/p1" "a chip (hwmon14, on USB - not read (detection only))" "  ... and the other USB device"
hasnt "$TMP/p1" "vrm temp" "  ... its label is not shown (not read)"
hasnt "$TMP/p1" "38.2" "  ... nor its reading"
hasnt "$TMP/p1" "VRM pump" "  ... nor the USB device's label"
has "$TMP/p1" "45.0 C (asusec, read only)" "  ... the board's EC sensor is still read"
grep -E '"[^"]*(/usb1/|/usb3/|hwmon13|hwmon14)[^"]*"' "$TMP/st-usb.txt" | grep -E 'open(at)?\(' >"$TMP/hits" && [ -s "$TMP/hits" ] && bad "  ... a file of a USB chip was opened: $(head -1 "$TMP/hits")" || ok "  ... strace: no file of either USB chip was opened (not its name, labels or readings)"
proof usb "burner vrm (USB chips)" "$R/sys/class/hwmon/hwmon7/temp1_input"
B vrm --json >"$TMP/p1.json" 2>/dev/null
python3 -I -c '
import json, sys
d = json.load(open(sys.argv[1]))
assert [s["chip"] for s in d["board"]["sensors"]] == ["asusec", "asusec"], d["board"]["sensors"]
n = [(x["hwmon"], x["driver"], x["why"]) for x in d["board"]["not_read"]]
assert n == [("hwmon13", "corsair-psu", "on USB"), ("hwmon14", None, "on USB")], n
' "$TMP/p1.json" && ok "  ... the JSON: no USB sensor in board.sensors, both in board.not_read (why: on USB)" || { bad "  ... the JSON"; head -c 900 "$TMP/p1.json"; }

echo "== (phase 12 triple check) the firmware file's date: the undo window, dates no such file can have, 14.0.2, none"
for v in "window|2025-11-25|between the change (2025-11-19) and the day it was put back after being undone (2025-12-01), so its date does not tell whether it has the change|null|true" \
         "epoch|1970-01-01|is one no such file can have (before 2025, or later than today), so SRS cannot tell from it whether this system has the change|null|false" \
         "future|2099-01-01|is one no such file can have (before 2025, or later than today)|null|false" \
         "y2024|2024-06-01|is one no such file can have|null|false" \
         "new|2026-10-22|after that, which suggests|true|true" "old|2025-11-11|before it. SRS does not test|false|true"; do
    IFS='|' read -r fw day words after usable <<<"$v"
    EX_FW=$fw ex_fixture "$R" "$HOME"; B vrm >"$TMP/fd" 2>&1; B vrm --json >"$TMP/fd.json" 2>/dev/null
    hasj "$TMP/fd" "$words" "a file dated $day ($fw): $(echo "$words" | cut -c1-70)..."
    python3 -I -c '
import json, sys
c = json.load(open(sys.argv[1]))["cards"][0]
want = {"true": True, "false": False, "null": None}
assert c["firmware_date"] == sys.argv[2] and c["firmware_after_nov_2025"] is want[sys.argv[3]] and c["firmware_date_usable"] is want[sys.argv[4]], c
' "$TMP/fd.json" "$day" "$after" "$usable" && ok "  ... JSON: firmware_after_nov_2025 $after, firmware_date_usable $usable" || { bad "  ... the JSON for $fw"; grep -o '"firmware_[a-z_]*":[^,]*' "$TMP/fd.json" | head; }
    case $fw in window|epoch|future|y2024) grep -iE "after that, which suggests|before it\. SRS" "$TMP/fd" >/dev/null && bad "  ... a before / after verdict for a $fw date" || ok "  ... no before / after verdict" ;; esac
done
EX_IP2=1 ex_fixture "$R" "$HOME"; B vrm >"$TMP/f2" 2>&1
has "$TMP/f2" "amdgpu/smu_14_0_2.bin - found at /lib/firmware/amdgpu/smu_14_0_2.bin.zst" "a 14.0.2 card: smu_14_0_2.bin"
hasj "$TMP/f2" "For this firmware block (14.0.2) linux-firmware updated the file in the same batch as the RX 9070 series' change of November 2025 (put back on 2025-12-01), but that it closes the path to the regulator chips was not separately confirmed." "  ... its own words: the update, not confirmed to close the path"
hasj "$TMP/f2" "which suggests that the firmware on this system has the update too; whether it closes the path on this card is not confirmed." "  ... and no \"no program can reach\" claim for it"
hasnt "$TMP/f2" "no program can reach" "  ... (that sentence is the 14.0.3 card's only)"

echo "== (phase 12 triple check) srs-root's list in the cache as a link to the bait: never followed"
EX_DBG=closed ex_fixture "$R" "$HOME"
mkdir -p "$HOME/.cache/srs/root"
printf '0000:03:00.0 amdgpu_soft_min_sclk\n' >"$R/dev/i2c-4"   # the bait holds a valid list line: only following the link would show it
printf 'Thu Nov 26 10:00:00 UTC 2026\n' >"$R/dev/i2c-5"
ln -sf "$R/dev/i2c-4" "$HOME/.cache/srs/root/dri-debugfs.txt"; ln -sf "$R/dev/i2c-5" "$HOME/.cache/srs/root/collected.txt"
T link expert clock-limits >"$TMP/l1" 2>&1
hasnt "$TMP/l1" "from the last Run as root" "a list that is a link (to the bait, which holds a valid line): not used"
has "$TMP/l1" "not there yet" "  ... the page says there is none"
grep -E 'open(at)?\(.*(dri-debugfs\.txt|collected\.txt|/dev/i2c)' "$TMP/st-link.txt" >"$TMP/hits" && bad "  ... it was opened: $(head -1 "$TMP/hits")" || ok "  ... strace: neither link nor the bait was opened (lstat first, then O_NOFOLLOW)"
proof link "clock-limits (linked list)" "$R/proc/sys/kernel/osrelease"

echo "== (phase 12 triple check) the debug folder under several names: told by folder names, never its name files"
EX_DBG=many ex_fixture "$R" "$HOME"
T many expert clock-limits >"$TMP/m1" 2>&1
has "$TMP/m1" "patched kernel: amdgpu_soft_min_sclk and amdgpu_soft_min_max_sclk are there (looked now)" "card0 under 0, 128 and its PCI name (and two bogus folders): patched, looked now"
grep -E 'open(at)?\(.*/sys/kernel/debug/dri/[^"]*/name"' "$TMP/st-many.txt" >"$TMP/hits" && bad "  ... a name file was opened: $(head -1 "$TMP/hits")" || ok "  ... no folder's name file was opened (they are mode 000 here)"
mkdir -p "$HOME/.cache/srs/root"
( cd "$HOME/.cache/srs/root" && strace -f -qq -o "$TMP/st-blk2.txt" -e trace=%file,%process bash "$TMP/blk.sh" ) >/dev/null 2>&1
grep -v '^#' "$HOME/.cache/srs/root/dri-debugfs.txt" >"$TMP/m2"
[ "$(cat "$TMP/m2")" = "$(printf '0000:03:00.0 amdgpu_soft_min_sclk\n0000:03:00.0 amdgpu_soft_min_max_sclk')" ] && ok "srs-root's block on the same folders: each file once for the card (no line three times), nothing for the bogus folder names" || { bad "srs-root's block on many folders"; cat "$HOME/.cache/srs/root/dri-debugfs.txt"; }
grep -E 'open(at)?\(.*/sys/kernel/debug/dri/[^"]*/name"' "$TMP/st-blk2.txt" >"$TMP/hits" && bad "  ... the block opened a name file: $(head -1 "$TMP/hits")" || ok "  ... the block opened no name file either (the card from the folder's name and /sys/class/drm)"
grep -qE '(zz|`id`)' "$HOME/.cache/srs/root/dri-debugfs.txt" && bad "  ... a bogus folder name reached the list" || ok "  ... no bogus name in the list (hex addresses only)"
grep -q "printf '%s %s" "$HERE/../srs-root.sh" && ok "  ... it writes with printf" || bad "  ... no printf in the block"

echo "== (phase 12 triple check) a card that falls asleep between the list and its readings is not read"
ex_fixture "$R" "$HOME"
T rs1 vrm >/dev/null 2>&1; T rs2 expert power-details >/dev/null 2>&1
n1=$(grep -cE "open(at)?\(.*card0/device/power/runtime_status" "$TMP/st-rs1.txt"); n2=$(grep -cE "open(at)?\(.*card0/device/power/runtime_status" "$TMP/st-rs2.txt")
[ "$n1" -ge 2 ] && [ "$n2" -ge 3 ] && ok "the sleep state is asked again just before the readings (VRM page: $n1 reads of card0's runtime_status, power details: $n2)" || bad "runtime_status reads: vrm $n1, power-details $n2"
if command -v cc >/dev/null || [ -x /usr/bin/gcc ]; then
    cat >"$TMP/flip.c" <<'EOF'
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
/* tests only: from the 2nd open on, a path ending in FLIP_SUFFIX opens FLIP_TO instead (the card "falls asleep") */
static int seen;
static const char *flip(const char *p)
{
    const char *w = getenv("FLIP_SUFFIX"), *to = getenv("FLIP_TO");
    size_t l, n;
    if (!p || !w || !to) return p;
    l = strlen(p); n = strlen(w);
    if (l < n || strcmp(p + l - n, w)) return p;
    return seen++ ? to : p;
}
#define WRAP(name, ...) int name(__VA_ARGS__)
int open(const char *p, int f, ...) { static int (*r)(const char *, int, ...); mode_t m = 0; va_list a; if (!r) r = dlsym(RTLD_NEXT, "open"); if (f & O_CREAT) { va_start(a, f); m = va_arg(a, int); va_end(a); } return r(flip(p), f, m); }
int open64(const char *p, int f, ...) { static int (*r)(const char *, int, ...); mode_t m = 0; va_list a; if (!r) r = dlsym(RTLD_NEXT, "open64"); if (f & O_CREAT) { va_start(a, f); m = va_arg(a, int); va_end(a); } return r(flip(p), f, m); }
int openat(int d, const char *p, int f, ...) { static int (*r)(int, const char *, int, ...); mode_t m = 0; va_list a; if (!r) r = dlsym(RTLD_NEXT, "openat"); if (f & O_CREAT) { va_start(a, f); m = va_arg(a, int); va_end(a); } return r(d, flip(p), f, m); }
int openat64(int d, const char *p, int f, ...) { static int (*r)(int, const char *, int, ...); mode_t m = 0; va_list a; if (!r) r = dlsym(RTLD_NEXT, "openat64"); if (f & O_CREAT) { va_start(a, f); m = va_arg(a, int); va_end(a); } return r(d, flip(p), f, m); }
EOF
    "$(command -v cc || echo /usr/bin/gcc)" -shared -fPIC -O1 -o "$TMP/flip.so" "$TMP/flip.c" -ldl 2>"$TMP/flip.err" || { bad "the stand-in did not build"; cat "$TMP/flip.err"; }
    printf 'suspended\n' >"$TMP/suspended"
    for pg in "expert power-details" vrm; do
        # shellcheck disable=SC2086
        env LD_PRELOAD="$TMP/flip.so" FLIP_SUFFIX=card0/device/power/runtime_status FLIP_TO="$TMP/suspended" \
            strace -f -qq -o "$TMP/st-flip.txt" -e trace=%file "$SRS" burner $pg >"$TMP/fl" 2>&1
        case $pg in vrm) has "$TMP/fl" "Graphics card card0 - PCI 0000:03:00.0" "burner vrm, card0 falls asleep after the list: still listed" >/dev/null
                         sed -n '/^Graphics card card0/,/^Graphics card card1/p' "$TMP/fl" | grep -q "nothing more of it is read" && ok "burner vrm: card0 fell asleep after the list - it is shown asleep, its readings are not read" || bad "burner vrm: card0 asleep late: $(sed -n '/^Graphics card card0/,/^Graphics card card1/p' "$TMP/fl" | head -5)"
                         m=gpu_metrics ;;
                    *) sed -n '/^Graphics card card0/,/^Graphics card card1/p' "$TMP/fl" | grep -q "not read, so it stays asleep" && ok "burner expert power-details: card0 fell asleep after the list - not read" || bad "power-details: card0 asleep late: $(sed -n '/^Graphics card card0/,/^Graphics card card1/p' "$TMP/fl" | head -4)"
                       m='hwmon/|gpu_metrics|pp_dpm|pp_power' ;;
        esac
        grep -E "open(at)?\(.*$R/sys/class/drm/card0/device/($m)" "$TMP/st-flip.txt" >"$TMP/hits" && bad "  ... its readings were opened anyway: $(head -1 "$TMP/hits")" || ok "  ... strace: none of its readings ($m) was opened"
    done
else echo "  skip  no C compiler for the stand-in that flips runtime_status"; fi

echo "== (phase 12 triple check) SRSDEF.ini as a link is never replaced; a strict version"
mkdir -p "$TMP/elsewhere"; printf '[SRSDEF]\nTheme=Light\nExpert GPU Pages=1, 2026-11-27\n' >"$TMP/elsewhere/SRSDEF.ini"
rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; ln -s "$TMP/elsewhere/SRSDEF.ini" "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
sum0=$(sha256sum <"$TMP/elsewhere/SRSDEF.ini")
B expert off >"$TMP/sl" 2>&1; rc=$?
[ $rc = 2 ] && [ -L "$XDG_CONFIG_HOME/srs/SRSDEF.ini" ] && [ "$(sha256sum <"$TMP/elsewhere/SRSDEF.ini")" = "$sum0" ] && ok "burner expert off on a symlinked SRSDEF.ini: refused (exit 2), the link and its target unchanged" || { bad "symlinked SRSDEF.ini: exit $rc"; cat "$TMP/sl"; ls -l "$XDG_CONFIG_HOME/srs/"; }
has "$TMP/sl" "is a symbolic link; SRS does not replace it, so nothing was written" "  ... with a message that says so and what to do"
B agree --withdraw >/dev/null 2>&1; [ -L "$XDG_CONFIG_HOME/srs/SRSDEF.ini" ] && ok "  ... burner agree --withdraw (the same writer) leaves the link too" || bad "  ... agree replaced the link"
rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
for v in "01x, z|off" "1x|off" "1 , 2026-11-27|on" " 1|on" "1|on" "1.5, d|off" "-1, d|off" "2, d|off" "1 2|off"; do
    val=${v%|*}; want=${v##*|}
    printf '[SRSDEF]\nExpert GPU Pages=%s\n' "$val" >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    B expert >"$TMP/sv" 2>&1
    if [ $want = on ]; then grep -q "are ON" "$TMP/sv" || bad "\"Expert GPU Pages=$val\" should count as on"; else grep -q "are OFF" "$TMP/sv" || bad "\"Expert GPU Pages=$val\" should count as off"; fi
done
ok "a strict version: \"01x, z\", \"1x\", \"1.5\", \"-1\", \"2\", \"1 2\" count as off; \"1\", \" 1\", \"1 , <date>\" as on"
# RTM review L36: the GPU tuning agreement's version is read as strictly (it unlocks the client-side gate)
for v in "01x, z|NOT accepted" "1x, z|NOT accepted" "1.9|NOT accepted" "1 2|NOT accepted" "2, d|NOT accepted" "1, 2026-11-25|accepted" " 1 , 2026-11-25|accepted" "1|accepted"; do
    val=${v%|*}; want=${v##*|}
    printf '[SRSDEF]\nGPU Tuning Agreement=%s\n' "$val" >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    B agree --show >"$TMP/sv" 2>&1
    grep -q "You have $want this agreement" "$TMP/sv" || bad "\"GPU Tuning Agreement=$val\" should count as $want"
done
ok "the agreement's version is strict too: \"01x, z\", \"1x, z\", \"1.9\", \"1 2\", \"2\" are not accepted; \"1, <date>\", \" 1 , <date>\", \"1\" are"
# RTM review L37: a line longer than 1023 bytes (written by hand or another tool) is kept whole by burner expert on / off,
# and its tail is never read as a key of its own ("Note=" and 1018 x: the old reader's second 1023-byte piece began with
# the key)
LONGV=$(printf 'x%.0s' $(seq 1 1018))
printf '[SRSDEF]\nTheme=Light\nNote=%sExpert GPU Pages=1, 2026-11-27\nGPU Tuning Agreement=1, 2026-11-25\n[Tabs]\nLineup=Expert\n' "$LONGV" >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
cp "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/long.before"
B expert >"$TMP/sv" 2>&1; grep -q "are OFF" "$TMP/sv" && ok "a 1053-byte line whose tail (from byte 1024) reads \"Expert GPU Pages=1, ...\": its tail is no key (the pages stay off)" || { bad "long line tail read as a key"; cat "$TMP/sv"; }
B expert off >"$TMP/sv" 2>&1; rc=$?
[ $rc = 0 ] && cmp -s "$XDG_CONFIG_HOME/srs/SRSDEF.ini" "$TMP/long.before" && ok "  ... burner expert off keeps that line whole (the file is byte for byte the same)" || { bad "long line rewritten: exit $rc"; diff <(tr -c '\n' '.' <"$TMP/long.before" | head -c 200) <(tr -c '\n' '.' <"$XDG_CONFIG_HOME/srs/SRSDEF.ini" | head -c 200); }
B agree --withdraw >/dev/null 2>&1
grep -c . "$XDG_CONFIG_HOME/srs/SRSDEF.ini" | grep -qx 5 && grep -q "^Note=x*Expert GPU Pages=1, 2026-11-27$" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ! grep -q "^GPU Tuning Agreement" "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "  ... burner agree --withdraw removes only its own line; the long line stays one line" || { bad "withdraw with a long line"; wc -l "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"

echo "== (phase 12 triple check) kernel text: valid UTF-8, no control characters (C0, DEL, C1)"
ini_on; EX_ODD=1 ex_fixture "$R" "$HOME"
B vrm >"$TMP/u1" 2>&1
has "$TMP/u1" "VRM sensor: VRM ?tage?" "a label with a Latin-1 byte and a C1 control (0x9b): shown as '?'"
python3 -I -c '
import sys
b = open(sys.argv[1], "rb").read()
t = b.decode("utf-8")   # strict: fails on anything that is not UTF-8
bad = [c for c in t if (ord(c) < 0x20 and c not in "\n\t") or 0x7f <= ord(c) < 0xa0]
assert not bad, bad[:5]
' "$TMP/u1" && ok "  ... the whole page is valid UTF-8 with no C0 / C1 control character" || bad "  ... control or non-UTF-8 bytes in the output"

srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
