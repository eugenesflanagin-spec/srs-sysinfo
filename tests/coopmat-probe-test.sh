#!/usr/bin/env bash
# tests/coopmat-probe-test.sh - 4.2 part B, task 1: the toolchain gate for the Vulkan matrix-unit row.
# Proves that glslangValidator, the Vulkan loader and lavapipe run a GL_KHR_cooperative_matrix kernel with SRS's own
# rules (vulkan1.1 target, spec-constant shape and local size, the full-subgroups flag, 2-D dispatch, FP32 sums
# converted to FP16 outside the coopmat, gpu_fill.h pattern A) and return an exact result. It stays in the suite, so
# it fails clearly if a Mesa update drops the extension from lavapipe.
#
#   tests/coopmat-probe-test.sh
#
# SAFETY: lavapipe only (VK_DRIVER_FILES / VK_ICD_FILENAMES point at the lvp ICD file); the probe refuses to run on
# any device that is not llvmpipe. Run it through nogpu.sh as well when in doubt.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
LVP=${LVP_ICD:-/usr/share/vulkan/icd.d/lvp_icd.x86_64.json}
[ -r "$LVP" ] || { echo "SKIP: no lavapipe ICD ($LVP) - install vulkan-swrast"; exit 0; }
command -v glslangValidator >/dev/null || { echo "SKIP: glslangValidator not installed"; exit 0; }
[ -r /usr/include/vulkan/vulkan_core.h ] || { echo "SKIP: no vulkan/vulkan_core.h (install vulkan-headers)"; exit 0; }
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
export VK_DRIVER_FILES=$LVP VK_ICD_FILENAMES=$LVP VK_LOADER_LAYERS_DISABLE='~implicit~' DISABLE_MANGOHUD=1 LP_NUM_THREADS=2
unset OCL_ICD_FILENAMES OPENCL_VENDOR_PATH VK_ADD_DRIVER_FILES VK_ADD_LAYER_PATH VK_LAYER_PATH
unset VK_LOADER_DRIVERS_DISABLE   # a PC that hides lavapipe from its own programs (environment.d) must not hide it from this test
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

echo "== build the shader (as shaders/gpu/build.sh does) and the probe"
if glslangValidator -V --target-env vulkan1.1 -o "$TMP/probe.spv" "$SRC/tests/coopmat_probe.comp" >"$TMP/glsl.log" 2>&1; then ok "coopmat_probe.comp compiles (vulkan1.1)"
else cat "$TMP/glsl.log"; bad "coopmat_probe.comp does not compile"; exit 1; fi
if command -v spirv-val >/dev/null; then
    spirv-val --target-env vulkan1.1 "$TMP/probe.spv" && ok "spirv-val accepts it" || bad "spirv-val rejects it"
else echo "  skip  spirv-val not installed"; fi
if gcc -std=c11 -Wall -Wextra -I"$SRC" -o "$TMP/probe" "$SRC/tests/coopmat_probe.c" -ldl 2>"$TMP/cc.log"; then ok "coopmat_probe.c builds without warnings"
else cat "$TMP/cc.log"; bad "coopmat_probe.c does not build"; exit 1; fi
[ -s "$TMP/cc.log" ] && { cat "$TMP/cc.log"; bad "compiler warnings"; }
P=$TMP/probe

echo "== run it on lavapipe"
out=$("$P" "$TMP/probe.spv" 64 2>&1)
grep -q '^REFUSED' <<<"$out" && bad "a device that is not llvmpipe was seen"
grep -qE '^SHAPE\|8\|8\|8\|0\|0\|1\|1\|3\|0$' <<<"$out" && ok "lavapipe offers 8x8x8 FP16 x FP16 -> FP32 at subgroup scope" || bad "shape list: $out"
grep -q '^PICK|8|8|8$' <<<"$out" && ok "picked 8x8x8" || bad "pick: $out"
grep -q '^RESULT|64|wrong=0$' <<<"$out" && ok "64 x 64 exact" || bad "64: $out"
grep -q '^PIN|[01]|sg=[0-9]' <<<"$out" && ok "$(grep '^PIN|' <<<"$out")" || bad "no PIN line: $out"
out=$("$P" "$TMP/probe.spv" 128 2>&1); grep -q '^RESULT|128|wrong=0$' <<<"$out" && ok "128 x 128 exact (2-D grid)" || bad "128: $out"
if ls /usr/share/vulkan/explicit_layer.d/*khronos_validation* >/dev/null 2>&1; then
  out=$(VK_LOADER_LAYERS_ENABLE='*validation*' "$P" "$TMP/probe.spv" 64 2>&1)
  grep -q 'Validation Error' <<<"$out" && bad "validation layer: $(grep -m2 'Validation Error' -A2 <<<"$out")" || ok "no validation errors (full subgroups flag, features enabled)"
  grep -q '^RESULT|64|wrong=0$' <<<"$out" || bad "64 under validation: $out"
else echo "  skip  no Khronos validation layer"; fi
out=$("$P" "$TMP/probe.spv" 64 --spoil 2>&1); grep -qE '^RESULT\|64\|wrong=[1-9]' <<<"$out" && ok "the host check catches a spoiled value" || bad "spoil: $out"

[ $fail = 0 ] && echo "coopmat-probe-test: all ok" || echo "coopmat-probe-test: FAILED"
exit $fail
