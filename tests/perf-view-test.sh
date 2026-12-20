#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # 2.6.0: a private D-Bus session bus, never the desktop's (tray, notifications)
# tests/perf-view-test.sh - the Performance tab of the GPU Top window: the sampler (perf_data.c) on two /proc + /sys
# snapshots taken one second apart (every rate and percentage checked against hand-worked numbers), the GPU part on the
# RX 9070 XT fixture, then each of the six pages for 10 s under xvfb (no crash, no GTK criticals).
#
#   tests/perf-view-test.sh [SYSREPORT-SEARCH]      (the argument is accepted for make test-bench and not used)
#   SRS_PERF_SHOTS=/abs/dir  also saves a screenshot of every page (light and dark theme) there, and of the process
#                            actions menu and End Task confirmation
#
# Process actions (End Task, Force Kill, tree, Suspend / Resume, priority, affinity, zombies) are tested ONLY on processes
# this script starts itself (sleep copies, a zombie maker); pkexec is never run (SRS_TEST_PKEXEC = a logging fake).
#
# SAFETY: the sampler reads fixtures (SRS_TEST_PROC_ROOT, SRS_TEST_GPU_ROOT; GRBM performance counters are never read by
# this view). The GUI runs in xvfb with a throw-away HOME / XDG_* folders and a private runtime folder (tests/private-runtime.sh); systemctl and loginctl are
# tests/fake-systemctl.sh (logs its arguments, changes nothing); no button is pressed, so nothing is started, stopped
# or disconnected. Its process list comes from the real /proc, read only.
set -u
cd "$(dirname "$0")/.." || exit 2
command -v pkg-config >/dev/null && pkg-config --exists glib-2.0 || { echo "  skip  no glib-2.0 development files"; exit 0; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
. "$PWD/tests/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
CC=/usr/bin/gcc   # full path, like the Makefile (/opt/aocc/bin shadows gcc here; $CC may be clang)
FLAGS="-std=c11 -Wall -Wextra -Werror -Wno-format-truncation -O2 -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread -D_FORTIFY_SOURCE=2 -ffunction-sections -fdata-sections -Wl,--gc-sections -I."
DATA="perf_data.c cpu_clock.c power_src.c power_model.c gpu_energy.c gpu_top.c gpu_top_amd.c gpu_top_nvml.c lists.c plat_posix.c cpu_hwread_client.c cpu_hwread.c tjson.c runenv.c sec_core.c pcie_pm.c tests/pd_bd_stub.c"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
has() { grep -qxF -- "$2" <<<"$1" && ok "$3" || { bad "$3"; printf '        wanted line: %s\n' "$2"; }; }

echo "== sampler on fixtures (t0 -> t1, 1 s)"
# shellcheck disable=SC2046,SC2086
$CC $FLAGS $(pkg-config --cflags glib-2.0) -o "$TMP/pdh" tests/perf_data_harness.c $DATA $(pkg-config --libs glib-2.0) -lm -ldl \
    || { echo "  FAIL  build (sampler)"; exit 1; }
F=$PWD/tests/perf_fixtures
HZ=$(getconf CLK_TCK)
O=$(XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent "$TMP/pdh" "$F/t0" "$F/t1")
has "$O" "ncpu: 2" "two logical CPUs"
has "$O" "model: Fixture CPU 2-Thread" "CPU model"
has "$O" "cpu: 25.0" "total CPU 25 % (50 of 200 ticks)"
has "$O" "user: 20.0" "user time 20 %"
has "$O" "kernel: 5.0" "kernel time 5 %"
has "$O" "cpu0: 30.0 10.0" "CPU 0 user / kernel"
has "$O" "cpu1: 10.0 0.0" "CPU 1 user / kernel"
has "$O" "mhz: 3500" "average clock"
has "$O" "max_mhz: 5000" "maximum clock"
# 2.6.0: limits worked out at 100 MHz follow the base clock (BCLK / eCLK); the current clock is already real
O104=$(SRS_BASE_CLOCK_MHZ=104 XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent "$TMP/pdh" "$F/t0" "$F/t1")
has "$O104" "max_mhz: 5200" "maximum clock x 1.04 at a 104 MHz base clock"
has "$O104" "mhz: 3500" "current clock not scaled at a 104 MHz base clock (already measured)"
has "$O" "governor: schedutil" "governor"
has "$O" "cpu_temp: 61.2 (k10temp Tctl)" "k10temp Tctl"
has "$O" "mem_used: 8192000000" "memory in use = total - available"
has "$O" "mem_cached: 3328000000" "cached = Cached + SReclaimable"
has "$O" "swap_used: 1024000000" "swap in use"
has "$O" "psi: 1 cpu=12.50 mem=1.25/0.50 io=3.00/2.00" "pressure stall avg10"
has "$O" "disk nvme0n1: rd=1048576 wr=2097152 busy=25.0 resp=5.00 size=1024000000 model=Fixture NVMe 1TB" "disk rates, active time, response"
grep -q '^disk loop0' <<<"$O" && bad "loop device listed" || ok "loop devices left out"
has "$O" "net eth0: rx=125000 tx=25000 kind=Ethernet speed=1000" "adapter rates (lo left out)"
if [ "$HZ" = 100 ]; then
    has "$O" "proc 4242: name=fixture app ppid=1 user=$(id -un) state=R cpu=40.0 rss=8192000 rd=1048576 wr=524288 thr=3 nice=5 gpu=-1 app=1 kthread=0 session=3 unit=session-3.scope cmd=/usr/bin/fixture-app --flag" \
        "process: CPU 40 %, disk rates, application (desktop entry + graphical session), session from the cgroup"
else
    ok "process CPU check skipped (CLK_TCK=$HZ, fixture assumes 100)"
fi
grep -q '^proc 1: .* rd=-1 wr=-1 ' <<<"$O" && ok "unreadable /proc/<pid>/io = not readable (shown as a dash)" || bad "unreadable io"
grep -q '^proc 77: .*kthread=1 .*cmd=\[kworker/0:1\]' <<<"$O" && ok "kernel thread" || bad "kernel thread"

echo "== GPU through gpu_top.h (RX 9070 XT fixture, counters off)"
G=$(SRS_TEST_GPU_ROOT=$PWD/tests/gpu_top_fixtures/rx9070xt XDG_DATA_DIRS=$F "$TMP/pdh" --gpu "$F/t0" "$F/t1")
grep -q '^gpu 0: open=1 .*vram=[0-9]*/17095983104 .*name=AMD Radeon RX 9070 XT' <<<"$G" && ok "GPU sampled: VRAM total, name" || { bad "GPU sampled"; grep '^gpu' <<<"$G"; }
grep -q '^temp GPU Hotspot: [0-9]' <<<"$G" && ok "GPU hotspot in Thermals" || bad "GPU hotspot"
N=$(SRS_TEST_GPU_ROOT=$PWD/tests/gpu_top_fixtures/rx9070xt XDG_DATA_DIRS=$F "$TMP/pdh" --gpu --no-procs "$F/t0" "$F/t1")
grep -qx 'procs: 0' <<<"$N" && grep -q '^gpu 0: open=1 .*vram=[0-9]*/17095983104' <<<"$N" && ok "pd_set_procs(0): no process walk, GPU still sampled (gt no_fdinfo)" \
    || bad "pd_set_procs(0)"
# (release review finding 2) the APU mark comes from the card's own AMDGPU_INFO answer (ids_flags bit 0), here the
# made-up five-card PC: the two integrated GPUs are marked, the discrete cards are not; without a CPU reading the
# APU's watts count (28 W: 27 + 231 + 28 = 286)
M=$(SRS_TEST_GPU_ROOT=$PWD/tests/gpu_top_fixtures/multi XDG_DATA_DIRS=$F "$TMP/pdh" --gpu --no-procs "$F/t0" "$F/t1")
grep -q '^gpu 1: open=1 .* apu=0 name=AMD Radeon RX 9070 XT$' <<<"$M" && grep -q '^gpu 2: open=1 .* apu=0 name=AMD Radeon RX 6800$' <<<"$M" \
    && grep -q '^gpu 3: open=1 .* apu=1 name=AMD Radeon Graphics$' <<<"$M" && grep -q '^gpu 4: open=1 .* apu=1 name=AMD Radeon 890M Graphics$' <<<"$M" \
    && ok "integrated GPUs marked from the card's AMDGPU_INFO (ids_flags), discrete cards not" || { bad "APU marks"; grep '^gpu' <<<"$M"; }
has "$M" "power_total: 286.0 (3 GPUs only (CPU n/a) (2 GPUs not read))" "five cards, CPU not read: the APU's 28 W counts (no CPU package to hold it)"

echo "== 4.2.1 Power Usage: the measured total (CPU package + graphics cards) and the NVMe power state as text"
has "$G" "power_total: 27.0 (1 GPU only (CPU n/a))" "total = the card's 27 W; CPU not read in test mode, said so"
has "$O" "power_total: n/a (Nothing measured)" "no CPU, no card: total n/a, never 0 W"
has "$O" "nvme nvme0: model=Fixture NVMe 1TB power state n/a (needs root) · PCI D0 · APST allowed (wake-up up to 100000 µs)" \
    "NVMe: power state root-only, PCI state and APST latency (from sysfs)"
has "$O" "nvme nvme1: model=Fixture NVMe 2TB power state n/a (needs root) · PCI D3hot · APST off" \
    "NVMe: asleep in D3hot, APST off read at the second sample (state re-read every sample)"
has "$O" "nvme nvme10: model=Fixture NVMe Ten power state n/a (needs root) · controller resetting · no APST" \
    "NVMe: controller not live, no PCI file, no APST file"
grep -q '^nvme.* W\b' <<<"$O$G" && bad "NVMe line with watts" || ok "no NVMe watts anywhere"
T=$("$TMP/pdh" --total)
has "$T" "total cpu+1gpu: 165.8 (CPU + 1 GPU) [120.2 W]" "CPU 45.5 + card 120.25"
has "$T" "total cpu+2gpus: 345.5 (CPU + 2 GPUs) [150.0 W] [150.0 W]" "CPU + two cards"
has "$T" "total cpu-nocard: 45.5 (CPU only (no graphics card found))" "no card in the PC"
has "$T" "total cpu-cardasleep: 45.5 (CPU only (1 GPU not read)) [Suspended (not woken)]" "card asleep / unreadable: said, not a silent CPU-only total"
has "$T" "total cpu+1of2: 165.5 (CPU + 1 GPU (1 GPU not read)) [120.0 W] [Suspended (not woken)]" "one card of two read"
has "$T" "total gpu-cpuroot: 120.0 (1 GPU only (CPU needs root)) [120.0 W]" "CPU root-only: cards only, said so"
has "$T" "total gpu-cpuna: 120.0 (1 GPU only (CPU n/a)) [120.0 W]" "CPU not measured: cards only, said so"
has "$T" "total nothing: n/a (Nothing measured) [Suspended (not woken)]" "nothing measured"
has "$T" "total cpu-waiting: n/a (Waiting for the CPU reading) [120.0 W]" "CPU source but no value yet: no total (no cards-only dip in the graph)"
has "$T" "total apu+dgpu: 280.0 (CPU + 1 GPU (the integrated GPU inside the CPU package)) [60.0 W (integrated: inside the CPU package, not added to the total)] [200.0 W]" \
    "an integrated GPU (APU) beside a discrete card: CPU 80 + card 200 = 280 W, the APU's 60 W (the socket's) NOT added; its row says so"
has "$T" "total apu-only: 80.0 (CPU only (the integrated GPU inside the CPU package)) [60.0 W (integrated: inside the CPU package, not added to the total)]" "... an APU alone: the CPU package only, never about double"
has "$T" "total apu-cpuna: 260.0 (2 GPUs only (CPU n/a)) [60.0 W] [200.0 W]" "... without a CPU reading the APU's power counts (the best measure of the socket then)"
has "$T" "total gpu-failed-once: 165.5 (CPU + 1 GPU) [120.0 W (kept from the last reading: this read failed)]" "one failed card read keeps its last watts in the row AND the total (no dip; the rows add up)"
has "$T" "total gpu-failed-twice: 45.5 (CPU only (1 GPU not read)) [not read (the last reads failed)]" "... two in a row: n/a in the row and out of the total, said"
# R2 review N5: through perf_data.c's own pd_gpu_read_failed; a card that never had a good read has nothing to keep
has "$T" "readfail first: 45.5 (CPU only (1 GPU not read)) [not read (this read failed)] gpu_w=-1.0 n=0" "R2 N5: a card's FIRST read fails: n/a in the row and out of the total (never \"0.0 W (kept ...)\")"
has "$T" "readfail first-zeroed: 45.5 (CPU only (1 GPU not read)) [not read (this read failed)] gpu_w=-1.0 n=0" "... also when its power still holds 0 from a zeroed card"
has "$T" "readfail first-twice: 45.5 (CPU only (1 GPU not read)) [not read (the last reads failed)] gpu_w=-1.0 n=0" "... and a second failure says so"
has "$T" "readfail after-good: 165.5 (CPU + 1 GPU) [120.0 W (kept from the last reading: this read failed)] gpu_w=120.0 n=1" "... after a good read one failure keeps the last watts (row and total)"
has "$T" "readfail after-good-twice: 45.5 (CPU only (1 GPU not read)) [not read (the last reads failed)] gpu_w=-1.0 n=0" "... and two in a row make it n/a"
has "$T" "total cpu-stalled: 120.0 (CPU 0 W (its counter is not moving) + 1 GPU) [120.0 W]" "a CPU counter that stopped moving (0 W): the label says so, not a plain 'CPU + 1 GPU'"
has "$T" "total cpu-wait-9: n/a (Waiting for the CPU reading) [120.0 W]" "9 samples without a CPU reading: still waiting"
has "$T" "total cpu-wait-10: 120.0 (1 GPU only (zenergy gave no CPU reading for 10 samples)) [120.0 W]" "10 in a row: the cards alone, and why (never 'Waiting' for ever)"
has "$T" "total cpu-wait-nothing: n/a (Nothing measured (zenergy gave no CPU reading for 12 samples)) [Suspended (not woken)]" "... and with no card read either"
has "$T" "nvme as-root: not read (SRS never sends the drive a command) · PCI D0 · APST off" "as root the NVMe power state is not 'needs root' - SRS never sends the drive a command"
has "$T" "nvme apst-any: n/a (needs root) · PCI D3hot · APST allowed" "APST with no latency limit"
has "$T" "nvme no-apst: n/a (needs root) · PCI D0 · no APST" "no APST file"
# 4.2.2: the service's answer as text (the formatting rule is in perf_data.c's pd_nvme_text_as); the PCI / APST suffix still follows
has "$T" "nvme-ps ps0: PS0, up to 8.0 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "PS0, up to 8.0 W (operational)"
has "$T" "nvme-ps ps3: PS3, up to 0.05 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "PS3, up to 0.05 W (two decimals when exact)"
has "$T" "nvme-ps ps4-sleeping: PS4, up to 0.0050 W (sleeping) · PCI D0 · APST allowed (wake-up up to 100000 µs)" "PS4, up to 0.0050 W (sleeping) (four decimals for 0.0001 W units)"
has "$T" "nvme-ps no-watts: PS2 · PCI D0 · APST allowed (wake-up up to 100000 µs)" "no stated maximum: PSn alone, no number invented"
has "$T" "nvme-ps no-watts-sleeping: PS4 (sleeping) · PCI D0 · APST allowed (wake-up up to 100000 µs)" "no maximum, non-operational: PS4 (sleeping)"
has "$T" "nvme-ps nonop-unknown: PS5, up to 0.35 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "operational-ness not known (null): no (sleeping) suffix"
has "$T" "nvme-ps as-root: PS0, up to 8.0 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "as root the service's answer reads the same"
has "$T" "nvme-ps tenths: PS1, up to 3.5 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "3.5 W: one decimal"
has "$T" "nvme-ps hundredths-over-1: PS1, up to 1.25 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "1.25 W: not rounded to 1.2 / 1.3"
has "$T" "nvme-ps fine-over-1: PS1, up to 1.2345 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "1.2345 W: four decimals, nothing lost"
has "$T" "nvme-ps fine-1.0049: PS1, up to 1.0049 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "1.0049 W is not shown as 1.00 W"
has "$T" "nvme-ps fine-units: PS3, up to 0.0150 W (sleeping) · PCI D0 · APST allowed (wake-up up to 100000 µs)" "0.0150 W: four decimals, nothing lost"
has "$T" "nvme-total unchanged: yes (165.5 vs 165.5; CPU + 1 GPU)" "the rule 'measured parts only': NVMe rated watts never enter pd_power_total"
# nvme-ps-client-fallback: pd_set_nvme_ps(on) through the real client (cpu_hwread_client.c) against a stand-in for the service
# (tests/pd_bd_stub.c: no socket is opened, the real srs-burnerd is never reached). SRS_TESTING=1 as in every test.
PSEUDO=$TMP/test.sock
nv() { env "$@" XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 "$TMP/pdh" --nvme-ps "$F/t0" "$F/t1"; }
TODAY0="nvme nvme0: model=Fixture NVMe 1TB power state n/a (needs root) · PCI D0 · APST allowed (wake-up up to 100000 µs)"
NV=$(nv -u SRS_BURNERD_SOCKET)   # (the test environment may already name a socket: this case names none)
has "$NV" "$TODAY0" "nvme-ps-client-fallback: test mode, no test socket: today's text for nvme0"
has "$NV" "nvme nvme1: model=Fixture NVMe 2TB power state n/a (needs root) · PCI D3hot · APST off" "... and for nvme1"
has "$NV" "stub asks: 0" "... the real service is never asked (nothing reached the stand-in)"
NV=$(nv -u PDH_STUB_REPLY SRS_BURNERD_SOCKET=$PSEUDO)
has "$NV" "$TODAY0" "nvme-ps-client-fallback: a test socket nobody listens on (service not running): today's text"
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"unknown method (the requests are: status, ...)","code":"bad-request"}')
has "$NV" "$TODAY0" "nvme-ps-client-fallback: an older service (unknown method): today's text, no error line"
has "$NV" "stub asks: 1" "... asked once for two samples a second apart (at most every 5 s)"
has "$NV" "stub request: $PSEUDO {\"method\":\"nvme_ps_read\"}" "... the fixed request, no fields, to the test socket"
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"not set up","code":"not-set-up"}')
has "$NV" "$TODAY0" "nvme-ps-client-fallback: service refuses (not set up): today's text"
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":"junk"}')
has "$NV" "$TODAY0" "nvme-ps-client-fallback: an answer SRS does not understand: today's text"
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":120,"nvme":[{"ctrl":"nvme0","ok":true,"ps":3,"npss":4,"max_w":0.05,"nonop":false},{"ctrl":"nvme1","ok":true,"ps":4,"npss":4,"max_w":0.005,"nonop":true},{"ctrl":"nvme10","ok":false,"why":"no usable /dev/nvme10"}]}')
has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state PS3, up to 0.05 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "service answer: nvme0 shows PS3, up to 0.05 W"
has "$NV" "nvme nvme1: model=Fixture NVMe 2TB power state PS4, up to 0.0050 W (sleeping) · PCI D3hot · APST off" "service answer: nvme1 PS4 (sleeping), matched by controller name"
has "$NV" "nvme nvme10: model=Fixture NVMe Ten power state n/a (no usable /dev/nvme10) · controller resetting · no APST" "service could not read nvme10 (ok false): \"n/a (<why>)\", the service's reason (final review M4)"
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":true,"ps":2,"npss":2,"max_w":null,"nonop":null}]}')
has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state PS2 · PCI D0 · APST allowed (wake-up up to 100000 µs)" "null max_w and null nonop: PS2 alone"
# final review M4: a long reason is cut short in the row
NV=$(nv SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":false,"why":"skipped for 10 minutes (Get Features failed: Input/output error) and then some more words"}]}')
has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state n/a (skipped for 10 minutes (Get Features failed: Input/output er…) · PCI D0 · APST allowed (wake-up up to 100000 µs)" "a long reason: cut at 60 characters with an ellipsis"
# final review M2: a refusal (not allowed, not set up, bad settings) stops the asking until the page is opened again (no journal spam)
OKR='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":true,"ps":3,"npss":4,"max_w":0.05,"nonop":false},{"ctrl":"nvme1","ok":true,"ps":1,"npss":4,"max_w":5,"nonop":false}]}'
for code in not-allowed not-set-up bad-settings; do
    NV=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY="{\"ok\":false,\"error\":\"refused\",\"code\":\"$code\"}" PDH_STUB_REPLY2="$OKR" "$TMP/pdh" --nvme-ps-two "$F/t0" "$F/t1")
    has "$NV" "stub asks: 1" "refusal ($code): not asked again while the page stays open"
    has "$NV" "$TODAY0" "refusal ($code): today's text, no error"
    NV=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY="{\"ok\":false,\"error\":\"refused\",\"code\":\"$code\"}" PDH_STUB_REPLY2="$OKR" "$TMP/pdh" --nvme-ps-reopen "$F/t0" "$F/t1")
    has "$NV" "stub asks: 2" "refusal ($code): the page opened again: asked again"
    has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state PS3, up to 0.05 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "refusal ($code): ... and the answer is shown"
done
NV=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"busy","code":"busy"}' PDH_STUB_REPLY2="$OKR" "$TMP/pdh" --nvme-ps-two "$F/t0" "$F/t1")
has "$NV" "stub asks: 2" "busy is not a refusal: asked again"
# I2e: a busy answer after a good one keeps the good rows (one busy ask never blanks the drives)
NV=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY="$OKR" PDH_STUB_REPLY2='{"ok":false,"error":"busy","code":"busy"}' "$TMP/pdh" --nvme-ps-two "$F/t0" "$F/t1")
has "$NV" "stub asks: 2" "busy after an answer: asked twice"
has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state PS3, up to 0.05 W · PCI D0 · APST allowed (wake-up up to 100000 µs)" "busy after an answer: nvme0 keeps PS3"
has "$NV" "nvme nvme1: model=Fixture NVMe 2TB power state PS1, up to 5.0 W · PCI D3hot · APST off" "busy after an answer: nvme1 keeps PS1"
# I2e: a partial answer (one drive slow) keeps the healthy rows and says why for the slow one
NV=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY="$OKR" PDH_STUB_REPLY2='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":false,"why":"still waiting for the drive'"'"'s answer"},{"ctrl":"nvme1","ok":true,"ps":2,"npss":4,"max_w":3,"nonop":false}]}' "$TMP/pdh" --nvme-ps-two "$F/t0" "$F/t1")
has "$NV" "nvme nvme0: model=Fixture NVMe 1TB power state n/a (still waiting for the drive's answer) · PCI D0 · APST allowed (wake-up up to 100000 µs)" "partial answer: the slow nvme0 says why"
has "$NV" "nvme nvme1: model=Fixture NVMe 2TB power state PS2, up to 3.0 W · PCI D3hot · APST off" "partial answer: the healthy nvme1 is fresh"
# R1 (4.2.2): the report's [stornvme] / [secnvme] row, through the same client: asked once for all the controllers of a report,
# the same text; no answer (no service, an older one, a refusal, test mode) = no row, as in the 4.2.1 report
it() { env "$@" XDG_DATA_HOME=/nonexistent SRS_TESTING=1 "$TMP/pdh" --nvme-item nvme0 nvme1 nvme7 nvme0; }
IT=$(it SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":true,"ps":4,"npss":4,"max_w":0.005,"nonop":true},{"ctrl":"nvme1","ok":false,"why":"not live (resetting)"}]}')
has "$IT" "item nvme0: PS4, up to 0.0050 W (sleeping)" "report row: the service's answer, the Power Usage page's text"
has "$IT" "item nvme1: n/a (not live (resetting))" "report row: a drive the service could not read says why"
has "$IT" "item nvme7: (no row)" "report row: a controller the answer does not name: no row"
has "$IT" "stub asks: 1" "report row: one ask for four rows (never in a loop)"
IT=$(it SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"unknown method (the requests are: status, ...)","code":"bad-request"}')
has "$IT" "item nvme0: (no row)" "report row: an older service: no row (the 4.2.1 report)"
has "$IT" "stub asks: 1" "report row: ... asked once"
IT=$(it SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"refused","code":"not-allowed"}')
has "$IT" "item nvme0: (no row)" "report row: not allowed: no row, no error"
IT=$(it SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":false,"error":"busy","code":"busy"}')
has "$IT" "item nvme0: (no row)" "report row: busy: no row"
IT=$(it -u SRS_BURNERD_SOCKET)
has "$IT" "item nvme0: (no row)" "report row: test mode without a test socket: no row"
has "$IT" "stub asks: 0" "report row: ... and the service is never asked"
N0=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 "$TMP/pdh" "$F/t0" "$F/t1")
[ "$(grep '^power_total:' <<<"$NV")" = "$(grep '^power_total:' <<<"$N0")" ] && ok "pd_power_total identical with and without the NVMe answer" || bad "power_total changed with the NVMe answer"
N1=$(env XDG_DATA_DIRS=$F XDG_DATA_HOME=/nonexistent SRS_TESTING=1 SRS_BURNERD_SOCKET=$PSEUDO PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":true,"ps":3,"npss":4,"max_w":0.05,"nonop":false}]}' "$TMP/pdh" "$F/t0" "$F/t1")
grep -q "PS3" <<<"$N1" && bad "the page asks the service without pd_set_nvme_ps(on)" || ok "without pd_set_nvme_ps(on) the service is never asked (page not open)"

echo "== a process that exec()s keeps its PID and start time: the name is read again"
cp "$(command -v sleep)" "$TMP/srs-exec-after"
sh -c "sleep 1.2; exec \"$TMP/srs-exec-after\" 300" & EX=$!
EO=$("$TMP/pdh" --live 3 2>/dev/null | grep "^proc $EX: ")
kill $EX 2>/dev/null; wait $EX 2>/dev/null
grep -q "name=srs-exec-after " <<<"$EO" && ok "after exec() the process shows its new name" || bad "exec name: $EO"

echo "== process actions (only on processes this test started)"
# shellcheck disable=SC2046,SC2086
$CC $FLAGS -Wno-deprecated-declarations $(pkg-config --cflags gtk+-3.0) -o "$TMP/pph" tests/perf_procs_harness.c perf_procs.c $DATA \
    $(pkg-config --libs gtk+-3.0) -lm -ldl || { echo "  FAIL  build (process actions)"; exit 1; }
P=$TMP/pph
sleep 300 & A=$!
sleep 0.3
[ "$("$P" signal $A STOP)" = "0 " ] && sleep 0.2 && [ "$("$P" stat $A | cut -d' ' -f2)" = T ] && ok "Suspend: SIGSTOP, state T" || bad "Suspend"
[ "$("$P" signal $A CONT)" = "0 " ] && sleep 0.2 && [ "$("$P" stat $A | cut -d' ' -f2)" = S ] && ok "Resume: SIGCONT, sleeping again" || bad "Resume"
[ "$("$P" renice $A 10)" = "0 " ] && [ "$(ps -o ni= -p $A | tr -d ' ')" = 10 ] && ok "Set Priority: nice 10 (every thread)" || bad "Set Priority"
"$P" aff-set $A 0 >/dev/null && [ "$("$P" aff-get $A)" = 0 ] && ok "Set CPU Affinity: CPU 0 only" || bad "Set CPU Affinity"
[ "$("$P" signal $A TERM 12345 | cut -c1)" = 2 ] && kill -0 $A 2>/dev/null && ok "wrong start time (PID reuse): nothing is signalled" || bad "PID reuse guard"
[ "$("$P" signal $A TERM)" = "0 " ] && wait $A 2>/dev/null; [ "$("$P" stat $A)" = gone ] && ok "End Task: SIGTERM ends it" || bad "End Task"
sleep 300 & A=$!
sleep 0.2
"$P" signal $A KILL >/dev/null; wait $A 2>/dev/null; [ "$("$P" stat $A)" = gone ] && ok "Force Kill: SIGKILL" || bad "Force Kill"
bash -c 'sleep 0.1 & exec sleep 300' & Z=$!      # the child exits, exec'd sleep never reaps it: a zombie
sleep 0.6
ZC=$(ps -o pid= --ppid $Z | tr -d ' ' | head -1)
[ -n "$ZC" ] && [ "$("$P" stat "$ZC" | cut -d' ' -f2)" = Z ] && ok "zombie maker: child $ZC is a zombie of $Z" || bad "zombie maker"
kill $Z; wait $Z 2>/dev/null; sleep 0.2
[ -n "$ZC" ] && [ "$("$P" stat "$ZC")" = gone ] && ok "ending the zombie's parent removes the zombie" || bad "zombie parent"
bash -c 'sleep 300 & sleep 300 & wait' & T=$!
sleep 0.4
TK=$("$P" tree $T)
[ "$(wc -w <<<"$TK")" = 2 ] && ok "End Process Tree: the two children found (deepest first)" || bad "tree: '$TK'"
for k in $TK; do "$P" signal "$k" TERM >/dev/null; done; "$P" signal $T TERM >/dev/null; wait $T 2>/dev/null
[ "$("$P" signal 1 TERM | cut -c1-2)" = -1 ] && ok "PID 1 refused" || bad "PID 1"
grep -q 'kernel thread' <<<"$("$P" untouchable 77 2 1)" && ok "kernel threads untouchable" || bad "kernel thread"
grep -q 'Plasma desktop' <<<"$("$P" critical 999999 plasmashell)" && ok "critical: plasmashell warned" || bad "critical"
[ "$(SRS_TEST_PKEXEC=/fake/pkexec "$P" elevated kill TERM 4242)" = "/fake/pkexec $(type -P kill) -s TERM 4242" ] \
    && ok "other users: pkexec kill -s TERM <pid> (fake, not run)" || bad "pkexec argv"
if command -v python3 >/dev/null; then   # a 3-thread process of this test: the elevated renice names every thread
    python3 -c 'import threading,time
for _ in range(2): threading.Thread(target=time.sleep, args=(300,), daemon=True).start()
time.sleep(300)' & PY=$!
    sleep 0.5
    RA=$(SRS_TEST_PKEXEC=/fake/pkexec "$P" elevated renice 5 $PY)
    kill $PY; wait $PY 2>/dev/null
    [ "$(wc -w <<<"${RA#*-p }")" = 3 ] && [ "${RA##* }" = "$PY" ] && ok "other users: pkexec renice -n 5 -p <every thread> (fake, not run)" \
        || bad "renice argv: $RA"
fi

echo "== the six pages (and Performance on Power Usage) under xvfb, 10 s each"
if ! command -v xvfb-run >/dev/null || ! pkg-config --exists gtk+-3.0; then
    echo "  skip  no xvfb-run or GTK 3 development files"
else
    # shellcheck disable=SC2046,SC2086
    # no -Werror here: this link also builds other agents' files (perf_tray.c, perf_sni.c)
    $CC ${FLAGS/-Werror /} -Wno-deprecated-declarations $(pkg-config --cflags gtk+-3.0) -o "$TMP/demo" tests/perf_view_demo.c perf_view.c \
        perf_admin.c perf_autostart.c perf_tray.c perf_sni.c perf_procs.c $DATA $(pkg-config --libs gtk+-3.0) -lm -ldl || { echo "  FAIL  build (view)"; exit 1; }
    H=$TMP/home
    mkdir -p "$H/.config" "$H/.cache" "$H/.local/share" "$H/.local/state"
    cp -r tests/autostart_fixtures/user/. "$H/.config/"
    cp -r tests/perf_fixtures/fake "$TMP/fake"
    themes="Adwaita"
    [ -n "${SRS_PERF_SHOTS:-}" ] && { mkdir -p "$SRS_PERF_SHOTS"; themes="Adwaita Adwaita:dark"; }
    for th in $themes; do
        for pg in summary performance power processes startup users services; do
            res=cpu; [ "$pg" = performance ] && [ "$th" != Adwaita ] && res=gpu
            # 4.2.1: "power" = the Performance page on Power Usage (SRS_PERF_RES keeps its old token "power"), labels printed
            [ "$pg" = power ] && res=power
            shot=""; [ -n "${SRS_PERF_SHOTS:-}" ] && shot="$SRS_PERF_SHOTS/$pg-${th/:/-}.png"
            # 4.2.2: the Power Usage page asks srs-burnerd for the NVMe power states: here the stand-in of tests/pd_bd_stub.c answers
            # for nvme0 (a test socket is named, SRS_TESTING=1: the real service is never asked); every other page: nothing named
            nvenv="SRS_NONE=1"
            [ "$pg" = power ] && nvenv="SRS_TESTING=1"
            out=$(env -u WAYLAND_DISPLAY -u DISPLAY GDK_BACKEND=x11 NO_AT_BRIDGE=1 GTK_THEME="$th" HOME="$H" XDG_CONFIG_HOME="$H/.config" \
                XDG_CACHE_HOME="$H/.cache" XDG_DATA_HOME="$H/.local/share" XDG_STATE_HOME="$H/.local/state" \
                XDG_CONFIG_DIRS="$PWD/tests/autostart_fixtures/sys" SRS_TEST_AUTOSTART_NO_ETC=1 XDG_CURRENT_DESKTOP=KDE \
                SRS_TEST_SYSTEMCTL="$PWD/tests/fake-systemctl.sh" SRS_TEST_LOGINCTL="$PWD/tests/fake-systemctl.sh" \
                FAKE_SYSTEMCTL_DIR="$TMP/fake" FAKE_SYSTEMCTL_LOG="$TMP/fake/log" $nvenv SRS_BURNERD_SOCKET="$TMP/gui.sock" \
                PDH_STUB_REPLY='{"ok":true,"age_ms":0,"nvme":[{"ctrl":"nvme0","ok":true,"ps":3,"npss":4,"max_w":0.05,"nonop":false}]}' \
                SRS_TEST_GPU_ROOT="$PWD/tests/gpu_top_fixtures/rx9070xt" SRS_PERF_PAGE=${pg/power/performance} SRS_PERF_RES=$res \
                SRS_PERF_DEMO_SECONDS=11 SRS_PERF_DEMO_LABELS=$([ "$pg" = power ] && echo 1 || echo 0) xvfb-run -a -s "-screen 0 1400x900x24" bash -c "\"$TMP/demo\" & P=\$!; sleep 9; [ -n \"$shot\" ] && import -window root \"$shot\"; wait \$P; echo exit=\$?" 2>&1)
            if grep -q '^exit=0$' <<<"$out" && ! grep -qE 'CRITICAL|Segmentation|Aborted|AddressSanitizer' <<<"$out"; then ok "$pg ($th)"
            else bad "$pg ($th)"; printf '%s\n' "$out" | tail -5 | sed 's/^/        /'; fi
            if [ "$pg" = power ]; then
                n=$(grep -cxF 'label: Power Usage' <<<"$out")
                [ "$n" = 2 ] && ok "Power Usage: the tile and the page title ($th)" || bad "Power Usage label x$n, wanted 2 ($th)"
                lp=$(grep -nxF 'label: Power Usage' <<<"$out" | head -1 | cut -d: -f1); lt=$(grep -nxF 'label: Thermals' <<<"$out" | head -1 | cut -d: -f1)
                lm=$(grep -nxF 'label: Memory' <<<"$out" | head -1 | cut -d: -f1)
                [ -n "$lp" ] && [ -n "$lt" ] && [ -n "$lm" ] && [ "$lm" -lt "$lp" ] && [ "$lp" -lt "$lt" ] \
                    && ok "Power Usage listed between Memory and Thermals ($th)" || bad "list order Memory $lm / Power Usage $lp / Thermals $lt ($th)"
                grep -q '^label: CPU Power$' <<<"$out" && bad "old name CPU Power still shown ($th)" || ok "no \"CPU Power\" left ($th)"
                has "$out" "label: Included:" "Included row ($th)"
                # the window reads this PC's /proc and /sys (CPU watts if zenergy etc. is there) and the fixture card
                grep -qE '^label: (CPU \+ 1 GPU|1 GPU only \(CPU (n/a|needs root)\))$' <<<"$out" \
                    && ok "tile line 2 and Included say what the total holds ($th)" || bad "what the total holds ($th)"
                if [ -d /sys/class/nvme/nvme0 ]; then
                    has "$out" "label: nvme0 Power State:" "NVMe row ($th)"
                    # (the hub asked the stand-in because the Power Usage page is open; the demo prints a row's value label just before its name label)
                    grep -B1 -xF "label: nvme0 Power State:" <<<"$out" | grep -q '^label: PS3, up to 0.05 W' \
                        && ok "NVMe row shows the service's answer: PS3, up to 0.05 W ($th)" || bad "NVMe row did not show PS3, up to 0.05 W ($th)"
                else ok "no NVMe drive on this PC: no NVMe row checked ($th)"; fi
                has "$out" "label: The rest of the PC (board, drives, RAM, fans, PSU losses) is not measured" "Note row ($th)"
            fi
        done
    done
    grep -E ' (start|stop|restart|enable|disable|terminate-session) ' "$TMP/fake/log" && bad "a change was asked of systemctl / loginctl" \
        || ok "systemctl / loginctl only read (list / show)"
    # End Task through the window: a copy of sleep named srs-test-victim, selected by SRS_PERF_SELECT_PID, Delete, the
    # confirmation's End Task (Alt+E); only that process is ever touched
    if command -v xdotool >/dev/null; then
        cp "$(command -v sleep)" "$TMP/srs-test-victim"
        printf '#!/bin/sh\necho "pkexec $*" >> "%s"\nexit 1\n' "$TMP/pkexec.log" > "$TMP/fake-pkexec"; chmod +x "$TMP/fake-pkexec"
        for th in $themes; do
            "$TMP/srs-test-victim" 300 & V=$!
            sh1=""; sh2=""; sh3=""
            [ -n "${SRS_PERF_SHOTS:-}" ] && { sh1="$SRS_PERF_SHOTS/procs-menu-${th/:/-}.png"; sh2="$SRS_PERF_SHOTS/procs-confirm-${th/:/-}.png"
                                             sh3="$SRS_PERF_SHOTS/procs-result-${th/:/-}.png"; }
            env -u WAYLAND_DISPLAY -u DISPLAY GDK_BACKEND=x11 NO_AT_BRIDGE=1 GTK_THEME="$th" HOME="$H" XDG_CONFIG_HOME="$H/.config" \
                XDG_CACHE_HOME="$H/.cache" XDG_DATA_HOME="$H/.local/share" XDG_STATE_HOME="$H/.local/state" \
                SRS_TEST_SYSTEMCTL="$PWD/tests/fake-systemctl.sh" SRS_TEST_LOGINCTL="$PWD/tests/fake-systemctl.sh" \
                FAKE_SYSTEMCTL_DIR="$TMP/fake" FAKE_SYSTEMCTL_LOG="$TMP/fake/log" SRS_TEST_PKEXEC="$TMP/fake-pkexec" \
                SRS_TEST_GPU_ROOT="$PWD/tests/gpu_top_fixtures/rx9070xt" SRS_PERF_PAGE=processes SRS_PERF_SELECT_PID=$V \
                SRS_PERF_DEMO_SECONDS=20 xvfb-run -a -s "-screen 0 1400x900x24" bash -c "\"$TMP/demo\" & P=\$!; sleep 6
                    xdotool key shift+F10; sleep 1; [ -n \"$sh1\" ] && import -window root \"$sh1\"; xdotool key Escape; sleep 0.5
                    xdotool key Delete; sleep 1.5; [ -n \"$sh2\" ] && import -window root \"$sh2\"
                    xdotool key alt+e; sleep 1.5; [ -n \"$sh3\" ] && import -window root \"$sh3\"; sleep 1.5; kill \$P; wait \$P" >/dev/null 2>&1
            sleep 0.3
            if kill -0 $V 2>/dev/null; then bad "End Task in the window ($th): srs-test-victim ($V) still runs"; kill $V; wait $V 2>/dev/null
            else ok "End Task in the window ($th): Delete, confirm, srs-test-victim ended"; wait $V 2>/dev/null; fi
        done
        [ -s "$TMP/pkexec.log" ] && bad "pkexec was asked for" || ok "no pkexec for the user's own process"
        # Users > Disconnect with the question left open while the session list is read again (every 5 s): the fake
        # loginctl must get the id that was asked about (t77), after "--"; nothing else is ever terminated. The id is one no
        # real session can have: the process rows come from the real /proc, and with the id "3" a real session 3 on the PC
        # put its programs under the made-up row, End then chose a program and Disconnect stayed grey ("not called")
        cp -r "$TMP/fake" "$TMP/fake3"; : >"$TMP/fake3/log"
        printf '    t77 1000 user -     4242  user    pts/9 no   -\n' >>"$TMP/fake3/sessions.txt"
        printf '\nId=t77\nName=user\nUser=1000\nState=online\nActive=no\nType=tty\nClass=user\nSeat=\nTTY=pts/9\nRemote=yes\nRemoteHost=test\nService=sshd\nDesktop=\nLeader=4242\n' >>"$TMP/fake3/show-sessions.txt"
        env -u WAYLAND_DISPLAY -u DISPLAY GDK_BACKEND=x11 NO_AT_BRIDGE=1 GTK_THEME=Adwaita HOME="$H" XDG_CONFIG_HOME="$H/.config" \
            XDG_CACHE_HOME="$H/.cache" XDG_DATA_HOME="$H/.local/share" XDG_STATE_HOME="$H/.local/state" XDG_SESSION_ID=1 \
            SRS_TEST_SYSTEMCTL="$PWD/tests/fake-systemctl.sh" SRS_TEST_LOGINCTL="$PWD/tests/fake-systemctl.sh" \
            FAKE_SYSTEMCTL_DIR="$TMP/fake3" FAKE_SYSTEMCTL_LOG="$TMP/fake3/log" SRS_TEST_PKEXEC="$TMP/fake-pkexec" \
            SRS_TEST_GPU_ROOT="$PWD/tests/gpu_top_fixtures/rx9070xt" SRS_PERF_PAGE=users SRS_PERF_DEMO_SECONDS=30 \
            xvfb-run -a -s "-screen 0 1400x900x24" bash -c "\"$TMP/demo\" & P=\$!; sleep 7
                xdotool mousemove 700 165 click 1; sleep 0.3; xdotool key End; sleep 0.5; xdotool key alt+o; sleep 12
                xdotool key alt+d; sleep 1.5; kill \$P; wait \$P" >/dev/null 2>&1
        T3=$(grep -c 'terminate-session' "$TMP/fake3/log")
        grep -q 'terminate-session -- t77$' "$TMP/fake3/log" && [ "$T3" = 1 ] \
            && ok "Disconnect after a 12 s question (the list was re-read twice): loginctl terminate-session -- t77 (fake)" \
            || bad "Disconnect: $(grep terminate "$TMP/fake3/log" || echo 'not called')"
    else
        echo "  skip  End Task through the window (no xdotool)"
    fi
fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "perf-view-test: all passed" || echo "perf-view-test: FAILED"
exit $fail
