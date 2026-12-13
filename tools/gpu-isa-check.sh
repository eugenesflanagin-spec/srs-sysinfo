#!/usr/bin/env bash
# tools/gpu-isa-check.sh - 4.1: compile SRS's own HIP and OpenCL kernel text (gpu_kernels.h, exactly what gk_source / gk_source_h2 hand to
# hipRTC and to ROCm's OpenCL compiler) for an AMD GPU generation OFFLINE, with ROCm's clang alone, and look at the machine code:
#   - every text must compile (the fake GPU runtime of tests/gpu-stub-test.sh never compiles anything, so a typo in the kernel text
#     would otherwise show first on a real card);
#   - fma_h2 (the FP16 multiply-add chain, packed pairs) must use the packed instruction v_pk_fma_f16, not one value at a time
#     (v_fma_f16 / v_fmac_f16): the comparison's row says "packed pairs";
#   - for information: the FP32 chain's instruction mix (v_dual_fmac_f32 = two per clock on RDNA 3 / 4) and the wave size.
# And the built-in CUDA PTX for FP16 (gpu_kernels_ptx.inc, gk_ptx_fp16): .target sm_53 and fma.rn.f16x2 present.
#
#   tools/gpu-isa-check.sh [gfx1201]        exit 0 = all fine, 1 = a check failed, 2 = ROCm's clang not found (nothing checked)
#
# NO GPU: no runtime, no device node is opened; the compiler only writes assembly text (--cuda-device-only / -S, -nogpulib). Run it
# like the other GPU tests anyway, inside a sandbox that hides the GPU: a private mount namespace with /dev/kfd and /dev/dri hidden
# (for example /dev/null bound over /dev/kfd and an empty tmpfs over /dev/dri), as was done for 4.1.
# Needs: gcc, /opt/rocm/llvm/bin/clang (or ROCM_CLANG=...), the HIP headers of /opt/rocm (ROCM_PATH=...).
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
GFX=${1:-gfx1201}
top=$(cd "$(dirname "$0")/.." && pwd)
ROCM=${ROCM_PATH:-/opt/rocm}
CL=${ROCM_CLANG:-$ROCM/llvm/bin/clang}
[ -x "$CL" ] || { echo "  skip  ROCm's clang not found ($CL): nothing checked"; exit 2; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
info() { printf '  info  %s\n' "$*"; }

cat > "$tmp/emit.c" <<'C'
#include "gpu_kernels.h"
/* emit DIALECT WHAT PLAIN: WHAT = 32 / 64 (gk_source) or h2 (gk_source_h2) */
int main(int argc, char **argv)
{
    int d, plain;
    char *s;
    if (argc < 4) return 2;
    d = !strcmp(argv[1], "cl") ? GKD_OPENCL : !strcmp(argv[1], "ptx") ? GKD_PTX : GKD_CUDA_HIP;
    plain = argv[3][0] == '1';
    s = !strcmp(argv[2], "h2") ? gk_source_h2(d, plain) : gk_source(d, !strcmp(argv[2], "64"), plain);
    if (!s) return 1;
    fputs(s, stdout);
    free(s);
    return 0;
}
C
gcc -std=c11 -Wall -Wextra -I"$top" -o "$tmp/emit" "$tmp/emit.c" || { bad "the kernel text emitter does not build"; exit 1; }

# the body of one kernel in an AMDGPU assembly listing (from its label to s_endpgm)
body() { awk -v k="$2" '$0 ~ "^"k":" {on=1} on {print} on && /s_endpgm/ {exit}' "$1"; }

# hipRTC puts the HIP device built-ins (threadIdx, __syncthreads, __barrier ...) in front of every program; offline that is hip_runtime.h
hip_cc()  { "$CL" -x hip --offload-arch="$GFX" --cuda-device-only -nogpulib --rocm-path="$ROCM" -I"$ROCM/include" -include hip/hip_runtime.h -O3 -S -Wno-unused-command-line-argument "$@"; }
ocl_cc()  { "$CL" -x cl -cl-std=CL2.0 -target amdgcn-amd-amdhsa -mcpu="$GFX" -Xclang -finclude-default-header -O3 -S "$@"; }

echo "== $GFX, HIP (the text hipRTC builds; HIP headers of $ROCM, -O3)"
for what in 32 64 h2; do
    for plain in 0 1; do
        for w64 in 1 0; do
            [ "$what" = 64 ] && [ $w64 = 1 ] && continue        # FP64 is never built 64 wide (gpuburn_rt.c)
            opt=(); [ $w64 = 1 ] && opt=(-mwavefrontsize64)
            tag="HIP $what plain=$plain wave64=$w64"
            "$tmp/emit" hip "$what" $plain > "$tmp/k.hip"
            if hip_cc "${opt[@]}" -o "$tmp/k.s" "$tmp/k.hip" 2>"$tmp/err"; then ok "$tag: compiles"
            else bad "$tag: does not compile: $(head -5 "$tmp/err")"; continue; fi
            if [ "$what" = h2 ]; then
                b=$(body "$tmp/k.s" fma_h2)
                pk=$(grep -c 'v_pk_fma_f16' <<<"$b"); sc=$(grep -cE 'v_fma_f16|v_fmac_f16' <<<"$b")
                [ "$pk" -gt 0 ] && [ "$sc" = 0 ] && ok "$tag: fma_h2 uses the packed v_pk_fma_f16 ($pk), no one-value-at-a-time FP16 multiply-add" \
                    || bad "$tag: fma_h2 v_pk_fma_f16 $pk, v_fma_f16 / v_fmac_f16 $sc"
            elif [ "$what" = 32 ] && [ $plain = 0 ]; then
                b=$(body "$tmp/k.s" fma_r)
                info "$tag: fma_r v_dual_fmac_f32 $(grep -c 'v_dual_fmac_f32' <<<"$b"), v_fma_f32 / v_fmac_f32 $(grep -cE 'v_fmac?_f32' <<<"$b"), v_pk_fma_f32 $(grep -c 'v_pk_fma_f32' <<<"$b"); wave size $(grep -m1 -oE '\.wavefront_size: *[0-9]+' "$tmp/k.s" | grep -o '[0-9]*$')"
            fi
        done
    done
done

echo "== $GFX, OpenCL (the text ROCm's OpenCL compiler builds; OpenCL C 2.0, -O3)"
for what in 32 64 h2; do
    for plain in 0 1; do
        for w64 in 1 0; do
            [ "$what" = 64 ] && [ $w64 = 1 ] && continue
            opt=(); [ $w64 = 1 ] && opt=(-mwavefrontsize64)
            tag="OpenCL $what plain=$plain wave64=$w64"
            "$tmp/emit" cl "$what" $plain > "$tmp/k.cl"
            if ocl_cc "${opt[@]}" -o "$tmp/k.s" "$tmp/k.cl" 2>"$tmp/err"; then ok "$tag: compiles"
            else bad "$tag: does not compile: $(head -5 "$tmp/err")"; continue; fi
            if [ "$what" = h2 ]; then
                b=$(body "$tmp/k.s" fma_h2)
                pk=$(grep -c 'v_pk_fma_f16' <<<"$b"); sc=$(grep -cE 'v_fma_f16|v_fmac_f16' <<<"$b")
                [ "$pk" -gt 0 ] && [ "$sc" = 0 ] && ok "$tag: fma_h2 uses the packed v_pk_fma_f16 ($pk), no one-value-at-a-time FP16 multiply-add" \
                    || bad "$tag: fma_h2 v_pk_fma_f16 $pk, v_fma_f16 / v_fmac_f16 $sc"
            fi
        done
    done
done

echo "== the built-in CUDA PTX for FP16 (gpu_kernels_ptx.inc)"
cat > "$tmp/ptx.c" <<'C'
#include <stdio.h>
#include "gpu_kernels_ptx.inc"
int main(void) { fputs(gk_ptx_fp16, stdout); return 0; }
C
if gcc -I"$top" -o "$tmp/ptx" "$tmp/ptx.c" 2>"$tmp/err"; then
    "$tmp/ptx" > "$tmp/h2.ptx"
    grep -qx '.target sm_53' "$tmp/h2.ptx" && ok "gk_ptx_fp16: .target sm_53" || bad "gk_ptx_fp16 target: $(grep '^\.target' "$tmp/h2.ptx")"
    n=$(grep -c 'fma\.rn\.f16x2' "$tmp/h2.ptx"); [ "$n" -gt 0 ] && ok "gk_ptx_fp16: fma_h2 uses fma.rn.f16x2 ($n)" || bad "gk_ptx_fp16: no fma.rn.f16x2"
    grep -qE '^\s*fma\.rn\.f16\s' "$tmp/h2.ptx" && bad "gk_ptx_fp16: a one-value fma.rn.f16" || ok "gk_ptx_fp16: no one-value fma.rn.f16"
else bad "gpu_kernels_ptx.inc has no gk_ptx_fp16: $(head -3 "$tmp/err")"; fi

[ $fail = 0 ] && echo "gpu-isa-check: all ok ($GFX)" || echo "gpu-isa-check: SOME FAILED ($GFX)"
exit $fail
