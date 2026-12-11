/* gpu_libscan.c - 4.1: the FP16 vendor library's kernel files, read only (see gpu_libscan.h). Written for SRS.
 * Phase 0 stub: every call answers "cannot tell", so nothing is said under any column. The scan itself comes with the HIP / CUDA /
 * OpenCL back-end work (agent 2).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_libscan.h"

#include <stdio.h>

int gb_libscan_gfx(const char *root, const char *pci, char *gfx, size_t gn)
{
    (void)root; (void)pci;
    if (gfx && gn) gfx[0] = 0;
    return -1;
}

int gb_libscan_dir_of(const void *addr, char *dir, size_t dn)
{
    (void)addr;
    if (dir && dn) dir[0] = 0;
    return -1;
}

int gb_libscan(int lib, const char *lib_dir, const char *gfx, int *n_kernels, int *n_mx, char *why, size_t wn)
{
    (void)lib; (void)lib_dir; (void)gfx;
    if (n_kernels) *n_kernels = 0;
    if (n_mx) *n_mx = 0;
    if (why && wn) snprintf(why, wn, "the library scan is not built in yet");
    return -1;
}

void gb_libscan_note(const char *blas, const char *blas_dir, const char *lt_dir, const char *gfx, char *out, size_t on)
{
    (void)blas; (void)blas_dir; (void)lt_dir; (void)gfx;
    if (out && on) out[0] = 0;
}
