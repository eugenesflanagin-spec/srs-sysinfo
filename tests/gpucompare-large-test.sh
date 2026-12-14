#!/usr/bin/env bash
# tests/gpucompare-large-test.sh - 4.1: the GPU Compute comparison's large-matrix rows (gpu-compare --matrix-large off / 4096 / 8192 /
# auto) and its other 4.1 report parts, on the FAKE GPU runtime of tests/gpu_stub.c (built with tests/gpu-stub-test.sh's recipe) in
# the tests' tiny mode (SRS_TEST_GPUCMP_TINY: matrices 64, large rows 128 - 256 for 8192, so the climb has an in-between step -
# and the host-computed stub stays quick):
#   off adds no row and no "large=" to the history; a large size adds the six rows (4.2: five, and the own-kernel matrix-unit row) after the 1024 ones, titled with the size that
#   ran, and "Sizes" says it; the doubling guard (a slow multiply at the size before) and the memory guards (video memory, unknown video
#   memory, free system memory) leave a cell out with the reason; Auto picks 8192 / 4096 / none from the card; the history keys fma16,
#   gemm16lib, gemm16mx, gemm16ownmx (4.2) and "large N:"; the own-kernel matrix-unit row (4.2, Vulkan only) says why HIP has none; the "FP16 library" line in place of the size note (a made-up line: SRS_TEST_GPUCMP_LIBNOTE);
#   pattern B of gpu_fill.h at the large size (SRS_TEST_FILL_B=1: every result still right); a bad value is refused.
# SAFETY as tests/gpu-stub-test.sh: HIP / CUDA = the stub, OpenCL and Vulkan = files that do not exist, every run traced with
# LD_DEBUG=libs (FAIL if a real GPU runtime library loaded); a made-up /sys with an RDNA3 card, so the ROCm-on-RDNA4 question is not
# asked. Video and system memory are made up through SRS_TEST_GPUCMP_VRAM_MIB / _HOST_MIB / _DISCRETE (SRS_TESTING=1 with SRS_TEST_GPUCMP_TINY only: the program ignores them outside the tiny mode).
#   tests/gpucompare-large-test.sh SYSREPORT-SEARCH      (make test-bench passes the path)
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-}
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

echo "== build the fake GPU runtime"
STUB=$TMP/libgpustub.so
if gcc -O2 -Wall -Wextra -shared -fPIC -fvisibility=hidden -o "$STUB" "$SRC/tests/gpu_stub.c" -lm 2>"$TMP/stub.log" && [ ! -s "$TMP/stub.log" ]; then ok "gpu_stub.c built"
else cat "$TMP/stub.log"; bad "gpu_stub.c does not build cleanly"; exit 1; fi
d="$TMP/sys/sys/bus/pci/devices/ffff:ff:1f.7"   # the stub's card: RDNA3 (GC 11), so HIP is not held back
mkdir -p "$d/ip_discovery/die/0/GC/0"; echo 0x1002 >"$d/vendor"; echo 0x030000 >"$d/class"; echo 11 >"$d/ip_discovery/die/0/GC/0/major"

n=0
run() {   # run ENV... -- ARGS...   sets OUT, RC, HIST (the last history line)
    local extra=()
    while [ "$1" != -- ]; do extra+=("$1"); shift; done
    shift
    n=$((n + 1))
    rm -f "$TMP/ld.$n".*
    OUT=$(env -u SRS_GPU_SOFTWARE_ONLY \
        SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_CUDA_RTC=/nonexistent/libnvrtc.so SRS_CUDA_BLAS=/nonexistent/libcublas.so \
        SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" SRS_HIP_BLASLT=/nonexistent/libhipblaslt.so SRS_CUDA_BLASLT=/nonexistent/libcublasLt.so \
        SRS_OPENCL_LIB=/nonexistent/libOpenCL.so SRS_CLBLAST_LIB=/nonexistent/libclblast.so VK_DRIVER_FILES=/nonexistent VK_ICD_FILENAMES=/nonexistent VK_LOADER_DRIVERS_DISABLE='*' \
        DISABLE_MANGOHUD=1 STUB_LOG=/dev/null LD_DEBUG=libs LD_DEBUG_OUTPUT="$TMP/ld.$n" SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$TMP/sys" SRS_TEST_GPUCMP_TINY=1 "${extra[@]}" \
        timeout 300 nice -n 15 "$BIN" gpu-compare --backends hip --seconds 0.1 --yes "$@" 2>&1)
    RC=$?
    HIST=$(grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" 2>/dev/null | tail -1)
    local other
    other=$(cat "$TMP/ld.$n".* 2>/dev/null | grep "calling init" | grep -iE 'libcuda|libnvidia|libamdhip|libhsa|librocm|libhiprtc|libnvrtc|libcublas|libhipblas|libOpenCL|libclblast|libRusticl|libpocl|zluda|libvulkan_' | grep -v "$STUB")
    [ -n "$other" ] && bad "a real GPU runtime library was loaded: $other"
}
has()  { grep -qF -- "$1" <<<"$OUT"; }
OWNMX="FP16 matrix multiply, own kernel, matrix units"   # 4.2: SRS's own matrix-unit kernel - Vulkan only; HIP says why
cell() { grep -F -- "$1" <<<"$OUT" | head -1; }   # the table line of a row

echo "== off (the default): the 4.1 rows at the normal size, no large row, no large= in the history"
run --
[ $RC = 0 ] && ok "exit 0" || bad "rc=$RC $(tail -3 <<<"$OUT")"
has "FP16 multiply-add chain, packed pairs (peak)" && has "FP16 matrix multiply, vendor library, matrix units (GFLOPS)" && ok "the two new rows are shown" || bad "new rows missing: $(head -20 <<<"$OUT")"
! has "large matrices" && ! has "128 x 128" && ok "no large row, no large size" || bad "a large row without --matrix-large: $(grep -i large <<<"$OUT" | head -3)"
has "Matrix multiply uses 64 x 64 matrices" && has "--matrix-large) run the same tests at 4096 or 8192" && ok "the size note points at the large rows (no 'not a fault' claim)" || bad "size note: $(grep -i 'matrices:' <<<"$OUT")"
# 4.1 fix round 3 (review I-3, re-review n-4): the made-up card is RDNA3 (GC 11), so GPU Compute shows its own FP16 note, not the GPU Benchmark's 1.04x
F=$(tr '\n' ' ' <<<"$OUT" | tr -s ' ')
grep -qF "packed FP16 is not expected to be twice as fast as FP32" <<<"$F" && grep -qF "depends on the back end and its compiler" <<<"$F" && ! grep -qF "about 1.04x" <<<"$F" \
    && ok "GPU Compute's own FP16 note on a Radeon RX 7000 / 9000 class card (no 1.04x)" || bad "FP16 note: $(grep -i 'packed pairs (two' <<<"$OUT" | head -3)"
# 4.2 part B: the note's tail names both matrix-unit rows
grep -qF "(the matrix-unit rows: SRS's own kernel on Vulkan, hipBLASLt / cuBLASLt on ROCm and CUDA)" <<<"$F" && ok "4.2: the FP16 note names the matrix-unit rows (own kernel on Vulkan, hipBLASLt / cuBLASLt)" || bad "FP16 note tail: $(grep -io 'faster mainly.*' <<<"$F" | head -2)"
! has "That is the small size, not a fault" && ok "the old 'small size, not a fault' sentence is gone" || bad "old sentence still there"
grep -q "fma16 [0-9]* gflops, gemm16lib [0-9]* gflops, gemm16mx [0-9]* gflops" <<<"$HIST" && ok "history: fma16, gemm16lib, gemm16mx" || bad "history keys: $HIST"
! grep -q "large" <<<"$HIST" && ok "history: no large= / large N (an old reader sees the same line)" || bad "history has large: $HIST"
cell "$OWNMX (GFLOPS)" | grep -q "not available" && ok "4.2: the own-kernel matrix-unit row is not available on HIP" || bad "ownmx cell: $(cell "$OWNMX (GFLOPS)")"
grep -q "not available *$OWNMX: SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through hipBLASLt (the vendor-library matrix-unit row)" <<<"$OUT" \
    && ok "  ... with the reason: the hipBLASLt row is HIP's way to the matrix units" || bad "ownmx reason: $(grep -A1 "not available *$OWNMX" <<<"$OUT")"
grep -q "gemm16mx [0-9]* gflops, gemm16ownmx 0 gflops" <<<"$HIST" && ok "history: gemm16ownmx 0 right after gemm16mx" || bad "history ownmx: $HIST"

echo "== --matrix-large 4096 (tiny: 128): six more rows after the 1024 ones, with the size"
run -- --matrix-large 4096
[ $RC = 0 ] && ok "exit 0" || bad "rc=$RC $(tail -3 <<<"$OUT")"
for r in "FP32 matrix multiply, own kernel, 128 x 128" "FP32 matrix multiply, vendor library, 128 x 128" "FP16 matrix multiply, vendor library, 128 x 128"; do
    grep -qE "^$r \(GFLOPS\) +[0-9.]+" <<<"$OUT" && ok "row with a value: $r" || bad "row $r: $(cell "$r")"
done
cell "FP16 matrix multiply, vendor library, matrix units, 128 x 128" | grep -q "not available" && ok "matrix units at 128: not available, as at 64" || bad "MX large: $(cell 'matrix units, 128')"
cell "$OWNMX, 128 x 128" | grep -q "not available" && ok "4.2: own-kernel matrix units at 128: not available, as at 64" || bad "ownmx large: $(cell "$OWNMX, 128")"
l1=$(grep -n "^Kernel launch round trip" <<<"$OUT" | cut -d: -f1); l2=$(grep -n "^FP32 matrix multiply, own kernel, 128" <<<"$OUT" | cut -d: -f1)
[ -n "$l1" ] && [ -n "$l2" ] && [ "$l2" -gt "$l1" ] && ok "the large rows come after the normal ones" || bad "row order: launch $l1, large $l2"
has "Sizes" && grep -q "matrices 64 x 64; large matrices 128 x 128;" <<<"$OUT" && ok "Sizes names the large size" || bad "Sizes: $(grep Sizes <<<"$OUT")"
has "large-matrix rows show the same tests at 128 x 128" && ok "the size note names the large rows" || bad "size note with large: $(grep -i 'large-matrix' <<<"$OUT")"
grep -q "seconds=0.1 matrix=64 mem=1MiB large=128" <<<"$HIST" && ok "history settings: large=128" || bad "history settings: $HIST"
grep -qE ", large 128: gemm32 [0-9]+ gflops, gemm32lib [0-9]+ gflops, gemm16 [0-9]+ gflops, gemm16lib [0-9]+ gflops, gemm16mx [0-9]+ gflops" <<<"$HIST" && ok "history: large 128 results" || bad "history large results: $HIST"
grep -qE "large 128: .* gemm16mx [0-9]+ gflops, gemm16ownmx 0 gflops" <<<"$HIST" && ok "history: large 128 ... gemm16ownmx 0 after gemm16mx" || bad "history large ownmx: $HIST"
# every row's first cell starts in the same place, after its whole title (the column is as wide as the longest title shown)
cols=$(grep -E '^(FP|Video|Upload|Download|Kernel).*\((GFLOPS|GB/s|µs)\) ' <<<"$OUT" | grep -v '^FP.*:' | sed -E 's/^(.*\((GFLOPS|GB\/s|µs)\) +).*/\1/' | awk '{ print length($0) }' | sort -u)
[ "$(wc -l <<<"$cols")" = 1 ] && [ -n "$cols" ] && ok "every value starts in one column ($cols characters in), after the longest title" || bad "values start at: $(tr '\n' ' ' <<<"$cols")"

echo "== the doubling guard: one multiply at the size before already too slow"
run STUB_MS=100 -- --matrix-large 8192
cell "FP32 matrix multiply, own kernel, 256 x 256" | grep -q "not available" && ok "the cell is left out at the first step" || bad "guard did not stop: $(cell 'own kernel, 256')"
has "not run at 256: one multiply at 64 already took 0.10 s here, so 256 would take about 6.40 s, 9.60 s with SRS's 1.5x safety margin; SRS keeps each piece of GPU work under half a second" \
    && ok "the reason names both sizes and times, and the time with the 1.5x margin the check uses (fix round 2)" || bad "guard reason: $(grep 'not run at' <<<"$OUT" | head -2)"
[ $RC = 0 ] && ok "exit 0 (a guarded cell is not an error)" || bad "rc=$RC"
# (fix round 2) the case seen on the real card: the plain estimate is under half a second (0.40 s), the check's estimate with the
# 1.5x margin is over it (0.60 s): the reason must say both, so it does not read as a contradiction (4096 is 128 in tiny mode)
run STUB_MS=50 -- --matrix-large 4096
has "not run at 128: one multiply at 64 already took 0.05 s here, so 128 would take about 0.40 s, 0.60 s with SRS's 1.5x safety margin; SRS keeps each piece of GPU work under half a second" \
    && ok "0.40 s plain, 0.60 s with the margin: left out, and the reason shows the time the check used" || bad "margin reason: $(grep 'not run at' <<<"$OUT" | head -2)"
# the in-between size's time is the reference multiply of its prep (gb_ops.ref_secs; made up here as 0.36 s, so the test does not
# depend on whether the back end has ref_secs or on the host's speed): 0.03 s at 64 lets 128 be tried, and 256 would then be
# 2.9 s: the in-between prep ran, the second step stops
run STUB_MS=30 SRS_TEST_GPUCMP_REF_S=0.36 -- --matrix-large 8192
has "not run at 256: one multiply at 128 already took 0.36 s here, so 256 would take about 2.88 s, 4.32 s with SRS's 1.5x safety margin" && ok "the climb ran its in-between step (128) and stopped at the second (256)" \
    || bad "second step: $(grep 'not run at\|256 x 256' <<<"$OUT" | head -3)"
run STUB_MS=2 -- --matrix-large 8192
grep -qE "^FP32 matrix multiply, own kernel, 256 x 256 \(GFLOPS\) +[0-9.]+" <<<"$OUT" && ! has "WRONG" && ok "quick enough: climbed through 128 to 256, every result right" || bad "climb through: $(cell 'own kernel, 256')"

echo "== the memory guards"
run SRS_TEST_GPUCMP_VRAM_MIB=0.5 -- --matrix-large 4096
cell "FP32 matrix multiply, own kernel, 128 x 128" | grep -q "not available" && has "not run at 128: it needs about" && has "of video memory, more than half of the" \
    && ok "video memory: FP32 needs more than half of a made-up 0.5 MiB card" || bad "vram guard: $(grep 'not run at' <<<"$OUT" | head -2)"
grep -qE "^FP16 matrix multiply, vendor library, 128 x 128 \(GFLOPS\) +[0-9.]+" <<<"$OUT" && ok "  ... FP16 (half the bytes) still fits and runs" || bad "FP16 at 0.5 MiB: $(cell 'vendor library, 128')"
run SRS_TEST_GPUCMP_VRAM_MIB=0 -- --matrix-large 8192
has "not run at 256: this card's video memory is not known" && ok "video memory not known: 8192 is not tried" || bad "unknown vram 8192: $(grep 'not run at' <<<"$OUT" | head -2)"
run SRS_TEST_GPUCMP_VRAM_MIB=0 -- --matrix-large 4096
grep -qE "^FP32 matrix multiply, own kernel, 128 x 128 \(GFLOPS\) +[0-9.]+" <<<"$OUT" && ok "  ... 4096 asked for explicitly: tried" || bad "unknown vram 4096: $(cell 'own kernel, 128')"
run SRS_TEST_GPUCMP_HOST_MIB=0.1 -- --matrix-large 4096
has "not run at 128: it needs about" && has "of free system memory and" && ok "free system memory too small: left out" || bad "host guard: $(grep 'not run at' <<<"$OUT" | head -2)"

echo "== auto"
run -- --matrix-large auto
has "Auto chose none: the GPU is not a graphics card of its own" && ! grep -qE "^FP32 matrix multiply, own kernel, 128" <<<"$OUT" && ok "HIP alone cannot say 'a card of its own': none" || bad "auto, no Vulkan: $(grep Sizes <<<"$OUT")"
grep -q "large=auto:0" <<<"$HIST" && ok "history: large=auto:0" || bad "history auto none: $HIST"
run SRS_TEST_GPUCMP_DISCRETE=1 SRS_TEST_GPUCMP_VRAM_MIB=16384 -- --matrix-large auto
has "Auto chose 8192 (16.0 GiB of video memory)" && grep -qE "^FP32 matrix multiply, own kernel, 256 x 256" <<<"$OUT" && ok "16 GiB card of its own: 8192 (tiny: 256)" || bad "auto 16G: $(grep Sizes <<<"$OUT")"
grep -q "large=auto:256" <<<"$HIST" && ok "history: large=auto:256 (what ran)" || bad "history auto: $HIST"
run SRS_TEST_GPUCMP_DISCRETE=1 SRS_TEST_GPUCMP_VRAM_MIB=4096 -- --matrix-large auto
has "Auto chose 4096 (4.0 GiB of video memory)" && ok "4 GiB: 4096" || bad "auto 4G: $(grep Sizes <<<"$OUT")"
run SRS_TEST_GPUCMP_DISCRETE=1 SRS_TEST_GPUCMP_VRAM_MIB=2048 -- --matrix-large auto
has "Auto chose none: 2.0 GiB of video memory is less than 3 GiB" && ok "2 GiB: none" || bad "auto 2G: $(grep Sizes <<<"$OUT")"

echo "== the FP16 library line (made up here; the real one comes from the library's files) replaces the size note"
LN="rocBLAS has no matrix-unit kernels for gfx1201, so the FP16 vendor-library row runs on the vector units only, far below what matrix units can do"
run SRS_TEST_GPUCMP_LIBNOTE="$LN" -- 
tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -qF "FP16 library $LN" && ok "the line is under the ROCm / HIP column" || bad "no FP16 library line: $(grep -i 'library' <<<"$OUT" | head -3)"
! has "Matrix multiply uses 64 x 64 matrices" && ok "  ... and the size note is left out" || bad "size note still shown with the library line"

echo "== pattern B of the shared fill at the large size (SRS_TEST_FILL_B=1): every result still checks out"
run SRS_TEST_FILL_B=1 -- --matrix-large 4096
grep -qE "^FP16 matrix multiply, vendor library, 128 x 128 \(GFLOPS\) +[0-9.]+" <<<"$OUT" && ! has "WRONG" && [ $RC = 0 ] && ok "FP32 and FP16 at 128 with pattern B: right" || bad "pattern B: rc=$RC $(grep -E 'WRONG|128 x 128' <<<"$OUT" | head -3)"

echo "== a bad value is refused before anything starts"
run -- --matrix-large 1234
[ $RC = 2 ] && has "--matrix-large is off, 4096, 8192 or auto" && ok "exit 2 with the valid words" || bad "bad value: rc=$RC $OUT"
OUT=$("$BIN" gpu-compare --help 2>&1)
has "--matrix-large off|4096|8192|auto" && ok "--help names --matrix-large" || bad "help: no --matrix-large"

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
[ $fail = 0 ] && echo "gpucompare-large-test: all passed" || echo "gpucompare-large-test: SOME FAILED"
exit $fail
