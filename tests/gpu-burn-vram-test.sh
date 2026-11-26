#!/usr/bin/env bash
# tests/gpu-burn-vram-test.sh - GPU Burnin's VRAM pattern load (SRS 3.0, "gpu-burn --load vram"): its options (no GPU at
# all), then on LAVAPIPE ONLY (Mesa's CPU renderer) two runs of 5 s: one that must pass with a bandwidth from its probe,
# and one with known wrong values put into the "video memory" (test switch SRS_TEST_VRAM_WRONG=3, honoured only with
# SRS_TESTING=1 on a software renderer) that must FAIL with exactly those 3 wrong values - the load checks every value it
# reads back.
#
#   tests/gpu-burn-vram-test.sh SYSREPORT-SEARCH      (make test-vram-load passes the path)
#
# SAFETY: Vulkan sees ONLY lavapipe (VK_DRIVER_FILES / VK_ICD_FILENAMES), at most 2 threads (LP_NUM_THREADS=2), nice 19,
# SRS_GPU_SOFTWARE_ONLY=1 refuses any device that is not a software renderer, and the HIP / CUDA / OpenCL libraries point
# at files that do not exist; LD_DEBUG=libs proves no real GPU library was loaded. A lavapipe "video memory" is the PC's
# RAM: the load fills 32 MiB there (its fixed size on a software renderer). Throw-away HOME and XDG folders (GPU Burnin
# saves its report and a history line there). SRS_TEST_SKIP_LAVAPIPE=1 skips the two runs.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRS=${1:-}
[ -x "$SRS" ] || { echo "usage: $0 SYSREPORT-SEARCH"; exit 2; }
TMP=$(mktemp -d "${TMPDIR:-/tmp}/srsl.XXXXXX") || exit 2
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
js() { python3 -I -c 'import json,sys
d = json.loads(open(sys.argv[1], "rb").read().decode("utf-8", "strict"))
sys.exit(0 if eval(sys.argv[2]) else 1)' "$1" "$2" 2>/dev/null; }
NOGPU="VK_DRIVER_FILES=/nonexistent/icd.json VK_ICD_FILENAMES=/nonexistent/icd.json SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_HIP_LIB=/nonexistent/libamdhip64.so SRS_OPENCL_LIB=/nonexistent/libOpenCL.so"

echo "== the options (no GPU is opened: these are refused before anything starts)"
env $NOGPU nice -n 19 "$SRS" gpu-burn --load vram --backend hip --yes --json >"$TMP/o1" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "Vulkan back end only" "$TMP/o1" && ok "--load vram --backend hip: refused (exit 2), the VRAM pattern load is Vulkan only" || { bad "hip taken: exit $rc"; cat "$TMP/o1"; }
env $NOGPU nice -n 19 "$SRS" gpu-burn --load vram --fp64 --yes --json >"$TMP/o2" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "compute load" "$TMP/o2" && ok "--load vram --fp64: refused (the VRAM load has no precision)" || { bad "fp64 taken: exit $rc"; cat "$TMP/o2"; }
env $NOGPU nice -n 19 "$SRS" gpu-burn --load memory --yes --json >"$TMP/o3" 2>&1; rc=$?
[ $rc = 2 ] && grep -q "compute, vram" "$TMP/o3" && ok "--load memory: refused (valid: compute, vram)" || { bad "unknown load: exit $rc"; cat "$TMP/o3"; }
nice -n 19 "$SRS" gpu-burn --help >"$TMP/h" 2>&1
grep -q -- "--load L" "$TMP/h" && grep -q "VRAM pattern (checked)" "$TMP/h" && ok "gpu-burn --help names the VRAM pattern load" || { bad "help"; cat "$TMP/h"; }

echo "== on lavapipe: two runs of 5 s, 2 threads, nice 19 (the whole GPU budget of this test)"
LVP=/usr/share/vulkan/icd.d/lvp_icd.x86_64.json
if [ "${SRS_TEST_SKIP_LAVAPIPE:-0}" = 1 ]; then
    echo "  skip  SRS_TEST_SKIP_LAVAPIPE=1"
elif [ ! -f "$LVP" ]; then
    echo "  skip  no lavapipe ICD ($LVP)"
else
    lvp() {   # lvp NAME [VAR=VALUE ...]: one run of 5 s on lavapipe
        local name=$1; shift
        env "$@" VK_DRIVER_FILES=$LVP VK_ICD_FILENAMES=$LVP VK_LOADER_LAYERS_DISABLE='~implicit~' DISABLE_MANGOHUD=1 LP_NUM_THREADS=2 \
            SRS_GPU_SOFTWARE_ONLY=1 SRS_TESTING=1 \
            SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_CUDA_RTC=/nonexistent/libnvrtc.so SRS_HIP_LIB=/nonexistent/libamdhip64.so SRS_HIP_BLAS=/nonexistent \
            SRS_OPENCL_LIB=/nonexistent/libOpenCL.so SRS_CLBLAST_LIB=/nonexistent/libclblast.so LD_DEBUG=libs LD_DEBUG_OUTPUT="$TMP/ld.$name" \
            timeout 60 nice -n 19 "$SRS" gpu-burn --load vram --seconds 5 --backend vulkan --yes --json >"$TMP/$name.json" 2>"$TMP/$name.err"
    }
    lvp pass
    rc=$?
    if [ $rc = 0 ] && js "$TMP/pass.json" 'd["result"] == "pass" and d["load"] == "vram" and d["errors"] == 0 and d["bandwidth_gbs"] > 0 and d["probe_mb"] == 4 and d["probe_runs"] == 7 and d["fill_mb"] == 32 and d["iterations"] >= 2 and d["pattern_gbs_avg"] > 0'; then
        ok "a clean run: PASS, 0 wrong values in $(python3 -I -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["iterations"], "checked parts of", int(d["fill_mb"]), "MiB, bandwidth", d["bandwidth_gbs"], "GB/s (median of", d["probe_runs"], "copies of", d["probe_mb"], "MiB)")' "$TMP/pass.json")"
    else bad "the clean run: exit $rc"; cat "$TMP/pass.json"; tail -5 "$TMP/pass.err"; fi
    js "$TMP/pass.json" '"llvmpipe" in d["device"] and d["devices"][0]["bandwidth_gbs"] > 0' && ok "  ... on llvmpipe (lavapipe), the device's own bandwidth in the JSON" || { bad "  ... device"; cat "$TMP/pass.json"; }
    grep -q "VRAM pattern" "$HOME/.cache/srs/bench-gpuburn.txt" 2>/dev/null && grep -q "Bandwidth" "$HOME/.cache/srs/bench-gpuburn.txt" && grep -q "Wrong values" "$HOME/.cache/srs/bench-gpuburn.txt" \
        && ok "  ... the saved report is the VRAM pattern's (wrong values, the fill, the bandwidth)" || { bad "  ... report"; head -30 "$HOME/.cache/srs/bench-gpuburn.txt" 2>&1; }
    lvp wrong SRS_TEST_VRAM_WRONG=3
    rc=$?
    if [ $rc = 11 ] && js "$TMP/wrong.json" 'd["result"] == "fail" and d["errors"] == 3 and d["end"] == "compute-errors" and d["load"] == "vram"'; then
        ok "THREE KNOWN WRONG VALUES put into the filled memory: the load FAILS (exit 11) and counts exactly 3"
    else bad "the forced wrong values: exit $rc"; cat "$TMP/wrong.json"; tail -5 "$TMP/wrong.err"; fi
    [ "$(grep -c 'load=vram' "$HOME/.cache/srs/bench-history.tsv" 2>/dev/null)" = 2 ] && grep 'load=vram' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -q "FAIL 3 wrong values" \
        && ok "  ... both history lines name the VRAM load; the second says FAIL 3 wrong values" || { bad "  ... history"; tail -3 "$HOME/.cache/srs/bench-history.tsv" 2>&1; }
    if cat "$TMP"/ld.* 2>/dev/null | grep "calling init" | grep -Eq 'libvulkan_radeon|libvulkan_intel|libvulkan_nouveau|libamdhip64|libcuda\.so|libnvcuda|libOpenCL|libamdocl|libnvidia|libhsa-runtime|libRusticl|libpocl|zluda'; then
        bad "  ... a real GPU library was loaded"
    else ok "  ... no real GPU library was loaded (LD_DEBUG=libs of both runs)"; fi
fi
[ $fail = 0 ] && echo "gpu-burn-vram-test: all ok" || echo "gpu-burn-vram-test: FAILED"
exit $fail
