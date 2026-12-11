/* tests/cuda_libs_harness.c - the CUDA back end's library rule (gpuburn_rt.c, 3.0 RTM M12) driven alone, for
 * tests/cuda-libs-test.sh: which libcuda / libnvrtc / libcublas file it may load, and when. Linked with gpuburn_rt.c (and gpu_rocm.c)
 * only; the test points SRS_TEST_CUDA_DIRS (with SRS_TESTING=1) at made-up library folders and SRS_PCI_SYSFS at a
 * made-up PCI tree, so no real library is ever looked up.
 *
 *   cuda_libs_harness avail | list | hiplist | probe [avoid]     (avoid = the user's choice "skip ROCm" is set first)
 *
 * Prints AVAIL|rc|hint, LIST|n|label|runtime|why, PROBE|libcuda|zluda|nvrtc|path, then LOADED|path for every shared
 * object in this process whose path has "cuda", "nvrtc", "cublas" or "gpustub" in it (dl_iterate_phdr: what is mapped).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "gpu_backend.h"

#include <link.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* what gpu_backend.c gives the back ends (the same text) */
const char *const gb_hint[GB_N] = {
    "not installed - install the Vulkan loader and your GPU's Vulkan driver",
    "not installed - install ROCm (the HIP runtime)",
    "not installed - install the NVIDIA driver and CUDA",
    "not installed - install an OpenCL driver (ROCm, Mesa Rusticl, NVIDIA, PoCL ...)"
};
int gb_software_only(int so)
{
    const char *e = getenv("SRS_GPU_SOFTWARE_ONLY");
    return so || (e && e[0] == '1');
}

static int show(struct dl_phdr_info *i, size_t sz, void *u)
{
    (void)sz; (void)u;
    if (i->dlpi_name && (strstr(i->dlpi_name, "cuda") || strstr(i->dlpi_name, "nvrtc") || strstr(i->dlpi_name, "cublas") || strstr(i->dlpi_name, "gpustub")))
        printf("LOADED|%s\n", i->dlpi_name);
    return 0;
}

int main(int argc, char **argv)
{
    const char *m = argc > 1 ? argv[1] : "";
    char h[600] = "";
    if (argc > 2 && !strcmp(argv[2], "avoid")) gb_rocm_choice_set(GB_ROCM_AVOID);
    if (!strcmp(m, "avail")) printf("AVAIL|%d|%s\n", gb_cuda.available(h, sizeof h), h);
    else if (!strcmp(m, "list") || !strcmp(m, "hiplist")) {
        gb_info l[4];
        int n = (m[0] == 'h' ? gb_hip : gb_cuda).list(l, 4, h, sizeof h);
        printf("LIST|%d|%s|%s|%s\n", n, n > 0 ? l[0].label : "", n > 0 ? l[0].runtime : "", h);
        printf("PENDING|%d\n", gb_rocm_pending());   /* (release check N6) set by the list's own ROCm gate */
    } else if (!strcmp(m, "probe")) {
        gb_cuda_state st;
        gb_cuda_probe(&st, 1);
        printf("PROBE|%d|%d|%d|%s\n", st.libcuda, st.zluda, st.nvrtc, st.cuda_lib);
    } else { fprintf(stderr, "usage: %s avail|list|probe\n", argv[0]); return 2; }
    dl_iterate_phdr(show, NULL);
    return 0;
}
