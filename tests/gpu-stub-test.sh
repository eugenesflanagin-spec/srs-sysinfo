#!/usr/bin/env bash
# tests/gpu-stub-test.sh - regression test for the HIP, CUDA and OpenCL back ends of GPU Burnin and the GPU Compute
# comparison (gpuburn_rt.c, gpuburn_cl.c) against a FAKE GPU runtime (tests/gpu_stub.c). Needs no GPU, no driver, no
# ROCm / CUDA / OpenCL install. It also checks the CUDA kernels built into SRS as PTX (gpu_kernels_ptx.inc) offline.
#
#   tests/gpu-stub-test.sh SYSREPORT-SEARCH      (make test-bench passes the path)
#
# Why it exists: a kernel launch with a NULL function handle crashes a real driver (SIGSEGV in cuLaunchKernel). It happened when
# the vendor GEMM library (hipBLAS / cuBLAS) was measured while the own kernels had not been built, because the library variant
# checks every result with one of the own kernels. The stub ABORTS with a message on any NULL launch, so the test fails loudly.
#
# SAFETY: nothing here touches a real GPU. The CLI is started with
#   SRS_HIP_LIB / SRS_CUDA_LIB, SRS_HIP_RTC / SRS_CUDA_RTC, SRS_HIP_BLAS / SRS_CUDA_BLAS  = the stub (or a file that does not exist),
#   SRS_OPENCL_LIB / SRS_CLBLAST_LIB = a file that does not exist (or the stub), VK_DRIVER_FILES = a file that does not exist
# (no Vulkan driver at all), so none of the real libcuda (ZLUDA) / libamdhip64 / nvrtc / hiprtc / cublas / hipblas / OpenCL /
# CLBlast is looked up by name. As a second
# line, every run is traced with LD_DEBUG=libs and the test FAILS if any GPU runtime library other than the stub was loaded.
# (SRS_GPU_SOFTWARE_ONLY must be unset here: it makes HIP and CUDA refuse to open, which is the opposite of this test.)
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
BIN=${1:-}
GUIBIN=${2:-$(dirname "${1:-/nonexistent/x}")/srs-gui}   # 4.0: srs-gui, for its ROCm pre-check (skipped when it is not there)
[ -x "$BIN" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

echo "== build the fake GPU runtime"
STUB=$TMP/libgpustub.so
if gcc -O2 -Wall -Wextra -shared -fPIC -fvisibility=hidden -o "$STUB" "$SRC/tests/gpu_stub.c" -lm 2>"$TMP/stub.log" && [ ! -s "$TMP/stub.log" ]; then ok "gpu_stub.c built, no warnings"
else cat "$TMP/stub.log"; bad "gpu_stub.c does not build cleanly"; exit 1; fi
# 4.1: a copy built to stand in for hipBLASLt / cuBLASLt (the matrix-unit row). It writes its counts to its own log, and only when it was
# loaded at all: "never loaded" = no log file, which is what the ROCm-on-RDNA4 question must leave behind until the user chose
LTSTUB=$TMP/libgpustub.so.lt
if gcc -O2 -Wall -Wextra -shared -fPIC -fvisibility=hidden -DSTUB_LT -o "$LTSTUB" "$SRC/tests/gpu_stub.c" -lm 2>"$TMP/ltstub.log" && [ ! -s "$TMP/ltstub.log" ]; then ok "the stand-in matrix-unit library (gpu_stub.c -DSTUB_LT) built"
else cat "$TMP/ltstub.log"; bad "the stand-in matrix-unit library does not build cleanly"; exit 1; fi
if [ "${SRS_GPU_SOFTWARE_ONLY:-}" != "" ]; then echo "  note  SRS_GPU_SOFTWARE_ONLY is set in your environment; it is removed for these runs"; fi

# 4.0 (2026-12-10): HIP devices are told RDNA4 or not from /sys (the stub's HIP device is at PCI ffff:ff:1f.7). Every run gets a
# made-up /sys where that card is RDNA3 (GC 11), so the HIP tests below are not held back; the RDNA4 tests pass the GC 12 tree.
mksys() {   # mksys DIR GC_MAJOR   (4.1: also a KFD topology node for the card, so the library file scan can name it: gfx1100 / gfx1200)
    local d="$1/sys/bus/pci/devices/ffff:ff:1f.7" k="$1/sys/class/kfd/kfd/topology/nodes/1"
    mkdir -p "$d/ip_discovery/die/0/GC/0"; echo 0x1002 >"$d/vendor"; echo 0x030000 >"$d/class"; echo "$2" >"$d/ip_discovery/die/0/GC/0/major"
    mkdir -p "$k"; printf 'location_id %d\ndomain %d\ngfx_target_version %d0000\n' $(( (0xff << 8) | (0x1f << 3) | 7 )) 0xffff "$2" >"$k/properties"
}
mksys "$TMP/sys-rdna3" 11; mksys "$TMP/sys-rdna4" 12
# (fix round 3, F-1) the tested card (the stub's, ffff:ff:1f.7) is RDNA3, and an RDNA4 card sits beside it at 0000:03:00.0
mksys "$TMP/sys-mixed" 11
mkdir -p "$TMP/sys-mixed/sys/bus/pci/devices/0000:03:00.0/ip_discovery/die/0/GC/0"; echo 0x1002 >"$TMP/sys-mixed/sys/bus/pci/devices/0000:03:00.0/vendor"
echo 0x030000 >"$TMP/sys-mixed/sys/bus/pci/devices/0000:03:00.0/class"; echo 12 >"$TMP/sys-mixed/sys/bus/pci/devices/0000:03:00.0/ip_discovery/die/0/GC/0/major"
# run_cli ENV... -- ARGS...   sets OUT (stdout+stderr), RC, LOG (launch counts), and checks which GPU libraries were loaded
n=0
run_cli() {
    local extra=()
    while [ "$1" != -- ]; do extra+=("$1"); shift; done
    shift
    n=$((n + 1))
    rm -f "$TMP/ld.$n".* "$TMP/stub.log.$n" "$TMP/zstub.log.$n" "$TMP/ltstub.log.$n"
    OUT=$(env -u SRS_GPU_SOFTWARE_ONLY -u SRS_TEST_FILL_B -u ROCBLAS_TENSILE_LIBPATH \
        SRS_CUDA_LIB="$STUB" SRS_CUDA_RTC="$STUB" SRS_CUDA_BLAS="$STUB" SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" \
        SRS_HIP_BLASLT="$LTSTUB" SRS_CUDA_BLASLT="$LTSTUB" STUB_LT_LOG="$TMP/ltstub.log.$n" \
        SRS_OPENCL_LIB=/nonexistent/libOpenCL.so SRS_CLBLAST_LIB=/nonexistent/libclblast.so VK_DRIVER_FILES=/nonexistent VK_ICD_FILENAMES=/nonexistent VK_LOADER_DRIVERS_DISABLE='*' \
        DISABLE_MANGOHUD=1 STUB_LOG="$TMP/stub.log.$n" STUB_ZLUDA_LOG="$TMP/zstub.log.$n" LD_DEBUG=libs LD_DEBUG_OUTPUT="$TMP/ld.$n" SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna3" "${extra[@]}" \
        timeout 300 nice -n 15 "$BIN" "$@" 2>&1)
    RC=$?
    LOG=$(cat "$TMP/stub.log.$n" 2>/dev/null)
    ZLOG=$(cat "$TMP/zstub.log.$n" 2>/dev/null)   # (fix round 3, F-3) the ZLUDA-built stub's own counts
    LTLOG=$(cat "$TMP/ltstub.log.$n" 2>/dev/null)   # 4.1: the stand-in hipBLASLt / cuBLASLt's counts ("" = it was never loaded)
    LTLOADED=$(cat "$TMP/ld.$n".* 2>/dev/null | grep "calling init" | grep -c "$LTSTUB")
    local other
    other=$(cat "$TMP/ld.$n".* 2>/dev/null | grep "calling init" | grep -iE 'libcuda|libnvidia|libamdhip|libhsa|librocm|librocblas|libhiprtc|libnvrtc|libcublas|libhipblas|libOpenCL|libclblast|libRusticl|libpocl|zluda' | grep -v "$STUB")
    if [ -n "$other" ]; then bad "a real GPU runtime library was loaded: $other"; fi
}
count() { sed -n "s/^launch $1 //p;s/^$1 //p" <<<"$LOG" | head -1; }
zcount() { local v; v=$(sed -n "s/^launch $1 //p;s/^$1 //p" <<<"$ZLOG" | head -1); echo "${v:-0}"; }   # the ZLUDA stub's count (0 when it never wrote: not even loaded)
ltcount() { local v; v=$(sed -n "s/^$1 //p" <<<"$LTLOG" | head -1); echo "${v:-0}"; }   # 4.1: the stand-in matrix-unit library's count (0 = never loaded)
no_abort() { ! grep -q "NULL FUNCTION HANDLE\|core dumped\|Segmentation" <<<"$OUT" && [ "$RC" != 134 ] && [ "$RC" != 139 ]; }

echo "== the Vulkan loader skips NVIDIA's Vulkan driver without an NVIDIA card (3.0 RTM final fixes F1; a stand-in libvulkan that only records)"
# the stand-in's constructor writes what the loader would read (it has no vk* function, so SRS then says the loader is too
# old): nothing real is loaded, no Vulkan driver at all
printf '#include <stdio.h>\n#include <stdlib.h>\n__attribute__((constructor)) static void rec(void) { FILE *f = fopen(getenv("VKREC_OUT"), "w"); const char *v = getenv("VK_LOADER_DRIVERS_DISABLE"); if (f) { fprintf(f, "%%s\\n", v ? v : "(unset)"); fclose(f); } }\n' >"$TMP/vkrec.c"
if gcc -O1 -shared -fPIC -o "$TMP/vkrec.so" "$TMP/vkrec.c" 2>"$TMP/vkrec.log"; then
    mkdir -p "$TMP/vk-nv/0000:01:00.0" "$TMP/vk-none"; echo 0x10de >"$TMP/vk-nv/0000:01:00.0/vendor"; echo 0x030000 >"$TMP/vk-nv/0000:01:00.0/class"
    ln -sfn ../../../bus/pci/drivers/nvidia "$TMP/vk-nv/0000:01:00.0/driver"
    vkrec() { rm -f "$TMP/vkrec.out"; env -u VK_LOADER_DRIVERS_DISABLE -u VK_LOADER_DRIVERS_SELECT -u VK_DRIVER_FILES -u VK_ICD_FILENAMES SRS_TESTING=1 SRS_VULKAN_LIB="$TMP/vkrec.so" VKREC_OUT="$TMP/vkrec.out" \
                    SRS_CUDA_LIB=/nonexistent SRS_HIP_LIB=/nonexistent SRS_OPENCL_LIB=/nonexistent "$@" timeout 30 "$BIN" gpu-burn --backend vulkan --list >/dev/null 2>&1; cat "$TMP/vkrec.out" 2>/dev/null; }
    [ "$(vkrec SRS_PCI_SYSFS="$TMP/vk-none")" = "*nvidia*" ] && ok "no NVIDIA card: VK_LOADER_DRIVERS_DISABLE=*nvidia* before the loader is opened" || bad "no NVIDIA card: [$(vkrec SRS_PCI_SYSFS="$TMP/vk-none")]"
    [ "$(vkrec SRS_PCI_SYSFS="$TMP/vk-nv")" = "(unset)" ] && ok "  ... an NVIDIA card on NVIDIA's driver: left alone" || bad "  ... NVIDIA card: [$(vkrec SRS_PCI_SYSFS="$TMP/vk-nv")]"
    [ "$(vkrec SRS_PCI_SYSFS="$TMP/vk-none" VK_LOADER_DRIVERS_DISABLE='*radeon*')" = "*radeon*" ] && [ "$(vkrec SRS_PCI_SYSFS="$TMP/vk-none" VK_DRIVER_FILES=/nonexistent)" = "(unset)" ] \
        && ok "  ... the user's own driver choice (VK_LOADER_DRIVERS_DISABLE, VK_DRIVER_FILES) is kept" || bad "  ... user's choice overridden"
else bad "the stand-in libvulkan does not build: $(head -3 "$TMP/vkrec.log")"; fi

echo "== the CUDA kernels built into SRS as PTX (gpu_kernels_ptx.inc), checked offline: no GPU, no ptxas needed"
INC=$SRC/gpu_kernels_ptx.inc
cat > "$TMP/ptxdump.c" <<'C'
#include <stdio.h>
#include <string.h>
#include "gpu_kernels_ptx.inc"
int main(int c, char **v) { (void)c; fputs(!strcmp(v[1], "16") ? gk_ptx_fp16 : strcmp(v[1], "64") ? gk_ptx_fp32 : gk_ptx_fp64, stdout); return 0; }
C
if gcc -Wall -Wextra -I"$SRC" -o "$TMP/ptxdump" "$TMP/ptxdump.c" 2>"$TMP/pd.log" && [ ! -s "$TMP/pd.log" ]; then
    # what the NVRTC source declares: kernel names in order and their parameter count
    # (4.1: fma_h2, the FP16 chain, is a module of its own: checked below)
    want=$(grep -oE 'KERNEL (FAST_ATTR )?void [a-z0-9_]*\([^)]*\)' "$SRC/gpu_kernels.h" | sed -E 's/KERNEL (FAST_ATTR )?void ([a-z0-9_]*)\((.*)\)/\2 \3/' | awk '{n=split(substr($0, index($0," ")+1), a, ","); print $1, n}' | grep -v '^fma_h2 ')
    for pr in 32 64; do
        "$TMP/ptxdump" $pr > "$TMP/k$pr.ptx"
        real=$([ $pr = 64 ] && echo f64 || echo f32)
        grep -q "SRS own kernels, FP$pr" "$TMP/k$pr.ptx" || bad "PTX FP$pr: header comment missing"
        { sed -n 1,12p "$TMP/k$pr.ptx" | grep -qx '.version 6.0' && sed -n 1,12p "$TMP/k$pr.ptx" | grep -qx '.target sm_50' && grep -qx '.address_size 64' "$TMP/k$pr.ptx"; } \
            && ok "PTX FP$pr: .version 6.0, .target sm_50, .address_size 64" || bad "PTX FP$pr header: $(sed -n 1,12p "$TMP/k$pr.ptx" | grep '^\.')"
        # name + number of parameters of every .entry, in order
        have=$(awk '/^\.visible \.entry /{n=$3; sub(/\(.*/, "", n); c=0; inp=1; next} inp && /\.param /{c++} inp && /^\)/{print n, c; inp=0}' "$TMP/k$pr.ptx")
        [ "$have" = "$want" ] && ok "PTX FP$pr: the six entries match the NVRTC source (names, order, parameter counts)" || bad "PTX FP$pr entries: have [$have] want [$want]"
        types=$(awk '/^\.visible \.entry /{n=$3; sub(/\(.*/, "", n); inp=1; next} inp && /\.param /{printf "%s:%s ", n, $2} inp && /^\)/{inp=0}' "$TMP/k$pr.ptx")
        expect="gemm_r:.u64 gemm_r:.u64 gemm_r:.u64 gemm_r:.u32 fma_r:.u64 fma_r:.$real fma_r:.$real fma_r:.$real fma_r:.$real fma_r:.u32 fma_r:.u32 fma_r:.u32 copy_u4:.u64 copy_u4:.u64 copy_u4:.u32 cmp_u32:.u64 cmp_u32:.u64 cmp_u32:.u64 cmp_u32:.u32 tick:.u64 gemm_b:.u64 gemm_b:.u64 gemm_b:.u64 gemm_b:.u32 "
        [ "$types" = "$expect" ] && ok "PTX FP$pr: parameter types match (pointers .u64, REAL .$real, int / unsigned .u32)" || bad "PTX FP$pr types: $types"
        grep -qE '^\s*(call|\.extern|\.func)' "$TMP/k$pr.ptx" && bad "PTX FP$pr calls an outside function (unresolvable without libdevice)" || ok "PTX FP$pr: self-contained (no call / .extern / .func)"
        [ "$(grep -c '^{' "$TMP/k$pr.ptx")" = 6 ] && [ "$(grep -c '^}' "$TMP/k$pr.ptx")" = 6 ] && [ "$(grep -c 'ret;' "$TMP/k$pr.ptx")" -ge 6 ] && ok "PTX FP$pr: six bodies, each ends in ret" || bad "PTX FP$pr: body structure"
        [ $pr = 32 ] && { grep -q '\.f64' "$TMP/k$pr.ptx" && bad "PTX FP32 uses FP64 instructions" || ok "PTX FP32: no FP64 instruction"; }
        [ $pr = 64 ] && { grep -q 'fma\.rn\.f64' "$TMP/k$pr.ptx" && ok "PTX FP64: uses fma.rn.f64" || bad "PTX FP64: no fma.rn.f64"; }
    done
    grep -q 'ld\.global\.v4' "$TMP/k32.ptx" && ok "PTX: copy_u4 moves 16 bytes per load (v4)" || bad "PTX: copy_u4 not vectorised"
    # 4.1: the FP16 multiply-add chain's own module (sm_53: FP16 arithmetic)
    "$TMP/ptxdump" 16 > "$TMP/k16.ptx"
    { grep -q "SRS own kernels, FP16 multiply-add chain (packed pairs)" "$TMP/k16.ptx" && sed -n 1,12p "$TMP/k16.ptx" | grep -qx '.version 6.0' && sed -n 1,12p "$TMP/k16.ptx" | grep -qx '.target sm_53' && grep -qx '.address_size 64' "$TMP/k16.ptx"; } \
        && ok "PTX FP16: .version 6.0, .target sm_53, .address_size 64" || bad "PTX FP16 header: $(sed -n 1,12p "$TMP/k16.ptx" | grep '^\.')"
    have=$(awk '/^\.visible \.entry /{n=$3; sub(/\(.*/, "", n); c=0; inp=1; next} inp && /\.param /{c++} inp && /^\)/{print n, c; inp=0}' "$TMP/k16.ptx")
    [ "$have" = "fma_h2 8" ] && ok "PTX FP16: one entry, fma_h2 with 8 parameters (as the NVRTC source declares it)" || bad "PTX FP16 entries: [$have]"
    types=$(awk '/^\.visible \.entry /{n=$3; sub(/\(.*/, "", n); inp=1; next} inp && /\.param /{printf "%s:%s ", n, $2} inp && /^\)/{inp=0}' "$TMP/k16.ptx")
    [ "$types" = "fma_h2:.u64 fma_h2:.f32 fma_h2:.f32 fma_h2:.f32 fma_h2:.f32 fma_h2:.u32 fma_h2:.u32 fma_h2:.u32 " ] && ok "PTX FP16: parameters as fma_r's FP32 ones (pointer, four float, three u32): the FP32 launch" || bad "PTX FP16 types: $types"
    grep -qE '^\s*(call|\.extern|\.func)' "$TMP/k16.ptx" && bad "PTX FP16 calls an outside function" || ok "PTX FP16: self-contained"
    grep -q 'fma\.rn\.f16x2' "$TMP/k16.ptx" && ! grep -qE '^\s*fma\.rn\.f16\s' "$TMP/k16.ptx" && ok "PTX FP16: packed fma.rn.f16x2, no one-value fma.rn.f16" || bad "PTX FP16: not packed"
    # the binary carries the same text
    grep -aqF "$(sed -n '/\.entry fma_r(/,/^)/p' "$TMP/k64.ptx" | head -3 | tr -d '\n')" <(tr -d '\n' < "$BIN") && ok "the program file carries the built-in PTX" || bad "the built-in PTX is not in $BIN"
else cat "$TMP/pd.log"; bad "gpu_kernels_ptx.inc does not compile cleanly"; fi
if command -v clang >/dev/null && clang -print-targets 2>/dev/null | grep -q nvptx64; then
    "$SRC/tools/gen-cuda-ptx.sh" --check >"$TMP/gen.log" 2>&1; grc=$?
    case $grc in
    0) ok "gpu_kernels_ptx.inc is what clang makes of gpu_kernels.h now (tools/gen-cuda-ptx.sh --check)" ;;
    1) bad "$(cat "$TMP/gen.log")" ;;
    *) echo "  skip  $(tail -1 "$TMP/gen.log")" ;;
    esac
else echo "  skip  no clang with the NVPTX target: the .inc was not recompiled for comparison"; fi

for be in cuda hip; do
    case $be in cuda) LIBN=libnvrtc; BLASN=cuBLAS; U=CUDA ;; hip) LIBN=libhiprtc; BLASN=hipBLAS; U=HIP ;; esac
    echo "== $be, gpu-compare: stub runtime with compiler and GEMM library"
    run_cli X=1 -- gpu-compare --backends $be --seconds 0.1 --yes
    if [ $RC = 0 ] && no_abort; then ok "$be compare: exit 0, no NULL launch"; else bad "$be compare: rc=$RC $(tail -3 <<<"$OUT")"; fi
    [ "$(count gemm_r)" -gt 0 ] && [ "$(count cmp_u32)" -gt 0 ] && [ "$(count blas)" -gt 0 ] && ok "$be compare: own GEMM, library GEMM and the error check all ran" || bad "$be compare: launch counts: $LOG"
    grep -q "vendor library (GFLOPS) *[0-9]" <<<"$OUT" && ! grep -q "WRONG RESULT\|failed" <<<"$OUT" && ok "$be compare: every library row has a speed, none failed or wrong" || bad "$be compare rows: $(grep -E 'library|WRONG|failed' <<<"$OUT" | head -4)"

    if [ $be = cuda ]; then
        [ "$(count ptxload)" -gt 0 ] && [ "$(count rtccompile)" = 0 ] && ok "cuda compare: the built-in PTX was loaded, NVRTC not used" || bad "cuda compare: PTX/NVRTC counts: $LOG"
        echo "== cuda, gpu-compare: NO runtime compiler (libnvrtc), as with ZLUDA: every row must still run"
        run_cli SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort; then ok "cuda compare, no NVRTC: exit 0, no NULL launch"; else bad "cuda compare, no NVRTC: rc=$RC $(tail -3 <<<"$OUT")"; fi
        for k in gemm_r fma_r copy_u4 cmp_u32 tick blas ptxload; do [ "$(count $k)" -gt 0 ] || bad "cuda compare, no NVRTC: $k never ran: $LOG"; done
        [ "$(count rtccompile)" = 0 ] && ok "cuda compare, no NVRTC: own kernels (all five) and cuBLAS rows ran from the built-in PTX" || bad "rtc used: $LOG"
        # (4.1: the two new FP16 rows run here too - the chain from the built-in sm_53 PTX, the matrix units through the stand-in cuBLASLt)
        [ "$(grep 'not available' <<<"$OUT" | grep -vc 'FP16 matrix multiply, own kernel')" = 0 ] && grep -q "not available *FP16 matrix multiply, own kernel: FP16 is measured through the GEMM library only" <<<"$OUT" \
            && ok "cuda compare, no NVRTC: only the FP16 own-kernel row (never offered) is not available" || bad "cuda compare, no NVRTC rows: $(grep -E 'not available|failed' <<<"$OUT" | head -5)"
        grep -q "own kernels built in (PTX), no NVRTC" <<<"$OUT" && ok "cuda compare, no NVRTC: the software line says the kernels are built in" || bad "software line: $(grep software <<<"$OUT")"
        ! grep -q "WRONG\|failed" <<<"$OUT" && ok "cuda compare, no NVRTC: nothing wrong or failed" || bad "$(grep -E 'WRONG|failed' <<<"$OUT" | head -3)"

        echo "== cuda, gpu-compare: the driver refuses the built-in PTX, NVRTC present -> the same kernels are compiled instead"
        run_cli STUB_PTX_FAIL=1 -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort && [ "$(count rtccompile)" -gt 0 ] && [ "$(count ptxload)" = 0 ] && [ "$(count blas)" -gt 0 ] && ! grep -q "failed" <<<"$OUT"; then ok "cuda compare, PTX refused: NVRTC fallback ran every row"
        else bad "cuda compare, PTX refused: rc=$RC $LOG $(grep -E 'failed|not available' <<<"$OUT" | head -3)"; fi

        echo "== cuda, gpu-compare: the driver refuses the built-in PTX and there is no NVRTC (a made-up PCI tree: with / without an NVIDIA card)"
        mkdir -p "$TMP/pci-nv/0000:01:00.0" "$TMP/pci-none"; echo 0x10de >"$TMP/pci-nv/0000:01:00.0/vendor"; echo 0x030000 >"$TMP/pci-nv/0000:01:00.0/class"
        ln -sfn ../../../bus/pci/drivers/nvidia "$TMP/pci-nv/0000:01:00.0/driver"
        run_cli SRS_TESTING=1 SRS_PCI_SYSFS="$TMP/pci-nv" STUB_PTX_FAIL=1 SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "the CUDA driver refused the built-in kernels (stub error (error 218)) and libnvrtc is not installed: see Options > NVIDIA CUDA toolkit" <<<"$OUT" && [ "$(count blas)" = 0 ]
        then ok "cuda compare, PTX refused + no NVRTC, an NVIDIA card: not available with both reasons and the toolkit named, library not run unchecked"; else bad "cuda compare, PTX refused + no NVRTC (NVIDIA card): rc=$RC $(grep -E 'not available|failed' <<<"$OUT" | head -3)"; fi
        run_cli SRS_TESTING=1 SRS_PCI_SYSFS="$TMP/pci-none" STUB_PTX_FAIL=1 SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "the CUDA driver refused the built-in kernels (stub error (error 218)): update the driver (NVIDIA's compiler is used only with an NVIDIA card)" <<<"$OUT" \
            && ! grep -q "NVIDIA CUDA toolkit" <<<"$OUT" && [ "$(count blas)" = 0 ]
        then ok "  ... no NVIDIA card (RTM final fixes F3 M7): says to update the driver, never sends you to the toolkit (not offered there)"; else bad "  ... no NVIDIA card: rc=$RC $(grep -E 'toolkit' <<<"$OUT" | head -3)"; fi
        cp "$STUB" "$TMP/stubz.so"; printf 'ZLUDA_marker\0' >>"$TMP/stubz.so"   # (ZLUDA's marker inside; no "zluda" in the path)
        run_cli SRS_TESTING=1 SRS_PCI_SYSFS="$TMP/pci-none" SRS_CUDA_LIB="$TMP/stubz.so" STUB_PTX_FAIL=1 SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-compare --backends cuda --seconds 0.1 --yes
        grep -q "refused the built-in kernels (stub error (error 218)): update ZLUDA (NVIDIA's compiler is used only with an NVIDIA card)" <<<"$OUT" && ! grep -q "NVIDIA CUDA toolkit" <<<"$OUT" \
            && ok "  ... ZLUDA without an NVIDIA card: says to update ZLUDA" || bad "  ... ZLUDA: rc=$RC $(grep -E 'refused|toolkit' <<<"$OUT" | head -3)"
        echo "== cuda: an event that cannot be made when the run opens (RTM final fixes p2-F23): the context is not leaked"
        run_cli STUB_EVENT_FAIL_AFTER=1 -- gpu-burn --backend cuda --seconds 1 --yes
        if no_abort && [ "$(count ctxcreate)" -ge 1 ] && [ "$(count ctxcreate)" = "$(count ctxdestroy)" ] && [ "$(count evcreate)" = "$(count evdestroy)" ]
        then ok "cuda burn, the second event refused: every context made ($(count ctxcreate)) and every event made ($(count evcreate)) is destroyed again"; else bad "event fail: rc=$RC ctx $(count ctxcreate)/$(count ctxdestroy) ev $(count evcreate)/$(count evdestroy) $(tail -2 <<<"$OUT")"; fi

        echo "== cuda, gpu-compare: PTX refused and NVRTC rejects the kernels"
        run_cli STUB_PTX_FAIL=1 STUB_RTC_FAIL=1 -- gpu-compare --backends cuda --seconds 0.1 --yes
        if no_abort && [ $RC = 0 ] && grep -q "vendor library: the kernel did not compile: stub: the test compiler said no (after the built-in kernels were refused" <<<"$OUT" && [ "$(count cmp_u32)" = 0 ]
        then ok "cuda compare, both fail: the row says both reasons, nothing launched"; else bad "cuda compare, both fail: rc=$RC $(grep -E 'library|compile' <<<"$OUT" | head -3) $LOG"; fi

        echo "== cuda, gpu-compare: the GEMM library has no FP64 (ZLUDA's cuBLAS answers NOT_SUPPORTED)"
        run_cli STUB_DGEMM_UNSUP=1 -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "not available *FP64 matrix multiply, vendor library: cuBLAS on this driver does not support FP64 matrix multiply" <<<"$OUT" && ! grep -q "failed" <<<"$OUT"
        then ok "cuda compare, cuBLAS without FP64: not available (not failed)"; else bad "cuda compare, cuBLAS without FP64: rc=$RC $(grep -E 'FP64 matrix multiply, vendor|failed' <<<"$OUT" | head -3)"; fi

        echo "== cuda, gpu-compare: the GEMM library takes the size in prep, then says NOT_SUPPORTED during the run"
        run_cli STUB_DGEMM_UNSUP_AFTER=1 -- gpu-compare --backends cuda --seconds 0.1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "not available *FP64 matrix multiply, vendor library: cuBLAS on this driver does not support FP64 matrix multiply" <<<"$OUT" \
            && ! grep -qiE "failed|not run|did not run|skipped" <<<"$OUT"
        then ok "cuda compare, NOT_SUPPORTED during the run: that one cell is not available, the column goes on"
        else bad "cuda compare, NOT_SUPPORTED during the run: rc=$RC $(grep -iE 'FP64 matrix multiply, vendor|failed|not run|skipped' <<<"$OUT" | head -4)"; fi

        echo "== cuda, gpu-compare: a kernel the module should hold comes back NULL"
        run_cli STUB_NO_FN=cmp_u32 -- gpu-compare --backends cuda --seconds 0.1 --yes
        if no_abort && [ $RC = 0 ] && grep -q "returned no kernel" <<<"$OUT"; then ok "cuda compare, NULL kernel handle: refused with a message"; else bad "cuda compare, NULL kernel: rc=$RC $(tail -3 <<<"$OUT")"; fi

        echo "== cuda, gpu-burn"
        run_cli X=1 -- gpu-burn --backend cuda --seconds 1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count cmp_u32)" -gt 0 ]; then ok "cuda burn FP32: PASS, exit 0"; else bad "cuda burn: rc=$RC $(tail -4 <<<"$OUT")"; fi
        run_cli X=1 -- gpu-burn --backend cuda --fp64 --seconds 1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT"; then ok "cuda burn FP64: PASS, exit 0"; else bad "cuda burn FP64: rc=$RC $(tail -4 <<<"$OUT")"; fi
        run_cli SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-burn --backend cuda --seconds 1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count ptxload)" -gt 0 ]; then ok "cuda burn, no NVRTC: PASS from the built-in PTX"; else bad "cuda burn, no NVRTC: rc=$RC $(tail -4 <<<"$OUT")"; fi
        [ "$(count gemm_b)" -gt 0 ] && [ "$(count gemm_r)" = 0 ] && grep -q "register-blocked" <<<"$OUT" && ok "cuda burn, no NVRTC: the built-in PTX's register-blocked gemm_b ran (results checked in full)" || bad "cuda burn kernel: gemm_b=$(count gemm_b) gemm_r=$(count gemm_r)"
        run_cli SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-burn --backend cuda --fp64 --seconds 1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT"; then ok "cuda burn FP64, no NVRTC: PASS"; else bad "cuda burn FP64, no NVRTC: rc=$RC $(tail -4 <<<"$OUT")"; fi
        run_cli STUB_PTX_FAIL=1 SRS_CUDA_RTC=/nonexistent/libnvrtc.so -- gpu-burn --backend cuda --seconds 1 --yes
        if no_abort && [ $RC = 1 ] && grep -q "refused the built-in kernels" <<<"$OUT"; then ok "cuda burn, PTX refused + no NVRTC: ended with a clear message, no crash"; else bad "cuda burn, PTX refused + no NVRTC: rc=$RC $(tail -4 <<<"$OUT")"; fi
        continue
    fi

    echo "== $be, gpu-compare: the runtime compiler rejects the kernels (own kernels cannot be built; the library rows must not crash)"
    run_cli STUB_RTC_FAIL=1 -- gpu-compare --backends $be --seconds 0.1 --yes
    if no_abort && [ $RC = 0 ]; then ok "$be compare, compiler fails: exit 0, no NULL launch"; else bad "$be compare, compiler fails: rc=$RC $(tail -3 <<<"$OUT")"; fi
    grep -q "vendor library: the kernel did not compile" <<<"$OUT" && ok "$be compare, compiler fails: the library row says why" || bad "$be compare, compiler fails: no reason on the library row"
    [ "$(count cmp_u32)" = 0 ] && ok "$be compare, compiler fails: nothing was launched" || bad "launches after a failed compile: $LOG"

    echo "== $be, gpu-compare: a kernel the module should hold comes back NULL"
    run_cli STUB_NO_FN=cmp_u32 -- gpu-compare --backends $be --seconds 0.1 --yes
    if no_abort && [ $RC = 0 ] && grep -q "returned no kernel" <<<"$OUT"; then ok "$be compare, NULL kernel handle: refused with a message"; else bad "$be compare, NULL kernel: rc=$RC $(tail -3 <<<"$OUT")"; fi

    echo "== $be, gpu-compare: no runtime compiler installed"
    run_cli SRS_${U}_RTC=/nonexistent/$LIBN.so -- gpu-compare --backends $be --seconds 0.1 --yes
    if no_abort && [ $RC = 0 ]; then ok "$be compare, no compiler: exit 0, no NULL launch"; else bad "$be compare, no compiler: rc=$RC $(tail -3 <<<"$OUT")"; fi
    grep -q "$BLASN needs the runtime compiler ($LIBN) for the error check" <<<"$OUT" && ok "$be compare, no compiler: library row says it needs the compiler for the error check" || bad "$be compare, no compiler message: $(grep -i 'vendor\|compiler' <<<"$OUT" | head -3)"
    [ "$(count blas)" = 0 ] && ok "$be compare, no compiler: the library was not run unchecked" || bad "library ran without the error check: $LOG"

    echo "== $be, gpu-burn"
    run_cli X=1 -- gpu-burn --backend $be --seconds 1 --yes
    if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count cmp_u32)" -gt 0 ]; then ok "$be burn FP32: PASS, exit 0"; else bad "$be burn: rc=$RC $(tail -4 <<<"$OUT")"; fi
    # which matrix multiply GPU Burnin used: the register-blocked gemm_b (emulated thread by thread in the stub; CUDA: checked above)
    if [ $be = hip ]; then
        [ "$(count gemm_b)" -gt 0 ] && [ "$(count gemm_r)" = 0 ] && grep -q "register-blocked" <<<"$OUT" && ok "hip burn FP32: register-blocked gemm_b ran (results checked), gemm_r not used" || bad "hip burn FP32 kernel: gemm_b=$(count gemm_b) gemm_r=$(count gemm_r) $(grep -i kernel <<<"$OUT")"
    fi
    run_cli X=1 -- gpu-burn --backend $be --fp64 --seconds 1 --yes
    if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT"; then ok "$be burn FP64: PASS, exit 0"; else bad "$be burn FP64: rc=$RC $(tail -4 <<<"$OUT")"; fi
    if [ $be = hip ]; then
        [ "$(count gemm_b)" -gt 0 ] && ok "hip burn FP64: gemm_b ran" || bad "hip burn FP64: gemm_b=$(count gemm_b)"
        run_cli STUB_NO_FN=gemm_b -- gpu-burn --backend hip --seconds 1 --yes
        if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_r)" -gt 0 ] && [ "$(count gemm_b)" = 0 ]; then ok "hip burn, gemm_b missing: fell back to gemm_r, PASS, no NULL launch"; else bad "hip burn gemm_b missing: rc=$RC gemm_r=$(count gemm_r) $(tail -3 <<<"$OUT")"; fi
        run_cli SRS_GPUBURN_SIMPLE=1 -- gpu-burn --backend hip --seconds 1 --yes
        if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_b)" = 0 ] && [ "$(count gemm_r)" -gt 0 ]; then ok "hip burn, SRS_GPUBURN_SIMPLE=1: the old gemm_r kernel"; else bad "hip SIMPLE: rc=$RC gemm_b=$(count gemm_b)"; fi
        run_cli X=1 -- gpu-compare --backends hip --seconds 0.1 --yes
        [ "$(count gemm_b)" = 0 ] && ok "hip compare: still gemm_r only (comparison unchanged)" || bad "hip compare used gemm_b: $LOG"
    fi
    run_cli SRS_${U}_RTC=/nonexistent/$LIBN.so -- gpu-burn --backend $be --seconds 1 --yes
    if no_abort && [ $RC = 1 ] && grep -q "needs the runtime compiler ($LIBN) for the error check" <<<"$OUT"; then ok "$be burn, no compiler: ended with a clear message, no crash"; else bad "$be burn, no compiler: rc=$RC $(tail -4 <<<"$OUT")"; fi
    run_cli STUB_RTC_FAIL=1 -- gpu-burn --backend $be --seconds 1 --yes
    if no_abort && [ $RC = 1 ] && grep -q "did not compile" <<<"$OUT"; then ok "$be burn, compiler fails: ended with a clear message, no crash"; else bad "$be burn, compiler fails: rc=$RC $(tail -4 <<<"$OUT")"; fi
done

echo "== opencl: a device WITHOUT FP64 (Rusticl often): FP64 rows are 'not available' with the reason, never built"
CLENV=(SRS_OPENCL_LIB="$STUB" SRS_CLBLAST_LIB="$STUB" SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_HIP_LIB=/nonexistent/libamdhip64.so)
run_cli "${CLENV[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort; then ok "opencl compare, no FP64: exit 0"; else bad "opencl compare, no FP64: rc=$RC $(tail -3 <<<"$OUT")"; fi
for r in "FP64 matrix multiply, own kernel" "FP64 matrix multiply, vendor library" "FP64 multiply-add chain"; do
    grep -q "^$r.* not available" <<<"$OUT" || bad "opencl, no FP64: '$r' is not 'not available': $(grep "^$r" <<<"$OUT")"
done
grep -q "this OpenCL driver has no FP64 (double precision)" <<<"$OUT" && ok "opencl, no FP64: own, CLBlast and multiply-add FP64 rows say why" || bad "opencl, no FP64: reason missing"
[ "$(count clbuild64)" = 0 ] && [ "$(count clbuild32)" -gt 0 ] && ok "opencl, no FP64: the FP64 program was never built" || bad "opencl FP64 program built: $LOG"
! grep -q "failed\|WRONG" <<<"$OUT" && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT" && ok "opencl, no FP64: FP32 rows ran, nothing failed" || bad "opencl rows: $(grep -E 'failed|WRONG|FP32' <<<"$OUT" | head -4)"

echo "== opencl: a device WITH FP64: the FP64 rows run"
run_cli "${CLENV[@]}" STUB_CL_FP64=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clbuild64)" -gt 0 ] && grep -q "^FP64 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^FP64 matrix multiply, vendor library (GFLOPS) *[0-9]" <<<"$OUT"
then ok "opencl, FP64: own and CLBlast FP64 rows have a speed"; else bad "opencl FP64: rc=$RC $(grep FP64 <<<"$OUT")"; fi

echo "== opencl, gpu-burn: the register-blocked gemm_b (emulated thread by thread, launch shape checked)"
run_cli "${CLENV[@]}" -- gpu-burn --backend opencl --seconds 1 --yes
if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_b)" -gt 0 ] && [ "$(count gemm_r)" = 0 ] && grep -q "register-blocked" <<<"$OUT"; then ok "opencl burn FP32: gemm_b ran, results checked in full, PASS"; else bad "opencl burn FP32: rc=$RC gemm_b=$(count gemm_b) gemm_r=$(count gemm_r) $(tail -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" STUB_CL_FP64=1 -- gpu-burn --backend opencl --fp64 --seconds 1 --yes
if [ $RC = 0 ] && no_abort && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_b)" -gt 0 ]; then ok "opencl burn FP64: gemm_b ran, PASS"; else bad "opencl burn FP64: rc=$RC gemm_b=$(count gemm_b) $(tail -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" SRS_GPUBURN_SIMPLE=1 -- gpu-burn --backend opencl --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_b)" = 0 ] && [ "$(count gemm_r)" -gt 0 ]; then ok "opencl burn, SRS_GPUBURN_SIMPLE=1: the old gemm_r kernel"; else bad "opencl SIMPLE: rc=$RC gemm_b=$(count gemm_b)"; fi
run_cli "${CLENV[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes
[ "$(count gemm_b)" = 0 ] && ok "opencl compare: still gemm_r only (comparison unchanged)" || bad "opencl compare used gemm_b: $LOG"

echo "== opencl: the kernel build fails with an EMPTY build log: the reason is never empty"
run_cli "${CLENV[@]}" STUB_CL_BUILD_FAIL=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if no_abort && [ $RC = 0 ] && grep -q "the OpenCL kernel did not build (OpenCL error -11; the driver gave no build log)" <<<"$OUT" && ! grep -q "did not build: *$" <<<"$OUT"
then ok "opencl, build fails silently: the error code is shown"; else bad "opencl build fail: rc=$RC $(grep -i 'build' <<<"$OUT" | head -3)"; fi

# ---- 2.6: the comparison's compiler hints (64-wide waves on AMD's compiler), the launch round trip's wait, Rusticl transfers
HIPENV=(SRS_CUDA_LIB=/nonexistent/libcuda.so)
echo "== hip, gpu-compare: FP32 own kernels are built for 64-wide waves (the option), FP64 is not"
run_cli "${HIPENV[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count rtccompile)" = 2 ] && [ "$(count rtcwave64)" = 1 ] && [ "$(count rtcplain)" = 0 ] && grep -q "how it ran *FP32 own kernels built for 64-wide waves" <<<"$OUT"
then ok "hip compare: the FP32 module asked for 64-wide waves, the FP64 module did not, the column says so"; else bad "hip wave64: rc=$RC $LOG $(grep 'how it ran' <<<"$OUT")"; fi
# 3.1.1 (owner): the line says how to switch back, the right way round; a note says why the library rows stay below peak
grep -q "how it ran *FP32 own kernels built for 64-wide waves, as the Vulkan driver builds its shaders (set SRS_GPU_WAVE=32 to use the compiler's default, 32-wide waves, instead)" <<<"$OUT" \
    && ok "  ... \"set SRS_GPU_WAVE=32 to use the compiler's default, 32-wide waves, instead\" (3.1.1)" || bad "  ... wave words: $(grep 'how it ran' <<<"$OUT")"
tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -q "Matrix multiply uses 1024 x 1024 matrices: enough to compare the back ends, but too small to keep a big graphics card busy" \
    && ok "  ... the note on the matrix size under the table (3.1.1)" || bad "  ... no matrix size note: $(grep -i 'matri' <<<"$OUT" | head -3)"
echo "== hip, gpu-compare: the option and the hinted text are tried independently; every row still runs"
# the four tries of the FP32 module: hinted + option, plain + option, hinted, plain; FP64: hinted, plain
run_cli "${HIPENV[@]}" STUB_RTC_NO_WAVE64=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count rtccompile)" = 4 ] && [ "$(count rtcwave64)" = 2 ] && [ "$(count rtcplain)" = 1 ] && [ "$(count gemm_r)" -gt 0 ] && [ "$(count fma_r)" -gt 0 ] && ! grep -q "failed\|WRONG" <<<"$OUT" \
    && grep -q "how it ran *the compiler refused the option for 64-wide waves; FP32 own kernels use its default wave width \[the first refusal: the kernel did not compile: stub: the test compiler said no" <<<"$OUT" \
    && ! grep -q "refused the tuned kernel text" <<<"$OUT" \
    && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^FP32 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT"
then ok "hip compare, option refused: the hinted text is kept without it, nothing failed, the column says so and why"; else bad "hip wave64 refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi
run_cli "${HIPENV[@]}" STUB_RTC_NO_HINTS=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count rtccompile)" = 4 ] && [ "$(count rtcwave64)" = 2 ] && [ "$(count rtcplain)" = 2 ] && ! grep -q "failed\|WRONG" <<<"$OUT" && grep -q "^FP64 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT" \
    && grep -q "how it ran *FP32 own kernels built for 64-wide waves.*; the compiler refused the tuned kernel text; the plain text was built instead \[the first refusal: " <<<"$OUT"
then ok "hip compare, hinted text refused (FP32 and FP64): the plain text is built for both, FP32 still 64 wide"; else bad "hip hints refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi
run_cli "${HIPENV[@]}" STUB_RTC_NO_HINTS=1 STUB_RTC_NO_WAVE64=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count rtccompile)" = 6 ] && [ "$(count rtcwave64)" = 2 ] && [ "$(count rtcplain)" = 3 ] && ! grep -q "failed\|WRONG" <<<"$OUT" \
    && grep -q "how it ran *the compiler refused the option for 64-wide waves; FP32 own kernels use its default wave width; the compiler refused the tuned kernel text; the plain text" <<<"$OUT" \
    && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT"
then ok "hip compare, both refused: the fourth try (plain text, no option) is the build before 2.6"; else bad "hip both refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi
echo "== hip, gpu-compare: SRS_GPU_WAVE=32 keeps the compiler's default"
run_cli "${HIPENV[@]}" SRS_GPU_WAVE=32 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count rtcwave64)" = 0 ] && [ "$(count rtcplain)" = 0 ] && grep -q "how it ran *FP32 own kernels built for the compiler's default wave width, 32-wide (because SRS_GPU_WAVE=32 is set)" <<<"$OUT"
then ok "hip compare, SRS_GPU_WAVE=32: no option, the column says so"; else bad "hip SRS_GPU_WAVE=32: rc=$RC $LOG $(grep 'how it ran' <<<"$OUT")"; fi
echo "== hip, gpu-burn: GPU Burnin's module is not built for 64-wide waves (unchanged)"
run_cli "${HIPENV[@]}" -- gpu-burn --backend hip --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count rtcwave64)" = 0 ] && [ "$(count rtccompile)" = 1 ] && [ "$(count rtcplain)" = 1 ] && [ "$(count gemm_b)" -gt 0 ]; then ok "hip burn: gemm_b, the plain text, no 64-wide-wave option"; else bad "hip burn wave64: rc=$RC $LOG"; fi
# GPU Burnin with its simple kernel preps gemm_r first (not the register-blocked variant): still the build before 2.6
run_cli "${HIPENV[@]}" SRS_GPUBURN_SIMPLE=1 -- gpu-burn --backend hip --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count rtcwave64)" = 0 ] && [ "$(count rtccompile)" = 1 ] && [ "$(count rtcplain)" = 1 ] && [ "$(count gemm_r)" -gt 0 ]; then ok "hip burn, simple kernel: gemm_r from the plain text, no 64-wide-wave option"; else bad "hip burn simple: rc=$RC $LOG"; fi
echo "== cuda, gpu-compare: NVRTC is never given AMD's option"
run_cli STUB_PTX_FAIL=1 SRS_HIP_LIB=/nonexistent/libamdhip64.so -- gpu-compare --backends cuda --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count rtccompile)" -gt 0 ] && [ "$(count rtcwave64)" = 0 ] && [ "$(count rtcplain)" = 0 ] && ! grep -q "how it ran" <<<"$OUT"; then ok "cuda compare, NVRTC: no option, no plain rebuild, no note"; else bad "cuda NVRTC option: rc=$RC $LOG"; fi

echo "== hip / cuda / opencl, gpu-compare: a GPU that is still working when asked (the wait loop without sleeping)"
for be in hip cuda; do
    run_cli STUB_EV_BUSY=5 -- gpu-compare --backends $be --seconds 0.1 --yes
    if [ $RC = 0 ] && no_abort && ! grep -q "failed\|WRONG" <<<"$OUT" && [ "$(count evquery)" -gt "$(count evrecord)" ] && [ "$(count tick)" -ge 500 ] \
        && grep -q "^Kernel launch round trip (lower is better) (µs) *[0-9]" <<<"$OUT"
    then ok "$be compare, busy events: every wait ended, $(count tick) launches counted and checked"; else bad "$be busy events: rc=$RC $LOG $(grep -E 'failed|round trip' <<<"$OUT" | head -3)"; fi
    # the launch round trip queues ONE event per launch (no start event in the timed part): 504 launches, and no more
    # event records than launches + the other tests' two per piece
    lat=$(count tick)
    [ "$lat" = 504 ] && ok "$be compare: 4 warm-up + 500 timed launches" || bad "$be launches: $lat"
done
run_cli "${CLENV[@]}" STUB_EV_BUSY=5 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && ! grep -q "failed\|WRONG" <<<"$OUT" && [ "$(count tick)" = 504 ] && grep -q "^Kernel launch round trip (lower is better) (µs) *[0-9]" <<<"$OUT"
then ok "opencl compare, busy events: every wait ended, 504 launches counted and checked"; else bad "opencl busy events: rc=$RC $LOG $(grep -E 'failed|round trip' <<<"$OUT" | head -3)"; fi

echo "== opencl (AMD ROCm platform): FP32 own kernels are built with the 64-wide-wave option; a refusal falls back"
AMDP="STUB_CL_PLATFORM=AMD Accelerated Parallel Processing"
AMDD="STUB_CL_DEVICE=gfx1100"   # 4.0: an RDNA3 name, so the stub is not taken for ROCm on an RDNA4 card (that is asked about; see below)
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" STUB_CL_FP64=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clwave64)" = 1 ] && [ "$(count clplain)" = 0 ] && [ "$(count clbuild64)" = 1 ] && [ "$(count clcopy)" = 0 ] \
    && grep -q "^Test *OpenCL (ROCm)" <<<"$OUT" && grep -q "how it ran *FP32 own kernels built for 64-wide waves" <<<"$OUT"
then ok "opencl ROCm: the FP32 program asked for 64-wide waves, the FP64 one did not, transfers stay read / write"; else bad "opencl ROCm wave64: rc=$RC $LOG $(grep 'how it ran' <<<"$OUT")"; fi
grep -q "extra checks" <<<"$OUT" && bad "  ... the .dbg note shown for a platform version without .dbg" || ok "  ... no \".dbg\" note for the version \"OpenCL 3.0 stub\" (3.1.1)"
# 3.1.1 (owner): Arch's ROCm OpenCL reports "OpenCL 2.1 AMD-APP.dbg (3686.0)" - a runtime built with extra checks; the
# report says so in one line, without claiming a measured difference
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "STUB_CL_PLATFORM_VERSION=OpenCL 2.1 AMD-APP.dbg (3686.0)" -- gpu-compare --backends opencl --seconds 0.1 --yes
tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -q "note this OpenCL runtime is built with extra checks (\".dbg\" in its version; Arch's normal ROCm OpenCL package, for one, is built this way); builds without them may be a little faster" \
    && grep -q "OpenCL 2.1 AMD-APP.dbg (3686.0)" <<<"$OUT" \
    && ok "opencl ROCm, platform version \"OpenCL 2.1 AMD-APP.dbg (3686.0)\": the one-line note on the .dbg build (3.1.1)" || bad "  .dbg note: rc=$RC $(grep -A1 'software' <<<"$OUT" | head -4)"
# 4.1 (fix round 2): Mesa's Rusticl gives its platform version with a space at the end; names and versions are trimmed at both
# ends, so the software line reads "OpenCL 3.1; driver ..." (it said "OpenCL 3.1 ; driver ...")
run_cli "${CLENV[@]}" "STUB_CL_PLATFORM_VERSION=OpenCL 3.1 " "STUB_CL_DEVICE_VERSION= OpenCL 3.0 Mesa 27.0 " "STUB_CL_DEVICE= SRS test stub OpenCL GPU " -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "OpenCL 3.1; driver OpenCL 3.0 Mesa 27.0;" <<<"$OUT" && ! grep -q "OpenCL 3.1 ;" <<<"$OUT" && ! grep -q "Mesa 27.0 ;" <<<"$OUT"
then ok "opencl: platform and driver versions with spaces at the ends are trimmed (\"OpenCL 3.1; driver OpenCL 3.0 Mesa 27.0\")"
else bad "  opencl trim: rc=$RC $(grep -E 'software|OpenCL 3' <<<"$OUT" | head -3)"; fi
run_cli "${CLENV[@]}" "STUB_CL_PLATFORM_VERSION=OpenCL 3.1 " "STUB_CL_DEVICE= SRS test stub OpenCL GPU " -- gpu-burn --list --backend opencl </dev/null
grep -q "^  0  SRS test stub OpenCL GPU  (OpenCL (SRS stub OpenCL), GPU, OpenCL 3.1; driver stub 1.0" <<<"$OUT" && ok "  ... gpu-burn --list: the device name is trimmed too" || bad "  opencl trim, list: rc=$RC $OUT"
# 3.1.1 (release check N4): with no vendor GEMM library in any shown column there are no library rows, so no matrix size note
run_cli "${CLENV[@]}" SRS_CLBLAST_LIB=/nonexistent/libclblast.so -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "no vendor GEMM library" <<<"$OUT" && ! tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -q "Matrix multiply uses .* matrices: enough to compare"
then ok "opencl without CLBlast: no vendor library, so no matrix size note (3.1.1)"; else bad "  no-library matrix note: rc=$RC $(grep -iE 'software|matrix multiply uses' <<<"$OUT" | head -3)"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" STUB_CL_NO_WAVE64=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clbuild32)" = 3 ] && [ "$(count clwave64)" = 2 ] && [ "$(count clplain)" = 1 ] && ! grep -q "failed\|WRONG" <<<"$OUT" \
    && grep -q "how it ran *the compiler refused the option for 64-wide waves; FP32 own kernels use its default wave width \[the first refusal: the OpenCL kernel did not build (OpenCL error -43" <<<"$OUT" \
    && ! grep -q "refused the tuned kernel text" <<<"$OUT" && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT"
then ok "opencl ROCm, option refused: the hinted text is kept without it (third try), nothing failed, the column says so and why"; else bad "opencl ROCm option refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi

echo "== opencl (AMD ROCm platform) on an RDNA4 card (4.0): asked about before anything is opened (a FAKE runtime: no GPU)"
RDNA4=("$AMDP" STUB_CL_DEVICE=gfx1201 STUB_CL_PLATFORM_VERSION="OpenCL 2.1 AMD-APP (3686.0)")
run_cli "${CLENV[@]}" "${RDNA4[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU and caused a full GPU reset on the author's PC" <<<"$OUT" && grep -q -e "--allow-rocm-rdna4" <<<"$OUT" && grep -q -e "--skip-rocm-rdna4" <<<"$OUT" && [ "$(count clctx)" = 0 ]
then ok "gpu-compare --yes, no flag, no terminal: refused with the question, exit 2"; else bad "rdna4 compare refusal: rc=$RC $(head -3 <<<"$OUT")"; fi
[ "$(count clctx)" = 0 ] && ok "  ... no OpenCL context was created before the choice (stub log: clctx 0)" || bad "  ... a context was created before the choice"
run_cli "${CLENV[@]}" "${RDNA4[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes --skip-rocm-opencl-rdna4 </dev/null
[ "$(count clctx)" = 0 ] && ok "  ... --skip-rocm-opencl-rdna4: no context created (rc=$RC)" || bad "  ... --skip-rocm-opencl-rdna4 still opened a context"
run_cli "${CLENV[@]}" "${RDNA4[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes --allow-rocm-opencl-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "used by the user's choice" <<<"$OUT" && [ "$(count clctx)" -ge 1 ]; then ok "--allow-rocm-opencl-rdna4: it runs (a context only now), and the report says it was the user's choice"; else bad "rdna4 allow: rc=$RC $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "${RDNA4[@]}" -- gpu-burn --backend opencl --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT"; then ok "gpu-burn --backend opencl --yes, no flag: refused, exit 2"; else bad "rdna4 burn refusal: rc=$RC $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "${RDNA4[@]}" -- gpu-burn --backend opencl --seconds 1 --yes --skip-rocm-opencl-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "no other OpenCL platform has this GPU, and the Vulkan back end could not take over" <<<"$OUT" && [ "$(count clctx)" = 0 ]; then ok "gpu-burn with --skip-rocm-opencl-rdna4 (the earlier name), no other platform and no Vulkan driver here: tries Vulkan, says so, does not run"; else bad "rdna4 burn skip: rc=$RC $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" STUB_CL_NO_HINTS=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clbuild32)" = 2 ] && [ "$(count clwave64)" = 2 ] && [ "$(count clplain)" = 1 ] && ! grep -q "failed\|WRONG" <<<"$OUT" \
    && grep -q "how it ran *FP32 own kernels built for 64-wide waves.*; the compiler refused the tuned kernel text (FP32); the plain text was built instead" <<<"$OUT"
then ok "opencl ROCm, hinted text refused: the plain text is built with the option (second try), still 64 wide"; else bad "opencl ROCm hints refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" STUB_CL_NO_HINTS=1 STUB_CL_NO_WAVE64=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clbuild32)" = 4 ] && [ "$(count clplain)" = 2 ] && ! grep -q "failed\|WRONG" <<<"$OUT" && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT"
then ok "opencl ROCm, both refused: the fourth try (plain text, no option) is the build before 2.6"; else bad "opencl ROCm both refused: rc=$RC $LOG $(grep -E 'how it ran|failed' <<<"$OUT" | head -3)"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" SRS_GPU_WAVE=32 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count clwave64)" = 0 ] && [ "$(count clbuild32)" = 1 ]; then ok "opencl ROCm, SRS_GPU_WAVE=32: no option"; else bad "opencl ROCm SRS_GPU_WAVE=32: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" -- gpu-burn --backend opencl --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count clwave64)" = 0 ] && [ "$(count clbuild32)" = 1 ] && [ "$(count clplain)" = 1 ] && [ "$(count gemm_b)" -gt 0 ]; then ok "opencl ROCm burn: gemm_b, the plain text, no 64-wide-wave option (unchanged)"; else bad "opencl ROCm burn: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" SRS_GPUBURN_SIMPLE=1 -- gpu-burn --backend opencl --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count clwave64)" = 0 ] && [ "$(count clbuild32)" = 1 ] && [ "$(count clplain)" = 1 ] && [ "$(count gemm_r)" -gt 0 ]; then ok "opencl ROCm burn, simple kernel: gemm_r from the plain text, no 64-wide-wave option"; else bad "opencl ROCm burn simple: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count clwave64)" = 0 ] && [ "$(count clplain)" = 0 ] && [ "$(count clbuild32)" = 1 ] && [ "$(count clcopy)" = 0 ] && [ "$(count profq)" -gt 0 ] && ! grep -q "how it ran" <<<"$OUT"
then ok "opencl, any other platform: no option, one build, read / write transfers, the driver's event times, no note"; else bad "opencl other platform: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" STUB_CL_BUILD_FAIL=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
[ "$(count clbuild32)" -le 6 ] && [ "$(count clplain)" = 0 ] && ok "opencl, other platform, build fails: not retried with another text" || bad "opencl build retries: $LOG"

echo "== opencl (Rusticl): upload / download go through a host-memory buffer and clEnqueueCopyBuffer, and are checked"
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clcopy)" -gt 0 ] && [ "$(count clwave64)" = 0 ] && ! grep -q "failed\|WRONG" <<<"$OUT" && grep -q "^Test *OpenCL (Rusticl)" <<<"$OUT" \
    && grep -q "^Upload (system to video memory) (GB/s) *[0-9]" <<<"$OUT" && grep -q "^Download (video to system memory) (GB/s) *[0-9]" <<<"$OUT" \
    && grep -q "how it ran *timed on the host, on a queue without profiling; upload / download are GPU copies from / to a system-memory buffer" <<<"$OUT" \
    && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^FP32 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT" && [ "$(count profq)" = 0 ]
then ok "opencl Rusticl: both transfer rows ran through the copy, no kernel went to the profiling queue, the column says so"; else bad "opencl Rusticl transfers: rc=$RC $LOG $(grep -E 'how it ran|load|failed' <<<"$OUT" | head -4)"; fi
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl STUB_CL_COPY_BAD=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 1 ] && grep -q "^Upload (system to video memory) (GB/s) *WRONG RESULT" <<<"$OUT" && grep -q "^Download (video to system memory) (GB/s) *WRONG RESULT" <<<"$OUT"
then ok "opencl Rusticl, a copy that delivers one wrong byte: both rows are WRONG RESULT, exit 1"; else bad "opencl Rusticl bad copy: rc=$RC $(grep -E 'load' <<<"$OUT" | head -3)"; fi
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl SRS_CL_XFER=plain -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count clcopy)" = 0 ] && ! grep -q "GPU copies" <<<"$OUT" && grep -q "^Upload (system to video memory) (GB/s) *[0-9]" <<<"$OUT"; then ok "opencl Rusticl, SRS_CL_XFER=plain: read / write as before"; else bad "opencl Rusticl plain: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl SRS_CL_TIMING=events -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count profq)" -gt 0 ] && ! grep -q "timed on the host" <<<"$OUT" && ! grep -q "failed\|WRONG" <<<"$OUT"; then ok "opencl Rusticl, SRS_CL_TIMING=events: the driver's event times, as before"; else bad "opencl Rusticl events timing: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl STUB_CL_COPY_FAIL=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && [ "$(count clcopy)" = 0 ] && ! grep -q "failed\|WRONG" <<<"$OUT" && grep -q "^Upload (system to video memory) (GB/s) *[0-9]" <<<"$OUT" && grep -q "^Download (video to system memory) (GB/s) *[0-9]" <<<"$OUT" \
    && grep -q "how it ran.*the driver refused the GPU copy from / to a system-memory buffer; upload / download used plain read / write" <<<"$OUT" && ! grep -q "are GPU copies" <<<"$OUT"
then ok "opencl Rusticl, the driver refuses the copy: both rows fall back to read / write and are checked, the column says so"; else bad "opencl Rusticl copy refused: rc=$RC $LOG $(grep -E 'how it ran|load|failed' <<<"$OUT" | head -4)"; fi
echo "== opencl (Rusticl), gpu-burn: GPU Burnin keeps the profiling queue and the driver's event times (unchanged)"
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl -- gpu-burn --backend opencl --seconds 1 --yes
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count profq)" -gt 0 ] && [ "$(count clcopy)" = 0 ] && [ "$(count clplain)" = 1 ] && [ "$(count gemm_b)" -gt 0 ]; then ok "opencl Rusticl burn: every kernel on the profiling queue, the plain text"; else bad "opencl Rusticl burn: rc=$RC $LOG"; fi
run_cli "${CLENV[@]}" SRS_CL_TIMING=host -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && [ "$(count profq)" = 0 ] && grep -q "how it ran *timed on the host" <<<"$OUT" && ! grep -q "failed\|WRONG" <<<"$OUT"; then ok "opencl, SRS_CL_TIMING=host on another driver: host timing"; else bad "opencl host timing: rc=$RC $LOG"; fi

echo "== ROCm's HIP on an RDNA4 card (4.0, 2026-12-10: HIP hung the owner's RX 9070 XT after ROCm's OpenCL had been skipped; a FAKE runtime: no GPU)"
R4=(SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna4")
HIPONLY=(SRS_CUDA_LIB=/nonexistent/libcuda.so)
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && grep -q -e "--allow-rocm-rdna4" <<<"$OUT" && [ "$(count hipinit)" = 0 ] && [ "$(count evcreate)" = 0 ]
then ok "gpu-compare --backends hip, no flag, no terminal: refused with the question, exit 2; HIP never started (stub log: hipinit 0, evcreate 0)"; else bad "hip rdna4 compare refusal: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "nothing is left to run" <<<"$OUT" && [ "$(count hipinit)" = 0 ] && [ "$(count evcreate)" = 0 ] && [ "$(count gemm_r)" = 0 ]
then ok "  ... --skip-rocm-rdna4: no HIP call at all (hipinit 0, no event, no launch); HIP alone chosen, so nothing is left to run, exit 2"; else bad "hip rdna4 compare skip: rc=$RC hipinit=$(count hipinit) $LOG $(head -3 <<<"$OUT")"; fi
run_cli "${R4[@]}" -- gpu-compare --backends hip,cuda --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 0 ] && [ "$(count hipinit)" = 0 ] && grep -q "ROCm on RDNA4.*not used, by the user's choice" <<<"$OUT" && grep -q "^FP32 matrix multiply, own kernel (GFLOPS) *not run *[0-9]" <<<"$OUT" \
   && grep -q "not used: ROCm on RDNA4 was skipped by the user's choice (see the ROCm on RDNA4 line)" <<<"$OUT"
then ok "  ... with CUDA beside it: CUDA runs, the HIP column says ROCm was not used by the user's choice (its ended-early line whole), HIP never started"; else bad "hip rdna4 compare skip + cuda: rc=$RC hipinit=$(count hipinit) $(grep -iE 'rocm|not used|FP32 matrix' <<<"$OUT" | head -4)"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "used by the user's choice" <<<"$OUT" && [ "$(count hipinit)" -ge 1 ] && [ "$(count gemm_r)" -gt 0 ]
then ok "  ... --allow-rocm-rdna4: HIP runs, and the report says it was the user's choice"; else bad "hip rdna4 compare allow: rc=$RC $LOG $(head -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --allow-rocm-opencl-rdna4 </dev/null
[ $RC = 0 ] && [ "$(count gemm_r)" -gt 0 ] && ok "  ... the earlier name --allow-rocm-opencl-rdna4 allows HIP too (one choice for every ROCm path)" || bad "hip rdna4 compare, old allow name: rc=$RC"
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-burn --backend hip --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && [ "$(count hipinit)" = 0 ]; then ok "gpu-burn --backend hip, no flag: refused, exit 2, HIP never started"; else bad "hip rdna4 burn refusal: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
if grep -q "ROCm would start on the card at PCI ffff:ff:1f.7 (RDNA4)\." <<<"$OUT" && ! grep -q "would also start" <<<"$OUT"; then ok "  ... (fix round 5, M-4) one AMD card in the PC: \"ROCm would start on the card at PCI ffff:ff:1f.7 (RDNA4)\", no \"also\""
else bad "one-card wording: $(grep -o 'ROCm[^.]*start on[^.]*' <<<"$OUT" | head -2)"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-burn --backend hip --seconds 1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "ROCm's HIP was not started, and the Vulkan back end could not take over" <<<"$OUT" && [ "$(count hipinit)" = 0 ] && [ "$(count evcreate)" = 0 ]
then ok "gpu-burn --backend hip --skip-rocm-rdna4: no HIP call, the Vulkan back end is tried instead (no Vulkan driver here, so it says so)"; else bad "hip rdna4 burn skip: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-burn --backend hip --seconds 1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && grep -q "used by the user's choice.*asked because of the card at PCI ffff:ff:1f.7 (RDNA4)" <<<"$OUT" && [ "$(count gemm_b)" -gt 0 ]; then ok "gpu-burn --backend hip --allow-rocm-rdna4: runs, PASS, the report says it was the user's choice and names the card"; else bad "hip rdna4 burn allow: rc=$RC $(tail -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" -- gpu-burn --backend hip --seconds 1 --yes </dev/null
[ $RC = 0 ] && ! grep -q "ROCm on RDNA4" <<<"$OUT" && ok "the same HIP device on an RDNA3 card (GC 11): no question, it runs" || bad "hip on rdna3 held back: rc=$RC $(head -3 <<<"$OUT")"
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-burn --backend auto --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && [ "$(count hipinit)" = 0 ]; then ok "gpu-burn --backend auto (no Vulkan GPU here) reaching HIP on an RDNA4 card: refused, HIP never started (hipinit 0)"; else bad "auto rdna4: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi

echo "== CUDA through ZLUDA on an RDNA4 card (fix round 2, R-1: ZLUDA's cuInit is a hipInit; told from /sys before cuInit)"
ZSTUB=$TMP/libgpustub.so.z   # (the name starts with the stub's own path, so the real-library check above leaves it alone)
if gcc -O2 -Wall -Wextra -shared -fPIC -fvisibility=hidden -DSTUB_ZLUDA -o "$ZSTUB" "$SRC/tests/gpu_stub.c" -lm 2>"$TMP/zstub.log" && [ ! -s "$TMP/zstub.log" ] && grep -q ZLUDA_ "$ZSTUB" && ! grep -q -i zluda_ "$STUB"
then ok "a fake libcuda that SRS takes for ZLUDA's built (its marker), the plain one has none"; else bad "the ZLUDA stub: $(head -3 "$TMP/zstub.log")"; fi
ZENV=(SRS_CUDA_LIB="$ZSTUB" SRS_CUDA_RTC="$ZSTUB" SRS_CUDA_BLAS="$ZSTUB" SRS_HIP_LIB=/nonexistent/libamdhip64.so)
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ] && [ "$(zcount evcreate)" = 0 ]
then ok "gpu-compare --backends cuda (ZLUDA), no flag: refused with the question, exit 2; ZLUDA never started (cuinit 0)"; else bad "zluda compare refusal: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "nothing is left to run" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ]; then ok "  ... --skip-rocm-rdna4: cuinit 0, nothing else chosen, exit 2"; else bad "zluda compare skip: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" -- gpu-compare --backends hip,cuda --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && [ -n "$ZLOG" ] && [ "$(zcount cuinit)" = 0 ] && [ "$(count hipinit)" = 0 ]; then ok "  ... HIP and ZLUDA both skipped: neither started (hipinit 0, cuinit 0)"; else bad "zluda+hip skip: rc=$RC cuinit=$(zcount cuinit) hipinit=$(count hipinit)"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && [ "$(zcount cuinit)" -ge 1 ] && grep -q "used by the user's choice" <<<"$OUT"; then ok "  ... --allow-rocm-rdna4: ZLUDA's CUDA runs (cuinit > 0), the report says it was the user's choice"; else bad "zluda compare allow: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes </dev/null
[ $RC = 0 ] && [ "$(zcount cuinit)" -ge 1 ] && ok "  ... the same ZLUDA on an RDNA3 card (GC 11): no question, it runs" || bad "zluda on rdna3: rc=$RC $(head -3 <<<"$OUT")"
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-burn --backend cuda --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ]; then ok "gpu-burn --backend cuda (ZLUDA), no flag: refused, cuinit 0"; else bad "zluda burn refusal: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-burn --backend cuda --seconds 1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "CUDA through ZLUDA (on ROCm's HIP) was not started, and the Vulkan back end could not take over" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ]
then ok "  ... --skip-rocm-rdna4: cuinit 0, the Vulkan back end is tried instead (no Vulkan driver here, so it says so)"; else bad "zluda burn skip: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-burn --backend auto --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm compute has hung the GPU" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ]; then ok "  ... --backend auto reaching ZLUDA's CUDA: refused, cuinit 0"; else bad "zluda auto: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-burn --backend cuda --seconds 1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(zcount cuinit)" -ge 1 ]; then ok "  ... --allow-rocm-rdna4: runs (cuinit > 0), PASS"; else bad "zluda burn allow: rc=$RC cuinit=$(zcount cuinit) $(tail -3 <<<"$OUT")"; fi

echo "== (fix round 3, F-1) the tested card is RDNA3, an RDNA4 card is beside it: hipInit / ZLUDA's cuInit would start ROCm on it too"
MIX=(SRS_TEST_SYSFS_ROOT="$TMP/sys-mixed")
run_cli "${HIPONLY[@]}" "${MIX[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "ROCm starts on every AMD card in the PC, so it would also start on the card at PCI 0000:03:00.0 (RDNA4)" <<<"$OUT" && [ "$(count hipinit)" = 0 ]
then ok "gpu-compare --backends hip on the RDNA3 card: asked, the question names the RDNA4 card beside it; hipinit 0"; else bad "mixed hip compare: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" "${MIX[@]}" -- gpu-burn --backend hip --pci ffff:ff:1f.7 --seconds 1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "ROCm's HIP was not started" <<<"$OUT" && [ "$(count hipinit)" = 0 ]; then ok "  ... gpu-burn --backend hip --pci (the RDNA3 card) --skip-rocm-rdna4: hipinit 0, Vulkan tried instead"; else bad "mixed hip burn skip: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${MIX[@]}" -- gpu-burn --backend cuda --pci ffff:ff:1f.7 --seconds 1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && [ -n "$ZLOG" ] && [ "$(zcount cuinit)" = 0 ]; then ok "  ... the same with CUDA through ZLUDA: cuinit 0 (ZLUDA stub's own count)"; else bad "mixed zluda burn skip: rc=$RC zcuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${MIX[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "would also start on the card at PCI 0000:03:00.0 (RDNA4)" <<<"$OUT" && [ "$(zcount cuinit)" = 0 ]; then ok "  ... gpu-compare with ZLUDA on the RDNA3 card: asked, cuinit 0"; else bad "mixed zluda compare: rc=$RC zcuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${MIX[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && [ "$(zcount cuinit)" -ge 1 ] && grep -q "ROCm on RDNA4.*used by the user's choice" <<<"$OUT"; then ok "  ... with --allow-rocm-rdna4: ZLUDA runs (cuinit > 0), and (fix round 5, I-1) the report says ROCm was used by the user's choice"
else bad "mixed zluda allow: rc=$RC zcuinit=$(zcount cuinit) $(grep -i 'rocm' <<<"$OUT" | head -3)"; fi
echo "== (fix round 5, I-1) allowed on the mixed PC: HIP / ZLUDA on the RDNA3 card still start ROCm on the RDNA4 card, so the report says so"
run_cli "${HIPONLY[@]}" "${MIX[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && [ "$(count hipinit)" -ge 1 ] && [ "$(count gemm_r)" -gt 0 ] && grep -q "ROCm on RDNA4.*used by the user's choice" <<<"$OUT"
then ok "gpu-compare --backends hip --allow-rocm-rdna4 on the RDNA3 card: HIP runs, the report has the \"used by the user's choice\" line"; else bad "mixed hip compare allow: rc=$RC hipinit=$(count hipinit) $(grep -i 'rocm' <<<"$OUT" | head -3)"; fi
run_cli "${HIPONLY[@]}" "${MIX[@]}" -- gpu-burn --backend hip --pci ffff:ff:1f.7 --seconds 1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(count gemm_b)" -gt 0 ] && grep -q "ROCm on RDNA4.*used by the user's choice.*asked because of the card at PCI 0000:03:00.0 (RDNA4)" <<<"$OUT"
then ok "  ... gpu-burn --backend hip --pci (the RDNA3 card) --allow-rocm-rdna4: PASS, the report has the line, naming the RDNA4 card beside it (M-2)"; else bad "mixed hip burn allow: rc=$RC $(grep -iE 'rocm|PASS|FAIL' <<<"$OUT" | head -3)"; fi
# (fix round 6, m-1) the history line holds a short, whole ROCm sentence, never the long report line cut at 150 bytes
HL=$(grep -P '\tgpuburn\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1)
if grep -qP "; ROCm on RDNA4: used by the user's choice\t" <<<"$HL" && ! grep -q "asked because" <<<"$HL"; then ok "  ... the Benchmark History line ends with the whole sentence \"ROCm on RDNA4: used by the user's choice\""; else bad "history line (allow): $HL"; fi
run_cli "${ZENV[@]}" "${MIX[@]}" -- gpu-burn --backend cuda --pci ffff:ff:1f.7 --seconds 1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "PASS" <<<"$OUT" && [ "$(zcount cuinit)" -ge 1 ] && grep -q "ROCm on RDNA4.*used by the user's choice" <<<"$OUT"
then ok "  ... the same with CUDA through ZLUDA: PASS, cuinit > 0, the report has the line"; else bad "mixed zluda burn allow: rc=$RC cuinit=$(zcount cuinit) $(grep -iE 'rocm|PASS|FAIL' <<<"$OUT" | head -3)"; fi
run_cli "${HIPONLY[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
[ $RC = 0 ] && ! grep -q "ROCm on RDNA4" <<<"$OUT" && ok "  ... no RDNA4 card in the PC: --allow-rocm-rdna4 adds no ROCm line" || bad "rdna3-only allow line: rc=$RC $(grep -i rocm <<<"$OUT" | head -3)"

echo "== (fix round 4, one rule for all ROCm) ROCm's OpenCL on the RDNA3 card, an RDNA4 card beside it: asked too; other platforms run"
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && grep -q "so it would also start on the card at PCI 0000:03:00.0 (RDNA4)" <<<"$OUT" && [ "$(count clctx)" = 0 ]
then ok "gpu-compare --backends opencl (ROCm, RDNA3 device): asked, the RDNA4 card named, no context (clctx 0)"; else bad "mixed rocm-cl compare: rc=$RC clctx=$(count clctx) $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "nothing is left to run: ROCm (HIP and OpenCL) was not used, by the user's choice" <<<"$OUT" && grep -q "asked because of the card at PCI 0000:03:00.0 (RDNA4)" <<<"$OUT" && [ "$(count clctx)" = 0 ]
then ok "  ... --skip-rocm-rdna4: no context on any card (clctx 0); nothing else chosen, so exit 2 with the skip line, which (fix round 5, M-2) names the RDNA4 card"
else bad "mixed rocm-cl skip: rc=$RC clctx=$(count clctx) $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-burn --backend opencl --seconds 1 --yes --skip-rocm-rdna4 </dev/null
if [ $RC = 2 ] && grep -q "no other OpenCL platform has this GPU, and the Vulkan back end could not take over" <<<"$OUT" && [ "$(count clctx)" = 0 ]
then ok "  ... gpu-burn --backend opencl --skip-rocm-rdna4: no context, the Vulkan back end tried instead"; else bad "mixed rocm-cl burn skip: rc=$RC clctx=$(count clctx) $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
[ $RC = 0 ] && [ "$(count clctx)" -ge 1 ] && ok "  ... --allow-rocm-rdna4: it runs (a context only now)" || bad "mixed rocm-cl allow: rc=$RC clctx=$(count clctx)"
run_cli "${CLENV[@]}" STUB_CL_PLATFORM=rusticl "${MIX[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes </dev/null
if [ $RC = 0 ] && [ "$(count clctx)" -ge 1 ] && ! grep -q "ROCm on RDNA4" <<<"$OUT"; then ok "  ... Rusticl on the same PC: not asked, it runs (another OpenCL platform still runs)"; else bad "mixed rusticl: rc=$RC clctx=$(count clctx) $(head -3 <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-burn --list --backend opencl </dev/null
if [ $RC = 0 ] && grep -q "ROCm on RDNA4: asked before use" <<<"$OUT" && [ "$(count clctx)" = 0 ]; then ok "  ... gpu-burn --list: ROCm's OpenCL device is listed by name (12-09 ruling) and marked \"asked before use\"; no context"; else bad "mixed rocm-cl list: rc=$RC $OUT"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-burn --list --backend opencl --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "ROCm on RDNA4: allowed (your choice)" <<<"$OUT" && ! grep -q "asked before use" <<<"$OUT" && [ "$(count clctx)" = 0 ]; then ok "  ... (fix round 5, M-3) with --allow-rocm-rdna4 the suffix says \"allowed (your choice)\""; else bad "list suffix allow: rc=$RC $OUT"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" "${MIX[@]}" -- gpu-burn --list --backend opencl --skip-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "ROCm on RDNA4: skipped (your choice)" <<<"$OUT" && ! grep -q "asked before use" <<<"$OUT"; then ok "  ... with --skip-rocm-rdna4: \"skipped (your choice)\""; else bad "list suffix skip: rc=$RC $OUT"; fi
run_cli "${HIPONLY[@]}" "${MIX[@]}" -- gpu-burn --list --backend hip --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "SRS test stub GPU.*ROCm on RDNA4: allowed (your choice)" <<<"$OUT"; then ok "  ... (I-1) HIP on the RDNA3 card of the mixed PC, listed with --allow-rocm-rdna4: marked \"allowed (your choice)\""; else bad "list suffix hip mixed: rc=$RC $OUT"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" -- gpu-compare --backends opencl --seconds 0.1 --yes </dev/null
[ $RC = 0 ] && ! grep -q "ROCm on RDNA4" <<<"$OUT" && ok "  ... ROCm's OpenCL on a PC with no RDNA4 card: not asked, as before" || bad "rocm-cl rdna3-only: rc=$RC $(head -3 <<<"$OUT")"

echo "== gpu-burn --list on an RDNA4 card (fix round 2, R-2): HIP and ZLUDA are not started without --allow-rocm-rdna4"
run_cli "${ZENV[@]}" "${R4[@]}" SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" -- gpu-burn --list </dev/null
if [ $RC = 0 ] && grep -q "^ROCm / HIP: not started (ROCm on RDNA4: use --allow-rocm-rdna4 to list it)" <<<"$OUT" && grep -q "^CUDA: not started (ROCm on RDNA4: use --allow-rocm-rdna4 to list it)" <<<"$OUT" \
   && [ "$(count hipinit)" = 0 ] && [ -n "$ZLOG" ] && [ "$(zcount cuinit)" = 0 ] && grep -q "^Vulkan:" <<<"$OUT"
then ok "--list: HIP and CUDA (ZLUDA) say \"not started (ROCm on RDNA4: use --allow-rocm-rdna4 to list it)\"; Vulkan is listed as before; hipinit 0, cuinit 0"; else bad "--list rdna4: rc=$RC hipinit=$(count hipinit) cuinit=$(zcount cuinit) $OUT"; fi
run_cli "${ZENV[@]}" "${R4[@]}" SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" -- gpu-burn --list --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "SRS test stub GPU" <<<"$OUT" && [ "$(count hipinit)" -ge 1 ] && ! grep -q "not started (ROCm on RDNA4" <<<"$OUT"; then ok "  ... with --allow-rocm-rdna4: listed (the runtimes start)"; else bad "--list allow: rc=$RC $OUT"; fi
run_cli -- gpu-burn --list --backend hip </dev/null
[ $RC = 0 ] && grep -q "SRS test stub GPU" <<<"$OUT" && ok "  ... on an RDNA3 card: HIP listed as before" || bad "--list rdna3: rc=$RC $OUT"

echo "== (fix round 5, I-2) SRS_GPU_SOFTWARE_ONLY=1: GPU Burnin never starts HIP or CUDA (no software renderer exists for them), as GPU Compute"
SO=(SRS_GPU_SOFTWARE_ONLY=1)
run_cli "${ZENV[@]}" "${R4[@]}" "${SO[@]}" SRS_HIP_LIB="$STUB" SRS_HIP_RTC="$STUB" SRS_HIP_BLAS="$STUB" -- gpu-burn --list </dev/null
if [ $RC = 0 ] && grep -q "^ROCm / HIP: left out - software renderers only" <<<"$OUT" && grep -q "^CUDA: left out - software renderers only" <<<"$OUT" && [ -n "$LOG" ] && [ -n "$ZLOG" ] && [ "$(count hipinit)" = 0 ] && [ "$(zcount cuinit)" = 0 ]
then ok "gpu-burn --list on an RDNA4 card: HIP and CUDA (ZLUDA) \"left out - software renderers only\"; hipinit 0, cuinit 0"; else bad "software-only --list: rc=$RC hipinit=$(count hipinit) cuinit=$(zcount cuinit) $OUT"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" "${SO[@]}" -- gpu-burn --list --backend hip --allow-rocm-rdna4 </dev/null
if [ $RC = 0 ] && grep -q "^ROCm / HIP: left out - software renderers only" <<<"$OUT" && [ -n "$LOG" ] && [ "$(count hipinit)" = 0 ]; then ok "  ... --list --backend hip --allow-rocm-rdna4: still left out, hipinit 0"; else bad "software-only --list allow: rc=$RC hipinit=$(count hipinit) $OUT"; fi
run_cli "${HIPONLY[@]}" "${SO[@]}" -- gpu-burn --list --backend hip </dev/null
if [ $RC = 0 ] && grep -q "^ROCm / HIP: left out - software renderers only" <<<"$OUT" && [ -n "$LOG" ] && [ "$(count hipinit)" = 0 ]; then ok "  ... on an RDNA3 card too: left out, hipinit 0"; else bad "software-only --list rdna3: rc=$RC hipinit=$(count hipinit) $OUT"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" "${SO[@]}" -- gpu-burn --backend hip --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "no software renderer exists for HIP / CUDA" <<<"$OUT" && [ -n "$LOG" ] && [ "$(count hipinit)" = 0 ] && ! grep -q "ROCm compute has hung the GPU" <<<"$OUT"
then ok "  ... gpu-burn --backend hip --yes: not started, exit 2, no question needed; hipinit 0"; else bad "software-only burn hip: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi
run_cli "${ZENV[@]}" "${R4[@]}" "${SO[@]}" -- gpu-burn --backend cuda --seconds 1 --yes </dev/null
if [ $RC = 2 ] && grep -q "no software renderer exists for HIP / CUDA" <<<"$OUT" && [ -n "$ZLOG" ] && [ "$(zcount cuinit)" = 0 ]; then ok "  ... gpu-burn --backend cuda (ZLUDA) --yes: not started, exit 2; cuinit 0"; else bad "software-only burn zluda: rc=$RC cuinit=$(zcount cuinit) $(head -3 <<<"$OUT")"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" "${SO[@]}" -- gpu-burn --backend auto --seconds 1 --yes --allow-rocm-rdna4 </dev/null
if [ $RC = 2 ] && [ -n "$LOG" ] && [ "$(count hipinit)" = 0 ]; then ok "  ... gpu-burn --backend auto (no Vulkan here), even with --allow-rocm-rdna4: HIP not picked, hipinit 0, exit 2"; else bad "software-only auto: rc=$RC hipinit=$(count hipinit) $(head -3 <<<"$OUT")"; fi

# ---- 4.1: the FP16 multiply-add chain (packed pairs, fma_h2), the matrix-unit row (hipBLASLt / cuBLASLt), the FP16 inputs above 4096
FMA16="FP16 multiply-add chain, packed pairs (peak)"; MX="FP16 matrix multiply, vendor library, matrix units"
OWNMX="FP16 matrix multiply, own kernel, matrix units"   # 4.2: SRS's own matrix-unit kernel, Vulkan only: the other back ends say why, before any runtime call
echo "== 4.1 hip, gpu-compare: the FP16 chain is built by hipRTC as its own program, the matrix-unit row runs through hipBLASLt"
run_cli "${HIPENV[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^$MX (GFLOPS) *[0-9]" <<<"$OUT" && ! grep -q "WRONG\|failed" <<<"$OUT" \
   && [ "$(count fma_h2)" -gt 0 ] && [ "$(count rtc16)" = 1 ] && [ "$(count rtc16wave64)" = 1 ] && [ "$(count rtccompile)" = 2 ] && [ "$(ltcount ltcreate)" -ge 1 ] && [ "$(ltcount ltmatmul)" -gt 0 ]
then ok "hip compare: \"$FMA16\" and \"$MX\" have speeds, results checked; the FP16 program is one more build (64 wide), the FP32 / FP64 builds unchanged (2)"
else bad "hip 4.1 rows: rc=$RC rtc16=$(count rtc16) lt=$(ltcount ltcreate)/$(ltcount ltmatmul) $(grep -E 'FP16|failed|WRONG' <<<"$OUT" | head -5)"; fi
grep -q "^$OWNMX (GFLOPS) .*not available" <<<"$OUT" && grep -q "not available *$OWNMX: SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through hipBLASLt (the vendor-library matrix-unit row)" <<<"$OUT" \
    && ok "4.2 hip: the own-kernel matrix-unit row is not available and points at hipBLASLt (the build and library counts above unchanged)" || bad "hip ownmx: $(grep -E "$OWNMX" <<<"$OUT")"
run_cli "${HIPENV[@]}" SRS_GPU_WAVE=32 -- gpu-compare --backends hip --seconds 0.1 --yes
[ $RC = 0 ] && [ "$(count rtc16)" = 1 ] && [ "$(count rtc16wave64)" = 0 ] && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && ok "  ... SRS_GPU_WAVE=32: the FP16 program without the option too" || bad "hip FP16 wave32: rtc16=$(count rtc16) w64=$(count rtc16wave64)"
run_cli "${HIPENV[@]}" STUB_RTC_FP16_FAIL=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && no_abort && grep -q "not available *$FMA16: hipRTC refused the FP16 kernel (the kernel did not compile: stub: the test compiler said no" <<<"$OUT" && [ "$(count fma_h2)" = 0 ] \
   && grep -q "^FP32 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^FP64 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT" && ! grep -q "failed\|WRONG" <<<"$OUT" && [ "$(count rtc16)" = 4 ]
then ok "hip, hipRTC refuses the FP16 text (all four tries): only that cell is \"not available\" with the reason; FP32 / FP64 chains run"
else bad "hip FP16 refused: rc=$RC rtc16=$(count rtc16) $(grep -E 'multiply-add|failed' <<<"$OUT" | head -4)"; fi
run_cli "${HIPENV[@]}" SRS_HIP_RTC=/nonexistent/libhiprtc.so -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$MX: hipBLASLt needs the runtime compiler (libhiprtc) for the error check" <<<"$OUT" && [ "$(ltcount ltmatmul)" = 0 ]
then ok "hip, no compiler: the matrix-unit row needs the error check too (hipBLASLt not run unchecked)"; else bad "hip MX no rtc: $(grep -E 'matrix units' <<<"$OUT") lt=$(ltcount ltmatmul)"; fi
run_cli "${HIPENV[@]}" SRS_HIP_BLASLT=/nonexistent/libhipblaslt.so -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$MX: hipBLASLt is not installed" <<<"$OUT" && [ -z "$LTLOG" ] && ! grep -q "failed" <<<"$OUT"
then ok "hip, no hipBLASLt: \"hipBLASLt is not installed\" (not available, nothing failed)"; else bad "hip no Lt: $(grep 'matrix units' <<<"$OUT")"; fi
run_cli "${HIPENV[@]}" STUB_LT_NO_ALGO=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$MX: hipBLASLt has no algorithm for this FP16 matrix multiply on this card" <<<"$OUT" && [ "$(ltcount ltmatmul)" = 0 ] && ! grep -q "failed" <<<"$OUT"
then ok "hip, hipBLASLt offers no algorithm: not available, never run"; else bad "hip Lt no algo: $(grep 'matrix units' <<<"$OUT")"; fi
run_cli "${HIPENV[@]}" STUB_LT_UNSUP=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$MX: hipBLASLt on this driver does not support this FP16 matrix multiply" <<<"$OUT" && ! grep -q "failed" <<<"$OUT"
then ok "hip, hipBLASLt answers NOT_SUPPORTED: not available (not failed)"; else bad "hip Lt unsupported: $(grep -E 'matrix units|failed' <<<"$OUT")"; fi
run_cli "${HIPENV[@]}" SRS_TEST_FILL_B=1 -- gpu-compare --backends hip --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "^FP16 matrix multiply, vendor library (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^$MX (GFLOPS) *[0-9]" <<<"$OUT" && ! grep -q "WRONG\|failed" <<<"$OUT"
then ok "hip, inputs in pattern B (gpu_fill.h, mod 17; SRS_TEST_FILL_B=1): the FP16 library and matrix-unit rows check out"; else bad "hip pattern B: $(grep -E 'FP16 matrix|WRONG|failed' <<<"$OUT" | head -4)"; fi

echo "== 4.1 cuda, gpu-compare: the FP16 chain from the built-in sm_53 PTX (never NVRTC), the matrix-unit row through cuBLASLt"
run_cli SRS_HIP_LIB=/nonexistent/libamdhip64.so -- gpu-compare --backends cuda --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && grep -q "^$MX (GFLOPS) *[0-9]" <<<"$OUT" && [ "$(count ptxload16)" = 1 ] && [ "$(count rtc16)" = 0 ] && [ "$(ltcount ltmatmul)" -gt 0 ] && ! grep -q "WRONG\|failed" <<<"$OUT"
then ok "cuda: both new rows have speeds; the FP16 module is the built-in PTX (ptxload16 1, NVRTC 0)"; else bad "cuda 4.1 rows: ptx16=$(count ptxload16) rtc16=$(count rtc16) lt=$(ltcount ltmatmul) $(grep -E 'FP16|failed' <<<"$OUT" | head -4)"; fi
grep -q "^$OWNMX (GFLOPS) .*not available" <<<"$OUT" && grep -q "not available *$OWNMX: SRS's own matrix-unit kernel is for Vulkan; this back end reaches the matrix units through cuBLASLt (the vendor-library matrix-unit row)" <<<"$OUT" \
    && ok "4.2 cuda: the own-kernel matrix-unit row is not available and points at cuBLASLt" || bad "cuda ownmx: $(grep -E "$OWNMX" <<<"$OUT")"
run_cli SRS_HIP_LIB=/nonexistent/libamdhip64.so STUB_CUDA_CC=5.0 -- gpu-compare --backends cuda --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$FMA16: FP16 arithmetic needs compute capability 5.3 or newer (this one: 5.0)" <<<"$OUT" && [ "$(count ptxload16)" = 0 ] && ! grep -q "failed" <<<"$OUT"
then ok "cuda, a compute capability 5.0 card: the FP16 chain is not available, the sm_53 module never loaded"; else bad "cuda cc 5.0: $(grep 'multiply-add chain, packed' <<<"$OUT") ptx16=$(count ptxload16)"; fi
run_cli SRS_HIP_LIB=/nonexistent/libamdhip64.so STUB_PTX16_FAIL=1 -- gpu-compare --backends cuda --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$FMA16: the CUDA driver refused the FP16 kernel (stub error (error 218))" <<<"$OUT" && [ "$(count rtc16)" = 0 ] && grep -q "^FP32 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT"
then ok "cuda, the driver refuses the FP16 PTX: not available with its error; NVRTC is not tried for it; FP32 runs"; else bad "cuda ptx16 refused: $(grep 'multiply-add' <<<"$OUT") rtc16=$(count rtc16)"; fi
run_cli SRS_HIP_LIB=/nonexistent/libamdhip64.so SRS_CUDA_BLASLT=/nonexistent/libcublasLt.so -- gpu-compare --backends cuda --seconds 0.1 --yes
grep -q "not available *$MX: cuBLASLt is not installed" <<<"$OUT" && [ -z "$LTLOG" ] && ok "cuda, no cuBLASLt: \"cuBLASLt is not installed\"" || bad "cuda no Lt: $(grep 'matrix units' <<<"$OUT")"

echo "== 4.1 opencl: the FP16 chain needs cl_khr_fp16; OpenCL has no matrix-unit row"
run_cli "${CLENV[@]}" -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && [ "$(count clbuild16)" = 1 ] && [ "$(count clbuild32)" = 1 ] && [ "$(count fma_h2)" -gt 0 ] && grep -q "not available *$MX: OpenCL has no access to the matrix units" <<<"$OUT" && ! grep -q "WRONG\|failed" <<<"$OUT"
then ok "opencl: the FP16 chain runs from its own program (clbuild16 1; the FP32 build count unchanged), the matrix-unit row says OpenCL has no access"; else bad "opencl 4.1: clbuild16=$(count clbuild16) $(grep -E 'FP16|failed' <<<"$OUT" | head -4)"; fi
grep -q "^$OWNMX (GFLOPS) .*not available" <<<"$OUT" && [ "$(tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -oF "OpenCL has no access to the matrix units" | wc -l)" = 1 ] \
    && ok "4.2 opencl: the own-kernel matrix-unit row is not available too, and the shared reason is shown once" || bad "opencl ownmx: $(grep -E "$OWNMX|no access" <<<"$OUT")"
run_cli "${CLENV[@]}" STUB_CL_NO_FP16=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$FMA16: this OpenCL driver has no FP16 (cl_khr_fp16)" <<<"$OUT" && [ "$(count clbuild16)" = 0 ] && ! grep -q "failed" <<<"$OUT"
then ok "opencl, no cl_khr_fp16: not available with the reason, never built"; else bad "opencl no fp16: $(grep 'packed pairs' <<<"$OUT") clbuild16=$(count clbuild16)"; fi
run_cli "${CLENV[@]}" STUB_CL_FP16_BUILD_FAIL=1 -- gpu-compare --backends opencl --seconds 0.1 --yes
if [ $RC = 0 ] && grep -q "not available *$FMA16: the OpenCL compiler refused the FP16 kernel (OpenCL error -11)" <<<"$OUT" && grep -q "^FP32 multiply-add chain (peak) (GFLOPS) *[0-9]" <<<"$OUT" && ! grep -q "failed" <<<"$OUT"
then ok "opencl, the compiler refuses the FP16 program: only that cell, with the error"; else bad "opencl fp16 refused: $(grep 'multiply-add' <<<"$OUT")"; fi
run_cli "${CLENV[@]}" "$AMDP" "$AMDD" -- gpu-compare --backends opencl --seconds 0.1 --yes
[ $RC = 0 ] && [ "$(count clwave64_16)" = 1 ] && [ "$(count clwave64)" = 1 ] && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && ok "opencl ROCm: the FP16 program is built 64 wide too (its own count; the FP32 one still 1)" || bad "opencl ROCm fp16 wave64: $(count clwave64_16) $(count clwave64)"

echo "== 4.1 the matrix-unit library is never loaded before the ROCm-on-RDNA4 choice (ASK / SKIP: not loaded; ALLOW: used)"
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && [ -z "$LTLOG" ] && [ "$LTLOADED" = 0 ] && [ "$(count hipinit)" = 0 ]; then ok "hip, no choice yet (ASK): hipBLASLt never loaded (Lt counters 0, not in the loader's trace), hipinit 0"
else bad "hip ASK Lt: rc=$RC ltloaded=$LTLOADED lt=[$LTLOG]"; fi
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --skip-rocm-rdna4 </dev/null
[ -z "$LTLOG" ] && [ "$LTLOADED" = 0 ] && ok "  ... SKIP: not loaded either" || bad "hip SKIP Lt: ltloaded=$LTLOADED"
run_cli "${HIPONLY[@]}" "${R4[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
[ $RC = 0 ] && [ "$(ltcount ltcreate)" -ge 1 ] && grep -q "^$MX (GFLOPS) *[0-9]" <<<"$OUT" && ok "  ... ALLOW: loaded in prep and used (ltcreate $(ltcount ltcreate))" || bad "hip ALLOW Lt: rc=$RC lt=$(ltcount ltcreate)"
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes </dev/null
if [ $RC = 2 ] && [ -z "$LTLOG" ] && [ "$LTLOADED" = 0 ] && [ "$(zcount cuinit)" = 0 ]; then ok "CUDA through ZLUDA, ASK: cuBLASLt never loaded, cuinit 0"; else bad "zluda ASK Lt: rc=$RC ltloaded=$LTLOADED"; fi
run_cli "${ZENV[@]}" "${R4[@]}" -- gpu-compare --backends cuda --seconds 0.1 --yes --allow-rocm-rdna4 </dev/null
[ $RC = 0 ] && [ "$(ltcount ltmatmul)" -gt 0 ] && grep -q "^$FMA16 (GFLOPS) *[0-9]" <<<"$OUT" && ok "  ... ALLOW: ZLUDA's cuBLASLt (stand-in) runs the matrix-unit row, the sm_53 FP16 chain runs" || bad "zluda ALLOW 4.1: rc=$RC lt=$(ltcount ltmatmul)"

echo "== 4.1 the FP16 library file scan under the HIP column (the stub's folder is the \"rocBLAS\" folder; a fallback-only index for gfx1100)"
mkdir -p "$TMP/rocblas/library"
printf 'solutions:\n- name: Cijk_Ailk_Bljk_HB_GB_MT64x64x8_SN_FMA_MIAV0_TT4_4_WG16_16_1\n' >"$TMP/rocblas/library/TensileLibrary_Type_HH_Contraction_l_Ailk_Bljk_Cijk_Dijk_fallback_gfx1100.dat"
run_cli "${HIPENV[@]}" -- gpu-compare --backends hip --seconds 0.1 --yes
if grep -q "FP16 library" <<<"$OUT"; then
    tr '\n' ' ' <<<"$OUT" | tr -s ' ' | grep -q "rocBLAS has no matrix-unit kernels for gfx1100 (only generic fallback kernels)" && ok "the HIP column carries the line (gfx1100 from the made-up /sys)" || bad "lib note: $(grep -A1 'FP16 library' <<<"$OUT")"
else echo "  skip  the comparison does not show gb_info.lib_note yet (agent 3's part); the scan itself: make test-rocm (gpu-libscan-unit)"; fi
rm -rf "$TMP/rocblas"

echo "== the GUI's ROCm pre-check is bounded (4.0, a FAKE runtime: a stalled OpenCL enumeration must not freeze the window)"
if [ -x "$GUIBIN" ]; then
    pre() {   # pre ENV... -- [auto]   sets PRE (stdout+stderr) and PRE_MS (how long it took)
        local extra=() t0
        while [ "$1" != -- ]; do extra+=("$1"); shift; done
        shift
        t0=$(date +%s%N)
        PRE=$(env -u SRS_GPU_SOFTWARE_ONLY -u WAYLAND_DISPLAY SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna3" "${CLENV[@]}" VK_DRIVER_FILES=/nonexistent VK_ICD_FILENAMES=/nonexistent VK_LOADER_DRIVERS_DISABLE='*' \
            SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_HIP_LIB=/nonexistent/libamdhip64.so "${extra[@]}" timeout 60 "$GUIBIN" --test-rocm-pre-check "$@" 2>&1)
        PRE_MS=$(( ($(date +%s%N) - t0) / 1000000 ))
    }
    pre "${RDNA4[@]}" -- ; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "ROCm on a gfx1201 card: listed (1)" || bad "pre-check rdna4: $PRE"
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna4" -- hip; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "GPU Burnin with HIP on an RDNA4 card (from /sys, no HIP start): asked (1)" || bad "pre-check hip rdna4: $PRE"
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna4" -- hip ffff:ff:1f.7; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "  ... the picked card's PCI address: asked (1)" || bad "pre-check hip rdna4 pci: $PRE"
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna3" -- hip; grep -q "rocm pre-check: 0" <<<"$PRE" && ok "  ... HIP on an RDNA3 card: not asked (0)" || bad "pre-check hip rdna3: $PRE"
    pre "$AMDP" "$AMDD" SRS_TEST_SYSFS_ROOT="$TMP/sys-mixed" --; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "  ... (fix round 4) ROCm's OpenCL on an RDNA3 card with an RDNA4 card beside it: asked (1)" || bad "pre-check rocm-cl mixed: $PRE"
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-mixed" -- hip ffff:ff:1f.7; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "  ... (F-1) the RDNA3 card picked, an RDNA4 card beside it: asked (1)" || bad "pre-check hip mixed: $PRE"
    mkdir -p "$TMP/zluda"; cp "$STUB" "$TMP/zluda/libcuda.so"   # a libcuda whose path says ZLUDA (is_zluda_file): CUDA on ROCm's HIP
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna4" SRS_CUDA_LIB="$TMP/zluda/libcuda.so" -- cuda; grep -q "rocm pre-check: 1" <<<"$PRE" && ok "GPU Burnin with CUDA through ZLUDA on an RDNA4 card: asked (1), no cuInit" || bad "pre-check zluda rdna4: $PRE"
    pre SRS_TEST_SYSFS_ROOT="$TMP/sys-rdna4" SRS_CUDA_LIB="$STUB" -- cuda; grep -q "rocm pre-check: 0" <<<"$PRE" && ok "  ... a CUDA that is not ZLUDA's: not asked (0)" || bad "pre-check cuda not zluda: $PRE"
    pre "$AMDP" "$AMDD" -- ; grep -q "rocm pre-check: 0" <<<"$PRE" && ok "ROCm on an RDNA3 card: not listed (0)" || bad "pre-check rdna3: $PRE"
    rm -f "$TMP/stall.pid"
    pre "$AMDP" "$AMDD" STUB_CL_STALL=30 STUB_CL_PIDFILE="$TMP/stall.pid" SRS_TEST_ROCM_CHECK_MS=1500 -- 
    if grep -q "rocm pre-check: 1" <<<"$PRE" && grep -q "SRS-TEST: rocm check timed out (1500 ms): could not check, the warning is shown" <<<"$PRE" && [ "$PRE_MS" -lt 8000 ]; then
        ok "a stalled enumeration: stopped after the limit (${PRE_MS} ms), result 1 = could not check, the warning is shown (fail safe)"
    else bad "pre-check stall: ${PRE_MS} ms: $PRE"; fi
    spid=$(cat "$TMP/stall.pid" 2>/dev/null)
    if [ -n "$spid" ] && ! kill -0 "$spid" 2>/dev/null; then ok "  ... and the stalled check child (PID $spid) was killed"; else bad "the stalled check child is still running or its PID was not recorded (${spid:-none})"; fi
    # a check child that crashes (signal) is not "no ROCm on RDNA4": it could not check, so the warning shows (fail safe)
    pre "$AMDP" "$AMDD" STUB_CL_CRASH=1 -- 
    if grep -q "rocm pre-check: 1" <<<"$PRE" && grep -q "SRS-TEST: rocm check child crashed: could not check, the warning is shown" <<<"$PRE"; then ok "a check child killed by a signal: result 1, the warning is shown (fail safe)"; else bad "pre-check crash: $PRE"; fi
    # an embedded tab is closed (Ctrl+W frees its swin; the main window lives on) while the check waits: -1 too, no crash; no window needed
    rm -f "$TMP/stall3.pid"
    pre "$AMDP" "$AMDD" STUB_CL_STALL=30 STUB_CL_PIDFILE="$TMP/stall3.pid" SRS_TEST_ROCM_CHECK_MS=3000 -- auto tab
    if grep -q "rocm pre-check: -1" <<<"$PRE" && ! grep -qiE "CRITICAL|Segmentation|core dumped|AddressSanitizer" <<<"$PRE"; then ok "the tab closed during the wait (the window did not): -1, no crash"; else bad "pre-check tab closed: $PRE"; fi
    # could not check (no thread / no /proc/self/exe) = 1, the warning shows
    pre "$AMDP" "$AMDD" SRS_TEST_ROCM_NO_THREAD=1 --
    if grep -q "rocm pre-check: 1" <<<"$PRE" && grep -q "could not start (no thread)" <<<"$PRE"; then ok "no thread to run the check: result 1 (fail safe), the warning shows"; else bad "pre-check no thread: $PRE"; fi
    # the window is closed (delete-event / tray Exit / quit) while the check waits: -1 = the caller must return at once; no crash
    if command -v Xvfb >/dev/null; then
        XD=$(mktemp -d "$TMP/xv.XXXXXX"); Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3>"$XD/fd" >/dev/null 2>&1 & XVP=$!
        for _ in $(seq 1 100); do [ -s "$XD/fd" ] && break; sleep 0.1; done
        xn=$(head -n1 "$XD/fd" | tr -cd '0-9')
        pre "$AMDP" "$AMDD" STUB_CL_STALL=30 STUB_CL_PIDFILE="$TMP/stall2.pid" SRS_TEST_ROCM_CHECK_MS=3000 GDK_BACKEND=x11 DISPLAY=:$xn -- auto window
        if grep -q "rocm pre-check: -1" <<<"$PRE" && ! grep -qiE "CRITICAL|Segmentation|core dumped|AddressSanitizer" <<<"$PRE"; then ok "the window closed during the wait: -1 (the caller returns without touching its window), no crash"; else bad "pre-check window closed: $PRE"; fi
        kill "$XVP" 2>/dev/null; wait "$XVP" 2>/dev/null
    else echo "  skip  no Xvfb for the window-closed check"; fi
    # the question itself (built as the run shows it, under Xvfb; nothing waits for an answer)
    if command -v Xvfb >/dev/null; then
        XD=$(mktemp -d "$TMP/xv.XXXXXX"); Xvfb -displayfd 3 -screen 0 800x600x24 -nolisten tcp 3>"$XD/fd" >/dev/null 2>&1 & XVP=$!
        for _ in $(seq 1 100); do [ -s "$XD/fd" ] && break; sleep 0.1; done
        xn=$(head -n1 "$XD/fd" | tr -cd '0-9')
        DLG=$(env -u WAYLAND_DISPLAY SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="$TMP/sys-mixed" GDK_BACKEND=x11 DISPLAY=:$xn timeout 30 "$GUIBIN" --test-rocm-dialog 2>&1)
        kill "$XVP" 2>/dev/null; wait "$XVP" 2>/dev/null
        if grep -qx "title: ROCm (HIP and OpenCL) on this graphics card" <<<"$DLG" && grep -q "^text: On RDNA4 cards (Radeon RX 9000), ROCm compute has hung the GPU and caused a full GPU reset on the author's PC" <<<"$DLG" \
           && grep -q "so it would also start on the card at PCI 0000:03:00.0 (RDNA4)" <<<"$DLG" && grep -qx "button: _Skip ROCm on this card" <<<"$DLG" && grep -qx "button: _Carry on anyway" <<<"$DLG" && grep -q "neither ROCm's HIP nor ROCm's OpenCL (nor CUDA through ZLUDA, which runs on HIP) runs on it" <<<"$DLG"
        then ok "the window's question: \"ROCm (HIP and OpenCL) on this graphics card\", the concrete warning, Skip ROCm on this card / Carry on anyway"; else bad "the ROCm dialog: $DLG"; fi
    else echo "  skip  no Xvfb for the dialog check"; fi
else echo "  skip  no srs-gui next to the CLI ($GUIBIN)"; fi

echo "== the stub itself aborts on a NULL launch (the test can see the bug)"
cat > "$TMP/nulllaunch.c" <<'C'
#include <dlfcn.h>
#include <stdio.h>
int main(int c, char **v)
{
    void *h = dlopen(v[1], RTLD_NOW);
    int (*l)(void *, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, unsigned, void *, void **, void **) = h ? dlsym(h, "cuLaunchKernel") : 0;
    (void)c;
    if (!l) return 3;
    l(NULL, 1024, 1, 1, 256, 1, 1, 0, NULL, NULL, NULL);
    return 0;
}
C
if gcc -o "$TMP/nulllaunch" "$TMP/nulllaunch.c" -ldl 2>/dev/null; then
    ( ulimit -c 0; "$TMP/nulllaunch" "$STUB" >/dev/null 2>&1 ) 2>/dev/null; rc=$?
    [ $rc = 134 ] && ok "a NULL function handle aborts the stub (exit 134)" || bad "NULL launch did not abort: rc=$rc"
else echo "  skip  no compiler for the helper"; fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
exit $fail
