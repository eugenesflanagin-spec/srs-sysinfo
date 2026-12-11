/* tests/gpu_libscan_unit.c - 4.1: the FP16 vendor library's kernel files (gpu_libscan.c, see gpu_libscan.h): made-up rocBLAS / hipBLASLt
 * folders (tests/gpu_libscan_fixtures: fallback kernels only, tuned with "_MI16x16x16", a zlib-compressed index, a missing folder) ->
 * exact counts and the line under the column. No GPU runtime, no real library folder.
 *   gpu-libscan-unit SRCDIR SCRATCHDIR      (make test-rocm passes them)
 * Phase 0 stub: the cases come with the scan (agent 2).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_libscan.h"

#include <stdio.h>

int main(int argc, char **argv)
{
    (void)argc; (void)argv;
    puts("gpu-libscan-unit: no cases yet (4.1 Phase 0 stub)");
    return 0;
}
