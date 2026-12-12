#!/usr/bin/env bash
# tests/cuda-libs-test.sh - which CUDA library files SRS may load, and when (gpuburn_rt.c, 3.0 RTM M12).
#
#   tests/cuda-libs-test.sh [SYSREPORT-SEARCH]      (make test-bench runs it; the argument is not needed)
#
# The rule: on a PC without an NVIDIA graphics card SRS never loads NVIDIA's own libcuda, libnvrtc or libcublas; it looks
# each name up as a file first and loads it (by that full path) only when the file is ZLUDA's. Opening GPU Burnin or the
# GPU Compute comparison (available()) loads nothing on such a PC: it only looks. The device list and a run load ZLUDA's
# libcuda (the "CUDA (ZLUDA)" back end the owner uses on purpose). With an NVIDIA card the names load as before.
#
# SAFETY: no real library is looked up or loaded. The harness (tests/cuda_libs_harness.c, gpuburn_rt.c with gpu_rocm.c, which it needs since 4.0) runs with
# SRS_TESTING=1 and SRS_TEST_CUDA_DIRS = made-up folders (the ONLY folders searched then) or SRS_TEST_CUDA_CONF = a made-up
# ld.so.conf (replaces /etc/ld.so.conf and the system folders; LD_LIBRARY_PATH then points at made-up folders), SRS_PCI_SYSFS = a made-up PCI
# tree; the "libraries" are copies of the fake GPU runtime (tests/gpu_stub.c), ZLUDA's ones with ZLUDA's marker added.
# Every run is traced three ways: dl_iterate_phdr in the harness (what is mapped), LD_DEBUG=libs ("calling init" of a
# real GPU library = FAIL) and, when strace is installed, strace -f -e trace=open,openat,openat2: no open of any libcuda /
# libnvcuda / libnvrtc / libcublas file outside this test's folder (this PC has ZLUDA's /usr/lib/libcuda.so.1). The
# stub's own init is checked too: a refused file must never even be initialised.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
set -u
SRC=$(cd "$(dirname "$0")/.." && pwd)
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT
export HOME=$TMP/home
mkdir -p "$HOME"
fail=0
ok()  { printf '  ok    %s\n' "$*"; }
bad() { printf '  FAIL  %s\n' "$*"; fail=1; }

echo "== build the harness and the fake libraries"
if nice -n 15 gcc -std=c11 -Wall -Wextra -Wno-format-truncation -D_GNU_SOURCE -O1 -g -I"$SRC" -o "$TMP/h" "$SRC/tests/cuda_libs_harness.c" "$SRC/gpuburn_rt.c" "$SRC/gpu_rocm.c" "$SRC/gpu_libscan.c" -ldl -lpthread -lm 2>"$TMP/b.log" && [ ! -s "$TMP/b.log" ] &&
   nice -n 15 gcc -O1 -Wall -Wextra -shared -fPIC -fvisibility=hidden -o "$TMP/libgpustub.so" "$SRC/tests/gpu_stub.c" -lm 2>>"$TMP/b.log" && [ ! -s "$TMP/b.log" ]; then ok "harness and stub built, no warnings"
else cat "$TMP/b.log"; bad "does not build cleanly"; exit 1; fi
grep -aqi zluda "$TMP/libgpustub.so" && { bad "the plain stub already carries a ZLUDA name"; exit 1; }
F=$TMP/f   # the made-up folders (no "zluda" in any path: only the file's contents may say ZLUDA)
mkdir -p "$F/nv" "$F/zl" "$F/zlcuda" "$F/junk" "$F/none"
for n in libcuda.so.1 libnvrtc.so.13 libcublas.so.13; do
    cp "$TMP/libgpustub.so" "$F/nv/$n"                                          # NVIDIA's (no ZLUDA name in it)
    cp "$TMP/libgpustub.so" "$F/zl/$n"; printf 'zluda_common\0' >> "$F/zl/$n"    # ZLUDA's (its libraries carry zluda_ names)
done
cp "$F/zl/libcuda.so.1" "$F/zlcuda/libcuda.so.1"                                 # ZLUDA's libcuda alone
printf 'not a library\n' > "$F/junk/libcuda.so.1"                                # not an ELF of ours: the loader would skip it
mk_pci() { mkdir -p "$1/$2"; echo "$3" > "$1/$2/vendor"; echo "$4" > "$1/$2/class"; [ -n "${5:-}" ] && ln -sfn "../../../bus/pci/drivers/$5" "$1/$2/driver"; return 0; }
mk_pci "$TMP/pci-amd" 0000:03:00.0 0x1002 0x030000
mk_pci "$TMP/pci-amd" 0000:03:00.1 0x1002 0x040300
mk_pci "$TMP/pci-amd" 0000:05:00.0 0x10de 0x0c0330          # an NVIDIA USB controller is not a graphics card
mk_pci "$TMP/pci-nv" 0000:01:00.0 0x10de 0x030000 nvidia
mk_pci "$TMP/pci-vfio" 0000:03:00.0 0x1002 0x030000 amdgpu
mk_pci "$TMP/pci-vfio" 0000:01:00.0 0x10de 0x030000 vfio-pci   # an NVIDIA card passed to a virtual machine (triage #38)
# (4.0, release check N6) ZLUDA's device list is itself gated on ROCm on RDNA4 (gpuburn_rt.c rt_list_x): every run gets a made-up /sys
# whose AMD card is RDNA3 (GC 11), so the real /sys of the PC running the test decides nothing; one check below passes a GC 12 tree
mk_gc() { local d="$1/sys/bus/pci/devices/0000:03:00.0"; mkdir -p "$d/ip_discovery/die/0/GC/0"; echo 0x1002 >"$d/vendor"; echo 0x030000 >"$d/class"; echo "$2" >"$d/ip_discovery/die/0/GC/0/major"; }
mk_gc "$TMP/sys-gc11" 11; mk_gc "$TMP/sys-gc12" 12

STRACE=$(command -v strace || true)
REAL='libcuda|libnvcuda|libnvrtc|libcublas|libnvidia|zluda'
# h DIRS PCI MODE [avoid]   sets OUT and LOADED (what the harness had mapped), and checks the traces
n=0
h() {
    n=$((n + 1))
    local pre=()
    [ -n "$STRACE" ] && pre=("$STRACE" -f -qq -e trace=open,openat,openat2 -o "$TMP/st.$n")
    OUT=$(env -i PATH="$PATH" HOME="$HOME" SRS_TESTING=1 SRS_TEST_SYSFS_ROOT="${ROCM_SYS:-$TMP/sys-gc11}" SRS_TEST_CUDA_DIRS="$1" SRS_PCI_SYSFS="$2" STUB_LOG="$TMP/stub.$n" \
          LD_DEBUG=libs LD_DEBUG_OUTPUT="$TMP/ld.$n" ${EXTRA:-} "${pre[@]}" "$TMP/h" "$3" ${4:-} 2>&1)
    LOADED=$(sed -n 's/^LOADED|//p' <<<"$OUT" | sed "s|^$F/||" | LC_ALL=C sort | tr '\n' ' ')
    local real
    real=$(cat "$TMP/ld.$n".* 2>/dev/null | grep "calling init" | grep -iE "$REAL" | grep -v "$F/")
    [ -n "$real" ] && bad "run $n: a real GPU library was initialised: $real"
    if [ -n "$STRACE" ]; then
        real=$(grep -E "$REAL" "$TMP/st.$n" 2>/dev/null | grep -v "$F/\|$TMP/\|\"/nonexistent/")
        [ -n "$real" ] && bad "run $n: a real CUDA library file was opened: $(head -3 <<<"$real")"
    fi
    return 0
}
inits() { cat "$TMP/ld.$n".* 2>/dev/null | grep "calling init" | grep -o "$F/[a-z]*/[a-z.0-9]*" | sed "s|^$F/||" | LC_ALL=C sort -u | tr '\n' ' '; }

echo "== a PC without an NVIDIA card, only NVIDIA's libraries installed"
h "$F/nv" "$TMP/pci-amd" avail
grep -q '^AVAIL|0|not loaded - no NVIDIA graphics card, and NVIDIA.s own libcuda is used only for one (ZLUDA.s on any PC); found: .*f/nv/libcuda.so.1$' <<<"$OUT" \
    && ok "opening the window: CUDA not available, says why (NVIDIA's libcuda, no NVIDIA card)" || bad "avail: $OUT"
[ -z "$LOADED" ] && [ -z "$(inits)" ] && ok "  ... nothing loaded" || bad "  ... loaded: $LOADED / $(inits)"
h "$F/nv" "$TMP/pci-amd" list
grep -q '^LIST|-1|||not loaded - no NVIDIA graphics card' <<<"$OUT" && [ -z "$LOADED" ] && [ -z "$(inits)" ] && ok "the device list (Yes / gpu-burn --list / Auto): refused, nothing loaded" || bad "list: $OUT / $LOADED"
h "$F/nv" "$TMP/pci-amd" probe
grep -q '^PROBE|0|0|0|$' <<<"$OUT" && [ -z "$LOADED" ] && ok "the CUDA toolkit check: no libcuda, nothing loaded" || bad "probe: $OUT / $LOADED"

echo "== a PC without an NVIDIA card, ZLUDA installed (the owner's PC)"
h "$F/zl" "$TMP/pci-amd" avail
grep -q '^AVAIL|1|$' <<<"$OUT" && ok "opening the window: CUDA available (ZLUDA's libcuda found)" || bad "avail: $OUT"
[ -z "$LOADED" ] && [ -z "$(inits)" ] && [ ! -s "$TMP/stub.$n" ] && ok "  ... and NOT loaded: opening a window loads nothing (it is loaded when CUDA is used)" || bad "  ... loaded: $LOADED / $(inits)"
h "$F/zl" "$TMP/pci-amd" list
grep -q '^LIST|[1-9][0-9]*|CUDA (ZLUDA)|.*translated to AMD by ZLUDA; own kernels built in (PTX), NVRTC as fallback|' <<<"$OUT" && ok "the device list: CUDA (ZLUDA), with ZLUDA's NVRTC" || bad "list: $OUT"
[ "$LOADED" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] && [ "$(inits)" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] \
    && ok "  ... ZLUDA's libcuda, libnvrtc and libcublas loaded, by their full paths" || bad "  ... loaded: [$LOADED] init [$(inits)]"
h "$F/zl" "$TMP/pci-amd" probe
grep -q "^PROBE|1|1|1|$F/zl/libcuda.so.1$" <<<"$OUT" && ok "the CUDA toolkit check (when the user asks): ZLUDA, NVRTC found" || bad "probe: $OUT"
# (release check N6) the list itself refuses ZLUDA's CUDA (on ROCm's HIP) with an RDNA4 card in the PC and no choice made: no cuInit,
# the question marked pending - also for a caller that does not gate first (this harness calls gb_cuda.list directly)
ROCM_SYS=$TMP/sys-gc12 h "$F/zl" "$TMP/pci-amd" list
if grep -q '^LIST|-1|||not started (ROCm on RDNA4 needs your choice first); nothing was opened$' <<<"$OUT" && grep -qx 'PENDING|1' <<<"$OUT" \
   && ! grep -q "^cuinit [1-9]" "$TMP/stub.$n" 2>/dev/null; then ok "  ... an RDNA4 card (GC 12) in the PC, no choice: the list refuses before cuInit, the question pending"
else bad "  ... list on GC 12: $OUT / $(cat "$TMP/stub.$n" 2>/dev/null | tr '\n' ' ')"; fi
# the same gate on the other two branches: HIP itself (cuda=0), and the user's choice "skip ROCm" (the AVOID message, nothing pending)
ROCM_SYS=$TMP/sys-gc12 h "$F/zl" "$TMP/pci-amd" hiplist
if grep -q '^LIST|-1|||not started (ROCm on RDNA4 needs your choice first); nothing was opened$' <<<"$OUT" && grep -qx 'PENDING|1' <<<"$OUT" \
   && ! grep -q "^hipinit [1-9]\|^cuinit [1-9]" "$TMP/stub.$n" 2>/dev/null; then ok "  ... the same for HIP's own list (an RDNA4 card, no choice): refused before hipInit, pending"
else bad "  ... hiplist on GC 12: $OUT / $(cat "$TMP/stub.$n" 2>/dev/null | tr '\n' ' ')"; fi
ROCM_SYS=$TMP/sys-gc12 h "$F/zl" "$TMP/pci-amd" list avoid
if grep -q '^LIST|-1|||ROCm on RDNA4 was not used (your choice: skip ROCm)$' <<<"$OUT" && grep -qx 'PENDING|0' <<<"$OUT" && ! grep -q "^cuinit [1-9]" "$TMP/stub.$n" 2>/dev/null; then
    ok "  ... the choice \"skip ROCm\" set: the list says so, nothing opened, no question pending"
else bad "  ... list, skip ROCm, GC 12: $OUT / $(cat "$TMP/stub.$n" 2>/dev/null | tr '\n' ' ')"; fi

echo "== ZLUDA's libcuda with NVIDIA's own libnvrtc and libcublas (the CUDA toolkit installed next to ZLUDA)"
h "$F/zlcuda:$F/nv" "$TMP/pci-amd" list
grep -q '^LIST|[1-9][0-9]*|CUDA (ZLUDA)|.*no NVRTC|' <<<"$OUT" && ok "the device list: CUDA (ZLUDA), no NVRTC (NVIDIA's is not used)" || bad "list: $OUT"
[ "$LOADED" = "zlcuda/libcuda.so.1 " ] && [ "$(inits)" = "zlcuda/libcuda.so.1 " ] && ok "  ... only ZLUDA's libcuda loaded; NVIDIA's libnvrtc and libcublas never" || bad "  ... loaded: [$LOADED] init [$(inits)]"

echo "== a file of the right name that is not a library of ours comes first"
h "$F/junk:$F/zl" "$TMP/pci-amd" list
grep -q '^LIST|[1-9]' <<<"$OUT" && [ "$LOADED" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] && ok "skipped (as the loader skips it); ZLUDA's taken" || bad "junk: $OUT / $LOADED"

echo "== NVIDIA's copies in an earlier folder do not hide ZLUDA's in a later one"
h "$F/nv:$F/zl" "$TMP/pci-amd" list
grep -q '^LIST|[1-9][0-9]*|CUDA (ZLUDA)|' <<<"$OUT" && [ "$LOADED" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] && [ "$(inits)" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] \
    && ok "ZLUDA's three taken from the later folder; NVIDIA's never initialised" || bad "nv before zl: $OUT / [$LOADED]"

echo "== the loader's own lookup: LD_LIBRARY_PATH, then an ld.so.conf with a comment, an include and a 32-bit copy first"
mkdir -p "$F/badclass" "$TMP/conf.d"
cp "$F/zl/libcuda.so.1" "$F/badclass/libcuda.so.1"; printf '\001' | dd of="$F/badclass/libcuda.so.1" bs=1 seek=4 conv=notrunc 2>/dev/null   # ELF class 32
printf '# made-up ld.so.conf\ninclude %s/conf.d/*.conf\n%s/zl\n' "$TMP" "$F" > "$TMP/ld.so.conf"
printf '%s/badclass %s/none   # two folders on one line\n' "$F" "$F" > "$TMP/conf.d/a.conf"
EXTRA="SRS_TEST_CUDA_CONF=$TMP/ld.so.conf"
h "" "$TMP/pci-amd" list
grep -q '^LIST|[1-9]' <<<"$OUT" && [ "$LOADED" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] && ok "the include's folders first (the 32-bit libcuda there skipped), then the conf's own: ZLUDA's taken" || bad "conf: $OUT / [$LOADED]"
EXTRA="SRS_TEST_CUDA_CONF=$TMP/ld.so.conf LD_LIBRARY_PATH=$F/none:relative:$F/zlcuda"
h "" "$TMP/pci-amd" list
EXTRA=
grep -q '^LIST|[1-9]' <<<"$OUT" && [ "$LOADED" = "zl/libcublas.so.13 zl/libnvrtc.so.13 zlcuda/libcuda.so.1 " ] && ok "LD_LIBRARY_PATH before the conf (a relative entry ignored): libcuda from it, the others from the conf" || bad "LD_LIBRARY_PATH: $OUT / [$LOADED]"

echo "== a PC with an NVIDIA graphics card: NVIDIA's libraries are loaded"
h "$F/nv" "$TMP/pci-nv" avail
grep -q '^AVAIL|1|' <<<"$OUT" && ok "CUDA available" || bad "avail: $OUT"
h "$F/nv" "$TMP/pci-nv" list
grep -q '^LIST|[1-9][0-9]*|CUDA|' <<<"$OUT" && [ "$LOADED" = "nv/libcublas.so.13 nv/libcuda.so.1 nv/libnvrtc.so.13 " ] && ok "the device list: CUDA, NVIDIA's libcuda, libnvrtc and libcublas" || bad "list: $OUT / $LOADED"

echo "== an NVIDIA card bound to vfio-pci (or nouveau), not to NVIDIA's driver: counts as no NVIDIA card (3.0 RTM final fixes, triage #38)"
h "$F/nv:$F/zl" "$TMP/pci-vfio" list
grep -q '^LIST|[1-9][0-9]*|CUDA (ZLUDA)|' <<<"$OUT" && [ "$LOADED" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] && [ "$(inits)" = "zl/libcublas.so.13 zl/libcuda.so.1 zl/libnvrtc.so.13 " ] \
    && ok "only ZLUDA's copies are taken; NVIDIA's (in an earlier folder) never initialised" || bad "vfio: $OUT / [$LOADED]"
h "$F/nv" "$TMP/pci-vfio" avail
grep -q '^AVAIL|0|not loaded - no NVIDIA graphics card' <<<"$OUT" && [ -z "$LOADED" ] && ok "  ... with only NVIDIA's libraries: not available, nothing loaded" || bad "vfio avail: $OUT / $LOADED"

echo "== nothing installed / the test mode without made-up folders"
h "$F/none" "$TMP/pci-amd" avail
grep -q '^AVAIL|0|not installed - install the NVIDIA driver and CUDA' <<<"$OUT" && [ -z "$LOADED" ] && ok "not installed: the install hint" || bad "none: $OUT"
h "" "$TMP/pci-nv" list
grep -q '^LIST|-1|' <<<"$OUT" && [ -z "$LOADED" ] && [ -z "$(inits)" ] && ok "SRS_TESTING=1 without SRS_TEST_CUDA_DIRS: nothing looked up, nothing loaded" || bad "test mode: $OUT / $LOADED"
EXTRA="SRS_CUDA_LIB=$F/nv/libcuda.so.1 SRS_CUDA_RTC=/nonexistent/libnvrtc.so SRS_CUDA_BLAS=/nonexistent/libcublas.so"
h "$F/zl" "$TMP/pci-amd" list
EXTRA=
grep -q '^LIST|[1-9][0-9]*|CUDA|' <<<"$OUT" && [ "$LOADED" = "nv/libcuda.so.1 " ] && ok "a library the user names (SRS_CUDA_LIB) is loaded as named" || bad "SRS_CUDA_LIB: $OUT / $LOADED"

[ -n "$STRACE" ] && ok "strace: no libcuda / libnvcuda / libnvrtc / libcublas file outside this test's folder was opened in $n runs" || echo "  skip  strace not installed (the LD_DEBUG and dl_iterate_phdr checks ran)"
[ $fail = 0 ] && echo "cuda-libs-test: all ok" || echo "cuda-libs-test: FAILED"
exit $fail
