#!/usr/bin/env bash
# tests/bootcheck-notify-test.sh - SRS 4.3 Boot Check: srs-gui's no-window notification mode
# (srs-gui --boot-check-notify FILE, bootcheck_notify_gui.c + srs_notify.c), on a PRIVATE session bus with the stand-in
# notification daemon (tests/fake_notifyd.c). Run by make test-bootcheck as
#
#   tests/bootcheck-notify-test.sh SYSREPORT-SEARCH SRS-GUI      (FAKE_NOTIFYD = the stand-in daemon, absolute paths)
#
# Cases: shown (title, body, actions, hint; notified.txt holds the snapshot's values; the pending file is gone), "Keep this
# change" (good.snap takes the items), "Open Boot Check" (a stand-in srs-gui on PATH is started with --gui-open=bootcheck;
# the AppImage form with $APPIMAGE), the ending alone (no Keep action), closed by the daemon (ends at once), no daemon on the
# bus and no session bus at all (exit 3, the text printed, pending file kept, nothing marked), a bad pending file (exit 2).
# srs-gui runs with no DISPLAY / WAYLAND_DISPLAY (this mode needs no display).
#
# SAFETY: private bus (tests/private-bus.sh) and private runtime folder (tests/private-runtime.sh); scratch HOME and all
# four XDG folders; the snapshots are made up; the srs-gui the notification starts is a stand-in that records its argv;
# never the real desktop, its notifications, its autostart folder or the real srs-gui. No hardware is read.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
. "$(dirname "$0")/private-bus.sh"
SRS=${1:-} GUI=${2:-}
[ -x "$GUI" ] || { echo "usage: $0 SYSREPORT-SEARCH SRS-GUI"; exit 2; }
[ -n "${FAKE_NOTIFYD:-}" ] && [ -x "$FAKE_NOTIFYD" ] || { echo "FAIL: FAKE_NOTIFYD (the stand-in notification daemon) is not set"; exit 1; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srs-bc-notify.XXXXXX") || exit 2
chmod 700 "$TMP"
FPID=
cleanup() { [ -n "$FPID" ] && kill "$FPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$(dirname "$0")/private-runtime.sh" "$TMP"
export LC_ALL=C.UTF-8 TZ=UTC SRS_TESTING=1
unset DISPLAY WAYLAND_DISPLAY
# the srs-gui (and AppImage) the notification's "Open Boot Check" starts: stand-ins that only record their argv
mkdir -p "$TMP/bin"
cat >"$TMP/bin/srs-gui" <<'EOF'
#!/bin/sh
printf '%s' "$0" >>"$SPAWN_LOG"; for a in "$@"; do printf ' %s' "$a" >>"$SPAWN_LOG"; done; echo >>"$SPAWN_LOG"
EOF
chmod 755 "$TMP/bin/srs-gui"
cp "$TMP/bin/srs-gui" "$TMP/bin/SRS-test.AppImage"
export PATH=$TMP/bin:$PATH SPAWN_LOG=$TMP/spawned.txt
# 4.3 final review X4: "Open Boot Check" starts the srs-gui beside the running program's own file before PATH's. In the build
# folder that is the real srs-gui (it would open the real window), so this test runs a COPY under another name in a scratch
# folder: nothing named srs-gui is beside it (PATH's stand-in is found as before) until the X4 case puts a stand-in there
mkdir -p "$TMP/prog"
cp "$GUI" "$TMP/prog/srs-gui-under-test" && chmod 755 "$TMP/prog/srs-gui-under-test" || { echo "FAIL: could not copy $GUI into the scratch folder"; exit 1; }
GUI=$TMP/prog/srs-gui-under-test
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

ID=0123456789abcdef0123456789abcdef
# fresh: a new scratch home with one stored boot (CO core 3 +5, interleaving off, the GPU 1 card gone) and good settings
# (CO core 3 -15, interleaving on, GPU 1 VBIOS present); a pending file naming those three keys
fresh() {
    H=$TMP/case-$1; rm -rf "$H"; mkdir -p "$H/.config" "$H/.cache" "$H/.local/share" "$H/.local/state"
    export HOME=$H XDG_CONFIG_HOME=$H/.config XDG_CACHE_HOME=$H/.cache XDG_DATA_HOME=$H/.local/share XDG_STATE_HOME=$H/.local/state
    C=$XDG_CACHE_HOME/srs/boot-check D=$XDG_DATA_HOME/srs/boot-check
    mkdir -p "$C/boots" "$D"; chmod 700 "$C" "$C/boots" "$D"
    cat >"$C/boots/000001-$ID.snap" <<EOF
srs-boot-check 1
seq 1
boot_id $ID
t_root 1797000000
t_user 1797000060
parts 3
item root 1 bios.version 1817
item root 1 cpu.co.3 +5
item root 1 mem.interleave off
item user 1 cpu.epp balance_performance
EOF
    cat >"$D/good.snap" <<EOF
srs-boot-check 1
seq 0
boot_id fedcba9876543210fedcba9876543210
t_root 1796000000
t_user 1796000060
parts 3
item root 1 bios.version 1817
item root 1 cpu.co.3 -15
item root 1 mem.interleave on
item root 1 gpu1.vbios 113-APM6370-100
item user 1 cpu.epp balance_performance
EOF
    P=$C/notify-pending.txt
    printf 'boot_id %s\ntitle Settings changed since your good settings\nbody Changed since your good settings: memory interleaving OFF (was ON),\\nCurve Optimizer core 3 +5 (was -15).\\nBIOS A&B <beta> re-flashed.\ndue cpu.co.3\ndue mem.interleave\ndue gpu1.vbios\nend 0\n' "$ID" >"$P"
    LOG=$TMP/notifyd-$1.log; : >"$LOG"; : >"$SPAWN_LOG"
}
# daemon CLICK: start the stand-in daemon on the private bus (it answers each Notify, then clicks CLICK)
daemon() {
    rm -f "$TMP/ready"
    FAKE_NOTIFYD_LOG=$LOG FAKE_NOTIFYD_READY=$TMP/ready FAKE_NOTIFYD_CLICK=$1 "$FAKE_NOTIFYD" 2>>"$TMP/notifyd.err" &
    FPID=$!
    for _ in $(seq 100); do [ -f "$TMP/ready" ] && return 0; sleep 0.05; done
    bad "the stand-in notification daemon did not start"; return 1
}
stop_daemon() { [ -n "$FPID" ] && { kill "$FPID" 2>/dev/null; wait "$FPID" 2>/dev/null; FPID=; }; }
run() {   # run WAIT_S: srs-gui --boot-check-notify $P; sets rc, secs
    local t0=$SECONDS
    SRS_TEST_BOOTCHECK_NOTIFY_WAIT_S=$1 timeout 60 "$GUI" --boot-check-notify "$P" >"$TMP/out" 2>"$TMP/err"; rc=$?
    secs=$((SECONDS - t0))
}
has() { grep -qxF -- "$2" "$1"; }
sanitizer() { if grep -qE 'Sanitizer|runtime error|CRITICAL \*\*|WARNING \*\*' "$TMP/err"; then bad "$1: errors on standard error: $(head -3 "$TMP/err")"; fi; }

echo "== shown: no click (the wait ends after the test's 2 s)"
fresh shown; daemon none
GOOD0=$(cat "$D/good.snap")
run 2
[ $rc -eq 0 ] && ok "exit 0 (shown)" || bad "exit $rc, expected 0 (shown); stderr: $(head -3 "$TMP/err")"
has "$LOG" "app SRS" && has "$LOG" "icon srs" && ok "app name SRS, icon srs" || bad "app / icon wrong: $(head -4 "$LOG")"
has "$LOG" "title Settings changed since your good settings" && ok "the title" || bad "the title is missing: $(grep '^title' "$LOG")"
has "$LOG" 'body Changed since your good settings: memory interleaving OFF (was ON),\nCurve Optimizer core 3 +5 (was -15).\nBIOS A&amp;B &lt;beta&gt; re-flashed.' \
    && ok "the body, its \\n decoded to a new line, & < > escaped for markup" || bad "the body is wrong: $(grep '^body' "$LOG")"
has "$LOG" "action open Open Boot Check" && has "$LOG" "action keep Keep this change" && ok "actions open \"Open Boot Check\", keep \"Keep this change\"" \
    || bad "the actions are wrong: $(grep '^action' "$LOG")"
has "$LOG" "hint desktop-entry srs-gui" && ok "hint desktop-entry srs-gui" || bad "no desktop-entry hint: $(grep '^hint' "$LOG")"
[ "$(grep -c '^notify ' "$LOG")" = 1 ] && ok "exactly one notification" || bad "$(grep -c '^notify ' "$LOG") notifications"
N=$D/notified.txt
if [ -f "$N" ] && has "$N" "v cpu.co.3 +5" && has "$N" "v mem.interleave off" && has "$N" "v gpu1.vbios "; then
    ok "notified.txt holds the snapshot's values (cpu.co.3 +5, mem.interleave off, gpu1.vbios removed)"
else bad "notified.txt is wrong: $(cat "$N" 2>/dev/null)"; fi
grep -q '^end ' "$N" 2>/dev/null && bad "the ending was marked (end 0 in the pending file)" || ok "no ending marked (end 0)"
[ -e "$P" ] && bad "the pending file is still there" || ok "the pending file is gone"
[ "$(cat "$D/good.snap")" = "$GOOD0" ] && ok "good.snap unchanged (no click)" || bad "good.snap changed without a click"
[ -s "$SPAWN_LOG" ] && bad "srs-gui was started without a click: $(cat "$SPAWN_LOG")" || ok "nothing started without a click"
has "$LOG" "expire 2000" && ok "expire 2000 ms = the 2 s wait (the daemon removes it when its buttons stop working)" || bad "expire: $(grep '^expire' "$LOG")"
grep -q '^close ' "$LOG" && bad "the notification was withdrawn when the wait ended (a user who was away would never read it)" \
    || ok "left on screen when the wait ended without an answer (no CloseNotification)"
sanitizer "shown"
stop_daemon

echo "== Keep this change"
fresh keep; daemon keep
run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc; stderr: $(head -3 "$TMP/err")"
[ $secs -lt 10 ] && ok "the click ended the wait (${secs} s)" || bad "the wait did not end at the click (${secs} s)"
has "$LOG" "expire 20000" && ok "expire 20000 ms = the 20 s wait" || bad "expire: $(grep '^expire' "$LOG")"
if grep -qx "item root 1 cpu.co.3 +5" "$D/good.snap" && grep -qx "item root 1 mem.interleave off" "$D/good.snap" \
   && ! grep -q "gpu1.vbios" "$D/good.snap" && grep -qx "item root 1 bios.version 1817" "$D/good.snap"; then
    ok "good.snap took the kept items (CO core 3 +5, interleaving off, the removed card gone), the rest as it was"
else bad "good.snap is wrong: $(grep '^item' "$D/good.snap")"; fi
grep -qE '^v (cpu\.co\.3|mem\.interleave|gpu1\.vbios) ' "$D/notified.txt" 2>/dev/null && bad "kept items still in notified.txt" \
    || ok "the kept items' notified lines are dropped"
[ -s "$SPAWN_LOG" ] && bad "srs-gui was started on Keep: $(cat "$SPAWN_LOG")" || ok "Keep starts nothing"
sanitizer "keep"
stop_daemon

echo "== Keep: an item of a part the good settings lack is not kept"
fresh keeppart; daemon keep
sed -i '/^item user /d; s/^parts 3$/parts 1/' "$D/good.snap"
printf 'item user 1 cpu.boost 0\n' >>"$C/boots/000001-$ID.snap"
printf 'due cpu.boost\ndue cpu.co.9\n' >>"$P"
run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc"
grep -q 'cpu.boost' "$D/good.snap" && bad "a user-part item was added to root-only good settings" || ok "the user-part item was not added"
grep -qx "parts 1" "$D/good.snap" && ok "good.snap's parts stay root only" || bad "good.snap's parts widened: $(grep '^parts' "$D/good.snap")"
grep -qx "item root 1 cpu.co.3 +5" "$D/good.snap" && ok "the root items were kept" || bad "the root items were not kept"
grep -q 'cpu.co.9' "$D/notified.txt" "$D/good.snap" && bad "a key in neither the snapshot nor the good settings was recorded" \
    || ok "a key in neither the snapshot nor the good settings is not recorded"
stop_daemon

echo "== Open Boot Check"
fresh open; daemon open
run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc; stderr: $(head -3 "$TMP/err")"
for _ in $(seq 40); do [ -s "$SPAWN_LOG" ] && break; sleep 0.05; done
[ "$(cat "$SPAWN_LOG")" = "$TMP/bin/srs-gui --gui-open=bootcheck" ] && ok "srs-gui --gui-open=bootcheck started (from PATH)" \
    || bad "started: '$(cat "$SPAWN_LOG")'"
grep -q 'cpu.co.3 +5' "$D/good.snap" && bad "Open changed the good settings" || ok "Open leaves the good settings"
stop_daemon

echo "== X4: Open Boot Check starts the srs-gui beside the program's own file, not PATH's"
fresh x4open; daemon open
cp "$TMP/bin/srs-gui" "$TMP/prog/srs-gui"
run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc; stderr: $(head -3 "$TMP/err")"
for _ in $(seq 40); do [ -s "$SPAWN_LOG" ] && break; sleep 0.05; done
[ "$(cat "$SPAWN_LOG")" = "$TMP/prog/srs-gui --gui-open=bootcheck" ] && ok "X4: the srs-gui beside it is started with --gui-open=bootcheck (PATH has another one)" \
    || bad "X4 started: '$(cat "$SPAWN_LOG")'"
rm -f "$TMP/prog/srs-gui"
stop_daemon

echo "== Open Boot Check from the AppImage (\$APPIMAGE)"
fresh appimage; daemon open
APPIMAGE=$TMP/bin/SRS-test.AppImage run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc"
for _ in $(seq 40); do [ -s "$SPAWN_LOG" ] && break; sleep 0.05; done
[ "$(cat "$SPAWN_LOG")" = "$TMP/bin/SRS-test.AppImage --gui-open=bootcheck" ] && ok "\"\$APPIMAGE\" --gui-open=bootcheck started" \
    || bad "started: '$(cat "$SPAWN_LOG")'"
stop_daemon

echo "== the ending alone (nothing due): Open only, the ending marked"
fresh ending; daemon none
# (4.3 final review, X6: the stored snapshot has the ending that is told; its class is recorded with the mark)
sed -i 's/^parts 3$/parts 7/' "$C/boots/000001-$ID.snap"; printf 'end unfinished 0 2 1797000000000000 1797000000000000 -\n' >>"$C/boots/000001-$ID.snap"
printf 'boot_id %s\ntitle The last start-up did not end normally (A&B <x>)\nbody The PC froze while shutting down.\nend 1\n' "$ID" >"$P"
run 1
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc"
has "$LOG" "title The last start-up did not end normally (A&B <x>)" && ok "the title is sent as plain text (not escaped: the spec has no markup in the summary)" || bad "title: $(grep '^title' "$LOG")"
has "$LOG" "action open Open Boot Check" && ! grep -q '^action keep' "$LOG" && ok "Open only, no Keep for an ending alone" \
    || bad "actions: $(grep '^action' "$LOG")"
has "$D/notified.txt" "end $ID" && ok "the ending is marked (end <boot id>)" || bad "the ending is not marked: $(cat "$D/notified.txt" 2>/dev/null)"
has "$D/notified.txt" "end.class $ID unfinished" && ok "... with the class that was told (end.class <boot id> unfinished)" || bad "the told class is not recorded: $(cat "$D/notified.txt" 2>/dev/null)"
grep -q '^v ' "$D/notified.txt" 2>/dev/null && bad "items were marked" || ok "no items marked"
stop_daemon

echo "== closed by the daemon (expired): the wait ends at once"
fresh closed; daemon close
run 20
[ $rc -eq 0 ] && ok "exit 0" || bad "exit $rc"
[ $secs -lt 10 ] && ok "NotificationClosed ended the wait (${secs} s)" || bad "the wait did not end (${secs} s)"
grep -q 'cpu.co.3 +5' "$D/good.snap" && bad "closing kept the change" || ok "closing keeps nothing"
[ -s "$SPAWN_LOG" ] && bad "closing started srs-gui" || ok "closing starts nothing"
grep -q '^close ' "$LOG" && bad "a notification the desktop closed was withdrawn again" || ok "no CloseNotification after the desktop closed it"
stop_daemon

echo "== no daemon on the bus: exit 3, the text printed, nothing marked, pending file kept"
fresh nodaemon
cp "$P" "$TMP/pending.before"
run 2
[ $rc -eq 3 ] && ok "exit 3 (not shown)" || bad "exit $rc, expected 3"
grep -qF "Settings changed since your good settings" "$TMP/out" && grep -qF "Curve Optimizer core 3 +5" "$TMP/out" && grep -qxF "BIOS A&B <beta> re-flashed." "$TMP/out" && ok "the title and body printed (as text, not escaped)" \
    || bad "the text was not printed: $(head -3 "$TMP/out")"
[ -e "$D/notified.txt" ] && bad "notified.txt was written: $(cat "$D/notified.txt")" || ok "notified.txt not written"
cmp -s "$P" "$TMP/pending.before" && ok "the pending file is kept as it was" || bad "the pending file changed or is gone"
sanitizer "no daemon"

echo "== no session bus at all (a daemon on the private bus, but the address points nowhere): exit 3"
fresh nobus; daemon keep
DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/srs-test-no-session-bus run 2
[ $rc -eq 3 ] && ok "exit 3 (not shown)" || bad "exit $rc, expected 3"
[ -e "$D/notified.txt" ] && bad "notified.txt was written" || ok "notified.txt not written"
[ -e "$P" ] && ok "the pending file is kept" || bad "the pending file is gone"
grep -q '^notify ' "$LOG" && bad "the daemon got a notification" || ok "the daemon on the private bus got nothing"
stop_daemon

echo "== a bad pending file: exit 2, nothing shown, nothing marked"
fresh badfile; daemon keep; BADLOG=$LOG
sed -i 's/^boot_id .*/boot_id ..\/..\/etc/' "$P"
run 2
[ $rc -eq 2 ] && ok "a boot_id that is not 32 hex digits: exit 2" || bad "bad boot_id: exit $rc, expected 2"
grep -q '^notify ' "$LOG" && bad "a notification was shown for a bad file" || ok "nothing shown"
[ -e "$D/notified.txt" ] && bad "notified.txt was written" || ok "notified.txt not written"
[ -e "$P" ] && ok "the pending file is kept" || bad "the pending file is gone"
fresh nosnap
sed -i "s/^boot_id .*/boot_id ffffffffffffffffffffffffffffffff/" "$P"
run 2
[ $rc -eq 2 ] && ok "a boot with no stored snapshot: exit 2" || bad "no snapshot: exit $rc, expected 2"
fresh nofile
SRS_TEST_BOOTCHECK_NOTIFY_WAIT_S=1 timeout 30 "$GUI" --boot-check-notify "$TMP/does-not-exist" >/dev/null 2>&1; rc=$?
[ $rc -eq 2 ] && ok "a pending file that does not exist: exit 2" || bad "missing file: exit $rc, expected 2"
SRS_TEST_BOOTCHECK_NOTIFY_WAIT_S=1 timeout 30 "$GUI" --boot-check-notify >/dev/null 2>&1; rc=$?
[ $rc -eq 2 ] && ok "no FILE argument: exit 2" || bad "no argument: exit $rc, expected 2"
grep -q '^notify ' "$BADLOG" && bad "a notification was shown" || ok "nothing shown for any bad input"
stop_daemon

srs_rt_check || fail=1
[ $fail -eq 0 ] && echo "bootcheck-notify-test: ALL OK" || echo "bootcheck-notify-test: FAILED"
exit $fail
