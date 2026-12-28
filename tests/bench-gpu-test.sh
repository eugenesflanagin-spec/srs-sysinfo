#!/usr/bin/env bash
# tests/bench-gpu-test.sh - correctness test for the GPU Benchmarks: GPU compute (bench_gpu.c), GPU Burnin
# (bench_gpuburn.c) and GPU Compute comparison (bench_gpucompare.c) with the shared Vulkan layer and the
# HIP / CUDA / OpenCL back ends.
#
#   tests/bench-gpu-test.sh [SYSREPORT-SEARCH]   (VERBOSE=1 also prints the rendered results)
#   With the path of a built sysreport-search (make test-bench passes it) the command-line checks run too.
#
# SAFETY: this test never touches a real GPU. Vulkan runs ONLY on lavapipe (the Mesa software renderer):
# VK_DRIVER_FILES and VK_ICD_FILENAMES point at the lvp ICD file, the engines are asked for software
# renderers only, and the test program refuses to dispatch anything unless every Vulkan device it sees is
# llvmpipe. HIP, CUDA and OpenCL are NOT started: only dlopen + dlsym (symbol binding) and the
# "library missing" / "no platform" paths are exercised (SRS_HIP_LIB / SRS_CUDA_LIB / SRS_OPENCL_LIB point
# at a library that does not exist; OCL_ICD_VENDORS points at an empty folder).
# Tiny sizes, a few seconds in all, 2 lavapipe threads. Results go to a throw-away HOME, with a private runtime folder (tests/private-runtime.sh).
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
LVP=${LVP_ICD:-/usr/share/vulkan/icd.d/lvp_icd.x86_64.json}
[ -r "$LVP" ] || { echo "SKIP: no lavapipe ICD ($LVP) - install vulkan-swrast"; exit 0; }
export HOME=$TMP/home XDG_CONFIG_HOME=$TMP/home/.config XDG_CACHE_HOME=$TMP/home/.cache XDG_DATA_HOME=$TMP/home/.local/share XDG_STATE_HOME=$TMP/home/.local/state
. "$SRC/tests/private-runtime.sh" "$TMP"   # 3.0: a private runtime folder (SRS's bench.lock never in the real /run/user/UID/srs)
mkdir -p "$HOME"
export VK_DRIVER_FILES=$LVP VK_ICD_FILENAMES=$LVP VK_LOADER_LAYERS_DISABLE='~implicit~' DISABLE_MANGOHUD=1 LP_NUM_THREADS=2 SRS_GPU_SOFTWARE_ONLY=1
unset OCL_ICD_FILENAMES OPENCL_VENDOR_PATH VK_ADD_DRIVER_FILES VK_ADD_LAYER_PATH VK_LAYER_PATH
unset VK_LOADER_DRIVERS_DISABLE   # 4.1: a PC that hides lavapipe from its own programs (environment.d) must not hide it from this test
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }
show() { [ -n "${VERBOSE:-}" ] && printf '%s\n' "$1"; return 0; }

echo "== cooperative-matrix shape choice and layout (unit)"
if gcc -std=c11 -Wall -Wextra -D_DEFAULT_SOURCE -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$SRC" -o "$TMP/coopmat-unit" "$SRC/tests/gpu_coopmat_unit.c" -lm 2>"$TMP/cmu.log"; then
    ok "gpu_coopmat_unit.c builds without warnings"
    [ -s "$TMP/cmu.log" ] && { cat "$TMP/cmu.log"; bad "gpu_coopmat_unit.c compiler warnings"; }
    if ASAN_OPTIONS=verify_asan_link_order=0:abort_on_error=1:detect_leaks=1 "$TMP/coopmat-unit" >"$TMP/cmu.out" 2>&1; then ok "$(tail -1 "$TMP/cmu.out")"
    else grep -v '^  ok' "$TMP/cmu.out"; bad "gpu_coopmat_unit failed"; fi
else cat "$TMP/cmu.log"; bad "gpu_coopmat_unit.c does not build"; fi

echo "== layout of the Vulkan types against the real header, 64-bit and 32-bit"
for m in -m64 -m32; do
    if gcc $m -std=c11 -Wall -Wextra -D_DEFAULT_SOURCE -DGVK_LAYOUT_CHECK -fsyntax-only -I"$SRC" "$SRC/gpu_vk.c" 2>"$TMP/lay.log"; then ok "gpu_vk.c layout ($m)"
    elif grep -q "bits/\|gnu/stubs\|No such file" "$TMP/lay.log"; then echo "  skip  $m (no 32-bit headers)"
    else cat "$TMP/lay.log"; bad "layout check ($m)"; fi
done

echo "== shaders are up to date"
if command -v glslangValidator >/dev/null; then "$SRC/shaders/gpu/build.sh" --check >/dev/null && ok "bench_gpu_spv.inc matches shaders/gpu/*.comp" || bad "bench_gpu_spv.inc is stale"
else echo "  skip  glslangValidator not installed"; fi

echo "== build the test program (address + undefined sanitizers on the GPU files)"
cat > "$TMP/harness.c" <<'C'
#define _GNU_SOURCE
#include "bench_gpu.h"
#include "bench_gpuburn.h"
#include "bench_gpucompare.h"
#include "burner.h"
#include "gpu_vk.h"
#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static volatile int cancel;
static void *stopper(void *p) { struct timespec d = { 0, (long)(size_t)p }; nanosleep(&d, NULL); cancel = 1; return NULL; }
static int live;
static void burn_cb(const gpuburn_snap *s, void *u) { (void)u; live++; if (live == 1) printf("LIVE|%d|%.1f\n", s->ndev, s->total); }

/* refuse to go on unless every Vulkan device is the software renderer */
static void only_lavapipe(void)
{
    gpu_dev d[GPU_MAXDEV];
    char why[200];
    int n = gpu_list(d, GPU_MAXDEV, why, sizeof why), i;
    if (n < 1) { printf("NODEV|%s\n", why); exit(3); }
    for (i = 0; i < n; i++)
        if (d[i].dtype != GPU_CPU || !strstr(d[i].name, "llvmpipe")) { printf("REFUSED|%s is not lavapipe\n", d[i].name); exit(4); }
}

int main(int argc, char **argv)
{
    const char *m = argc > 1 ? argv[1] : "";
    srs_out o;
    char why[300] = "";
    int rc, i;
    pthread_t t;
    so_text_init(&o, stdout);
    if (!strcmp(m, "novulkan")) {
        rc = gpu_available(why, sizeof why);
        printf("AVAIL|%d|%s\n", rc, why);
        { gpu_cfg c; gpu_cfg_default(&c); rc = bench_gpu(&c, NULL, NULL, why, sizeof why); printf("RC|%d|%s\n", rc, why); }
        return 0;
    }
    if (!strcmp(m, "nodevice")) {
        gpu_dev d[4];
        rc = gpu_list(d, 4, why, sizeof why);
        printf("LIST|%d|%s\n", rc, why);
        { gpu_cfg c; gpu_cfg_default(&c); rc = bench_gpu(&c, NULL, NULL, why, sizeof why); printf("RC|%d|%s\n", rc, why); }
        return 0;
    }
    if (!strcmp(m, "bind")) {   /* dlopen + dlsym only, nothing is started */
        for (i = GB_HIP; i < GB_N; i++) {
            char d[300];
            rc = gb_bind_check(i, d, sizeof d);
            printf("BIND|%s|%d|%s\n", gb_id[i], rc, d);
        }
        return 0;
    }
    if (!strcmp(m, "missing")) {   /* HIP, CUDA, OpenCL libraries missing: the table says so */
        gpucmp_cfg c;
        gpucmp_result *r = calloc(1, sizeof *r);
        gpucmp_cfg_default(&c);
        c.backends = (1u << GB_HIP) | (1u << GB_CUDA) | (1u << GB_OPENCL);
        rc = bench_gpucompare(&c, r, &o, NULL, why, sizeof why);
        printf("RC|%d|%s|cols=%d\n", rc, why, r->ncol);
        for (i = 0; i < r->ncol; i++) printf("COL|%s|shown=%d|%s\n", r->col[i].info.label, r->col[i].shown, r->col[i].hint);
        { gpuburn_cfg b; gpuburn_cfg_default(&b); b.backend = GB_HIP; b.seconds = 1; rc = bench_gpuburn(&b, NULL, NULL, why, sizeof why); printf("BURN|%d|%s\n", rc, why); }
        { gpuburn_cfg b; gpuburn_cfg_default(&b); b.backend = GB_OPENCL; b.seconds = 1; rc = bench_gpuburn(&b, NULL, NULL, why, sizeof why); printf("BURN|%d|%s\n", rc, why); }
        return 0;
    }
    if (!strcmp(m, "oclempty")) {   /* an OpenCL loader with no platforms registered (OCL_ICD_VENDORS = empty folder) */
        gb_info l[4];
        rc = gb_opencl.list(l, 4, why, sizeof why);
        printf("OCL|%d|%s\n", rc, why);
        return 0;
    }
    if (!strcmp(m, "cpuburn")) {   /* the CPU burner refuses while a GPU test holds the claim (one CPU only, stopped at once if it starts) */
        const char *who = NULL;
        burn_cfg b;
        burn_cfg_default(&b);
        for (i = 0; i < b.ncpu; i++) b.enabled[i] = i == 0;
        b.burn_s = 1;
        if (!gpu_claim("GPU Burnin", &who)) { printf("CLAIM|failed\n"); return 1; }
        rc = burn_start(&b);
        if (rc == 0) burn_stop();
        gpu_release();
        printf("CPUBURN|%d\n", rc);
        { burn_status st; burn_tick(&st); printf("CPUSTATUS|%s\n", st.status); }
        gpu_claim_hung();   /* after a driver call that never came back */
        { char t[200]; const char *w2 = NULL; if (gpu_claim("GPU Benchmark", &w2)) printf("HUNG|claimed\n"); else { gpu_claim_text(w2, t, sizeof t); printf("HUNGTEXT|%s\n", t); } }
        rc = burn_start(&b);
        { burn_status st; burn_tick(&st); printf("HUNGBURN|%d|%s\n", rc, st.status); }
        gpu_release();
        return 0;
    }
    only_lavapipe();
    if (!strcmp(m, "list")) { printf("LAVAPIPE|ok\n"); return 0; }
    if (!strcmp(m, "nocpu")) {   /* outside the test mode a software renderer is never burned: refused before anything is opened */
        gpuburn_cfg c;
        int dv[3] = { GPUBURN_ALL, -1, 0 };
        for (i = 0; i < 3; i++) {
            gpuburn_cfg_default(&c);
            c.backend = GB_VULKAN; c.device = dv[i]; c.software_only = 0; c.seconds = 1; c.n_max = 64;
            rc = bench_gpuburn(&c, NULL, NULL, why, sizeof why);
            printf("NOCPU|%d|%s\n", rc, why);
        }
        return 0;
    }
    if (!strcmp(m, "bench") || !strcmp(m, "benchstop") || !strcmp(m, "benchfp16s")) {
        gpu_cfg c;
        gpu_cfg_default(&c);
        c.software_only = 1; c.seconds = 0.1; c.mem_mib = 2;
        if (!strcmp(m, "benchfp16s")) c.tests = 1u << GT_FP16S;   /* 4.1: the new test alone (--only fp16s) */
        if (!strcmp(m, "benchstop")) pthread_create(&t, NULL, stopper, (void *)(size_t)150000000);
        rc = bench_gpu(&c, &o, &cancel, why, sizeof why);
        if (!strcmp(m, "benchstop")) pthread_join(t, NULL);
        printf("RC|%d|%s\n", rc, why);
        return 0;
    }
    if (!strcmp(m, "burn") || !strcmp(m, "burnstop") || !strcmp(m, "burn64") || !strcmp(m, "burnlimit")) {
        gpuburn_cfg c;
        gpuburn_cfg_default(&c);
        c.backend = GB_VULKAN; c.device = 0; c.software_only = 1; c.seconds = 2; c.n_max = 64; c.cb = burn_cb;
        if (!strcmp(m, "burn64")) c.prec = GP_FP64;
        if (!strcmp(m, "burnstop")) { c.seconds = 30; pthread_create(&t, NULL, stopper, (void *)(size_t)1200000000); }
        rc = bench_gpuburn(&c, &o, &cancel, why, sizeof why);
        if (!strcmp(m, "burnstop")) pthread_join(t, NULL);
        printf("RC|%d|%s|live=%d\n", rc, why, live);
        { gpuburn_cfg d; gpuburn_cfg_default(&d); d.backend = GB_VULKAN; d.software_only = 1; d.seconds = 1; d.n_max = 64;
          if (!strcmp(m, "burnlimit")) { char *a = getenv("SRS_TEST_BURN_NOTHING"); (void)a; }
          rc = bench_gpuburn(&d, NULL, NULL, why, sizeof why); printf("AGAIN|%d|%s\n", rc, why); }
        return 0;
    }
    if (!strcmp(m, "vkgemm")) {   /* 4.1: the Vulkan back end's matrix multiply as the comparison drives it (compare hook, ref_secs, sizes).
                                     4.2: also SRS's own kernel on the matrix units (GV_OWN_MX, MXGEMM lines), so the device is opened the
                                     way GPU Compute opens it (want_mx); NOTE = the back end's note under the column */
        static const struct { int prec; size_t n; int variant; } cs[] = {
            { GP_FP16, 128, GV_OWN }, { GP_FP32, 128, GV_OWN }, { GP_FP32, 1040, GV_OWN },
            { GP_FP16, 64, GV_OWN_MX }, { GP_FP16, 128, GV_OWN_MX }, { GP_FP16, 100, GV_OWN_MX }, { GP_FP16, 1088, GV_OWN_MX }, { GP_FP32, 64, GV_OWN_MX } };
        gb_info l[4];
        gb_ctx *ctx = NULL;
        int n = gb_vulkan.list(l, 4, why, sizeof why), k;
        if (n < 1) { printf("VKOPEN|%s\n", why); return 1; }
        l[0].want_mx = 1;
        if (gb_vulkan.open(&ctx, &l[0], 1, why, sizeof why)) { printf("VKOPEN|%s\n", why); return 1; }
        printf("HOOKS|compare=%d|ref_secs=%d\n", gb_vulkan.compare != NULL, gb_vulkan.ref_secs != NULL);
        gb_vulkan.compare(ctx);
        for (k = 0; k < (int)(sizeof cs / sizeof cs[0]); k++) {
            double work = 0, secs = 0;
            unsigned maxreps = 0;
            long wrong = -1;
            const char *pre = cs[k].variant == GV_OWN_MX ? "MXGEMM" : "GEMM", *pn = cs[k].prec == GP_FP16 ? "fp16" : "fp32";
            rc = gb_vulkan.prep(ctx, GK_GEMM, cs[k].prec, cs[k].variant, cs[k].n, &work, &maxreps);
            if (rc) { printf("%s|%s|%zu|prep=%d|%s\n", pre, pn, cs[k].n, rc, gb_vulkan.error(ctx)); continue; }
            rc = gb_vulkan.run(ctx, 2, &secs, &wrong);
            printf("%s|%s|%zu|run=%d|wrong=%ld|n=%.0f|ref=%.6f|maxreps=%u\n", pre, pn, cs[k].n, rc, wrong, cbrt(work / 2), gb_vulkan.ref_secs(ctx), maxreps);
            gb_vulkan.release(ctx);
            printf("AFTER|ref=%.6f\n", gb_vulkan.ref_secs(ctx));
        }
        { double work = 0; unsigned maxreps = 0; rc = gb_vulkan.prep(ctx, GK_GEMM, GP_FP16, GV_MX, 128, &work, &maxreps); printf("MX|%d|%s\n", rc, gb_vulkan.error(ctx)); }
        printf("NOTE|%s\n", gb_vulkan.note ? gb_vulkan.note(ctx) : "(no note hook)");
        gb_vulkan.close(ctx);
        return 0;
    }
    if (!strcmp(m, "vkcoopmat")) {   /* 4.2: cooperative matrices only when GPU Compute asks (gb_info.want_mx); the layer's own view of it */
        int want;
        for (want = 0; want <= 1; want++) {
            gb_info l[4];
            gb_ctx *ctx = NULL;
            double work = 0;
            unsigned maxreps = 0;
            int n = gb_vulkan.list(l, 4, why, sizeof why);
            if (n < 1) { printf("VKLIST|%s\n", why); return 1; }
            l[0].want_mx = want;
            if (gb_vulkan.open(&ctx, &l[0], 1, why, sizeof why)) { printf("VKOPEN|%s\n", why); return 1; }
            rc = gb_vulkan.prep(ctx, GK_GEMM, GP_FP16, GV_OWN_MX, 64, &work, &maxreps);
            printf("CM|want=%d|prep=%d|%s\n", want, rc, gb_vulkan.error(ctx));
            gb_vulkan.close(ctx);
            if (want) {
                gvk_dev g;
                if (gvk_open_ex(&g, 0, NULL, 1, GVK_OPEN_COOPMAT, why, sizeof why)) { printf("GVKOPEN|%s\n", why); return 1; }
                printf("GVK|coopmat=%d|%ux%ux%u|sg=%u|why=%s\n", g.coopmat, g.cm.m, g.cm.n, g.cm.k, g.mx_sg, g.cm_why);
                gvk_close(&g);
            }
        }
        return 0;
    }
    if (!strcmp(m, "compare") || !strcmp(m, "comparestop") || !strcmp(m, "comparelarge")) {
        gpucmp_cfg c;
        gpucmp_result *r = calloc(1, sizeof *r);
        gpucmp_cfg_default(&c);
        c.backends = 1u << GB_VULKAN; c.software_only = 1; c.tiny = 1; c.seconds = 0.1;
        if (!strcmp(m, "comparelarge")) c.large_n = 4096;   /* 4.2: the large rows too (tiny: 128) */
        if (!strcmp(m, "comparestop")) pthread_create(&t, NULL, stopper, (void *)(size_t)200000000);
        rc = bench_gpucompare(&c, r, &o, &cancel, why, sizeof why);
        if (!strcmp(m, "comparestop")) pthread_join(t, NULL);
        printf("RC|%d|%s|cols=%d\n", rc, why, r->ncol);
        return 0;
    }
    printf("unknown mode %s\n", m);
    return 2;
}
C
SECS=$(make -s -C "$SRC" --no-print-directory --eval 'srs-print-secs:; @echo $(SECS)' srs-print-secs)
GPUSRC="gpu_vk.c gpu_backend.c gpu_rocm.c gpuburn_vk.c gpuburn_rt.c gpuburn_cl.c bench_gpu.c bench_gpuburn.c bench_gpucompare.c"
SAN="-fsanitize=address,undefined -fno-omit-frame-pointer"
CF="-std=c11 -Wall -Wextra -Wno-format-truncation -DSRS_HAVE_SECTIONS -D_DEFAULT_SOURCE -pthread -I$SRC"
: > "$TMP/build.log"
( cd "$SRC" && for f in $GPUSRC; do nice /usr/bin/gcc $CF -O1 -g $SAN -c -o "$TMP/${f%.c}.o" "$f" || exit 1; done ) 2>>"$TMP/build.log"
if [ -f "$TMP/bench_gpucompare.o" ]; then
    ( cd "$SRC" && nice /usr/bin/gcc $CF -O1 $SAN -DSRS_NO_MAIN -o "$TMP/harness" "$TMP/harness.c" core.c cli.c plat_posix.c $(printf '%s\n' $SECS | grep -vE '^(bench_gpu|gpu_vk|gpu_backend|gpu_rocm|gpuburn_)') "$TMP"/gpu_vk.o "$TMP"/gpu_backend.o "$TMP"/gpu_rocm.o "$TMP"/gpuburn_*.o "$TMP"/bench_gpu*.o -lm ) 2>>"$TMP/build.log"
fi
if [ -x "$TMP/harness" ]; then
    grep -E "gpu|bench_gpu.*warning" "$TMP/build.log" | grep -q "warning" && { grep warning "$TMP/build.log" | head; bad "compiler warnings"; } || ok "built, no warnings"
else
    cat "$TMP/build.log" | head -30; bad "test program does not build"; exit 1
fi
export ASAN_OPTIONS=detect_leaks=0 UBSAN_OPTIONS=print_stacktrace=1
H="$TMP/harness"
leftlibs() { grep -c . <<<"$1"; }

echo "== Vulkan loader missing / no device"
out=$(SRS_VULKAN_LIB=/nonexistent/libvulkan.so.9 "$H" novulkan 2>&1)
grep -q '^AVAIL|0|the Vulkan loader' <<<"$out" && ok "gpu_available says the loader is not installed" || bad "AVAIL: $out"
grep -q '^RC|-1|the Vulkan loader' <<<"$out" && ok "bench_gpu: not started, says why" || bad "RC: $out"
out=$(VK_DRIVER_FILES=/nonexistent VK_ICD_FILENAMES=/nonexistent VK_LOADER_DRIVERS_DISABLE="*" "$H" nodevice 2>&1)
grep -q '^LIST|' <<<"$out" && grep -q '^RC|-1|' <<<"$out" && ok "no Vulkan driver: listed 0 / not started" || bad "nodevice: $out"

echo "== HIP, CUDA, OpenCL: libraries missing (nothing is started)"
out=$(SRS_HIP_LIB=/nonexistent/libhip.so SRS_CUDA_LIB=/nonexistent/libcuda.so SRS_OPENCL_LIB=/nonexistent/libOpenCL.so "$H" missing 2>&1); show "$out"
[ "$(grep -c '^COL|.*|shown=0|not installed' <<<"$out")" = 3 ] && ok "three columns, each 'not installed' with a hint" || bad "missing columns: $out"
grep -q "ROCm / HIP.*not installed - install ROCm" <<<"$out" && grep -q "install the NVIDIA driver" <<<"$out" && grep -q "install an OpenCL driver" <<<"$out" && ok "one-line install hints" || bad "hints"
[ "$(grep -c '^BURN|-1|' <<<"$out")" = 2 ] && ok "GPU Burnin with a missing back end: not started, says why" || bad "burn missing: $out"
grep -q "not installed" "$HOME/.cache/srs/bench-gpucompare.txt" && ok "result file says not installed" || bad "no bench-gpucompare.txt"

echo "== OpenCL loader with no platform registered (empty OCL_ICD_VENDORS)"
mkdir -p "$TMP/noicd"
out=$(OCL_ICD_VENDORS="$TMP/noicd" "$H" oclempty 2>&1)
grep -qE '^OCL\|0\|.*no OpenCL platform' <<<"$out" && ok "0 devices, plain-English reason" || bad "oclempty: $out"

echo "== binding of the real libraries (dlopen + dlsym only, no runtime started)"
out=$("$H" bind 2>&1)
while IFS='|' read -r _ id rc detail; do
    case "$rc" in
        0) ok "$id: $detail" ;;
        -1) echo "  skip  $id: not installed on this machine" ;;
        *) bad "$id: $detail" ;;
    esac
done < <(grep '^BIND|' <<<"$out")

echo "== CPU Burnin refuses while a GPU test runs"
out=$("$H" cpuburn 2>&1)
grep -q '^CPUBURN|-1' <<<"$out" && ok "burn_start refused while the GPU claim is held" || bad "cpuburn: $out"
grep -q '^CPUSTATUS|.*not started: GPU Burnin is running' <<<"$out" && ok "CPU Burnin says why it did not start" || bad "cpuburn status: $out"
grep -q '^HUNGTEXT|a GPU call did not return earlier; restart SRS' <<<"$out" && ok "after a hung driver call the next GPU test says to restart SRS" || bad "hung text: $out"
grep -q '^HUNGBURN|-1|.*not started: a GPU call did not return' <<<"$out" && ok "CPU Burnin says the same after a hung driver call" || bad "hung burn: $out"

echo "== lavapipe only"
out=$(VK_LOADER_DEBUG=driver "$H" list 2>&1)
grep -q '^LAVAPIPE|ok' <<<"$out" && ok "every Vulkan device is llvmpipe" || bad "device check: $out"
grep -i "radeon\|radv" <<<"$out" | grep -qi "loading\|found" && bad "a real driver was loaded" || ok "only the lvp driver was loaded"

echo "== GPU Burnin never burns a software renderer outside the test mode"
out=$("$H" nocpu 2>&1)
[ "$(grep -c '^NOCPU|-1|.*software renderer' <<<"$out")" = 3 ] && ok "All GPUs, the default and an explicit pick of llvmpipe: refused" || bad "nocpu: $out"
grep -q "^LIVE" <<<"$out" && bad "nocpu: a run started"

echo "== GPU compute benchmark, all tests, tiny sizes"
t0=$(date +%s.%N)
out=$("$H" bench 2>&1); show "$out"
t1=$(date +%s.%N)
grep -q '^RC|0|' <<<"$out" && ok "return 0 in $(printf '%.1f' "$(echo "$t1 - $t0" | bc)") s" || bad "bench: $(tail -5 <<<"$out")"
for t in "FP32 multiply-add" "INT32 multiply-add" "Video memory read" "Video memory write" "Video memory copy" "Upload" "Download" "Dispatch latency"; do
    grep -q "$t" <<<"$out" && ! grep "$t" <<<"$out" | grep -q "WRONG\|failed" && ok "$t measured" || bad "$t: $(grep "$t" <<<"$out")"
done
grep -q "WRONG RESULT" <<<"$out" && bad "a result was wrong"
# 4.1: FP16 twice - packed pairs (the old fp16, relabelled) and one value at a time (fp16s), right after it, measured or "not supported"
if grep -q "FP16 multiply-add (packed pairs)" <<<"$out" && grep -q "FP16 multiply-add (one value at a time)" <<<"$out"; then
    ok "both FP16 rows present (packed pairs, one value at a time)"
    [ "$(grep -A1 "FP16 multiply-add (packed pairs)" <<<"$out" | tail -1 | grep -c "one value at a time")" = 1 ] && ok "one value at a time is shown right after packed pairs" || bad "FP16 row order"
    grep "FP16 multiply-add" <<<"$out" | grep -q "failed\|WRONG" && bad "an FP16 row failed: $(grep "FP16 multiply-add" <<<"$out")"
    if grep "FP16 multiply-add (packed pairs)" <<<"$out" | grep -q GFLOPS; then
        grep -q "works on packed pairs (two FP16 values per instruction)" <<<"$out" && ok "packed-pairs note shown" || bad "no packed-pairs note"
        grep -q "Radeon RX 7000 and 9000" <<<"$out" && bad "the RDNA3/4 same-rate note was shown for lavapipe" || ok "no RDNA3/4 note on lavapipe"
    else echo "  note  lavapipe has no FP16 here: $(grep "FP16 multiply-add" <<<"$out" | head -1)"; fi
    grep "FP16 multiply-add (one value at a time)" <<<"$out" | grep -q GFLOPS && { grep -q "without pairs (one FP16 value per instruction)" <<<"$out" && ok "one-value-at-a-time note shown" || bad "no fp16s note"; }
else bad "FP16 rows: $(grep "FP16" <<<"$out")"; fi
grep -q "GB/s" <<<"$(grep "FP16 multiply-add" <<<"$out")" && bad "an FP16 row in GB/s"
grep -q "matching SRS builds" <<<"$out" && grep -q "Build" <<<"$out" && ok "result names the build and says to compare alike builds only" || bad "no build line / comparability note"
grep -q "GPU timestamps\|host clock" <<<"$out" && ok "result says how it was timed" || bad "no timing line"
grep -qiE "$(printf 'clea%s-room|ai%sa' n d)" <<<"$out" && bad "forbidden wording in the result"
[ -s "$HOME/.cache/srs/bench-gpu.txt" ] && ok "result file written" || bad "no bench-gpu.txt"
grep -q $'\tgpu\t' "$HOME/.cache/srs/bench-history.tsv" 2>/dev/null && ok "history line added" || bad "no history line"
grep $'\tgpu\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -q "fp16 .*, fp16s .*, fp64 " && ok "history line: fp16 (packed), then fp16s, then fp64" || bad "history ids: $(grep $'\tgpu\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1)"
out=$("$H" benchfp16s 2>&1); show "$out"
grep -q '^RC|0|' <<<"$out" && grep -q "FP16 multiply-add (one value at a time)" <<<"$out" && ! grep -q "FP32 multiply-add\|packed pairs)" <<<"$out" && ok "fp16s alone: only that row" || bad "benchfp16s: $(tail -5 <<<"$out")"
grep -q "works on packed pairs (two FP16" <<<"$out" && bad "packed-pairs note without the packed row"
grep -E "MYPC|$(hostname)" "$HOME/.cache/srs/bench-gpu.txt" >/dev/null 2>&1 && echo "  note  host name appears in the saved file (header line; -save redacts it by default)"
out=$("$H" benchstop 2>&1)
grep -q '^RC|1|' <<<"$out" && grep -q "Stopped before the end" <<<"$out" && ok "Stop: return 1, result says stopped" || bad "benchstop: $(tail -3 <<<"$out")"

echo "== GPU Burnin (Vulkan on lavapipe, 2 s, 64 x 64)"
out=$("$H" burn 2>&1); show "$out"
grep -q '^RC|0|' <<<"$out" && ok "PASS, return 0" || bad "burn: $(tail -5 <<<"$out")"
grep -q "PASS" <<<"$out" && grep -q "0 wrong results found" <<<"$out" && ok "result: PASS with 0 errors" || bad "no PASS / error count"
grep -qE 'live=[1-9]' <<<"$out" && ok "live callback called" || bad "no live callback"
grep -q '^AGAIN|0|' <<<"$out" && ok "the lock was released: a second run started" || bad "second run: $(grep AGAIN <<<"$out")"
grep -q "Highest temperatures" <<<"$out" && ok "sensors line present (values or 'not available')" || bad "no sensors line"
grep -q $'\tgpuburn\t.*PASS' "$HOME/.cache/srs/bench-history.tsv" && ok "history line records PASS and the back end" || bad "no gpuburn history"
grep -q "backend=Vulkan" "$HOME/.cache/srs/bench-history.tsv" && ok "history records the back end" || bad "back end not in history"
out=$("$H" burn64 2>&1)
if grep -q "no FP64\|cannot run that precision" <<<"$out"; then echo "  note  lavapipe reports no FP64 here"; else grep -q '^RC|0|' <<<"$out" && ok "FP64 run passes" || bad "burn64: $(tail -4 <<<"$out")"; fi
t0=$(date +%s)
out=$("$H" burnstop 2>&1)
t1=$(date +%s)
grep -q '^RC|1|' <<<"$out" && [ $((t1 - t0)) -le 8 ] && ok "Stop ended a 30 s run after ~1.2 s" || bad "burnstop: $(tail -3 <<<"$out") ($((t1 - t0)) s)"

echo "== Vulkan back end: matrix multiply as the comparison drives it (4.1: gpu_fill.h patterns, ref_secs, piece cap)"
out=$(SRS_TESTING=1 SRS_TEST_FILL_B=1 "$H" vkgemm 2>&1); show "$out"
grep -q '^HOOKS|compare=1|ref_secs=1' <<<"$out" && ok "Vulkan has the compare and ref_secs hooks" || bad "hooks: $out"
grep -qE '^GEMM\|fp16\|128\|run=0\|wrong=0\|n=128\|ref=0\.[0-9]*[1-9]' <<<"$out" && ok "FP16 128 x 128 with pattern B: exact, reference timed" || bad "fp16 gemm: $(grep 'GEMM|fp16' <<<"$out")"
grep -qE '^GEMM\|fp32\|128\|run=0\|wrong=0\|n=128\|.*maxreps=4096' <<<"$out" && ok "FP32 128 x 128 with pattern B: exact, 4096 reps allowed" || bad "fp32 gemm: $(grep 'GEMM|fp32|128' <<<"$out")"
l=$(grep '^GEMM|fp32|1040|' <<<"$out")
if grep -qE 'run=0\|wrong=0\|n=1040\|' <<<"$l"; then
    ref=$(sed 's/.*ref=\([0-9.]*\).*/\1/' <<<"$l"); mr=$(sed 's/.*maxreps=\([0-9]*\).*/\1/' <<<"$l")
    awk -v r="$ref" -v m="$mr" 'BEGIN { exit !(m >= 1 && m <= 4096 && (m == 1 || m * r * 1.5 <= 0.5 + 1e-9)) }' && ok "1040 x 1040 (above 1024): exact, $mr reps x $ref s x 1.5 within half a second" || bad "piece cap: $l"
else grep -q "prep=1|not run at 1040: one multiply took" <<<"$l" && ok "1040: one multiply slower than half a second on this CPU - not run, says why" || bad "fp32 1040: $l"; fi
[ "$(grep -c '^AFTER|' <<<"$out")" -ge 2 ] && ! grep '^AFTER|' <<<"$out" | grep -vq 'ref=0.000000' && ok "ref_secs is 0 after release" || bad "ref after release: $(grep AFTER <<<"$out")"
grep -q '^MX|1|Vulkan has no vendor library; its matrix-unit row is SRS.s own kernel' <<<"$out" && ok "the vendor-library matrix-unit row on Vulkan points at the own-kernel row" || bad "mx text: $(grep '^MX|' <<<"$out")"
grep -qE '^MXGEMM\|fp16\|128\|run=0\|wrong=0\|' <<<"$out" && ok "matrix units, pattern B (mod 17): exact" || bad "mx pattern B: $(grep 'MXGEMM|fp16|128' <<<"$out")"
out=$(SRS_TESTING=1 SRS_TEST_VK_REF_S=1 "$H" vkgemm 2>&1)
grep -q "^GEMM|fp32|1040|prep=1|not run at 1040: one multiply took 1.00 s here, 1.50 s with SRS's 1.5x safety margin; SRS keeps" <<<"$out" && ok "a multiply slower than half a second (test switch: 1 s): not run, says why" || bad "slow switch: $(grep 'GEMM|fp32|1040' <<<"$out")"
grep -qE '^GEMM\|fp32\|128\|run=0\|wrong=0\|.*maxreps=4096' <<<"$out" && ok "the test switch leaves 1024 and smaller alone" || bad "slow switch at 128: $(grep 'GEMM|fp32|128' <<<"$out")"
grep -q "^MXGEMM|fp16|1088|prep=1|not run at 1088: one multiply took 1.00 s here, 1.50 s with SRS's 1.5x safety margin" <<<"$out" && ok "the 1 s test switch stops 1088 on the matrix units too" || bad "mx slow switch: $(grep 'MXGEMM|fp16|1088' <<<"$out")"
out=$(SRS_TESTING=1 SRS_TEST_VK_REF_S=0.01 "$H" vkgemm 2>&1)
grep -qE '^GEMM\|fp32\|1040\|run=0\|wrong=0\|n=1040\|ref=0\.010000\|maxreps=33$' <<<"$out" && ok "a 10 ms multiply above 1024 (test switch): exact, at most 33 per piece (33 x 10 ms x 1.5 <= 0.5 s)" || bad "piece cap: $(grep 'GEMM|fp32|1040' <<<"$out")"

echo "== Vulkan back end: SRS's own FP16 kernel on the matrix units (4.2: gemm16mx.comp through VK_KHR_cooperative_matrix, GV_OWN_MX)"
out=$(SRS_TESTING=1 "$H" vkgemm 2>&1); show "$out"
grep -qE '^MXGEMM\|fp16\|64\|run=0\|wrong=0\|n=64\|ref=0\.[0-9]*[1-9]' <<<"$out" && ok "matrix units, 64 x 64: exact, reference timed" || bad "mx 64: $(grep 'MXGEMM|fp16|64|' <<<"$out")"
grep -qE '^MXGEMM\|fp16\|128\|run=0\|wrong=0\|n=128\|' <<<"$out" && ok "matrix units, 128 x 128 (4 x 4 workgroups of 32 x 32 at 8x8x8): exact" || bad "mx 128: $(grep 'MXGEMM|fp16|128|' <<<"$out")"
grep -qE '^MXGEMM\|fp16\|100\|run=0\|wrong=0\|n=64\|' <<<"$out" && ok "100 asked: rounded down to 64 (a multiple of the block), reported through the work" || bad "mx 100: $(grep 'MXGEMM|fp16|100' <<<"$out")"
l=$(grep '^MXGEMM|fp16|1088|' <<<"$out")   # above 1024: either within the piece cap, or not run with the reason
if grep -qE 'run=0\|wrong=0\|n=1088\|' <<<"$l"; then ref=$(sed 's/.*ref=\([0-9.]*\).*/\1/' <<<"$l"); mr=$(sed 's/.*maxreps=\([0-9]*\).*/\1/' <<<"$l")
  awk -v r="$ref" -v m="$mr" 'BEGIN { exit !(m >= 1 && m <= 4096 && (m == 1 || m * r * 1.5 <= 0.5 + 1e-9)) }' && ok "1088: exact, $mr reps within half a second (one multiply $ref s)" || bad "mx piece cap: $l"
else grep -q "prep=1|not run at 1088: one multiply took" <<<"$l" && ok "1088: slower than half a second here - not run, says why" || bad "mx 1088: $l"; fi
grep -q "^MXGEMM|fp32|64|prep=1|the matrix-unit rows are FP16 only" <<<"$out" && ok "FP32 on the matrix-unit variant: not available" || bad "mx fp32: $(grep 'MXGEMM|fp32' <<<"$out")"
grep -aqF "On other drivers and cards SRS cannot tell whether the driver uses the matrix units or ordinary vector instructions)" "$H" && ok "a card's note says SRS cannot tell how other drivers run the matrix units (text in the program; lavapipe takes the software note)" || bad "no GB_OWNMX_NOTE_HW text in the harness"
grep -q '^NOTE|FP16 matrix units: SRS.s own kernel through VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in subgroups of 8 (a software renderer: the matrix units are emulated on the CPU)$' <<<"$out" && ok "the note names the shape and the workgroup" || bad "note: $(grep NOTE <<<"$out")"
out=$(SRS_TESTING=1 SRS_TEST_VK_MX_WRONG=1 "$H" vkgemm 2>&1); grep -qE '^MXGEMM\|fp16\|64\|run=0\|wrong=[1-9]' <<<"$out" && ok "a spoiled reference value is counted as wrong (never a speed)" || bad "mx wrong switch: $(grep 'MXGEMM|fp16|64' <<<"$out")"
out=$(SRS_TESTING=1 SRS_TEST_VK_MX_WRONG=ref "$H" vkgemm 2>&1); grep -qE '^MXGEMM\|fp16\|64\|run=0\|wrong=[1-9]' <<<"$out" && ok "a spoiled first result (host copy, device reference right) is caught by the host check (never a speed)" || bad "mx wrong=ref switch: $(grep 'MXGEMM|fp16|64' <<<"$out")"
out=$(SRS_TESTING=1 SRS_TEST_VK_COOPMAT=noshape "$H" vkgemm 2>&1); grep -q '^MXGEMM|fp16|64|prep=1|the driver offers no FP16 matrix-unit shape' <<<"$out" && ok "no shape: not available with the reason (nothing runs on the vector units)" || bad "mx noshape: $(grep 'MXGEMM|fp16|64' <<<"$out")"
if ls /usr/share/vulkan/explicit_layer.d/*khronos_validation* >/dev/null 2>&1; then   # R5: the whole vkgemm mode (the device as GPU Compute opens it) under the Khronos layer
  out=$(SRS_TESTING=1 VK_LOADER_LAYERS_ENABLE='*validation*' "$H" vkgemm 2>&1)
  grep -q 'Validation Error' <<<"$out" && bad "validation layer: $(grep -m2 'Validation Error' -A2 <<<"$out")" || ok "no validation errors with cooperative matrices on (vkgemm: GEMM, matrix units, the checker's atomics)"
  grep -qE '^MXGEMM\|fp16\|128\|run=0\|wrong=0\|n=128\|' <<<"$out" || bad "mx 128 under validation: $(grep 'MXGEMM|fp16|128' <<<"$out")"
else echo "  skip  no Khronos validation layer"; fi

echo "== Vulkan layer: cooperative matrices only when GPU Compute asks (4.2: want_mx, GVK_OPEN_COOPMAT, test switch)"
out=$(SRS_TESTING=1 "$H" vkcoopmat 2>&1); show "$out"
grep -q '^GVK|coopmat=1|8x8x8|sg=8|why=$' <<<"$out" && ok "lavapipe: cooperative matrices on, 8x8x8, subgroups of 8" || bad "gvk: $(grep GVK <<<"$out")"
grep -q "^CM|want=0|prep=1|SRS's matrix-unit kernel runs only in GPU Compute" <<<"$out" && ok "without want_mx (GPU Burnin, GPU Benchmark) nothing new is enabled" || bad "want=0: $(grep 'CM|want=0' <<<"$out")"
grep -q '^CM|want=1|prep=0|' <<<"$out" && ok "with want_mx (GPU Compute) the matrix-unit kernel is prepared" || bad "want=1: $(grep 'CM|want=1' <<<"$out")"
for s in "noext:this Vulkan driver has no VK_KHR_cooperative_matrix" "off:does not offer it for compute shaders" "noshape:the driver offers no FP16 matrix-unit shape" "no16bit:lacks 16-bit storage" "create:the Vulkan driver refused to switch on its cooperative matrices"; do
  out=$(SRS_TESTING=1 SRS_TEST_VK_COOPMAT=${s%%:*} "$H" vkcoopmat 2>&1)
  grep -q "^GVK|coopmat=0|.*why=.*${s#*:}" <<<"$out" && ok "SRS_TEST_VK_COOPMAT=${s%%:*}: not enabled, says why" || bad "${s%%:*}: $(grep GVK <<<"$out")"
  if [ "${s%%:*}" = create ]; then   # 4.2 ruling R3: the device was created again without them - the GPU Compute copy still opened
    grep -q "^CM|want=1|prep=1|${s#*:}" <<<"$out" && ok "create refused: opened again without cooperative matrices, the matrix-unit cell says why" || bad "create: $(grep -E '^(CM|VKOPEN|GVKOPEN)' <<<"$out")"
  fi
done
out=$(SRS_TEST_VK_COOPMAT=noext "$H" vkcoopmat 2>&1); grep -q '^GVK|coopmat=1|' <<<"$out" && ok "the switch needs SRS_TESTING=1" || bad "switch without SRS_TESTING: $(grep GVK <<<"$out")"

echo "== GPU Compute: Vulkan column, tiny sizes"
out=$("$H" compare 2>&1); show "$out"
grep -q '^RC|0|' <<<"$out" && ok "return 0" || bad "compare: $(tail -5 <<<"$out")"
grep -q "FP32 matrix multiply, own kernel" <<<"$out" && grep -q "vendor library" <<<"$out" && ok "own-kernel and library rows present" || bad "rows"
grep -q "not available" <<<"$out" && ok "Vulkan has no library variant: shown as not available" || bad "library row"
grep -q "WRONG RESULT" <<<"$out" && bad "a result was wrong"
grep -q "\*" <<<"$out" && ok "fastest marked" || bad "no fastest marker"
grep -q $'\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" && ok "history line added" || bad "no gpucompare history"
# 4.2: SRS's own FP16 kernel on the matrix units (VK_KHR_cooperative_matrix) is a row of its own, right after the vendor-library one
grep -qE '^FP16 matrix multiply, own kernel, matrix units \(GFLOPS\) +[0-9.]+' <<<"$out" && ok "Vulkan: the own-kernel matrix-unit row has a value" || bad "ownmx row: $(grep 'own kernel, matrix units' <<<"$out")"
l1=$(grep -n '^FP16 matrix multiply, vendor library, matrix units' <<<"$out" | cut -d: -f1); l2=$(grep -n '^FP16 matrix multiply, own kernel, matrix units' <<<"$out" | cut -d: -f1)
[ -n "$l1" ] && [ "$l2" = $((l1 + 1)) ] && ok "it comes right after the vendor-library matrix-unit row" || bad "row order $l1 $l2"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF "how it ran FP16 matrix units: SRS's own kernel through VK_KHR_cooperative_matrix, tiles of 8 x 8 x 8 (FP16 in, FP32 sums), 32 threads per workgroup in subgroups of 8 (a software renderer: the matrix units are emulated on the CPU)" && ok "the Vulkan column's how-it-ran line names the shape and says lavapipe's matrix units are the CPU" || bad "how it ran"
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF "and on Vulkan SRS's own kernel through the driver's cooperative matrices (VK_KHR_cooperative_matrix)" && ok "legend names the Vulkan matrix-unit kernel" || bad "legend"
grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -qE 'gemm16mx [0-9]+ gflops, gemm16ownmx [0-9]+ gflops' && ok "history: gemm16ownmx right after gemm16mx (lavapipe at 64 x 64 may round to 0)" || bad "history key"
out=$(SRS_TESTING=1 SRS_TEST_VK_MX_WRONG=1 "$H" compare 2>&1); grep -q '^FP16 matrix multiply, own kernel, matrix units .*WRONG RESULT' <<<"$out" && grep -q '^RC|2|' <<<"$out" && ok "a wrong matrix-unit result: WRONG RESULT, return 2" || bad "wrong in table"
grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -qP ' WRONG\t' && ok "  ... and the history line's result ends in WRONG" || bad "history WRONG: $(grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1)"
out=$(SRS_TESTING=1 SRS_TEST_VK_COOPMAT=noext "$H" compare 2>&1)
tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -qF "not available FP16 matrix multiply, own kernel, matrix units: this Vulkan driver has no VK_KHR_cooperative_matrix, Vulkan's way to the matrix units" && ok "no extension: the reason under the Vulkan column" || bad "noext reason"

echo "== GPU Compute: Vulkan column with large matrices (4.2: the own-kernel matrix-unit row at the large size; tiny: 128)"
out=$(SRS_TESTING=1 SRS_TEST_GPUCMP_VRAM_MIB=16384 "$H" comparelarge 2>&1); show "$out"
grep -q '^RC|0|' <<<"$out" && ok "return 0" || bad "comparelarge: $(tail -5 <<<"$out")"
grep -qE '^FP16 matrix multiply, own kernel, matrix units, 128 x 128 \(GFLOPS\) +[0-9.]+' <<<"$out" && ok "the own-kernel matrix-unit row at 128 x 128 has a value" || bad "ownmx large: $(grep 'own kernel, matrix units' <<<"$out")"
grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1 | grep -qE ', large 128: .* gemm16mx [0-9]+ gflops, gemm16ownmx [0-9]+ gflops' && ok "history: large 128 ... gemm16mx, gemm16ownmx" || bad "history large key: $(grep -P '\tgpucompare\t' "$HOME/.cache/srs/bench-history.tsv" | tail -1)"
out=$(SRS_TESTING=1 SRS_TEST_GPUCMP_VRAM_MIB=16384 SRS_TEST_VK_COOPMAT=noshape "$H" comparelarge 2>&1); show "$out"
grep -q '^FP16 matrix multiply, own kernel, matrix units (GFLOPS) .*not available' <<<"$out" && grep -q '^FP16 matrix multiply, own kernel, matrix units, 128 x 128 (GFLOPS) .*not available' <<<"$out" \
    && ok "no fitting shape: both own-kernel matrix-unit rows are not available" || bad "noshape rows: $(grep 'own kernel, matrix units' <<<"$out")"
[ "$(tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -oF "offers no FP16 matrix-unit shape" | wc -l)" = 1 ] && ok "  ... and the reason is shown once" || bad "noshape reason count: $(tr '\n' ' ' <<<"$out" | tr -s ' ' | grep -oF "offers no FP16 matrix-unit shape" | wc -l)"
out=$("$H" comparestop 2>&1)
grep -q '^RC|1|' <<<"$out" && ok "Stop: return 1" || bad "comparestop: $(tail -3 <<<"$out")"


BIN=${1:-}
if [ -n "$BIN" ] && [ -x "$BIN" ]; then
echo "== command line: $BIN"
"$BIN" gpu --help | grep -q "usage: sysreport-search gpu" && ok "gpu --help" || bad "gpu --help"
"$BIN" gpu --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "gpu: unknown option -> exit 2, nothing started" || bad "gpu --bogus exit code"
"$BIN" gpu --seconds 99 >/dev/null 2>&1; [ $? = 2 ] && ok "gpu: --seconds out of range -> exit 2" || bad "gpu --seconds 99"
out=$("$BIN" gpu --list 2>&1)
if grep -q . <<<"$out" && ! grep -v llvmpipe <<<"$out" | grep -q '^[0-9]'; then
    ok "gpu --list shows only llvmpipe"
    out=$("$BIN" gpu --seconds 0.1 </dev/null 2>&1); rc=$?
    [ $rc = 2 ] && grep -q "not started" <<<"$out" && grep -q -- "--yes" <<<"$out" && ok "gpu: no terminal and no --yes -> not started, exit 2" || bad "gpu no tty: $rc $out"
    out=$(nice "$BIN" gpu --yes --seconds 0.1 --mem-mib 2 --only fp32,read,latency 2>&1); rc=$?; show "$out"
    [ $rc = 0 ] && grep -q "FP32 multiply-add" <<<"$out" && ok "gpu --yes on lavapipe: exit 0, result printed" || bad "gpu --yes: $rc $(tail -3 <<<"$out")"
    out=$(nice "$BIN" gpu --yes --seconds 0.1 --only fp16s 2>&1); rc=$?; show "$out"
    [ $rc = 0 ] && grep -q "FP16 multiply-add (one value at a time)" <<<"$out" && ok "gpu --only fp16s: exit 0, that row" || bad "gpu --only fp16s: $rc $(tail -3 <<<"$out")"
else
    bad "gpu --list shows a device that is not llvmpipe - the command-line runs are skipped: $out"
fi

"$BIN" gpu-burn --help | grep -q "usage: sysreport-search gpu-burn" && ok "gpu-burn --help" || bad "gpu-burn --help"
"$BIN" gpu-burn --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-burn: unknown option -> exit 2" || bad "gpu-burn --bogus"
"$BIN" gpu-burn --backend metal >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-burn: unknown back end -> exit 2" || bad "gpu-burn --backend metal"
"$BIN" gpu-burn --seconds 0 >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-burn: --seconds 0 -> exit 2" || bad "gpu-burn --seconds 0"
"$BIN" gpu-burn --limit 200 >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-burn: --limit 200 -> exit 2" || bad "gpu-burn --limit 200"
out=$(SRS_HIP_LIB=/nonexistent/libhip.so "$BIN" gpu-burn --backend hip --seconds 1 --yes 2>&1); rc=$?
[ $rc = 2 ] && grep -q "not installed" <<<"$out" && ok "gpu-burn --backend hip with no HIP: not started, says not installed" || bad "gpu-burn hip missing: $rc $out"
out=$("$BIN" gpu-burn --list --backend vulkan 2>&1)
if grep -q "^Vulkan:" <<<"$out" && ! grep '^  [0-9]' <<<"$out" | grep -vq llvmpipe; then
    ok "gpu-burn --list --backend vulkan shows only llvmpipe"
    out=$("$BIN" gpu-burn --backend vulkan --seconds 1 </dev/null 2>&1); rc=$?
    [ $rc = 2 ] && grep -q "not started" <<<"$out" && ok "gpu-burn: no terminal and no --yes -> not started, exit 2" || bad "gpu-burn no tty: $rc $out"
    out=$(nice "$BIN" gpu-burn --backend vulkan --seconds 1 --yes 2>&1); rc=$?; show "$out"
    [ $rc = 0 ] && grep -q "PASS" <<<"$out" && ok "gpu-burn --yes on lavapipe: PASS, exit 0" || bad "gpu-burn --yes: $rc $(tail -4 <<<"$out")"
else
    bad "gpu-burn --list shows a device that is not llvmpipe - the command-line run is skipped: $out"
fi

"$BIN" gpu-compare --help | grep -q "usage: sysreport-search gpu-compare" && ok "gpu-compare --help" || bad "gpu-compare --help"
"$BIN" gpu-compare --help | tr '\n' ' ' | tr -s ' ' | grep -qF "on Vulkan SRS's own kernel" && ok "4.2: gpu-compare --help names SRS's own kernel on Vulkan for the matrix units" || bad "gpu-compare --help: no Vulkan own kernel"
"$BIN" gpu-compare --bogus >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-compare: unknown option -> exit 2" || bad "gpu-compare --bogus"
"$BIN" gpu-compare --backends vulkan,metal >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-compare: unknown back end -> exit 2" || bad "gpu-compare --backends metal"
"$BIN" gpu-compare --seconds 61 >/dev/null 2>&1; [ $? = 2 ] && ok "gpu-compare: --seconds 61 -> exit 2" || bad "gpu-compare --seconds 61"
out=$(SRS_HIP_LIB=/nonexistent/libhip.so "$BIN" gpu-compare --backend hip --yes 2>&1); rc=$?
[ $rc = 2 ] && grep -q "none of the chosen back ends is installed" <<<"$out" && ok "gpu-compare --backend hip with no HIP: not started" || bad "gpu-compare hip missing: $rc $out"
out=$("$BIN" gpu-compare --backends vulkan --seconds 0.1 </dev/null 2>&1); rc=$?
[ $rc = 2 ] && grep -q "not started" <<<"$out" && ok "gpu-compare: no terminal and no --yes -> not started, exit 2" || bad "gpu-compare no tty: $rc $out"
if "$BIN" gpu --list 2>&1 | grep '^[0-9]' | grep -vq llvmpipe; then
    bad "a Vulkan device that is not llvmpipe is visible - gpu-compare run skipped"
else
    out=$(nice "$BIN" gpu-compare --backends vulkan --seconds 0.1 --yes 2>&1); rc=$?; show "$out"
    [ $rc = 0 ] && grep -q "FP32 matrix multiply, own kernel" <<<"$out" && ok "gpu-compare --yes on lavapipe: exit 0, table printed" || bad "gpu-compare --yes: $rc $(tail -4 <<<"$out")"
    grep -q "not installed - not installed" <<<"$out" && bad "doubled 'not installed' wording"
fi
fi

srs_rt_check || fail=1   # the real runtime folder of SRS was not touched
exit $fail
