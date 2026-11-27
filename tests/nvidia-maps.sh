# tests/nvidia-maps.sh - sourced by the NVIDIA tests (SRS 3.0 phase 11 triple check): nv_maps_check PID OUT tells whether a
# process's memory map holds a REAL NVIDIA or CUDA library. The maps file shows the files the loader really mapped, with
# symbolic links resolved: on an AMD PC with ZLUDA, libnvidia-ml.so.1 is /usr/lib/libnvml.so and libcuda.so.1 is
# /usr/lib/libnvcuda.so, so a match on "libnvidia" alone never sees them. TMP (the test's scratch folder, where its own
# stand-ins live) must be set before nv_maps_check is called. Read-only: it only reads ldconfig's list and /proc/PID/maps.
#
# SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later.
# the REAL NVIDIA / CUDA library files on this PC (their sonames' targets, symbolic links resolved: on an AMD PC with ZLUDA
# libnvidia-ml.so.1 is /usr/lib/libnvml.so and libcuda.so.1 is /usr/lib/libnvcuda.so - a name match on "libnvidia" would
# never see them)
NV_REAL=$( { ldconfig -p 2>/dev/null | awk '/(libnvidia-ml|libnvidia-api|libcuda|libnvcuda|libnvml)\.so/ { print $NF }';
             for f in /usr/lib/libnvidia-ml.so.1 /usr/lib/libnvidia-api.so.1 /usr/lib/libcuda.so.1 /usr/lib64/libnvidia-ml.so.1 /usr/lib64/libcuda.so.1 \
                      /usr/lib/x86_64-linux-gnu/libnvidia-ml.so.1 /usr/lib/x86_64-linux-gnu/libcuda.so.1; do [ -e "$f" ] && echo "$f"; done; } |
           while read -r f; do echo "$f"; readlink -f "$f"; done | sort -u)
NV_MAPS_CHECKED=0
# nv_maps_check PID OUT: the process's memory map holds no real NVIDIA / CUDA library (the resolved files above, and any
# name with nvidia, nvml, nvcuda or libcuda outside this test's scratch folder); hits are appended to OUT. 0 = none
nv_maps_check() {
    local m=/proc/$1/maps f hit=0
    [ -r "$m" ] || return 0
    NV_MAPS_CHECKED=$((NV_MAPS_CHECKED + 1))
    for f in $NV_REAL; do grep -F " $f" "$m" >>"$2" && hit=1; done
    grep -Ei 'nvidia|nvml|nvcuda|libcuda' "$m" | grep -vF "$TMP/" >>"$2" && hit=1
    return $hit
}
