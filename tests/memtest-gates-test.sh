#!/usr/bin/env bash
. "$(dirname "$0")/private-bus.sh"   # a private D-Bus session bus, never the desktop's
# tests/memtest-gates-test.sh - B's side of the load gate (SRS 4.0): while a heavy load runs (Memory Test, Core Cycler, CO search),
# Stress & Burnin, the GPU tests and the benchmarks do not start, on the command line and in the window.
#   - command line, one row per command class, with memtest.lock held by another process: burn, bench, cachemem, storage, net, gpu,
#     gpu-burn, gpu-compare each exit 2 with "not started - ... Memory Test ..."; burn and cachemem again with core-cycler.lock and
#     co-search.lock held (the lock-name probes name those loads)
#   - the light loads are untouched: only cpu-write.lock held -> burn and cachemem start; only another benchmark's bench.lock held ->
#     burn asks (no terminal: exit 2) and a benchmark with --yes starts, as in 3.2 (burn has no --yes of its own)
#   - window (needs SRS-GUI; without it these rows print "skip (no srs-gui)"): memtest.lock held by another process -> the Stress &
#     Burnin Start and the Cache & Memory Run are greyed and say "Memory Test"; and this window holds no bench.lock for it (L10)
#
#   SRS_TESTING=1 tests/memtest-gates-test.sh SYSREPORT-SEARCH [SRS-GUI]   (aborts without SRS_TESTING=1 in the environment)
#
# SAFETY: no real load. Fail closed: the script aborts (exit 2) before the first row unless SRS_TESTING=1, every GPU / Vulkan /
# service fake points at a path that does not exist and HOME, XDG_* and TMPDIR are inside the scratch folder; each lock holder is
# proved to hold its lock (a second flock -n must fail). Refusal rows use 1 thread (or an invalid mode) so that a missing gate
# starts nothing real; the only real loads are the "light load" rows (burn and cachemem 1 thread 1 s, crypto 1 thread 0.1 s).
# The GPU runtimes are made unavailable (non-existent libraries, no Vulkan driver), a throw-away HOME, XDG_*, TMPDIR and runtime
# folder, Xvfb on its own display. Processes are killed only by their recorded PID.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
BIN=${1:-}; GUI=${2:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH [SRS-GUI]"; exit 2; }
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/memtest-lib.sh"
TMP=$(mktemp -d)
PIDS=()
cleanup() { local p; for p in "${PIDS[@]:-}"; do [ -n "$p" ] && kill -9 "$p" 2>/dev/null; done; rm -rf "$TMP"; }
trap cleanup EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
export TMPDIR=$TMP/tmp SRS_TEST_BENCH_LOCK=$TMP/bench.lock SRS_BURNERD_SOCKET=/nonexistent/srs-test-no-srs-burnerd.sock
export SRS_HIP_LIB=/nonexistent/h SRS_CUDA_LIB=/nonexistent/c SRS_HIP_RTC=/nonexistent/h SRS_CUDA_RTC=/nonexistent/c SRS_HIP_BLAS=/nonexistent/h \
       SRS_CUDA_BLAS=/nonexistent/c SRS_OPENCL_LIB=/nonexistent/o SRS_CLBLAST_LIB=/nonexistent/o VK_DRIVER_FILES=/nonexistent/vk.json
unset SRS_GPU_SOFTWARE_ONLY
. "$HERE/private-runtime.sh" "$TMP"
mkdir -p "$XDG_CONFIG_HOME/srs" "$XDG_STATE_HOME/srs" "$HOME/.cache/srs" "$TMPDIR"
ST=$XDG_STATE_HOME/srs
# fail closed (fix round 1): a refusal row runs a real command, so if the gate ever regresses it must still start nothing real.
# Abort before the first row unless test mode and every fake are in place.
abort() { echo "ABORT: $*"; exit 2; }
# test mode comes from the CALLER (make passes SRS_TESTING=1): checked before mt_run, which exports it itself
[ "${SRS_TESTING:-}" = 1 ] || abort "SRS_TESTING is not 1 in the caller's environment (run it as SRS_TESTING=1 $0 ...)"
mt_run true || abort "test mode is not set up"
[ -z "${SRS_GPU_SOFTWARE_ONLY:-}" ] || abort "SRS_GPU_SOFTWARE_ONLY is set"
for v in SRS_BURNERD_SOCKET SRS_HIP_LIB SRS_CUDA_LIB SRS_HIP_RTC SRS_CUDA_RTC SRS_HIP_BLAS SRS_CUDA_BLAS SRS_OPENCL_LIB SRS_CLBLAST_LIB VK_DRIVER_FILES; do
    [ -n "${!v:-}" ] || abort "$v is not set (the GPU / service fakes)"
    [ ! -e "${!v}" ] || abort "$v points at something that exists: ${!v}"
done
for v in HOME XDG_CONFIG_HOME XDG_CACHE_HOME XDG_DATA_HOME XDG_STATE_HOME TMPDIR SRS_TEST_BENCH_LOCK; do
    case "${!v:-}" in "$TMP"/*) ;; *) abort "$v is not inside the scratch folder: ${!v:-unset}" ;; esac
done
case "${XDG_RUNTIME_DIR:-}" in ""|/run/user/*) abort "XDG_RUNTIME_DIR is unset or the real one: ${XDG_RUNTIME_DIR:-unset}" ;; esac
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

hold() {   # hold LOCKNAME: a process that holds $ST/LOCKNAME (flock -x) until it is killed; its PID in HP
    rm -f "$TMP/ready"
    python3 -I -c 'import fcntl,sys,time; f=open(sys.argv[1],"a"); fcntl.flock(f, fcntl.LOCK_EX); open(sys.argv[2],"w").close(); time.sleep(120)' "$ST/$1" "$TMP/ready" & HP=$!
    PIDS+=("$HP")
    local i; for i in $(seq 1 50); do [ -e "$TMP/ready" ] && break; sleep 0.1; done
    [ -e "$TMP/ready" ] || abort "the lock holder for $1 did not start"
    # the lock must really be held: a second process cannot take it
    if flock -n -x "$ST/$1" true 2>/dev/null; then abort "$1 is not held (a second flock -n succeeded)"; fi
}
unhold() { kill -9 "$HP" 2>/dev/null; wait "$HP" 2>/dev/null; HP=; rm -f "$ST/$1"; }
cli() { timeout 20 "$BIN" "$@" </dev/null 2>&1; }

# the command classes: name, arguments (tiny, so that a start would be short even without the gate)
declare -A ARGS=(
    [burn]="--yes --threads 1 --seconds 1"
    [bench]="zz --yes --seconds 1"   # not a real mode: with a missing gate this is a usage error, never an all-core run
    [cachemem]="--yes --threads 1 --seconds 1 --only l1 --tests read"
    [storage]="--yes --dir $TMP/no-such-folder --seconds 1"
    [net]="--yes --hosts 127.0.0.1:9 --streams 1 --seconds 1"
    [gpu]="--yes --seconds 1"
    [gpu-burn]="--yes --seconds 1"
    [gpu-compare]="--yes --seconds 1"
)
# what actually starts (burn takes no --yes of its own: the wrapper warns and cmd_burn runs, as in 3.2)
START_burn="--threads 1 --seconds 1"; START_cachemem=${ARGS[cachemem]}
ORDER=(burn bench cachemem storage net gpu gpu-burn gpu-compare)

echo "== command line: Memory Test (memtest.lock held by another process) refuses every other load"
hold memtest.lock
for c in "${ORDER[@]}"; do
    # shellcheck disable=SC2086
    out=$(cli "$c" ${ARGS[$c]}); rc=$?
    if [ $rc = 2 ] && grep -q "^$c: not started - .*Memory Test" <<<"$out"; then ok "$c: exit 2, not started, names Memory Test"
    else bad "$c: rc=$rc: $(head -c 300 <<<"$out")"; fi
done
echo "== command line: listing and help start no load, so they are not refused"
for c in gpu gpu-burn; do
    out=$(cli "$c" --list); rc=$?
    if ! grep -q "not started" <<<"$out" && ! grep -q "Memory Test" <<<"$out"; then ok "$c --list is not refused (rc $rc)"
    else bad "$c --list: rc=$rc: $(head -c 300 <<<"$out")"; fi
done
# a "--list" that is an option's VALUE must not skip the gate (it would start an all-thread load): still refused, nothing starts
for row in "work --threads --list --yes" "storage --dir --list --yes" "work --threads --help --yes" "compute --threads --help --yes"; do
    # shellcheck disable=SC2086
    out=$(cli $row); rc=$?
    if [ $rc = 2 ] && grep -q "^${row%% *}: not started - .*Memory Test" <<<"$out"; then ok "$row: still refused"
    else bad "$row: rc=$rc: $(head -c 300 <<<"$out")"; fi
done
for c in burn work; do
    out=$(cli "$c" --help); rc=$?
    if [ $rc = 0 ] && ! grep -q "not started" <<<"$out" && grep -qi "usage" <<<"$out"; then ok "$c --help is not refused"; else bad "$c --help: rc=$rc: $(head -c 200 <<<"$out")"; fi
done
unhold memtest.lock

echo "== command line: the Core Cycler and the CO search are named by their lock files"
for l in "core-cycler.lock:Core Cycler" "co-search.lock:CO search"; do
    hold "${l%%:*}"
    for c in burn cachemem; do
        # shellcheck disable=SC2086
        out=$(cli "$c" ${ARGS[$c]}); rc=$?
        if [ $rc = 2 ] && grep -q "^$c: not started - .*${l#*:}" <<<"$out"; then ok "$c with ${l%%:*}: refused, names ${l#*:}"
        else bad "$c with ${l%%:*}: rc=$rc: $(head -c 300 <<<"$out")"; fi
    done
    unhold "${l%%:*}"
done

echo "== command line: the light loads keep their 3.2 behaviour"
hold cpu-write.lock
for c in burn cachemem; do
    v=START_$c
    # shellcheck disable=SC2086
    out=$(cli "$c" ${!v}); rc=$?
    if [ $rc = 0 ] && ! grep -q "not started" <<<"$out"; then ok "$c with only cpu-write.lock held: starts"
    else bad "$c with only cpu-write.lock held: rc=$rc: $(head -c 300 <<<"$out")"; fi
done
unhold cpu-write.lock
sleep 60 & BP=$!; PIDS+=("$BP")
echo "$BP test-bench" >|"$SRS_TEST_BENCH_LOCK"
out=$(cli burn $START_burn); rc=$?
if [ $rc = 2 ] && grep -q "another SRS benchmark (test-bench, PID $BP)" <<<"$out"; then ok "burn with another benchmark's bench.lock: asks (no terminal: exit 2), as in 3.2"
else bad "burn asks: rc=$rc: $(head -c 300 <<<"$out")"; fi
out=$(cli crypto --threads 1 --seconds 0.1 --yes); rc=$?
if [ $rc = 0 ] && grep -q "warning - another SRS benchmark (test-bench" <<<"$out"; then ok "a benchmark with --yes: warns and starts, as in 3.2"
else bad "benchmark --yes: rc=$rc: $(head -c 300 <<<"$out")"; fi
kill -9 "$BP" 2>/dev/null; wait "$BP" 2>/dev/null; rm -f "$SRS_TEST_BENCH_LOCK"

echo "== window: greyed while another process runs a Memory Test; no bench.lock for it (L10)"
if [ -z "$GUI" ]; then echo "  skip (no srs-gui)"
elif [ ! -x "$GUI" ]; then bad "SRS-GUI is not executable: $GUI"
elif ! command -v Xvfb >/dev/null; then echo "  skip (no Xvfb)"
else
    GUI=$(cd "$(dirname "$GUI")" && pwd)/$(basename "$GUI")
    export GTK_USE_PORTAL=0 GIO_USE_VFS=local
    unset WAYLAND_DISPLAY
    d=:$((60 + RANDOM % 30))
    Xvfb "$d" -screen 0 1400x1000x24 -nolisten tcp >/dev/null 2>&1 & XP=$!; PIDS+=("$XP")
    sleep 1
    printf '[SRSDEF]\nTheme=Light\n[Tabs]\nLineup=Expert\nLayout=side\n' >|"$XDG_CONFIG_HOME/srs/SRSDEF.ini"
    hold memtest.lock
    env -u WAYLAND_DISPLAY GDK_BACKEND=x11 DISPLAY=$d SRS_TEST_TERMS_ANSWER=agree SRS_TEST_BENCH_AUTO=none SRS_OPEN=stressburn,cachemem "$GUI" >"$TMP/gui.log" 2>&1 & G=$!; PIDS+=("$G")
    for i in $(seq 1 40); do grep -q "SRS-TEST: gate cachemem" "$TMP/gui.log" && grep -q "SRS-TEST: gate stressburn" "$TMP/gui.log" && break; sleep 0.5; done
    sleep 1.2
    sb=$(grep "SRS-TEST: gate stressburn" "$TMP/gui.log" | tail -1); cm=$(grep "SRS-TEST: gate cachemem" "$TMP/gui.log" | tail -1)
    [[ "$sb" == *"start=0"* && "$sb" == *"Memory Test"* ]] && ok "Stress & Burnin Start is greyed, tip names Memory Test" || bad "Stress & Burnin: ${sb:-no line}"
    [[ "$cm" == *"start=0"* && "$cm" == *"Memory Test"* ]] && ok "Cache & Memory Run is greyed, tip names Memory Test" || bad "Cache & Memory: ${cm:-no line}"
    [ ! -s "$SRS_TEST_BENCH_LOCK" ] && ok "bench-lock-release: this window holds no bench.lock for another process's Memory Test" || bad "bench.lock is held: $(cat "$SRS_TEST_BENCH_LOCK")"
    unhold memtest.lock
    sleep 2.2
    sb=$(grep "SRS-TEST: gate stressburn" "$TMP/gui.log" | tail -1); cm=$(grep "SRS-TEST: gate cachemem" "$TMP/gui.log" | tail -1)
    [[ "$sb" == *"start=1"* && "$cm" == *"start=1"* ]] && ok "after the Memory Test ends both can start again" || bad "after: $sb / $cm"
    kill "$G" 2>/dev/null; wait "$G" 2>/dev/null
    kill "$XP" 2>/dev/null; wait "$XP" 2>/dev/null
    grep -qE "GLib-GObject-(CRITICAL|WARNING)|Gtk-(CRITICAL|WARNING)|GLib-CRITICAL" "$TMP/gui.log" && bad "GLib / GTK warnings: $(grep -E 'CRITICAL|WARNING' "$TMP/gui.log" | head -3)" || ok "no GLib / GTK warnings"
fi
srs_rt_check || fail=1
[ $fail = 0 ] && echo "memtest-gates-test: ALL OK" || echo "memtest-gates-test: SOME FAILED"
exit $fail
