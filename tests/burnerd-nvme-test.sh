#!/usr/bin/env bash
# tests/burnerd-nvme-test.sh - srs-burnerd's nvme_ps_read (SRS 4.2.2, protocol 1.10): each NVMe controller's current power state and
# that state's rated maximum power, through the service's TEST build on a made-up root. The test build does not make the NVMe ioctl:
# its stand-in answers Identify from ROOT/fake-nvme/nvmeN/idctrl.bin and Get Features from ROOT/fake-nvme/nvmeN/ps, and appends the
# opcode of every admin command that passed the service's gate to ROOT/fake-nvme/opcodes.log.
# Cases: two_ok (the power states and watts in the answer), bad_ctrl (a drive that cannot be asked is skipped with a reason, the
# others are answered), rate_limit (a second ask within 5 s: the cached answer with its age, no new command), opcodes_only (only
# 06 and 0a ever reach a drive), no_nvme (no drive: ok, an empty list), edges (a state beyond NPSS, MP 0: no invented number),
# refusals (a request with a field is refused before anything is sent).
#
#   tests/burnerd-nvme-test.sh SRS-BURNERD-TEST-BUILD     (make test-burnerd runs it)
#
# SAFETY: runs as the normal user, the service is its TEST build with SRS_TESTING=1 on a made-up root in a scratch folder, with its
# socket and settings file there. No real /dev/nvme*, /sys, /run or systemd is touched; no admin command is ever sent to a drive.
# The service is ended by its own PID only.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SRS-BURNERD-TEST-BUILD"; exit 2; }
BIN=$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")
HERE=$(cd "$(dirname "$0")" && pwd)
CL="python3 -I $HERE/burnerd-client.py"
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsn.XXXXXX") || exit 2
[ ${#TMP} -le 60 ] || { rm -rf "$TMP"; TMP=$(mktemp -d /tmp/srsn.XXXXXX) || exit 2; }
chmod 700 "$TMP"
DPID=
cleanup() { [ -n "$DPID" ] && kill "$DPID" 2>/dev/null; rm -rf "$TMP"; }
trap cleanup EXIT
. "$HERE/private-runtime.sh" "$TMP"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict").split("\n")[0])
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
jsok() { js "$1" "$2" && ok "$3" || { bad "$3 ($2)"; head -c 1500 "$1"; echo; }; }

R=$TMP/root
F=$R/fake-nvme
SOCK=$TMP/run/srs-burnerd.sock
CONF=$TMP/etc/srs-burner/srs-burnerd.conf
mkdir -p "$TMP/run" "$TMP/etc/srs-burner" "$TMP/home"; chmod 755 "$TMP/etc/srs-burner"
export SRS_TESTING=1 SRS_TEST_SYSFS_ROOT=$R SRS_BURNERD_SOCKET=$SOCK SRS_BURNERD_CONFIG=$CONF
export SRS_BURNERD_SYSTEMCTL=$HERE/fake-systemctl.sh FAKE_SYSTEMCTL_LOG=$TMP/systemctl.log FAKE_SYSTEMCTL_DIR=$TMP/nonexistent
printf 'allowed_uids = %s\n' "$(id -u)" >| "$CONF"; chmod 644 "$CONF"
start() {   # start [ENV=VALUE...]
    stop
    env "$@" "$BIN" >"$TMP/daemon.log" 2>&1 &
    DPID=$!
    for i in $(seq 1 100); do grep -q "srs-burnerd: ready" "$TMP/daemon.log" 2>/dev/null && [ -S "$SOCK" ] && return 0; sleep 0.05; done
    bad "the service did not start"; cat "$TMP/daemon.log"; return 1
}
stop() { [ -n "$DPID" ] && { kill "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; }; DPID=; }
ask() { $CL ask "$SOCK" "$@"; }
nops() { [ -f "$F/opcodes.log" ] && wc -l <"$F/opcodes.log" || echo 0; }
cnt() { [ -f "$F/opcodes.log" ] && { grep -c "^$1\$" "$F/opcodes.log" || true; } || echo 0; }

# ctrl NAME PS NPSS "MP,FLAGS ..." : a made-up controller: sys/class/nvme/NAME, dev/NAME (a plain file), its Identify block (entry
# n = "MP,FLAGS" at byte 2048 + 32 n; FLAGS = byte 3) and its current power state
ctrl() {
    mkdir -p "$R/sys/class/nvme/$1" "$R/dev" "$F/$1"
    : >"$R/dev/$1"
    python3 -I - "$F/$1/idctrl.bin" "$3" "$4" <<'PY'
import sys
b = bytearray(4096)
b[263] = int(sys.argv[2])
for n, e in enumerate(sys.argv[3].split()):
    mp, fl = e.split(",")
    o = 2048 + 32 * n
    b[o] = int(mp) & 255; b[o + 1] = int(mp) >> 8; b[o + 3] = int(fl)
open(sys.argv[1], "wb").write(b)
PY
    printf '%s\n' "$2" >"$F/$1/ps"
    printf 'SN%s\n' "$1" >"$R/sys/class/nvme/$1/serial"; printf 'Made-up SSD\n' >"$R/sys/class/nvme/$1/model"
    printf 'live\n' >"$R/sys/class/nvme/$1/state"; printf 'pcie\n' >"$R/sys/class/nvme/$1/transport"
}
cn() { [ -f "$F/$1/opcodes.log" ] && wc -l <"$F/$1/opcodes.log" || echo 0; }   # commands that reached one controller
fresh_root() { rm -rf "$R"; mkdir -p "$R/proc" "$R/run" "$R/sys/class" "$F"; }

echo "== two_ok: the current state and its rated maximum, one object per controller (nvme10 sorts after nvme2: numbers, not text)"
fresh_root
ctrl nvme0 0 4 "800,0 500,0 300,2 100,2 5,3"
ctrl nvme1 3 4 "800,0 500,0 300,2 100,0 500,3"    # PS3: MP 100 in 0.01 W = 1 W (flag 0); PS4: 500 x 0.0001 W
ctrl nvme10 4 4 "800,0 500,0 300,2 100,0 500,3"   # PS4: 0.05 W, non-operational (flags 3: MXPS + NOPS)
mkdir -p "$R/sys/class/nvme/nvme-subsys0"          # not a controller: ignored
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["age_ms"] == 0 and [c["ctrl"] for c in d["nvme"]] == ["nvme0", "nvme1", "nvme10"]' "two_ok: ok, age_ms 0, the three controllers in number order, no subsystem entry"
jsok "$TMP/a.json" 'd["nvme"][0] == {"ctrl": "nvme0", "ok": True, "ps": 0, "npss": 4, "max_w": 8.0, "nonop": False}' "two_ok: nvme0 PS0 up to 8 W, operational"
jsok "$TMP/a.json" 'd["nvme"][1]["ps"] == 3 and abs(d["nvme"][1]["max_w"] - 1.0) < 1e-9 and d["nvme"][1]["nonop"] is False' "two_ok: nvme1 PS3 up to 1 W (0.01 W units)"
jsok "$TMP/a.json" 'd["nvme"][2]["ps"] == 4 and abs(d["nvme"][2]["max_w"] - 0.05) < 1e-9 and d["nvme"][2]["nonop"] is True' "two_ok: nvme10 PS4 up to 0.05 W (0.0001 W units), non-operational"

echo "== bad_ctrl: a drive that cannot be asked is skipped with a reason, the others are answered"
fresh_root
ctrl nvme0 1 2 "800,0 500,0 100,2"
mkdir -p "$R/sys/class/nvme/nvme2"                  # listed, live and PCIe, but no /dev/nvme2 for the service
printf 'live\n' >"$R/sys/class/nvme/nvme2/state"; printf 'pcie\n' >"$R/sys/class/nvme/nvme2/transport"
ctrl nvme3 0 2 "800,0 500,0 100,2"; rm -f "$F/nvme3/idctrl.bin"      # Identify fails (EIO / not there)
ctrl nvme4 0 2 "800,0 500,0 100,2"; rm -f "$F/nvme4/ps"              # Get Features fails
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and [c["ok"] for c in d["nvme"]] == [True, False, False, False]' "bad_ctrl: the answer is ok, nvme0 answered, nvme2 / nvme3 / nvme4 are ok:false"
jsok "$TMP/a.json" 'd["nvme"][0]["ps"] == 1 and d["nvme"][0]["max_w"] == 5.0' "bad_ctrl: nvme0 still answered (PS1, 5 W)"
jsok "$TMP/a.json" 'd["nvme"][1]["ctrl"] == "nvme2" and "/dev/nvme2" in d["nvme"][1]["why"] and "ps" not in d["nvme"][1]' "bad_ctrl: nvme2 (no device node): a reason, no state"
jsok "$TMP/a.json" '"Identify" in d["nvme"][2]["why"] and "Get Features" in d["nvme"][3]["why"]' "bad_ctrl: nvme3 says Identify failed, nvme4 says Get Features failed"

echo "== rate_limit: a second ask within 5 s is the cached answer with its age; no command reaches a drive"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; ctrl nvme1 2 2 "800,0 500,0 100,2"
start || exit 1
n0=$(nops)
ask '{"method":"nvme_ps_read"}' >"$TMP/a1.json"
n1=$(nops)
[ "$n0" = 0 ] && [ "$n1" = 4 ] && ok "rate_limit: the first ask: Identify + Get Features for each of the two (4 commands)" || bad "rate_limit: first ask logged $((n1 - n0)) commands"
sleep 0.2
ask '{"method":"nvme_ps_read"}' >"$TMP/a2.json"
jsok "$TMP/a2.json" 'd["ok"] is True and d["age_ms"] >= 1 and d["age_ms"] < 5000 and len(d["nvme"]) == 2' "rate_limit: the second ask: the cached answer, age_ms >= 1"
[ "$(nops)" = "$n1" ] && ok "rate_limit: ... opcodes.log did not grow (no Get Features)" || bad "rate_limit: the second ask sent commands"
python3 -I - "$TMP/a1.json" "$TMP/a2.json" <<'PY' && ok "rate_limit: the cached states equal the first answer's" || bad "rate_limit: cached states differ"
import json, sys
a, b = [json.loads(open(f).read().split("\n")[0]) for f in sys.argv[1:]]
assert a["nvme"] == b["nvme"]
PY

echo "== window 0 (test knob): Get Features every ask, Identify once per controller for the daemon's life"
start SRS_TEST_NVME_CACHE_MS=0 || exit 1
rm -f "$F/opcodes.log"
ask '{"method":"nvme_ps_read"}' >"$TMP/b1.json"; ask '{"method":"nvme_ps_read"}' >"$TMP/b2.json"
echo 2 >"$F/nvme0/ps"
ask '{"method":"nvme_ps_read"}' >"$TMP/b3.json"
[ "$(cnt 06)" = 2 ] && ok "identify-cached: Identify (06) once per controller over three asks" || bad "identify-cached: $(cnt 06) Identify commands"
[ "$(cnt 0a)" = 6 ] && ok "get-features-live: Get Features (0a) on every ask (3 asks x 2 controllers)" || bad "get-features-live: $(cnt 0a) Get Features commands"
jsok "$TMP/b3.json" 'd["nvme"][0]["ps"] == 2 and d["nvme"][0]["nonop"] is True and d["age_ms"] == 0' "get-features-live: the changed state is read at once (PS2, non-operational)"

echo "== opcodes_only: nothing but 06 and 0a ever reached a drive"
[ -s "$F/opcodes.log" ] && ! grep -qvE '^(06|0a)$' "$F/opcodes.log" && ok "opcodes_only: opcodes.log holds only 06 and 0a" || { bad "opcodes_only"; sort "$F/opcodes.log" | uniq -c; }

echo "== refusals: a request with a field is refused, nothing is sent"
n0=$(nops)
for q in '{"method":"nvme_ps_read","ctrl":"nvme0"}' '{"method":"nvme_ps_read","pci":"0000:03:00.0"}' '{"method":"nvme_ps_read","opcode":1}' '{"method":"nvme_ps_read","wake":true}' '{"method":"nvme_set_ps"}' '{"method":"nvme_admin"}'; do
    ask "$q" >"$TMP/r.json"
    js "$TMP/r.json" 'd["ok"] is False and d["code"] == "bad-request"' && ok "refused: $q" || { bad "not refused: $q"; head -c 300 "$TMP/r.json"; echo; }
done
[ "$(nops)" = "$n0" ] && ok "refusals: no command reached a drive" || bad "refusals: commands were sent"
ask '{"method":"status"}' >"$TMP/s.json"
jsok "$TMP/s.json" 'd["result"]["protocol_minor"] >= 10' "status: protocol_minor >= 10"

echo "== edges: a state beyond NPSS and MP 0 give no watts, never an invented number"
fresh_root
ctrl nvme0 9 4 "800,0 500,0 300,2 100,2 5,3"         # PS9, the table lists 0..4
ctrl nvme1 2 4 "800,0 500,0 0,0 100,2 5,3"           # PS2 has MP 0
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["nvme"][0]["ok"] is True and d["nvme"][0]["ps"] == 9 and d["nvme"][0]["max_w"] is None and d["nvme"][0]["nonop"] is None' "edges: PS9 beyond NPSS 4: ok, max_w null, nonop null (nothing is known of the state)"
jsok "$TMP/a.json" 'd["nvme"][1]["ps"] == 2 and d["nvme"][1]["max_w"] is None and d["nvme"][1]["nonop"] is False' "edges: MP 0: max_w null, the state itself is known (operational)"

echo "== identify-rekey: a different drive under the same nvmeN is identified again (serial / model are part of the key)"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"
start SRS_TEST_NVME_CACHE_MS=0 || exit 1
rm -f "$F/opcodes.log"
ask '{"method":"nvme_ps_read"}' >"$TMP/k1.json"; ask '{"method":"nvme_ps_read"}' >"$TMP/k2.json"
[ "$(cnt 06)" = 1 ] && ok "identify-rekey: the same drive: Identify once over two asks" || bad "identify-rekey: $(cnt 06) Identify commands for one drive"
python3 -I - "$F/nvme0/idctrl.bin" <<'PY'
import sys
b = bytearray(open(sys.argv[1], "rb").read()); b[2048] = 0x2c; b[2049] = 0x01   # PS0 now MP 300 = 3 W
open(sys.argv[1], "wb").write(b)
PY
printf 'SNother\n' >"$R/sys/class/nvme/nvme0/serial"          # another drive took the name
ask '{"method":"nvme_ps_read"}' >"$TMP/k3.json"
[ "$(cnt 06)" = 2 ] && ok "identify-rekey: another serial: Identify sent again" || bad "identify-rekey: $(cnt 06) Identify commands after a serial change"
jsok "$TMP/k3.json" 'd["nvme"][0]["max_w"] == 3.0' "identify-rekey: and the new drive's table is used (PS0 3 W, not the old 8 W)"
printf 'Another model\n' >"$R/sys/class/nvme/nvme0/model"
ask '{"method":"nvme_ps_read"}' >"$TMP/k4.json"
[ "$(cnt 06)" = 3 ] && ok "identify-rekey: another model: Identify sent again" || bad "identify-rekey: $(cnt 06) Identify commands after a model change"

echo "== not_chardev: a /dev/nvmeN that is not a character device is skipped with a reason"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"
mkdir -p "$R/sys/class/nvme/nvme5" "$R/dev/nvme5"        # a folder where the device node should be
printf 'live\n' >"$R/sys/class/nvme/nvme5/state"; printf 'pcie\n' >"$R/sys/class/nvme/nvme5/transport"
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["nvme"][0]["ok"] is True and d["nvme"][1]["ctrl"] == "nvme5" and d["nvme"][1]["ok"] is False and "not a character device" in d["nvme"][1]["why"]' "not_chardev: nvme5 is ok:false, \"not a character device\"; nvme0 still answered"
[ "$(cnt 06)" = 1 ] && ok "not_chardev: no command was sent to the folder" || bad "not_chardev: $(cnt 06) Identify commands"

echo "== live_pcie (final review I2a): only a live PCIe controller is ever asked; the others are skipped with a reason, no command"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"
ctrl nvme1 0 2 "800,0 500,0 100,2"; printf 'resetting\n' >"$R/sys/class/nvme/nvme1/state"
ctrl nvme2 0 2 "800,0 500,0 100,2"; printf 'tcp\n' >"$R/sys/class/nvme/nvme2/transport"
ctrl nvme3 0 2 "800,0 500,0 100,2"; rm -f "$R/sys/class/nvme/nvme3/transport"     # no transport file: fail closed
ctrl nvme4 0 2 "800,0 500,0 100,2"; rm -f "$R/sys/class/nvme/nvme4/state"         # no state file: fail closed
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" '[c["ok"] for c in d["nvme"]] == [True, False, False, False, False]' "live_pcie: only nvme0 (live, pcie) answered"
jsok "$TMP/a.json" '"not live" in d["nvme"][1]["why"] and "resetting" in d["nvme"][1]["why"]' "live_pcie: nvme1 (resetting): \"not live (resetting)\""
jsok "$TMP/a.json" '"not a PCIe drive" in d["nvme"][2]["why"] and "tcp" in d["nvme"][2]["why"] and "not a PCIe drive" in d["nvme"][3]["why"] and "not live" in d["nvme"][4]["why"]' "live_pcie: nvme2 (tcp) and nvme3 (no transport) \"not a PCIe drive\", nvme4 (no state) \"not live\""
[ "$(cn nvme1)$(cn nvme2)$(cn nvme3)$(cn nvme4)" = 0000 ] && ok "live_pcie: no command reached nvme1 .. nvme4" || bad "live_pcie: commands reached a skipped controller"

echo "== timeout (final review I2b): every command carries timeout 0 (the kernel's own admin timeout), never a shorter one"
grep -qE '^06 t=0$' "$F/nvme0/opcodes.log" && grep -qE '^0a t=0$' "$F/nvme0/opcodes.log" && ! grep -qvE ' t=0$' "$F/nvme0/opcodes.log" \
    && ok "timeout: Identify and Get Features reached the drive with timeout_ms 0" || { bad "timeout: a command with a timeout of its own"; cat "$F/nvme0/opcodes.log"; }

echo "== slow_backoff (I2c): a command slower than the limit is answered, then the drive is not asked again for the back-off time"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; ctrl nvme1 1 2 "800,0 500,0 100,2"
echo 500 >"$F/nvme0/delay_0a"                        # Get Features takes 0.5 s (the test's limit: 0.3 s)
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_SLOW_MS=300 SRS_TEST_NVME_BACKOFF_MS=3000 || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a1.json"
jsok "$TMP/a1.json" 'd["nvme"][0]["ok"] is True and d["nvme"][0]["ps"] == 0 and d["nvme"][1]["ok"] is True' "slow_backoff: the slow answer itself is used (nvme0 PS0), nvme1 answered"
c0=$(cn nvme0); c1=$(cn nvme1)
ask '{"method":"nvme_ps_read"}' >"$TMP/a2.json"
jsok "$TMP/a2.json" 'd["nvme"][0]["ok"] is False and "skipped for 3 seconds after a slow answer" in d["nvme"][0]["why"] and d["nvme"][1]["ok"] is True' "slow_backoff: the next ask: nvme0 \"skipped for 3 seconds after a slow answer\" (the test's back-off), nvme1 still answered"
[ "$(cn nvme0)" = "$c0" ] && [ "$(cn nvme1)" -gt "$c1" ] && ok "slow_backoff: ... no command reached nvme0, nvme1 was asked" || bad "slow_backoff: nvme0 $(cn nvme0) (was $c0), nvme1 $(cn nvme1) (was $c1)"
printf 'SNswapped\n' >"$R/sys/class/nvme/nvme0/serial"; rm -f "$F/nvme0/delay_0a"
ask '{"method":"nvme_ps_read"}' >"$TMP/a3.json"
jsok "$TMP/a3.json" 'd["nvme"][0]["ok"] is True' "slow_backoff: another drive under nvme0 (serial changed): asked again at once"
echo 500 >"$F/nvme0/delay_0a"; ask '{"method":"nvme_ps_read"}' >/dev/null; rm -f "$F/nvme0/delay_0a"   # slow again: backed off
sleep 3.2
ask '{"method":"nvme_ps_read"}' >"$TMP/a4.json"
jsok "$TMP/a4.json" 'd["nvme"][0]["ok"] is True' "slow_backoff: after the back-off time nvme0 is asked again"

echo "== failed_backoff (I2c): a failed command also backs the drive off; the reason stays in the answer"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; rm -f "$F/nvme0/ps"     # Get Features fails
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_BACKOFF_MS=60000 || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a1.json"; c0=$(cn nvme0)
ask '{"method":"nvme_ps_read"}' >"$TMP/a2.json"
jsok "$TMP/a1.json" 'd["nvme"][0]["ok"] is False and "Get Features" in d["nvme"][0]["why"]' "failed_backoff: the first ask says Get Features failed"
jsok "$TMP/a2.json" 'd["nvme"][0]["ok"] is False and "skipped for 1 minute" in d["nvme"][0]["why"] and "Get Features" in d["nvme"][0]["why"]' "failed_backoff: the next one: skipped for the back-off time, the reason kept"
[ "$(cn nvme0)" = "$c0" ] && ok "failed_backoff: ... and no command reached the drive" || bad "failed_backoff: $(cn nvme0) commands (was $c0)"

echo "== slow_identify (I2c): a slow Identify means no Get Features in the same pass"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; echo 500 >"$F/nvme0/delay_06"
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_SLOW_MS=300 || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a1.json"
jsok "$TMP/a1.json" 'd["nvme"][0]["ok"] is False and "slow answer" in d["nvme"][0]["why"] and "10 minutes" in d["nvme"][0]["why"]' "slow_identify: nvme0 skipped (the real back-off: 10 minutes)"
[ "$(cat "$F/nvme0/opcodes.log")" = "06 t=0" ] && ok "slow_identify: only the Identify reached the drive" || { bad "slow_identify: commands"; cat "$F/nvme0/opcodes.log"; }

echo "== hung (I2d/e): a drive that does not answer never holds the asker past the service's wait; the others are fresh (a partial answer)"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; ctrl nvme1 2 2 "800,0 500,0 100,2"
echo 2500 >"$F/nvme0/delay_0a"
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_WAIT_MS=400 || exit 1
t0=$(date +%s%N); ask '{"method":"nvme_ps_read"}' >"$TMP/h1.json"; t1=$(date +%s%N)
ms=$(( (t1 - t0) / 1000000 ))
[ "$ms" -lt 1500 ] && ok "hung: the ask came back in $ms ms (the service waits 0.4 s here, never the drive's 2.5 s)" || bad "hung: the ask took $ms ms"
jsok "$TMP/h1.json" 'd["ok"] is True and d["nvme"][0]["ok"] is False and "still waiting" in d["nvme"][0]["why"] and d["nvme"][1]["ok"] is True and d["nvme"][1]["ps"] == 2' "hung: nvme0 \"still waiting for the drive's answer\", nvme1 answered (PS2)"
c1=$(cn nvme1); c0=$(cn nvme0)
t0=$(date +%s%N); ask '{"method":"nvme_ps_read"}' >"$TMP/h2.json"; t1=$(date +%s%N)
ms=$(( (t1 - t0) / 1000000 ))
# follow-up M-a: a controller whose reader is left from an earlier pass is answered at once, not waited for again
[ "$ms" -lt 250 ] && ok "hung: the next ask is not held by the hanging nvme0 again ($ms ms; the wait is 0.4 s)" || bad "hung: the next ask took $ms ms (waited for nvme0's old reader again)"
jsok "$TMP/h2.json" 'd["nvme"][0]["ok"] is False and "still waiting" in d["nvme"][0]["why"] and d["nvme"][1]["ok"] is True' "hung: a new ask while nvme0 still hangs: nvme0 still waiting, nvme1 fresh"
[ "$(cn nvme0)" = "$c0" ] && [ "$(cn nvme1)" -gt "$c1" ] && ok "hung: ... no second command was sent to the hanging nvme0; nvme1 was asked again" || bad "hung: nvme0 $(cn nvme0) (was $c0), nvme1 $(cn nvme1) (was $c1)"
sleep 2.5
c0=$(cn nvme0)
ask '{"method":"nvme_ps_read"}' >"$TMP/h3.json"
# follow-up M-a: the late answer is not thrown away: the next pass gives it (once), then the drive is backed off as slow
jsok "$TMP/h3.json" 'd["nvme"][0]["ok"] is True and d["nvme"][0]["ps"] == 0 and d["nvme"][1]["ok"] is True' "hung: once its answer came (2.5 s), the next ask gives nvme0's late answer (PS0)"
[ "$(cn nvme0)" = "$c0" ] && ok "hung: ... without asking nvme0 again" || bad "hung: nvme0 was asked again ($(cn nvme0), was $c0)"
ask '{"method":"nvme_ps_read"}' >"$TMP/h4.json"
jsok "$TMP/h4.json" 'd["nvme"][0]["ok"] is False and "slow answer" in d["nvme"][0]["why"] and d["nvme"][1]["ok"] is True' "hung: after that, nvme0 is backed off as slow"
[ "$(cn nvme0)" = "$c0" ] && ok "hung: ... and still not asked" || bad "hung: nvme0 asked while backed off"

echo "== slow_default (follow-up M-c): with the real wait, a drive 1.5 s slow never holds the answer for 1 s (the report's limit)"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; ctrl nvme1 2 2 "800,0 500,0 100,2"
echo 1500 >"$F/nvme0/delay_0a"
start SRS_TEST_NVME_CACHE_MS=0 || exit 1
t0=$(date +%s%N); ask '{"method":"nvme_ps_read"}' >"$TMP/d1.json"; t1=$(date +%s%N)
ms=$(( (t1 - t0) / 1000000 ))
[ "$ms" -lt 950 ] && ok "slow_default: answered in $ms ms (under the report's 1 s)" || bad "slow_default: took $ms ms"
jsok "$TMP/d1.json" 'd["nvme"][0]["ok"] is False and "still waiting" in d["nvme"][0]["why"] and d["nvme"][1]["ok"] is True and d["nvme"][1]["ps"] == 2' "slow_default: the healthy nvme1 answered, nvme0 still waiting"
stop

echo "== second_ask (I2d): while a read is in flight, another ask gets the last answer with its age, or busy, at once"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"
echo 1500 >"$F/nvme0/delay_06"
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_WAIT_MS=1200 || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/s1.json" &
AP=$!
sleep 0.3
t0=$(date +%s%N); ask '{"method":"nvme_ps_read"}' >"$TMP/s2.json"; t1=$(date +%s%N); wait $AP
ms=$(( (t1 - t0) / 1000000 ))
[ "$ms" -lt 500 ] && ok "second_ask: answered in $ms ms while the first read waited" || bad "second_ask: took $ms ms"
jsok "$TMP/s2.json" 'd["ok"] is False and d["code"] == "busy"' "second_ask: no answer yet: busy"
sleep 0.6; rm -f "$F/nvme0/delay_06" "$F/nvme0/opcodes.log"
start SRS_TEST_NVME_CACHE_MS=0 SRS_TEST_NVME_WAIT_MS=1200 || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/s0.json"                     # a first answer, cached
echo 1500 >"$F/nvme0/delay_0a"
ask '{"method":"nvme_ps_read"}' >"$TMP/s1.json" &
AP=$!
sleep 0.3
t0=$(date +%s%N); ask '{"method":"nvme_ps_read"}' >"$TMP/s2.json"; t1=$(date +%s%N); wait $AP
ms=$(( (t1 - t0) / 1000000 ))
[ "$ms" -lt 500 ] && jsok "$TMP/s2.json" 'd["ok"] is True and d["age_ms"] >= 1 and d["nvme"][0]["ok"] is True and d["nvme"][0]["ps"] == 0' "second_ask: with an earlier answer: that answer with its age, in $ms ms" || bad "second_ask (cached): took $ms ms"
sleep 1.3

echo "== many_ctrl (final review M3): more controllers than the answer holds (32): the LOWEST 32 numbers, in number order"
fresh_root
for i in $(seq 0 39); do mkdir -p "$R/sys/class/nvme/nvme$i"; done   # (no transport file: each is skipped at once, no command)
for i in $(seq 39 -1 0); do touch "$R/sys/class/nvme/nvme$i/x"; done
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" '[c["ctrl"] for c in d["nvme"]] == ["nvme%d" % i for i in range(32)]' "many_ctrl: nvme0 .. nvme31 (whatever order the folder lists them in)"

echo "== escape (final review M5): a reason with a quote, a backslash or a control character is escaped: the answer stays JSON"
fresh_root
ctrl nvme0 0 2 "800,0 500,0 100,2"; printf 'odd"st\\a\tte\n' >"$R/sys/class/nvme/nvme0/state"
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["nvme"][0]["ok"] is False and "odd\"st\\a\tte" in d["nvme"][0]["why"]' "escape: the state 'odd\"st\\a<TAB>te' comes back intact inside valid JSON"

echo "== no_nvme: no drive at all is ok with an empty list; a root without sys/class/nvme too"
fresh_root
start || exit 1
ask '{"method":"nvme_ps_read"}' >"$TMP/a.json"
jsok "$TMP/a.json" 'd["ok"] is True and d["nvme"] == []' "no_nvme: ok:true, nvme: []"
[ "$(nops)" = 0 ] && ok "no_nvme: no command sent" || bad "no_nvme: commands were sent"
stop

echo "== safety net"
grep -q . "$TMP/daemon.log" && grep -qi "fake-nvme\|FORBIDDEN" "$TMP/daemon.log" && bad "the daemon log mentions a problem" || ok "no stray messages in the daemon log"
srs_rt_check || fail=1
[ $fail = 0 ] && echo "ALL OK" || echo "SOME FAILED"
exit $fail
