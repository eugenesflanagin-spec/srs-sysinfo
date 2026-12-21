#!/usr/bin/env bash
# tests/bootcheck-gui-test.sh - SRS 4.3 Boot Check: srs-gui's Boot Check page (bootcheck_gui.c) and its Overview row, under
# xvfb-run, on made-up start-ups. Run by make test-bootcheck as
#
#   tests/bootcheck-gui-test.sh SYSREPORT-SEARCH SRS-GUI      (absolute paths; only SRS-GUI is used)
#
# The window opens with --gui-open=bootcheck (what the notification's "Open Boot Check" starts). With SRS_TESTING=1 the
# page writes its state to SRS_TEST_BOOTCHECK_DUMP once its reading (and the click SRS_TEST_BOOTCHECK_CLICK asks for) is
# done, then srs-gui ends. Cases: the changed rows (Setting | Good | This start-up | Keep; the same words as the CLI: ON /
# OFF, a CO value with its sign); "These are my good settings" (good.snap written; a second opening says nothing
# changed); the same button refused for a start-up with only an ending stored (the CLI's sentence, no good.snap); Keep on
# one row (only that item kept); the boot unit's status line (off: shown; on: not shown); no good settings ("Mark as my good
# settings?"); nothing stored (opening the page makes no folder and writes no options); Show older boots (the list, any
# boot against the one before it); a checkbox (boot-check.conf written only when it is clicked); the Overview row's
# words; srs-root's data coming after the page was read (the button stores it; no note to press again); the last warnings
# with their identifiers hidden (a made-up UUID and MAC, and this PC's own host name, written into the scratch fixture at
# run time only); the classic view without --gui-new (what the notification starts); identifiers hidden (the command
# line's UUID), never a boot ID. (The benchmark colours have their own target:
# make test-bench-colour, tests/bench-colour-gui-test.sh.)
# 4.3 final review: the login option's default (new installs only; an install from before 4.3 stays off and gets the
# page's one-time line "Check at login is off." with its button and close button), the login entry's program (the
# sysreport-search beside srs-gui by its path; the AppImage's entry follows a moved AppImage; the tooltip without the boot
# unit) and Options > Start with the desktop (the tray entry's three Exec forms, a replaced program file, a failed write).
# Those cases run COPIES of srs-gui in the scratch folder, so the entries name scratch paths.
#
# SAFETY: xvfb-run (its own X server), WAYLAND_DISPLAY unset, a PRIVATE session bus (tests/private-bus.sh) and runtime
# folder (tests/private-runtime.sh: the real /run/user/UID/srs is checked untouched); a scratch HOME and all four XDG
# folders per case; SRS_TESTING=1 with a made-up /proc (tests/bootcheck_fixtures/proc-amd), an empty made-up /sys and PM
# table folder, a made-up boot ID and srs-root data (tests/bootcheck_fixtures/root-amd); SRS's GPU service socket points at
# nothing; the journal is never read (SRS_TESTING=1 without a stand-in journalctl). No notification is sent, nothing is
# marked as told. The only load: short Cache & Memory runs (one thread, 0.2 s a test, nice 19; Task 33 and 33b).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
REAL_HOME=$HOME   # before any scratch HOME: only to check that the real ~/.config/autostart is never touched
. "$(dirname "$0")/private-bus.sh"
GUI=${2:-}
[ -x "$GUI" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-GUI"; exit 2; }
command -v xvfb-run >/dev/null || { echo "  skip  no xvfb-run"; exit 0; }
GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
SRC=$(cd "$(dirname "$0")/.." && pwd)
FIX=$SRC/tests/bootcheck_fixtures
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srs-bc-gui.XXXXXX") || exit 2
chmod 700 "$TMP"
LFD=
cleanup() { for p in $(jobs -p); do kill "$p" 2>/dev/null; done; wait 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$SRC/tests/private-runtime.sh" "$TMP"
nok=0 nbad=0
ok()  { printf '  ok    %s\n' "$*"; nok=$((nok + 1)); }
bad() { printf '  FAIL  %s\n' "$*"; nbad=$((nbad + 1)); }
HOSTN=$(cat /proc/sys/kernel/hostname 2>/dev/null)   # kept in the scratch folder only, never printed
nohost() { if [ ${#HOSTN} -ge 3 ]; then grep -viF -- "$HOSTN"; else cat; fi; }   # a FAIL message never prints a line with it
# the real ~/.config/autostart: names, times and sizes before the cases (compared at the end; never printed)
autostart_list() { find "$REAL_HOME/.config/autostart" -mindepth 1 -maxdepth 1 -printf '%f %T@ %s\n' 2>/dev/null | LC_ALL=C sort | md5sum; }
AS_BEFORE=$(autostart_list)

export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1 SRS_TEST_BOOTEND_NOW=1797670800 GTK_USE_PORTAL=0 GIO_USE_VFS=local
unset WAYLAND_DISPLAY DISPLAY SRS_TEST_RESETS_JOURNALCTL SRS_TEST_BOOTCHECK_BOOTROOT SRS_TEST_BOOTCHECK_ROOT_LATE SRS_TEST_BOOTCHECK_CLICK \
      SRS_TEST_RUNENV_ROOT APPIMAGE APPDIR
export SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
export SRS_TEST_BOOTCHECK_PROC=$FIX/proc-amd SRS_TEST_SYSFS_ROOT=$TMP/sys SRS_RSMU_DIR=$TMP/rsmu SRS_SPD_DIR=$TMP/no-spd
export SRS_BASE_CLOCK_MHZ=104 SRS_TEST_PM_LIMIT_DIR=$TMP/pm-limit
mkdir -p "$TMP/sys" "$TMP/rsmu" "$SRS_TEST_PM_LIMIT_DIR"

ID=0123456789abcdef0123456789abcdef      # this start-up (root-amd's boot.txt names it)
ID0=fedcba9876543210fedcba9876543210     # the one before
IDG=00112233445566778899aabbccddeeff     # the start-up the good settings came from
ALLIDS="$ID $ID0 $IDG"
export SRS_TEST_BOOTCHECK_BOOT_ID=$ID

# fresh NAME: a new scratch home; srs-root's data for this start-up in ~/.cache/srs/root; nothing of Boot Check stored
fresh() {
    H=$TMP/case-$1; rm -rf "$H"; mkdir -p "$H/.config/srs" "$H/.cache/srs" "$H/.local/share" "$H/.local/state"
    export HOME=$H XDG_CONFIG_HOME=$H/.config XDG_CACHE_HOME=$H/.cache XDG_DATA_HOME=$H/.local/share XDG_STATE_HOME=$H/.local/state
    printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    cp -r "$FIX/root-amd" "$H/.cache/srs/root"
    C=$XDG_CACHE_HOME/srs/boot-check D=$XDG_DATA_HOME/srs/boot-check
}
# snap FILE SEQ BOOTID PARTS [ITEM-LINES...]: a stored start-up (format 1)
snap() {
    local f=$1 seq=$2 id=$3 parts=$4; shift 4
    mkdir -p "$(dirname "$f")"; chmod 700 "$(dirname "$f")"
    { printf 'srs-boot-check 1\nseq %s\nboot_id %s\nt_root 1797600000\nt_user 1797600060\nparts %s\n' "$seq" "$id" "$parts"
      for l in "$@"; do printf '%s\n' "$l"; done; } >"$f"
}
END_CLEAN='end clean 1 2 1797590000000000 1797590000000000 plasmashell'
END_LOST='end no-shutdown 1 0 1797590000000000 0 -'
# stored: this start-up (seq 2: CO core 3 +5, interleaving OFF), the one before (seq 1) and the good settings (CO core 3
# -15, interleaving ON)
stored() {   # stored [END-LINE]
    local e=${1:-$END_CLEAN}
    mkdir -p "$C/boots" "$D"; chmod 700 "$C" "$D"
    snap "$C/boots/000001-$ID0.snap" 1 $ID0 7 'item root 1 bios.version 1817' 'item root 1 mem.interleave on' 'item user 1 cpu.co.3 -15' \
        'item user 1 os.cmdline BOOT_IMAGE=/vmlinuz-linux root=UUID=00000000-1111-2222-3333-444444444444 rw quiet' "$END_CLEAN"
    snap "$C/boots/000002-$ID.snap" 2 $ID 7 'item root 1 bios.version 1817' 'item root 1 mem.interleave off' 'item user 1 cpu.co.3 +5' \
        'item user 1 os.cmdline BOOT_IMAGE=/vmlinuz-linux root=UUID=00000000-1111-2222-3333-444444444444 rw quiet' "$e"
}
good() {
    mkdir -p "$D"; chmod 700 "$D"
    snap "$D/good.snap" 0 $IDG 3 'item root 1 bios.version 1817' 'item root 1 mem.interleave on' 'item user 1 cpu.co.3 -15' \
        'item user 1 os.cmdline BOOT_IMAGE=/vmlinuz-linux root=UUID=00000000-1111-2222-3333-444444444444 rw quiet'
}
# gui TAG [VAR=VALUE ...]: srs-gui on the Boot Check page under xvfb-run; its dump in $TMP/dump-TAG (DUMP=). With --gui-new
# unless GUI_NEW is set (GUI_NEW= : exactly what the notification starts, srs-gui --gui-open=bootcheck)
gui() {
    local tag=$1; shift
    DUMP=$TMP/dump-$tag
    rm -f "$DUMP"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 SRS_TEST_BOOTCHECK_DUMP="$DUMP" "$@" \
        timeout 120 xvfb-run -a -s "-screen 0 1600x1000x24 -nolisten tcp" nice -n 19 "$GUI" ${GUI_NEW---gui-new} --gui-open=bootcheck >"$TMP/gui-$tag.out" 2>&1
    GRC=$?
    [ "$GRC" = 0 ] || bad "$tag: srs-gui ended with $GRC: $(tail -3 "$TMP/gui-$tag.out")"
    [ -s "$DUMP" ] || { bad "$tag: no dump"; : >"$DUMP"; }
    srs_glib_check "$TMP/gui-$tag.out" "$tag" && nok=$((nok + 1)) || nbad=$((nbad + 1))
    private "$tag"
}
private() {   # no boot ID, no host name, the command line's UUID hidden
    local i
    for i in $ALLIDS; do grep -qF "$i" "$DUMP" && { bad "$1: a boot ID is shown"; return; }; done
    [ ${#HOSTN} -ge 3 ] && grep -qiF -- "$HOSTN" "$DUMP" && { bad "$1: the host name is shown"; return; }
    grep -q '00000000-1111-2222-3333-444444444444' "$DUMP" && { bad "$1: the command line's UUID is shown"; return; }
    ok "$1: no boot ID, no host name, the UUID hidden"
}
has() { grep -qxF -- "$1" "$DUMP"; }
rows() { grep -c '^row ' "$DUMP"; }

echo "== the changed rows (stored start-up vs good settings)"
fresh changed; stored; good
gui changed
has 'row cpu.co.3|Curve Optimizer core 3|-15|+5|keep' && ok "row: Curve Optimizer core 3, good -15, now +5, Keep" || bad "CO row: $(grep '^row' "$DUMP")"
has 'row mem.interleave|Memory interleaving|ON|OFF|keep' && ok "row: Memory interleaving ON -> OFF (the CLI's words)" || bad "interleave row: $(grep '^row' "$DUMP")"
[ "$(rows)" = 2 ] && ok "two changed rows, nothing else" || bad "$(rows) rows"
has 'button-accept These are my good settings' && ok "the button: These are my good settings" || bad "accept button: $(grep '^button-accept' "$DUMP")"
has 'button-older Show older boots...' && ok "the button: Show older boots..." || bad "older button: $(grep '^button-older' "$DUMP")"
has 'ending The last start-up ended normally: a program (plasmashell) at Fri 10:33.' && ok "the ending: the stored clean shutdown, in the CLI's sentence" || bad "ending: $(grep '^ending' "$DUMP")"
has 'prev-row cpu.co.3|Curve Optimizer core 3|-15|+5' && has 'prev-row mem.interleave|Memory interleaving|ON|OFF' && ok "changed since the previous start-up: the same two" || bad "prev rows: $(grep '^prev-' "$DUMP")"
grep -q '^item os.cmdline|' "$DUMP" && ok "the full list has the command line (its UUID checked hidden below)" || bad "no command line item"
has 'status Refresh root data at boot is off: BIOS, memory timings and the last start-up'"'"'s ending need it' && ok "boot unit off: the status line" || bad "status: $(grep '^status' "$DUMP")"
has 'check-clean 0' && has 'check-software 0' && ok "both checkboxes off (no boot-check.conf)" || bad "checks: $(grep '^check-' "$DUMP")"
has 'overview 1 2 settings changed since your good settings; the last start-up ended normally' && ok "Overview row: 2 settings changed; ended normally" || bad "overview: $(grep '^overview' "$DUMP")"
[ ! -e "$XDG_CONFIG_HOME/srs/boot-check.conf" ] && ok "opening the page wrote no options" || bad "boot-check.conf written by opening the page"
[ ! -e "$D/notified.txt" ] && ok "nothing marked as told (viewing is not telling)" || bad "notified.txt written: $(cat "$D/notified.txt")"

echo "== the boot unit on: no status line"
gui bootunit SRS_TEST_BOOTCHECK_BOOTROOT=1
grep -q '^status Refresh' "$DUMP" && bad "boot unit on: the status line is still there" || ok "boot unit on: no status line"

echo "== These are my good settings"
fresh accept; stored; good
GOOD0=$(cat "$D/good.snap")
gui accept SRS_TEST_BOOTCHECK_CLICK=accept
grep -q '^item user 1 cpu.co.3 +5$' "$D/good.snap" && grep -q '^item root 1 mem.interleave off$' "$D/good.snap" \
    && ok "good.snap written: CO core 3 +5, interleaving off" || bad "good.snap: $(cat "$D/good.snap")"
has "message Marked this start-up's settings as your good settings." && ok "the CLI's sentence: Marked ..." || bad "message: $(grep '^message' "$DUMP")"
has 'none Nothing changed since your good settings.' && [ "$(rows)" = 0 ] && ok "after the click: nothing changed" || bad "after accept: $(grep -E '^(row|none)' "$DUMP")"
gui accept2
has 'none Nothing changed since your good settings.' && [ "$(rows)" = 0 ] && ok "a second opening: no changes" || bad "second dump: $(grep -E '^(row|none)' "$DUMP")"
has 'overview 0 No changes; the last start-up ended normally' && ok "Overview row: No changes; ended normally" || bad "overview: $(grep '^overview' "$DUMP")"
grep -qE '^(v|end) ' "$D/notified.txt" 2>/dev/null && bad "something marked as told: $(cat "$D/notified.txt")" || ok "still nothing marked as told (notified.txt holds no item and no ending)"

echo "== These are my good settings with only an ending stored: refused"
fresh endonly
mkdir -p "$C/boots" "$D"; chmod 700 "$C" "$D"
snap "$C/boots/000001-$ID.snap" 1 $ID 4 "$END_CLEAN"
printf 'boot_id=%s\ncollected=1797670800\n' $ID0 >"$HOME/.cache/srs/root/boot-check/boot.txt"   # srs-root's data from another start-up
exec {LFD}>"$D/login.lock"; flock -n $LFD   # a login step at work (still settling): the desktop part is not stored
gui endonly SRS_TEST_BOOTCHECK_CLICK=accept
exec {LFD}>&-
[ ! -e "$D/good.snap" ] && ok "refused: no good.snap" || bad "good.snap written: $(cat "$D/good.snap")"
has 'message Nothing of this start-up has been read yet, so there is nothing to mark as good; try again in a minute.' \
    && ok "the CLI's refusal sentence" || bad "refusal: $(grep '^message' "$DUMP")"
has 'button-accept Mark as my good settings?' && ok "no good settings: the button reads Mark as my good settings?" || bad "button: $(grep '^button-accept' "$DUMP")"
has 'overview -2 hidden' && ok "Overview row hidden: no good settings and a normal ending (nothing to look at)" || bad "overview: $(grep '^overview' "$DUMP")"

echo "== Keep on one row"
fresh keep; stored; good
gui keep SRS_TEST_BOOTCHECK_CLICK=keep:cpu.co.3
grep -q '^item user 1 cpu.co.3 +5$' "$D/good.snap" && grep -q '^item root 1 mem.interleave on$' "$D/good.snap" \
    && ok "good.snap: CO core 3 kept (+5), interleaving still ON" || bad "good.snap: $(cat "$D/good.snap")"
has 'message Curve Optimizer core 3: kept in your good settings.' && ok "the CLI's sentence: kept in your good settings" || bad "message: $(grep '^message' "$DUMP")"
has 'row mem.interleave|Memory interleaving|ON|OFF|keep' && [ "$(rows)" = 1 ] && ok "one row left: interleaving" || bad "rows: $(grep '^row' "$DUMP")"

echo "== no good settings"
fresh nogood; stored "$END_LOST"
gui nogood
has 'button-accept Mark as my good settings?' && ok "the button reads Mark as my good settings?" || bad "button: $(grep '^button-accept' "$DUMP")"
has 'none No good settings yet, so nothing is reported as changed.' && [ "$(rows)" = 0 ] && ok "nothing reported as changed" || bad "nogood: $(grep -E '^(row|none)' "$DUMP")"
grep -q '^overview 2 No good settings marked yet; the last start-up did not end normally' "$DUMP" && ok "Overview row: a problem (the ending), no good settings yet" || bad "overview: $(grep '^overview' "$DUMP")"
[ ! -e "$D/good.snap" ] && ok "no good.snap written by opening the page" || bad "good.snap written"

echo "== nothing stored: opening the page makes no folder"
fresh empty
gui empty
[ ! -e "$C" ] && [ ! -e "$D" ] && ok "no ~/.cache/srs/boot-check, no ~/.local/share/srs/boot-check" || bad "folders made: $(ls -d "$C" "$D" 2>/dev/null)"
[ ! -e "$XDG_CONFIG_HOME/srs/boot-check.conf" ] && ok "no boot-check.conf" || bad "boot-check.conf written"
grep -q '^parts-boot read now from srs-root' "$DUMP" && ok "the boot settings: read now from srs-root's data, not stored yet" || bad "parts: $(grep '^parts' "$DUMP")"
has 'overview -2 hidden' && ok "Overview row hidden (nothing stored for this start-up)" || bad "overview: $(grep '^overview' "$DUMP")"
has 'item bios.version|BIOS version|1817' && ok "read now from the made-up srs-root data: BIOS version 1817" || bad "bios item: $(grep '^item bios' "$DUMP")"
grep -q '^item cpu.model|.*|Made-Up AMD Ryzen Test 8-Core Processor$' "$DUMP" && ok "read now from the made-up /proc: the CPU model" || bad "cpu item: $(grep '^item cpu.model' "$DUMP")"

echo "== Show older boots"
fresh older; stored; good
gui older SRS_TEST_BOOTCHECK_CLICK=older
[ "$(grep -c '^older-boot ' "$DUMP")" = 2 ] && grep -q '^older-boot 2|Start-up 2 ' "$DUMP" && grep -q '^older-boot 1|Start-up 1 ' "$DUMP" \
    && ok "the list: start-ups 2 and 1 (by number, never a boot ID)" || bad "older list: $(grep '^older' "$DUMP")"
has 'older-row cpu.co.3|Curve Optimizer core 3|-15|+5' && has 'older-row mem.interleave|Memory interleaving|ON|OFF' \
    && ok "start-up 2 against the one before it" || bad "older rows: $(grep '^older-row' "$DUMP")"

echo "== a checkbox writes the options only when clicked"
fresh check; stored; good
printf 'notify_clean=0\nnotify_software=1\n' >"$XDG_CONFIG_HOME/srs/boot-check.conf"
gui check SRS_TEST_BOOTCHECK_CLICK=clean
grep -qx 'notify_clean=1' "$XDG_CONFIG_HOME/srs/boot-check.conf" 2>/dev/null && grep -qx 'notify_software=1' "$XDG_CONFIG_HOME/srs/boot-check.conf" \
    && ok "Also tell me after a normal shutdown: notify_clean=1 saved, notify_software=1 kept" || bad "boot-check.conf: $(cat "$XDG_CONFIG_HOME/srs/boot-check.conf" 2>/dev/null)"
has 'check-clean 1' && has 'check-software 1' && ok "the checkboxes show both" || bad "check: $(grep '^check-' "$DUMP")"

echo "== srs-root's data comes after the page was read: These are my good settings stores it"
fresh lateroot   # no good settings yet: good.snap can only get srs-root's part from this press
gui lateroot SRS_TEST_BOOTCHECK_ROOT_LATE=1 SRS_TEST_BOOTCHECK_CLICK=accept   # the page's reading saw no srs-root data
grep -q '^item root 1 bios.version 1817$' "$D/good.snap" && grep -q '^item root [01] mem.interleave ' "$D/good.snap" \
    && ok "good.snap has srs-root's part (BIOS version 1817, the interleaving item)" || bad "good.snap: $(cat "$D/good.snap" 2>/dev/null)"
grep -q '^parts [0-9]*$' "$D/good.snap" && [ $(( $(sed -n 's/^parts //p' "$D/good.snap") & 1 )) = 1 ] \
    && ok "good.snap's parts include srs-root's" || bad "good.snap parts: $(grep '^parts' "$D/good.snap" 2>/dev/null)"
has "message Marked this start-up's settings as your good settings." && ok "Marked ..." || bad "message: $(grep '^message' "$DUMP")"
grep -qE "^message.*(not there yet|once it is there|again)" "$DUMP" && bad "a press-again note is left: $(grep '^message' "$DUMP")" || ok "no press-again note"
grep -q '^parts-boot read at start-up by srs-root' "$DUMP" && ok "the boot settings now show as stored (read at start-up by srs-root)" || bad "parts-boot: $(grep '^parts-boot' "$DUMP")"

echo "== the last warnings: identifiers hidden in the text"
fresh tail; stored "$END_LOST"; good
{ printf 'end.tail kernel: md/raid1: disk uuid 0a1b2c3d-4e5f-4a6b-8c7d-9e0f1a2b3c4d failed\n'
  printf 'end.tail kernel: r8169 eth0: link down on 0a:1b:2c:3d:4e:5f\n'
  printf 'end.tail sshd: Failed password for MYUSER from 192.0.2.44 port 22 ssh2\n'   # (4.3 final review X3: an IP address and the user's name)
  [ ${#HOSTN} -ge 3 ] && printf 'end.tail %s systemd-journald: host %s lost its watchdog\n' "$HOSTN" "$HOSTN"; } >>"$C/boots/000002-$ID.snap"
gui tail SRS_TEST_EXPLAIN_USER=MYUSER
NT=4; [ ${#HOSTN} -ge 3 ] || NT=3
has 'tail-line sshd: Failed password for XXXXXX from XXX.X.X.XX port 22 ssh2' && ! grep -qE 'MYUSER|192\.0\.2\.' "$DUMP" \
    && ok "X3: the IP address and the user's name are masked in the shown text, as on the Problems page" || bad "X3 tail line: $(grep '^tail-line sshd' "$DUMP")"
has "tail $NT" && ok "tail: $NT lines" || bad "tail count: $(grep '^tail ' "$DUMP")"
has 'tail-line kernel: md/raid1: disk uuid XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX failed' && ok "the made-up UUID is masked in the shown text" || bad "uuid line: $(grep '^tail-line' "$DUMP" | nohost)"
grep -q '^tail-line kernel: r8169 eth0: link down on 0a:1b:2c:XX:XX:XX$' "$DUMP" && ok "the made-up MAC is masked" || bad "mac line: $(grep '^tail-line' "$DUMP" | nohost)"
if [ ${#HOSTN} -ge 3 ]; then
    grep -q '^tail-line .*systemd-journald: host .* lost its watchdog$' "$DUMP" && ! grep -qiF -- "$HOSTN" "$DUMP" \
        && ok "the host name is masked in the shown text (both places)" || bad "host line not masked (line kept in the scratch dump only)"
fi

fresh x3unit; stored 'end unfinished 1 2 1797590000000000 1797589990000000 -'; good
printf 'end.waiting user@MYUSER.service\n' >>"$C/boots/000002-$ID.snap"
gui x3unit SRS_TEST_EXPLAIN_USER=MYUSER
grep -q '^ending .*did not finish: the last thing it was waiting for was user@XXXXXX\.service' "$DUMP" && ! grep -qF MYUSER "$DUMP" \
    && ok "X3: the waiting unit in the ending's sentence has the user's name masked" || bad "X3 ending: $(grep '^ending' "$DUMP")"

fresh x8unit; stored 'end unfinished 1 2 1797590000000000 1797589990000000 -'; good   # (X8: a UUID in an escaped unit name, through the stored file)
printf 'end.waiting systemd-cryptsetup@luks\\x2d1a2b3c4d\\x2d5e6f\\x2d4a1b\\x2d8c9d\\x2d0123456789ab.service\n' >>"$C/boots/000002-$ID.snap"
gui x8unit
grep -qF 'waiting for was systemd-cryptsetup@luks\x2dXXXXXXXX\x2dXXXX\x2dXXXX\x2dXXXX\x2dXXXXXXXXXXXX.service' "$DUMP" && ! grep -qF 1a2b3c4d "$DUMP" \
    && ok "X8: a UUID inside an escaped unit name (\\x2d for -) is masked in the ending's sentence" || bad "X8 ending: $(grep '^ending' "$DUMP")"

echo "== the classic view, no --gui-new (what the notification's Open Boot Check starts)"
fresh classic; stored; good
printf '[SRSDEF]\nTheme=Light\nClassic View=1\n[Tabs]\nLineup=Expert\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
GUI_NEW= gui classic
has 'row mem.interleave|Memory interleaving|ON|OFF|keep' && ok "srs-gui --gui-open=bootcheck from the classic view opens the page" || bad "classic: $(head -3 "$DUMP")"

echo "== Options: Check each boot and tell me what changed (the login autostart entry)"
# the default, the switch (a click on the real Options entry: SRS_TEST_BOOTCHECK_CLICK=opt:on|off), the Exec line (packaged
# and AppImage, its quoting pinned by a space and a $), the sandbox (greyed, never written) and the key in SRSDEF.ini.
# All in the scratch XDG_CONFIG_HOME; the real ~/.config/autostart is compared before / after at the end.
LABEL='Check each boot and tell me what changed'
af() { AF=$XDG_CONFIG_HOME/autostart/srs-boot-check.desktop; }
optst() { grep '^opt-bootcheck ' "$DUMP" | cut -d'|' -f1-2; }   # "opt-bootcheck ACTIVE SENSITIVE|LABEL" (then |TOOLTIP)
key() { sed -n 's/^Boot Check At Login=//p' "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
entry_ok() {   # entry_ok TAG EXEC-LINE TRYEXEC-LINE: the file and its keys, exactly
    local t=$1 ex=$2 te=$3
    [ -f "$AF" ] || { bad "$t: no $AF"; return; }
    grep -qxF -- "$ex" "$AF" && grep -qxF -- "$te" "$AF" && grep -qx 'Type=Application' "$AF" && grep -qx 'NoDisplay=true' "$AF" \
        && grep -qx 'X-GNOME-Autostart-Delay=20' "$AF" && grep -qx '\[Desktop Entry\]' "$AF" && [ "$(grep -c '^Exec=' "$AF")" = 1 ] \
        && ok "$t: the entry: $ex, $te, NoDisplay=true, X-GNOME-Autostart-Delay=20" || bad "$t: the entry: $(cat "$AF")"
}
# 4.3 final review X4: outside an AppImage the entry names the sysreport-search BESIDE srs-gui by its absolute path. The
# cases run a COPY of srs-gui in a scratch folder with a stand-in sysreport-search beside it (a file that only has to be
# there and executable: nothing in this script starts it), so the expected lines do not depend on the build folder
GUI0=$GUI
TMPR=$(cd "$TMP" && pwd -P)   # as /proc/self/exe names it (no symbolic link in the way)
PROG=$TMPR/prog; mkdir -p "$PROG"
cp "$GUI0" "$PROG/srs-gui" && chmod 755 "$PROG/srs-gui" || bad "could not copy srs-gui into the scratch folder"
printf '#!/bin/sh\nexit 0\n' >"$PROG/sysreport-search"; chmod 755 "$PROG/sysreport-search"
GUI=$PROG/srs-gui
SSB=$PROG/sysreport-search
case $PROG in *[!A-Za-z0-9/._+-]*) EXW="\"$PROG/sysreport-search\"" EXG="\"$PROG/srs-gui\"";; *) EXW=$SSB EXG=$PROG/srs-gui;; esac   # (quoted when TMPDIR needs it; no " ` $ \ % expected there)
HINT='login-hint Check at login is off.|Turn it on'
hkey() { sed -n 's/^Boot Check Login Hint=//p' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" 2>/dev/null; }
havegi() { python3 -c 'import gi; gi.require_version("GLib", "2.0"); from gi.repository import GLib' 2>/dev/null; }
readback() {   # readback FILE: "ARG0|ARG1|...#TRYEXEC" as GLib reads the entry (%% -> % as a launcher does)
    python3 - "$1" <<'PY'
import sys
from gi.repository import GLib
k = GLib.KeyFile(); k.load_from_file(sys.argv[1], GLib.KeyFileFlags.NONE)
ok, argv = GLib.shell_parse_argv(k.get_string("Desktop Entry", "Exec").replace("%%", "%"))
try: te = k.get_string("Desktop Entry", "TryExec")
except GLib.Error: te = ""
print("|".join(argv) + "#" + te)
PY
}

echo "== A4: an install from before 4.3 (an SRSDEF.ini without the key): off, decided, told once on the page"
fresh optdef; af
gui optdef SRS_TEST_BOOTCHECK_BOOTROOT=1
# expectation reversed by A4 (4.3 final review): was "the entry written, Boot Check At Login=1, the switch on"
[ ! -e "$AF" ] && ok "existing SRSDEF.ini without the key, boot unit on: NO entry is written (new installs only)" || bad "A4: an entry was written for an existing install: $(cat "$AF")"
[ "$(key)" = 0 ] && ok "decided and stored: Boot Check At Login=0" || bad "key: '$(key)'"
[ "$(hkey)" = 1 ] && has "$HINT" && ok "the page says it once: \"Check at login is off.\" with the button \"Turn it on\"" || bad "hint: key '$(hkey)', $(grep '^login-hint' "$DUMP")"
[ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "the switch: off, can be changed" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"
grep -q '^Theme=Light$' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && grep -q '^Lineup=Expert$' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "the rest of SRSDEF.ini is kept" || bad "SRSDEF.ini: $(cat "$XDG_CONFIG_HOME/srs/SRSDEF.ini")"
gui optdef2 SRS_TEST_BOOTCHECK_BOOTROOT=1
[ ! -e "$AF" ] && has "$HINT" && ok "the next start: still off, the line still there (not answered yet)" || bad "second start: $(ls "$AF" 2>&1) $(grep '^login-hint' "$DUMP")"
gui opthinton SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=hint:on
entry_ok "\"Turn it on\"" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && [ "$(hkey)" = 0 ] && ! grep -q '^login-hint' "$DUMP" && ! grep -q '^message' "$DUMP" \
    && ok "\"Turn it on\": Boot Check At Login=1, the line gone and answered for good (Boot Check Login Hint=0)" || bad "hint on: key '$(key)' hint '$(hkey)' $(grep -E '^(login-hint|message)' "$DUMP")"
[ "$(optst)" = "opt-bootcheck 1 1|$LABEL" ] && ok "the Options switch shows on" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"
[ "$(stat -c %a "$AF")" = 644 ] || [ "$(stat -c %a "$AF")" = 664 ] && ok "the entry is a plain file ($(stat -c %a "$AF"))" || bad "mode $(stat -c %a "$AF")"
gui optoff SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=opt:off
[ ! -e "$AF" ] && ok "switched off: the entry is removed" || bad "switched off: $AF still there"
[ "$(key)" = 0 ] && ok "switched off: Boot Check At Login=0 saved" || bad "key after off: '$(key)'"
[ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "the switch shows off" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"
! grep -q '^login-hint' "$DUMP" && [ "$(hkey)" = 0 ] && ok "switched off by the user: the line does not come back" || bad "the line came back: $(grep '^login-hint' "$DUMP")"
gui optrestart SRS_TEST_BOOTCHECK_BOOTROOT=1
[ ! -e "$AF" ] && [ "$(key)" = 0 ] && ! grep -q '^login-hint' "$DUMP" && ok "a new start with the key off (boot unit on): no entry written, no line" || bad "restart: $(ls "$AF" 2>&1) key '$(key)'"
gui opton SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=opt:on
entry_ok "switched on again" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && ok "switched on: Boot Check At Login=1 saved" || bad "key after on: '$(key)'"
rm -f "$AF"
gui opthand SRS_TEST_BOOTCHECK_BOOTROOT=1
[ ! -e "$AF" ] && ok "the entry removed by hand (key on): not written back at the next start" || bad "hand-removed entry written back"
[ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "the switch shows what is there (off)" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"

fresh opthintclose; af
gui opthintclose SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=hint:close
[ ! -e "$AF" ] && [ "$(key)" = 0 ] && [ "$(hkey)" = 0 ] && ! grep -q '^login-hint' "$DUMP" \
    && ok "the line's close button: nothing written, still off, the line gone (Boot Check Login Hint=0)" || bad "hint close: $(ls "$AF" 2>&1) key '$(key)' hint '$(hkey)' $(grep '^login-hint' "$DUMP")"
gui opthintclose2 SRS_TEST_BOOTCHECK_BOOTROOT=1
[ ! -e "$AF" ] && ! grep -q '^login-hint' "$DUMP" && [ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "closed is for good: the next start shows no line, and the switch is still in Options" || bad "after close: $(grep -E '^(login-hint|opt-bootcheck)' "$DUMP")"

fresh opthintopt; af
gui opthintopt SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=opt:on   # ticked in Options instead of the line's button
entry_ok "ticked in Options while the line was shown" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && [ "$(hkey)" = 0 ] && ok "ticking the option answers the line too (Boot Check Login Hint=0)" || bad "opt on: key '$(key)' hint '$(hkey)'"
gui opthintopt2 SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=opt:off
! grep -q '^login-hint' "$DUMP" && ok "a user who ticked the option never sees the line, also after unticking it" || bad "the line: $(grep '^login-hint' "$DUMP")"

fresh opthintfail; af
: >"$XDG_CONFIG_HOME/autostart"   # a file where the folder should be: the entry cannot be written
gui opthintfail SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=hint:on
has "$HINT" && [ "$(hkey)" = 1 ] && [ "$(key)" = 0 ] && grep -q '^message The login entry could not be written' "$DUMP" \
    && ok "\"Turn it on\" when the entry cannot be written: the line stays, the page says why, still off" || bad "hint fail: key '$(key)' hint '$(hkey)' $(grep -E '^(login-hint|message)' "$DUMP")"
rm -f "$XDG_CONFIG_HOME/autostart"

fresh optoldnounit; af   # an install from before 4.3 with the boot unit off: decided off as well
gui optoldnounit SRS_TEST_BOOTCHECK_BOOTROOT=0
# expectation reversed by A4: was "the key still absent" (and the entry written once the boot unit was on at a later start)
[ ! -e "$AF" ] && [ "$(key)" = 0 ] && has "$HINT" && ok "existing SRSDEF.ini, boot unit off: off, decided (key 0), the line shown" || bad "old, no unit: $(ls "$AF" 2>&1) key '$(key)'"
gui optoldnounit2 SRS_TEST_BOOTCHECK_BOOTROOT=1
[ ! -e "$AF" ] && [ "$(key)" = 0 ] && ok "the boot unit on by the next start: an existing install is never switched on silently" || bad "old, unit on later: $(cat "$AF" 2>&1) key '$(key)'"

echo "== a new install (no SRSDEF.ini before this start): on where the boot unit is on, never the line"
fresh optnoini; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # a new install: no SRSDEF.ini at all
gui optnoini SRS_TEST_BOOTCHECK_BOOTROOT=1
entry_ok "no SRSDEF.ini yet, boot unit on" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && ! grep -q '^Theme=' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "the default writes only its own key (no Theme: the window still follows the desktop)" \
    || bad "new install: key '$(key)', $(grep '^Theme' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" 2>&1)"
[ -z "$(hkey)" ] && ! grep -q '^login-hint' "$DUMP" && ok "a new install never shows the line (no Boot Check Login Hint key)" || bad "new install: hint '$(hkey)' $(grep '^login-hint' "$DUMP")"
# the default writes SRSDEF.ini before the tabs are read: that file (Boot Check's keys only) must not make a new user a "returning" one
grep -qx 'SRS-TEST: lineup at start: new or chosen' "$TMP/gui-optnoini.out" && ok "the first start is still a new user's for the tabs (Welcome, the default lineup)" || bad "lineup at the first start: $(grep '^SRS-TEST: lineup' "$TMP/gui-optnoini.out")"
[ "$(optst)" = "opt-bootcheck 1 1|$LABEL" ] && ok "the switch: on, can be changed" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"
if havegi; then
    [ "$(readback "$AF")" = "$SSB|boot-check|--notify#$SSB" ] && ok "X4: GLib reads the Exec line back as the absolute path beside srs-gui and two arguments; TryExec the same path" || bad "X4 GLib reads: '$(readback "$AF")'"
else
    echo "  skip  GLib check of the Exec line (no python3-gobject)"
fi
gui optnoini2 SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_BOOTCHECK_CLICK=hint:on   # (a click with no line there does nothing)
! grep -q '^login-hint' "$DUMP" && [ -z "$(hkey)" ] && ok "the next start of a new install: no line either" || bad "new install, second start: hint '$(hkey)'"
grep -qx 'SRS-TEST: lineup at start: new or chosen' "$TMP/gui-optnoini2.out" && ok "... and with only Boot Check's key in SRSDEF.ini the user is still new for the tabs" || bad "lineup at the second start: $(grep '^SRS-TEST: lineup' "$TMP/gui-optnoini2.out")"
fresh optold20; af; printf '[SRSDEF]\nTheme=Light\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # SRS 2.0's file: settings, no lineup
gui optold20 SRS_TEST_BOOTCHECK_BOOTROOT=1
grep -qx "SRS-TEST: lineup at start: returning (SRS 2.0's tabs)" "$TMP/gui-optold20.out" && ok "an SRSDEF.ini with settings and no lineup is still a returning user's (SRS 2.0's tabs kept)" || bad "lineup, 2.0 file: $(grep '^SRS-TEST: lineup' "$TMP/gui-optold20.out")"

fresh optclassic; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # a new install's first start from the Classic desktop action
GUI_NEW=--gui-classic gui optclassic SRS_TEST_BOOTCHECK_BOOTROOT=1
entry_ok "first start --gui-classic, boot unit on" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && ! grep -q '^Theme=' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" \
    && ok "--gui-classic first start: no Theme key stored (the classic window's Light is not saved as a choice)" \
    || bad "--gui-classic: key '$(key)', $(grep '^Theme' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" 2>&1)"

fresh optnounit; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # a new install whose boot unit is still off
gui optnounit SRS_TEST_BOOTCHECK_BOOTROOT=0
# expectation reversed by A4: was "the key still absent"; a new install that has not decided is now remembered as -1, so a
# later start (SRSDEF.ini is there by then) is not taken for an install from before 4.3
[ ! -e "$AF" ] && [ "$(key)" = -1 ] && ! grep -q '^login-hint' "$DUMP" && ok "new install, boot unit off: no entry, not decided yet (Boot Check At Login=-1), no line" || bad "no unit: $(ls "$AF" 2>&1) key '$(key)'"
[ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "the switch: off, can be changed" || bad "switch: $(grep '^opt-bootcheck' "$DUMP")"
# any change of an option saves the whole SRSDEF.ini (here: the settings read and saved, no window): the -1 must survive it
SRS_TEST_SETTINGS_REDACT=1 timeout 60 "$GUI" >"$TMP/save-noini.out" 2>&1 || bad "settings save: $(tail -2 "$TMP/save-noini.out")"
[ "$(key)" = -1 ] && grep -q '^Theme=' "$XDG_CONFIG_HOME/srs/SRSDEF.ini" && ok "after the settings were saved (the whole file is there now): still Boot Check At Login=-1" || bad "after a save: key '$(key)'"
gui optnounit2 SRS_TEST_BOOTCHECK_BOOTROOT=1
entry_ok "new install, the boot unit on by a later start" "Exec=$EXW boot-check --notify" "TryExec=$SSB"
[ "$(key)" = 1 ] && [ -z "$(hkey)" ] && ! grep -q '^login-hint' "$DUMP" && ok "then stored: Boot Check At Login=1, and no line" || bad "key: '$(key)' hint '$(hkey)'"

echo "== X4: the entry's program outside an AppImage (beside srs-gui; needing quotes; not there: by name)"
PQ="$TMPR/pro g\$x"; mkdir -p "$PQ"; cp "$PROG/srs-gui" "$PROG/sysreport-search" "$PQ/"
fresh optquote; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
GUI="$PQ/srs-gui" gui optquote SRS_TEST_BOOTCHECK_BOOTROOT=1
grep -qxF "Exec=\"$TMPR/pro g\\\\\$x/sysreport-search\" boot-check --notify" "$AF" && grep -qxF "TryExec=$PQ/sysreport-search" "$AF" \
    && ok "a folder with a space and a \$: Exec quoted as the Desktop Entry spec says, TryExec the plain path" || bad "quoted: $(grep -E '^(Try)?Exec=' "$AF" 2>&1)"
if havegi; then
    [ "$(readback "$AF")" = "$PQ/sysreport-search|boot-check|--notify#$PQ/sysreport-search" ] && ok "GLib reads that path back exactly (Exec argv and TryExec)" || bad "GLib reads: '$(readback "$AF")'"
else
    echo "  skip  GLib check of the quoted path (no python3-gobject)"
fi
PA=$TMPR/prog-alone; mkdir -p "$PA"; cp "$PROG/srs-gui" "$PA/"
fresh optalone; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
GUI="$PA/srs-gui" gui optalone SRS_TEST_BOOTCHECK_BOOTROOT=1
entry_ok "no sysreport-search beside srs-gui: the command by name (the fallback)" 'Exec=sysreport-search boot-check --notify' 'TryExec=sysreport-search'

echo "== the AppImage's entry, X10 (it follows an AppImage that moved) and X14 (no boot unit: the tooltip says what is missing)"
fresh optai; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
gui optai SRS_TEST_BOOTCHECK_BOOTROOT=1 APPIMAGE=/x/SRS.AppImage
entry_ok "AppImage" 'Exec="/x/SRS.AppImage" sysreport-search boot-check --notify' 'TryExec=/x/SRS.AppImage'
gui optai-moved SRS_TEST_BOOTCHECK_BOOTROOT=1 APPIMAGE=/x/SRS-4.3.1.AppImage
entry_ok "X10: started from another AppImage file (an update): the entry follows" 'Exec="/x/SRS-4.3.1.AppImage" sysreport-search boot-check --notify' 'TryExec=/x/SRS-4.3.1.AppImage'
T0=$(stat -c %Y.%i "$AF")
gui optai-same SRS_TEST_BOOTCHECK_BOOTROOT=1 APPIMAGE=/x/SRS-4.3.1.AppImage
[ "$(stat -c %Y.%i "$AF")" = "$T0" ] && ok "X10: the same AppImage again: the entry is not written again" || bad "X10: rewritten without a change"
gui optai-pkg SRS_TEST_BOOTCHECK_BOOTROOT=1
grep -qx 'TryExec=/x/SRS-4.3.1.AppImage' "$AF" && ok "X10: started outside an AppImage: the entry is left as it is (only an AppImage moves it)" || bad "X10: rewritten by a start outside an AppImage: $(grep '^TryExec' "$AF")"
rm -f "$AF"
gui optai-gone SRS_TEST_BOOTCHECK_BOOTROOT=1 APPIMAGE=/x/SRS-4.3.2.AppImage
[ ! -e "$AF" ] && ok "X10: no entry (switched off): a moved AppImage writes none" || bad "X10: an entry was written with the switch off"
fresh optai2; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"
gui optai2 SRS_TEST_BOOTCHECK_BOOTROOT=1 'APPIMAGE=/x/My Apps/$SRS.AppImage'
# the Desktop Entry spec: " ` $ \ get a backslash inside the quotes, then the key file's string escapes double every
# backslash (GLib refuses the whole Exec value with a single \$)
entry_ok "AppImage, a space and a \$ in its path" 'Exec="/x/My Apps/\\$SRS.AppImage" sysreport-search boot-check --notify' 'TryExec=/x/My Apps/$SRS.AppImage'
if havegi; then
    [ "$(readback "$AF")" = '/x/My Apps/$SRS.AppImage|sysreport-search|boot-check|--notify#/x/My Apps/$SRS.AppImage' ] && ok "GLib reads the Exec line back as the AppImage path and three arguments" || bad "GLib reads: '$(readback "$AF")'"
else
    echo "  skip  GLib check of the Exec line (no python3-gobject)"
fi
gui optai2same SRS_TEST_BOOTCHECK_BOOTROOT=1 'APPIMAGE=/x/My Apps/$SRS.AppImage'
T0=$(stat -c %Y.%i "$AF"); gui optai2same2 SRS_TEST_BOOTCHECK_BOOTROOT=1 'APPIMAGE=/x/My Apps/$SRS.AppImage'
[ "$(stat -c %Y.%i "$AF")" = "$T0" ] && ok "X10: a path with a \$ compares equal to its own entry (not rewritten at every start)" || bad "X10: the \$ path is rewritten every start"

fresh optai3; af; rm -f "$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # " ` \ % in the path: each escaped as the Desktop Entry spec says, read back by GLib
AI3='/x/a"b`c\d%e.AppImage'
gui optai3 SRS_TEST_BOOTCHECK_BOOTROOT=1 "APPIMAGE=$AI3"
grep -qxF 'Exec="/x/a\\"b\\`c\\\\d%%e.AppImage" sysreport-search boot-check --notify' "$AF" && grep -qxF 'TryExec=/x/a"b`c\\d%e.AppImage' "$AF" \
    && ok "AppImage path with \" \` \\ %: the Exec and TryExec lines (%%, backslashes doubled)" || bad "quoting: $(grep -E '^(Try)?Exec=' "$AF" 2>&1)"
if havegi; then
    [ "$(readback "$AF")" = "$AI3|sysreport-search|boot-check|--notify#$AI3" ] && ok "GLib reads the path back exactly (Exec argv and TryExec)" || bad "GLib reads: '$(readback "$AF")'"
else
    echo "  skip  GLib check of the quoted path (no python3-gobject)"
fi
T0=$(stat -c %Y.%i "$AF"); gui optai3same SRS_TEST_BOOTCHECK_BOOTROOT=1 "APPIMAGE=$AI3"
[ "$(stat -c %Y.%i "$AF")" = "$T0" ] && ok "X10: a path with a backslash compares equal to its own entry" || bad "X10: the backslash path is rewritten every start"

TIP_MISSING='The boot-time service (Refresh root data at boot) is not installed here, so the BIOS and memory rows are read only when you use Run as root in the menu, once after each start-up.'
fresh opttip; af
gui opttip0 SRS_TEST_BOOTCHECK_BOOTROOT=0 SRS_TEST_BOOTCHECK_UNIT=0
grep '^opt-bootcheck ' "$DUMP" | grep -qF "untick to remove it. $TIP_MISSING" && ok "X14: no boot unit installed (the AppImage): the tooltip says the BIOS and memory rows need Run as root after each start-up" \
    || bad "X14 tooltip: $(grep '^opt-bootcheck' "$DUMP")"
[ "$(optst)" = "opt-bootcheck 0 1|$LABEL" ] && ok "X14: the switch itself can still be changed" || bad "X14 switch: $(grep '^opt-bootcheck' "$DUMP")"
gui opttip1 SRS_TEST_BOOTCHECK_BOOTROOT=0 SRS_TEST_BOOTCHECK_UNIT=1
grep '^opt-bootcheck ' "$DUMP" | grep -q 'untick to remove it\.$' && ! grep -qF 'is not installed here' "$DUMP" && ok "X14: the boot unit installed: the tooltip without that sentence" || bad "X14 tooltip (unit there): $(grep '^opt-bootcheck' "$DUMP")"

RE=$TMP/runenv-flatpak; rm -rf "$RE"; mkdir -p "$RE"
printf '[Application]\nname=io.github.eugenesflanagin_spec.srs_sysinfo\n' >"$RE/.flatpak-info"; : >"$RE/environ"
fresh optsb; af
gui optsb SRS_TEST_BOOTCHECK_BOOTROOT=1 SRS_TEST_RUNENV_ROOT="$RE" SRS_TEST_BOOTCHECK_CLICK=opt:on   # a click on the greyed entry
[ ! -e "$AF" ] && [ ! -e "$XDG_CONFIG_HOME/autostart" ] && ok "inside a sandbox: no entry, even with the boot unit on and a click" || bad "sandbox: $(ls -A "$XDG_CONFIG_HOME/autostart" 2>&1)"
[ "$(optst)" = "opt-bootcheck 0 0|$LABEL (needs a session with root data)" ] && grep -q '^opt-bootcheck 0 0|.*|.' "$DUMP" \
    && ok "inside a sandbox: greyed out, needs a session with root data" || bad "sandbox switch: $(grep '^opt-bootcheck' "$DUMP")"
[ -z "$(key)" ] && ! grep -q '^login-hint' "$DUMP" && ok "inside a sandbox: no key stored, no line" || bad "sandbox key: '$(key)'"

echo "== Options: Start with the desktop (the tray entry): M4 its three Exec forms, M2 a replaced program file, M3 a failed write"
tf() { TF=$XDG_CONFIG_HOME/autostart/srs-gui.desktop; }
trayst() { grep '^opt-autostart ' "$DUMP" | cut -d'|' -f1; }
fresh trayplain; tf
gui trayplain SRS_TEST_BOOTCHECK_CLICK=tray:on
grep -qxF "Exec=$EXG --gui-tray" "$TF" 2>/dev/null && [ "$(grep -c '^Exec=' "$TF")" = 1 ] && grep -qx 'Type=Application' "$TF" \
    && ok "M4: a plain path: Exec=<this srs-gui> --gui-tray, not quoted" || bad "M4 plain: $(cat "$TF" 2>&1)"
[ "$(trayst)" = "opt-autostart 1 1" ] && ok "the switch shows on" || bad "tray switch: $(grep '^opt-autostart' "$DUMP")"
! grep -q '^SRS-TEST: Start with the desktop' "$TMP/gui-trayplain.out" && ok "nothing is said when it worked" || bad "said: $(grep '^SRS-TEST: Start' "$TMP/gui-trayplain.out")"
gui trayoff SRS_TEST_BOOTCHECK_CLICK=tray:off
[ ! -e "$TF" ] && [ "$(trayst)" = "opt-autostart 0 1" ] && ok "unticked: the entry is removed" || bad "tray off: $(ls "$TF" 2>&1)"
fresh trayquote; tf
GUI="$PQ/srs-gui" gui trayquote SRS_TEST_BOOTCHECK_CLICK=tray:on
grep -qxF "Exec=\"$TMPR/pro g\\\\\$x/srs-gui\" --gui-tray" "$TF" 2>/dev/null && ok "M4: a path with a space and a \$: quoted as the Desktop Entry spec says" || bad "M4 quoted: $(grep '^Exec' "$TF" 2>&1)"
fresh trayai; tf
AIT='/tmp/a b/$x%.AppImage'
gui trayai SRS_TEST_BOOTCHECK_CLICK=tray:on "APPIMAGE=$AIT"
grep -qxF 'Exec="/tmp/a b/\\$x%%.AppImage" --gui-tray' "$TF" 2>/dev/null && ok "M4: from an AppImage: the AppImage file, quoted (\$ escaped, % doubled)" || bad "M4 AppImage: $(grep '^Exec' "$TF" 2>&1)"
if havegi; then
    [ "$(readback "$TF")" = "$AIT|--gui-tray#" ] && ok "M4: GLib reads the AppImage entry back as that path and --gui-tray" || bad "M4 GLib (AppImage): '$(readback "$TF")'"
    fresh trayquote2; tf; GUI="$PQ/srs-gui" gui trayquote2 SRS_TEST_BOOTCHECK_CLICK=tray:on
    [ "$(readback "$TF")" = "$PQ/srs-gui|--gui-tray#" ] && ok "M4: GLib reads the quoted program path back exactly" || bad "M4 GLib (quoted): '$(readback "$TF")'"
    fresh trayplain2; tf; gui trayplain2 SRS_TEST_BOOTCHECK_CLICK=tray:on
    [ "$(readback "$TF")" = "$PROG/srs-gui|--gui-tray#" ] && ok "M4: GLib reads the plain entry back as this srs-gui and --gui-tray" || bad "M4 GLib (plain): '$(readback "$TF")'"
else
    echo "  skip  GLib check of the tray entry (no python3-gobject)"
fi

fresh trayfail; tf
: >"$XDG_CONFIG_HOME/autostart"   # a file where the folder should be: the entry cannot be written
gui trayfail SRS_TEST_BOOTCHECK_CLICK=tray:on
[ ! -e "$TF" ] && [ "$(trayst)" = "opt-autostart 0 1" ] && ok "M3: the entry could not be written: the tick goes back to off (what is on disk)" || bad "M3: $(grep '^opt-autostart' "$DUMP")"
grep -q '^SRS-TEST: Start with the desktop: The start-up entry could not be written, so SRS will not start with the desktop (' "$TMP/gui-trayfail.out" \
    && ok "M3: and one plain sentence says so" || bad "M3 sentence: $(grep '^SRS-TEST' "$TMP/gui-trayfail.out")"
rm -f "$XDG_CONFIG_HOME/autostart"

# M2: the program file replaced while SRS runs (a package upgrade): /proc/self/exe then ends in " (deleted)". Made here by
# starting srs-gui through an open descriptor of a copy that is removed first (and, for the upgrade, put back at the path)
PD=$TMPR/prog-del; mkdir -p "$PD"
delrun() {   # delrun TAG PUT-BACK(0|1) [VAR=VALUE...]: srs-gui started from $PD/srs-gui, which is gone (or replaced) by then
    local tag=$1 back=$2; shift 2
    cp "$PROG/srs-gui" "$PD/srs-gui"
    exec 9<"$PD/srs-gui"; rm -f "$PD/srs-gui"
    [ "$back" = 1 ] && cp "$PROG/srs-gui" "$PD/srs-gui"
    GUI=/proc/self/fd/9 gui "$tag" "$@"
    exec 9<&-
}
fresh traydel; tf
delrun traydel 1 SRS_TEST_BOOTCHECK_CLICK=tray:on
grep -qxF "Exec=$PD/srs-gui --gui-tray" "$TF" 2>/dev/null && ! grep -q 'deleted' "$TF" && [ "$(trayst)" = "opt-autostart 1 1" ] \
    && ok "M2: the running file was replaced: the entry names the new file at the same path, without \" (deleted)\"" || bad "M2 replaced: $(grep '^Exec' "$TF" 2>&1) $(grep '^opt-autostart' "$DUMP")"
fresh traygone; tf
delrun traygone 0 SRS_TEST_BOOTCHECK_CLICK=tray:on
[ ! -e "$TF" ] && [ "$(trayst)" = "opt-autostart 0 1" ] && ok "M2: the running file is gone and nothing is at its path: no entry, the tick goes back" || bad "M2 gone: $(cat "$TF" 2>&1) $(grep '^opt-autostart' "$DUMP")"
grep -q "^SRS-TEST: Start with the desktop: SRS's own program file is no longer where it was started from" "$TMP/gui-traygone.out" \
    && ok "M2: and the window says why" || bad "M2 sentence: $(grep '^SRS-TEST' "$TMP/gui-traygone.out")"
GUI=$GUI0

# ---- 4.3 Task 28: stream F shown in SRS. The [cpu] item's amd-pstate extras, [x3d] and [irqmap] through the command line
# ($1); the Processor page's tabs (Enthusiast lineup) and Show all; the CPU Tuning window's AOD line. Made-up trees only
# (F's committed fixtures, read only, and a made-up /proc with device names this PC cannot have); a stand-in systemctl
# (F's tests/irq_fixtures/fake-systemctl) - this PC's systemctl never runs under SRS_TESTING=1, its /proc/interrupts is
# never read (an absolute SRS_TEST_PROC_ROOT). The [cpu] table itself still reads this PC's cpufreq (sec_cpu.c's literal
# /sys path, read only): only the extras' lines are checked.
SRS=${1:-}
XFIX=$SRC/tests/x3d_fixtures AFIX=$SRC/tests/aod_fixtures
IRQP=$TMP/proc-t28   # 12 device interrupts on 4 CPUs, named t28madeup0 .. 11 (the busiest first), and the timer line
mkdir -p "$IRQP/proc"
{ printf '           CPU0       CPU1       CPU2       CPU3\n'
  for i in 0 1 2 3 4 5 6 7 8 9 10 11; do
      printf ' %3d: %10d %10d %10d %10d  PCI-MSIX-0000:%02x:00.0 0-edge      t28madeup%d\n' $((40 + i)) $(((12 - i) * 1000)) 7 0 0 $((i + 1)) $i
      mkdir -p "$IRQP/proc/irq/$((40 + i))"
      echo 0-3 >"$IRQP/proc/irq/$((40 + i))/smp_affinity_list"; echo 0 >"$IRQP/proc/irq/$((40 + i))/effective_affinity_list"
  done
  printf 'LOC:          5          5          5          5   Local timer interrupts\n'; } >"$IRQP/proc/interrupts"
T28ENV="SRS_TEST_PROC_ROOT=$IRQP SRS_TEST_SYSTEMCTL=$SRC/tests/irq_fixtures/fake-systemctl"
save() {   # save TAG ITEM [VAR=VALUE ...]: sysreport-search -save=[ITEM]=STDOUT into $TMP/save-TAG
    local tag=$1 item=$2; shift 2
    fresh "save-$tag"
    env "$@" timeout 60 "$SRS" "-save=[$item]=STDOUT" --no-redact >"$TMP/save-$tag" 2>"$TMP/save-$tag.err" || bad "save $tag: exit $?: $(tail -3 "$TMP/save-$tag.err")"
}
if [ -x "$SRS" ]; then
    echo "== Task 28: the [cpu] item's amd-pstate extras"
    save pse cpu SRS_TEST_SYSFS_ROOT="$XFIX/pstate-extras"
    grep -qxF 'Dynamic EPP (amd-pstate): on.' "$TMP/save-pse" && grep -qxF 'Floor frequency (amd-pstate): 3000 MHz on every core.' "$TMP/save-pse" \
        && ok "[cpu] with the pstate-extras tree: the dynamic EPP and floor lines (this PC's kernel has neither: the made-up tree was read)" \
        || bad "pstate extras: $(grep -i 'amd-pstate' "$TMP/save-pse")"
    save psenone cpu SRS_TEST_SYSFS_ROOT="$XFIX/pstate-none"
    # (the table's rows are this PC's: only the item's own header, which every PC prints, and the absent lines are checked)
    grep -q '^\[cpu\]' "$TMP/save-psenone" && ! grep -qE 'Dynamic EPP|Floor frequency' "$TMP/save-psenone" \
        && ok "[cpu] with the pstate-none tree: the item, and neither line (no \"not available\" noise)" || bad "pstate-none: $(grep -iE '^\[cpu|EPP|Floor' "$TMP/save-psenone" | head -3)"
    echo "== Task 28: [x3d] and [irqmap] in the report"
    save x3d x3d SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d"
    grep -qF 'CCD 0: 96 MB, V-Cache; CCD 1: 32 MB' "$TMP/save-x3d" && grep -q '^\[x3d\]' "$TMP/save-x3d" \
        && ok "[x3d] on a made-up two-CCD 9950X3D: L3 per CCD (this PC has one CCD)" || bad "x3d: $(head -5 "$TMP/save-x3d")"
    save x3dintel x3d SRS_TEST_SYSFS_ROOT="$XFIX/intel"
    grep -qxF 'This CPU has no 3D V-Cache.' "$TMP/save-x3dintel" && ok "[x3d] on a made-up Intel CPU: the one sentence" || bad "x3d intel: $(cat "$TMP/save-x3dintel")"
    save irq irqmap $T28ENV
    grep -qF 'Showing the 10 busiest of 12 device interrupts.' "$TMP/save-irq" && grep -qF 't28madeup0' "$TMP/save-irq" && ! grep -qF 't28madeup11' "$TMP/save-irq" \
        && grep -qF 'irqbalance is not running (service inactive).' "$TMP/save-irq" \
        && ok "[irqmap] on a made-up /proc: the 10 busiest of 12, the stand-in systemctl's answer" || bad "irqmap: $(cat "$TMP/save-irq" | head -20)"
    save irqall 'irqmap:all' $T28ENV
    grep -qF 't28madeup11' "$TMP/save-irqall" && ! grep -qF 'Showing the 10 busiest' "$TMP/save-irqall" \
        && ok "[irqmap:all]: every one of the 12" || bad "irqmap:all: $(cat "$TMP/save-irqall" | head -20)"
fi

echo "== Task 28: the Processor page's tabs (Enthusiast lineup): X3D V-Cache and Where Interrupts Land after Processors"
# tabdump TAG ITEM [VAR=VALUE ...]: srs-gui --gui-new --gui-open=ITEM; SRS_TEST_TAB_DUMP writes the page, the tab, the tab
# before it, its buttons and its text, then srs-gui ends. TAB_PRE: a function run in the new scratch home first (what is stored)
tabdump() {
    local tag=$1 item=$2; shift 2
    fresh "tab-$tag"; ${TAB_PRE:-:}; printf '[SRSDEF]\nTheme=Light\n%s[Tabs]\nLineup=Enthusiast\n' "${TAB_INI:-}" >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"   # TAB_INI: more [SRSDEF] lines (Task 33)
    DUMP=$TMP/tab-$tag; rm -f "$DUMP"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 SRS_TEST_TAB_DUMP="$DUMP" "$@" \
        timeout 120 xvfb-run -a -s "-screen 0 1600x1000x24 -nolisten tcp" nice -n 19 "$GUI" --gui-new "--gui-open=$item" >"$TMP/gui-tab-$tag.out" 2>&1
    GRC=$?
    [ "$GRC" = 0 ] || bad "tab $tag: srs-gui ended with $GRC: $(tail -3 "$TMP/gui-tab-$tag.out")"
    [ -s "$DUMP" ] || { bad "tab $tag: no dump"; : >"$DUMP"; }
    srs_glib_check "$TMP/gui-tab-$tag.out" "tab $tag" && nok=$((nok + 1)) || nbad=$((nbad + 1))
}
tabdump x3d x3d SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d"
has 'page=Processor' && has 'tab=X3D V-Cache' && has 'after=Processors' && ok "X3D V-Cache: a tab of the Processor page, right after Processors" || bad "x3d tab: $(head -4 "$DUMP")"
grep -qF 'CCD 0: 96 MB, V-Cache; CCD 1: 32 MB' "$DUMP" && ok "  ... its text from the made-up two-CCD tree" || bad "x3d tab text: $(sed -n '6,10p' "$DUMP")"
tabdump irq irqmap SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" $T28ENV
has 'page=Processor' && has 'tab=Where Interrupts Land' && has 'after=X3D V-Cache' && ok "Where Interrupts Land: the next tab, after X3D V-Cache" || bad "irq tab: $(head -4 "$DUMP")"
grep -q '^buttons=.*!irqall' "$DUMP" && ok "  ... with its Show all switch" || bad "irq buttons: $(grep '^buttons=' "$DUMP")"
grep -qF 'Showing the 10 busiest of 12 device interrupts.' "$DUMP" && ! grep -qF 't28madeup11' "$DUMP" && ok "  ... the 10 busiest at first" || bad "irq tab text: $(grep -E 't28|Showing' "$DUMP")"
tabdump irqall irqmap SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" $T28ENV SRS_TEST_IRQMAP_SHOW_ALL=1
grep -qF 't28madeup11' "$DUMP" && ! grep -qF 'Showing the 10 busiest' "$DUMP" && ok "Show all switched on: every one of the 12" || bad "show all: $(grep -E 't28|Showing' "$DUMP")"

echo "== 4.3 final review F8: the X3D V-Cache tab is hidden on a CPU without V-Cache (the item itself still answers)"
# the tab before Where Interrupts Land tells whether the X3D V-Cache tab is there (X3D tree above: after=X3D V-Cache)
for tree in intel 2ccd-9950 no-l3; do
    tabdump "nox3d-$tree" irqmap SRS_TEST_SYSFS_ROOT="$XFIX/$tree" $T28ENV
    has 'page=Processor' && has 'tab=Where Interrupts Land' && has 'after=Processors' \
        && ok "made-up $tree (no V-Cache): no X3D V-Cache tab - Where Interrupts Land comes right after Processors" || bad "nox3d $tree: $(head -4 "$DUMP")"
done
tabdump x3d1 irqmap SRS_TEST_SYSFS_ROOT="$XFIX/1ccd-7800x3d" $T28ENV
has 'after=X3D V-Cache' && ok "made-up one-CCD 7800X3D: the X3D V-Cache tab is there" || bad "x3d 1ccd: $(head -4 "$DUMP")"
tabdump x3dasked x3d SRS_TEST_SYSFS_ROOT="$XFIX/intel"   # asked for by name (--gui-open=x3d): opened, with its one sentence
has 'page=Processor' && has 'tab=X3D V-Cache' && grep -qxF 'This CPU has no 3D V-Cache.' "$DUMP" \
    && ok "--gui-open=x3d on the Intel tree: the tab opens when asked for, and says 'This CPU has no 3D V-Cache.'" || bad "x3d asked: $(head -8 "$DUMP")"

echo "== 4.3 final review X2: a network device named after its MAC in Where Interrupts Land - the saved item and the tab's Copy follow Redact"
IRQX=$TMP/proc-x2   # two made-up devices named after a MAC (enx with a queue name, wlx)
mkdir -p "$IRQX/proc"
{ printf '           CPU0       CPU1       CPU2       CPU3\n'
  printf '  40:       9000          7          0          0  PCI-MSIX-0000:05:00.0 1-edge      enx02005e123456-TxRx-0\n'
  printf '  41:       5000          7          0          0  PCI-MSI 524288-edge      wlx02005e654321\n'
  printf 'LOC:          5          5          5          5   Local timer interrupts\n'; } >"$IRQX/proc/interrupts"
X2ENV="SRS_TEST_PROC_ROOT=$IRQX SRS_TEST_SYSTEMCTL=$SRC/tests/irq_fixtures/fake-systemctl"
if [ -n "$SRS" ] && [ -x "$SRS" ]; then
    fresh save-x2
    env $X2ENV timeout 60 "$SRS" '-save=[irqmap]=STDOUT' >"$TMP/x2-save" 2>"$TMP/x2-save.err" || bad "x2 save: exit $?"
    grep -qF 'enx02005eXXXXXX' "$TMP/x2-save" && grep -qF 'wlx02005eXXXXXX' "$TMP/x2-save" && ! grep -qE '123456|654321' "$TMP/x2-save" \
        && ok "-save=[irqmap] (no switch): the Device column keeps only the maker's half (enx02005eXXXXXX, wlx02005eXXXXXX)" || bad "x2 save: $(grep -E 'enx|wlx' "$TMP/x2-save")"
    env $X2ENV timeout 60 "$SRS" '-save=[irqmap]=STDOUT' --no-redact >"$TMP/x2-save-raw" 2>"$TMP/x2-save.err" || bad "x2 save --no-redact: exit $?"
    grep -qF 'enx02005e123456' "$TMP/x2-save-raw" && grep -qF 'wlx02005e654321' "$TMP/x2-save-raw" && ok "  ... with --no-redact: the full names" || bad "x2 save --no-redact: $(grep -E 'enx|wlx' "$TMP/x2-save-raw")"
fi
tabdump x2on irqmap SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" $X2ENV SRS_TEST_TAB_COPY="$TMP/x2-copy-on"   # (no Redact line in the settings: on, the default)
grep -qF 'enx02005e123456' "$DUMP" && ok "Redact on: the tab itself shows the device's name (the panel is not masked)" || bad "x2 tab: $(grep -E 'enx|wlx' "$DUMP")"
grep -qF 'enx02005eXXXXXX' "$TMP/x2-copy-on" && grep -qF 'wlx02005eXXXXXX' "$TMP/x2-copy-on" && ! grep -qE '123456|654321' "$TMP/x2-copy-on" \
    && ok "Redact on: the tab's Copy keeps only the maker's half, like the saved item" || bad "x2 Copy, Redact on: $(grep -E 'enx|wlx' "$TMP/x2-copy-on" 2>/dev/null)"
TAB_INI=$'Redact Reports=0\nRedact Reports Default=3\n' tabdump x2off irqmap SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" $X2ENV SRS_TEST_TAB_COPY="$TMP/x2-copy-off"
grep -qF 'enx02005e123456' "$TMP/x2-copy-off" && grep -qF 'wlx02005e654321' "$TMP/x2-copy-off" \
    && ok "Redact off: the tab's Copy has the full names (the user decides)" || bad "x2 Copy, Redact off: $(grep -E 'enx|wlx' "$TMP/x2-copy-off" 2>/dev/null)"

echo "== 4.3 re-review: Copy on the Boot Check tab hides IP addresses and the user's name in the journal lines it quotes, and follows Redact"
# the stored start-up: no shutdown, three lines of last warnings (an IPv4 address and the user's name, an IPv6 address, a
# made-up MAC) and an AGESA version that changed since the good settings - a dotted version is an item's value, never masked
x3copy_store() {
    stored "$END_LOST"; good
    printf 'item root 1 bios.agesa ComboAm5PI 1.3.0.1\n' >>"$C/boots/000002-$ID.snap"
    printf 'item root 1 bios.agesa ComboAm5PI 1.2.0.3\n' >>"$D/good.snap"
    { printf 'end.tail sshd: Failed password for MYUSER from 192.0.2.44 port 22 ssh2\n'
      printf 'end.tail mount: /home/MYUSER/nas: connection to 2001:db8::17 timed out\n'
      printf 'end.tail kernel: r8169 eth0: link down on 0a:1b:2c:3d:4e:5f\n'; } >>"$C/boots/000002-$ID.snap"
}
TAB_PRE=x3copy_store tabdump x3copy-on bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_TAB_COPY="$TMP/x3-copy-on"   # (no Redact line in the settings: on, the default)
has 'page=Operating system' && has 'tab=Boot Check' && ok "the Boot Check tab of Operating system (its Report is what Copy gives)" || bad "x3copy tab: $(head -4 "$DUMP")"
CP=$TMP/x3-copy-on
grep -qF 'sshd: Failed password for XXXXXX from XXX.X.X.XX port 22 ssh2' "$CP" && ! grep -qE 'MYUSER|192\.0\.2\.' "$CP" \
    && ok "Redact on: Copy hides the IPv4 address and the user's name in the quoted journal line" || bad "x3 Copy, IPv4 and user name: $(grep -E 'sshd|MYUSER' "$CP" 2>/dev/null)"
grep -qF 'mount: /home/XXXXXX/nas: connection to ' "$CP" && ! grep -qiF '2001:db8' "$CP" \
    && ok "Redact on: Copy hides the IPv6 address too" || bad "x3 Copy, IPv6: $(grep -E 'mount:' "$CP" 2>/dev/null)"
grep -qF 'link down on 0a:1b:2c:XX:XX:XX' "$CP" && ok "Redact on: the MAC address keeps only the maker's half, as before" || bad "x3 Copy, MAC: $(grep -F 'link down' "$CP" 2>/dev/null)"
grep -qF 'ComboAm5PI 1.3.0.1' "$CP" && grep -qF 'ComboAm5PI 1.2.0.3' "$CP" && ok "Redact on: the AGESA version 1.3.0.1 (an item's value, not journal text) is not masked" || bad "x3 Copy, the dotted version: $(grep -iE 'agesa|ComboAm5PI' "$CP" 2>/dev/null)"
grep -qF 'The last warnings it logged:' "$CP" && grep -qF 'How the last start-up ended' "$CP" && [ "$(grep -c . "$CP")" -ge 8 ] && ok "  ... and it is the whole item's text" || bad "x3 Copy text: $(head -12 "$CP" 2>/dev/null)"
TAB_INI=$'Redact Reports=0\nRedact Reports Default=3\n' TAB_PRE=x3copy_store tabdump x3copy-off bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_TAB_COPY="$TMP/x3-copy-off"
CP=$TMP/x3-copy-off
grep -qF 'sshd: Failed password for MYUSER from 192.0.2.44 port 22 ssh2' "$CP" && grep -qF 'connection to 2001:db8::17 timed out' "$CP" && grep -qF '0a:1b:2c:3d:4e:5f' "$CP" \
    && grep -qF 'ComboAm5PI 1.3.0.1' "$CP" && ok "Redact off: Copy has the full text (the user decides)" || bad "x3 Copy, Redact off: $(grep -E 'sshd|mount:|link down|ComboAm5PI' "$CP" 2>/dev/null)"
# masking changes characters only: with every masked line taken out, the two copies are the same text, line for line
[ "$(wc -l <"$TMP/x3-copy-on")" = "$(wc -l <"$TMP/x3-copy-off")" ] && diff <(grep -vE 'sshd:|mount:|link down|root=UUID' "$TMP/x3-copy-on") <(grep -vE 'sshd:|mount:|link down|root=UUID' "$TMP/x3-copy-off") >/dev/null \
    && ok "  ... and apart from the masked lines the two copies are the same text" || bad "x3 Copy: Redact on and off differ outside the masked lines: $(diff <(grep -vE 'sshd:|mount:|link down|root=UUID' "$TMP/x3-copy-on") <(grep -vE 'sshd:|mount:|link down|root=UUID' "$TMP/x3-copy-off") | head -4)"

# the tab's text has two sources (Options > Sortable tables on: the item's own order; off: the view): both give the same copy,
# so the masked copy (drawn in the item's own order) is the tab's text whichever is set
TAB_INI=$'Redact Reports=0\nRedact Reports Default=3\nSortable Tables=0\n' TAB_PRE=x3copy_store tabdump x3copy-off-plain bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_TAB_COPY="$TMP/x3-copy-off-plain"
cmp -s "$TMP/x3-copy-off" "$TMP/x3-copy-off-plain" && [ -s "$TMP/x3-copy-off-plain" ] && ok "  ... with Sortable tables off the copied text is the same" || bad "x3 Copy: Sortable tables off gives another text: $(diff "$TMP/x3-copy-off" "$TMP/x3-copy-off-plain" | head -4)"
TAB_INI=$'Sortable Tables=0\n' TAB_PRE=x3copy_store tabdump x3copy-on-plain bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_TAB_COPY="$TMP/x3-copy-on-plain"
cmp -s "$TMP/x3-copy-on" "$TMP/x3-copy-on-plain" && [ -s "$TMP/x3-copy-on-plain" ] && ok "  ... and the masked copy too" || bad "x3 Copy, Redact on: Sortable tables off gives another text: $(diff "$TMP/x3-copy-on" "$TMP/x3-copy-on-plain" | head -4)"
# 4.3 release check I-1: Menu > Copy This Tab on a Boot Check tab still on its page (the Report never shown) gives the
# same text as the tab's Copy button, with Redact off and on (it copied an empty text with Redact off)
TAB_INI=$'Redact Reports=0\nRedact Reports Default=3\n' TAB_PRE=x3copy_store tabdump i1menu-off bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_MENU_COPY="$TMP/i1-menu-off"
cmp -s "$TMP/x3-copy-off" "$TMP/i1-menu-off" && [ "$(grep -c . "$TMP/i1-menu-off")" -ge 8 ] && ok "Menu > Copy This Tab, Redact off, Report never shown: the same text as the Copy button" || bad "I-1 menu Copy, Redact off: $(head -3 "$TMP/i1-menu-off" 2>/dev/null)"
TAB_PRE=x3copy_store tabdump i1menu-on bootcheck SRS_TEST_EXPLAIN_USER=MYUSER SRS_TEST_MENU_COPY="$TMP/i1-menu-on"
cmp -s "$TMP/x3-copy-on" "$TMP/i1-menu-on" && [ -s "$TMP/i1-menu-on" ] && ok "  ... and with Redact on" || bad "I-1 menu Copy, Redact on: $(diff "$TMP/x3-copy-on" "$TMP/i1-menu-on" | head -4)"

echo "== Task 28: the CPU Tuning window's AOD line"
# ctw TAG ROOT: srs-gui --gui-open=cputune with a made-up /sys; its test script dumps the window once the first reading is in
ctw() {
    local tag=$1 root=$2
    fresh "ctw-$tag"
    L=$TMP/ctw-$tag.log; rm -f "$L"
    printf 'wait 2500\ndump\nquit\n' >"$TMP/ctw-$tag.script"
    : >"$TMP/kmsg-t28"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 SRS_TEST_SYSFS_ROOT="$root" SRS_TEST_CPUSEE_KMSG="$TMP/kmsg-t28" SRS_TEST_CTW_SCRIPT="$TMP/ctw-$tag.script" SRS_TEST_CTW_LOG="$L" \
        timeout 120 xvfb-run -a -s "-screen 0 1600x1000x24 -nolisten tcp" nice -n 19 "$GUI" --gui-new --gui-open=cputune >"$TMP/gui-ctw-$tag.out" 2>&1
    GRC=$?
    [ "$GRC" = 0 ] || bad "ctw $tag: srs-gui ended with $GRC: $(tail -3 "$TMP/gui-ctw-$tag.out")"
    [ -s "$L" ] || { bad "ctw $tag: no log"; : >"$L"; }
    srs_glib_check "$TMP/gui-ctw-$tag.out" "ctw $tag" && nok=$((nok + 1)) || nbad=$((nbad + 1))
}
AODNODRV="AMD's overclocking interface is present on this board; Linux has no driver for it yet (one was proposed upstream in October 2026). When it arrives, SRS can show settings that apply at the next start-up."
ctw nodrv "$AFIX/present-no-driver"
grep -qxF "aod: $AODNODRV | shown" "$L" && ok "the interface on the board, no driver: the plain line, shown" || bad "aod: $(grep '^aod' "$L")"
ctw drv "$AFIX/driver-attrs"
grep -qxF "aod: AMD's overclocking interface: driver amd-wmi-aod loaded: 3 settings readable | shown" "$L" \
    && ok "a made-up driver (none exists for this PC): its name and 3 settings readable" || bad "aod driver: $(grep '^aod' "$L")"
ctw absent "$AFIX/absent"
grep -qxF "aod: (none)" "$L" && ok "no interface on the board: nothing shown" || bad "aod absent: $(grep '^aod' "$L")"

echo "== Task 33: the Run on choice on the CPU Benchmark and Cache & Memory pages (two-CCD AMD chips only)"
# tabdump (above) on the benchmark pages: the dump's runon= line lists the drop-down's entries and the chosen one, or says
# "hidden". SRS_TEST_RUNON_PICK=N (SRS_TESTING=1) picks entry N through the drop-down itself first; its own handler then writes
# only its key to SRSDEF.ini (never the keys only a full save writes). Nothing runs: no Run is pressed.
ini() { cat "$XDG_CONFIG_HOME/srs/SRSDEF.ini"; }
inikeys() { ini | grep -c '='; }
for pg in benchmark:Benchmark cache-memory:Cache\ Memory; do
    item=${pg%%:*} key="${pg#*:} Run On"
    tabdump "ro1-$item" "$item" SRS_TEST_SYSFS_ROOT="$XFIX/1ccd-7800x3d"
    has 'runon=hidden' && ok "$item, one-CCD 7800X3D: no Run on choice" || bad "$item 1ccd: $(grep '^runon=' "$DUMP" || echo 'no runon line')"
    TAB_INI="$key=ccd1"$'\n' tabdump "roi-$item" "$item" SRS_TEST_SYSFS_ROOT="$XFIX/intel"   # (a key from another PC: still hidden)
    has 'runon=hidden' && ok "$item, Intel: no Run on choice" || bad "$item intel: $(grep '^runon=' "$DUMP" || echo 'no runon line')"
    n0=2   # fresh(): Theme and Lineup
    tabdump "ro2-$item" "$item" SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d"
    has 'runon=whole CPU|CCD 0 (V-Cache)|CCD 1 active=0' && ok "$item, two-CCD 9950X3D: whole CPU | CCD 0 (V-Cache) | CCD 1, whole CPU chosen" \
        || bad "$item 2ccd: $(grep '^runon=' "$DUMP" || echo 'no runon line')"
    [ "$(inikeys)" = "$n0" ] && ! ini | grep -q 'Run On' && ok "  ... opening the page wrote nothing to SRSDEF.ini" || bad "  ... SRSDEF.ini changed: $(ini | tr '\n' ' ')"
    tabdump "ro2p-$item" "$item" SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" SRS_TEST_RUNON_PICK=2
    has 'runon=whole CPU|CCD 0 (V-Cache)|CCD 1 active=2' && ok "$item: CCD 1 picked" || bad "$item pick: $(grep '^runon=' "$DUMP")"
    ini | grep -qxF "$key=ccd1" && ok "  ... SRSDEF.ini: $key=ccd1" || bad "  ... SRSDEF.ini: $(ini | tr '\n' ' ')"
    ini | grep -qxF 'Theme=Light' && ! ini | grep -qE '^(Colour Find Text|Text Size|Tray Icon|Classic View)=' && [ "$(inikeys)" = $((n0 + 1)) ] \
        && ok "  ... only that key was written (Theme kept, no key of a full save)" || bad "  ... SRSDEF.ini: $(ini | tr '\n' ' ')"
    # the saved choice comes back at the next opening (a new scratch home with only that key)
    TAB_INI="$key=ccd1"$'\n' tabdump "ro2s-$item" "$item" SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d"
    has 'runon=whole CPU|CCD 0 (V-Cache)|CCD 1 active=2' && ok "  ... and comes back at the next opening" || bad "$item saved: $(grep '^runon=' "$DUMP")"
done

echo "== Task 33 fix round 1: Run pressed on Cache & Memory with CCD 1 saved (the made-up two-CCD tree)"
# benchauto TAG PREFIX: srs-gui opens Cache & Memory (SRS_OPEN=cachemem) with "Cache Memory Run On=ccd1" saved; the existing
# SRS_TEST_BENCH_AUTO hook sets the smallest settings (0.2 s a test, 1 thread), presses Run and answers the question Yes;
# srs-gui is ended once its log says the run ended or did not start. PREFIX (e.g. "taskset -c 0-3") runs before srs-gui.
# A quiet made-up /proc for the busy figures; pinned threads write their CPU list to $AFF (SRS_TEST_BENCH_AFFINITY_DUMP).
benchauto() {
    local tag=$1 pre=$2
    fresh "ba-$tag"; printf '[SRSDEF]\nTheme=Light\nCache Memory Run On=ccd1\n[Tabs]\nLineup=Expert\n' >"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    LOG=$TMP/ba-$tag.log AFF=$TMP/ba-$tag.aff; rm -f "$LOG" "$AFF"
    env -u WAYLAND_DISPLAY -u GTK_THEME GDK_BACKEND=x11 SRS_TEST_SYSFS_ROOT="$XFIX/2ccd-9950x3d" SRS_TEST_BUSY_PROC="$SRC/tests/busy_fixtures/quiet" \
        SRS_TEST_BENCH_AFFINITY_DUMP="$AFF" SRS_TEST_TERMS_ANSWER=agree SRS_TEST_BENCH_AUTO=cachemem,0.2,1,0 SRS_OPEN=cachemem \
        timeout 150 xvfb-run -a -s "-screen 0 1600x1000x24 -nolisten tcp" bash -c '
            $2 nice -n 19 "$0" >"$1" 2>&1 & g=$!
            for i in $(seq 1 240); do grep -qE "SRS-TEST: bench .*(done|not started)" "$1" && break; kill -0 $g 2>/dev/null || break; sleep 0.5; done
            kill $g 2>/dev/null; wait $g 2>/dev/null; exit 0' "$GUI" "$LOG" "$pre"
    [ -s "$LOG" ] || { bad "benchauto $tag: no log"; : >"$LOG"; }
    grep -q 'SRS-TEST: bench cachemem run pressed' "$LOG" || bad "benchauto $tag: Run was not pressed: $(grep SRS-TEST "$LOG" | tail -3)"
    srs_glib_check "$LOG" "benchauto $tag" && nok=$((nok + 1)) || nbad=$((nbad + 1))
}
CM_TXT() { cat "$XDG_CACHE_HOME/srs/bench-cachemem.txt" 2>/dev/null; }
REFUSE='Not started: SRS may not use the CPUs of CCD 1 (taskset or a cgroup keeps it off them). Run it on the whole CPU.'
benchauto taskset "taskset -c 0-3"
grep -qxF "SRS-TEST: bench run-on not started status=$REFUSE" "$LOG" && ok "under taskset -c 0-3: '$REFUSE' (status line and the SRS-TEST line)" \
    || bad "taskset: $(grep SRS-TEST "$LOG" | tail -3)"
! grep -q 'SRS-TEST: bench cachemem done' "$LOG" && [ -z "$(CM_TXT)" ] && [ ! -e "$AFF" ] && ok "  ... nothing ran: no worker, no result file, nothing pinned" \
    || bad "  ... something ran: $(grep SRS-TEST "$LOG" | tail -2)"
if python3 -I -c 'import os, sys; sys.exit(not {8,9,10,11,12,13,14,15,24,25,26,27,28,29,30} & os.sched_getaffinity(0))'; then
    benchauto run ""
    grep -qF 'SRS-TEST: bench cachemem done stopped=0 rc=0 run=1 status=Finished' "$LOG" && ok "unrestricted: the run finished ($(grep -o 'done.*' "$LOG" | tail -1))" \
        || bad "run: $(grep SRS-TEST "$LOG" | tail -3)"
    CM_TXT | grep -qx 'Ran on: CCD 1' && ok "  ... the result says 'Ran on: CCD 1' (bench-cachemem.txt)" || bad "  ... result: $(CM_TXT | head -12 | tr '\n' '|')"
    tail -1 "$XDG_CACHE_HOME/srs/bench-history.tsv" 2>/dev/null | cut -f3 | grep -q ' ccd=1$' && ok "  ... history settings end in ' ccd=1'" \
        || bad "  ... history: $(tail -1 "$XDG_CACHE_HOME/srs/bench-history.tsv" 2>/dev/null)"
    aff=$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$AFF" 2>/dev/null | sort -un | tr '\n' ' ')
    [ -n "$aff" ] && [ -z "$(sed -n 's/^Cpus_allowed_list:[[:space:]]*//p' "$AFF" | grep -vxE '8|9|1[0-5]|2[4-9]|30')" ] \
        && ok "  ... every pinned thread on one CPU of CCD 1 (8-15,24-30): $aff" || bad "  ... pinned: '$aff'"
else
    echo "  skip  this runner may not use any CPU of CCD 1 of the made-up tree (8-15,24-30)"
fi

[ "$(autostart_list)" = "$AS_BEFORE" ] && ok "the real ~/.config/autostart is unchanged (names, times, sizes)" || bad "the real ~/.config/autostart changed"

srs_rt_check && nok=$((nok + 1)) || { bad "the real runtime folder changed"; }
echo "bootcheck-gui-test: $nok ok, $nbad FAIL"
[ $nbad = 0 ]
