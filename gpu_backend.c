/* gpu_backend.c - names, hints and tables shared by the GPU compute back ends (see gpu_backend.h).
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#include "gpu_backend.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

const char *const gb_id[GB_N] = { "vulkan", "hip", "cuda", "opencl" };
const char *const gb_name[GB_N] = { "Vulkan", "ROCm / HIP", "CUDA", "OpenCL" };
const char *const gb_hint[GB_N] = {
    "not installed - install the Vulkan loader and your GPU's Vulkan driver",
    "not installed - install ROCm (the HIP runtime)",
    "not installed - install the NVIDIA driver and CUDA",
    "not installed - install an OpenCL driver (ROCm, Mesa Rusticl, NVIDIA, PoCL ...)"
};
const gb_ops *const gb_table[GB_N] = { &gb_vulkan, &gb_hip, &gb_cuda, &gb_opencl };

int gb_bind_check(int backend, char *detail, size_t dn)
{
    if (detail && dn) detail[0] = 0;
    switch (backend) {
    case GB_HIP: return gb_rt_bind_check(0, detail, dn);
    case GB_CUDA: return gb_rt_bind_check(1, detail, dn);
    case GB_OPENCL: return gb_cl_bind_check(detail, dn);
    default: return gb_vulkan.available(detail, dn) ? 0 : -1;
    }
}

int gb_find_by_pci(const gb_info *l, int n, const char *pci)
{
    int i;
    if (!pci || !pci[0]) return -1;
    for (i = 0; i < n; i++) if (l[i].pci[0] && !strcmp(l[i].pci, pci)) return i;
    return -1;
}

int gb_software_only(int so)
{
    const char *e = getenv("SRS_GPU_SOFTWARE_ONLY");
    return so || (e && e[0] == '1');
}

/* ---------------------------------------------------------------- 4.0: ROCm OpenCL on RDNA4 */
static int g_rocm_choice = GB_ROCM_ASK;

static int ci_has(const char *s, const char *w)
{
    size_t n = strlen(w), i, k;
    if (!s) return 0;
    for (i = 0; s[i]; i++) {
        for (k = 0; k < n && s[i + k]; k++) {
            char a = s[i + k], b = w[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
            if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
            if (a != b) break;
        }
        if (k == n) return 1;
    }
    return 0;
}

/* RDNA4 = gfx12xx (gfx1200, gfx1201, gfx12-generic): "gfx12" followed by a digit or '-', at the start of a word */
static int is_gfx12(const char *s)
{
    const char *p = s;
    if (!s) return 0;
    while ((p = strstr(p, "gfx12"))) {
        if ((p == s || p[-1] == ' ' || p[-1] == ':' || p[-1] == '_') && ((p[5] >= '0' && p[5] <= '9') || p[5] == '-')) return 1;
        p += 5;
    }
    return 0;
}

int gb_rocm_rdna4_match(const char *pn, const char *pv, const char *pver, const char *dn, const char *board)
{
    int rocm, rdna4;
    if (!pn) pn = "";
    if (!pv) pv = "";
    if (!pver) pver = "";
    if (!dn) dn = "";
    if (!board) board = "";
    /* the platform: AMD's own runtime (rocclr: "AMD Accelerated Parallel Processing", version "... AMD-APP ..."). Mesa's Rusticl and
       Clover, PoCL, NVIDIA and Intel are never it, whatever the device is */
    if (ci_has(pn, "rusticl") || ci_has(pn, "clover") || ci_has(pn, "pocl") || ci_has(pn, "portable") || ci_has(pv, "mesa")) return 0;
    rocm = ci_has(pn, "amd accelerated parallel processing") || ci_has(pn, "rocm") || ci_has(pver, "amd-app");
    if (!rocm) return 0;
    rdna4 = is_gfx12(dn) || ci_has(board, "rx 9070") || ci_has(board, "rx 9060") || ci_has(board, "r9700") || ci_has(board, "r9600");
    return rdna4;
}

void gb_rocm_choice_set(int c) { g_rocm_choice = c == GB_ROCM_ALLOW || c == GB_ROCM_AVOID ? c : GB_ROCM_ASK; }
int gb_rocm_choice(void) { return g_rocm_choice; }
const char *gb_rocm_flag_allow(void) { return "--allow-rocm-opencl-rdna4"; }
const char *gb_rocm_flag_skip(void) { return "--skip-rocm-opencl-rdna4"; }

const char *gb_rocm_warning(void)
{
    return "ROCm OpenCL has hung the GPU on this PC before (the screen may go black for a moment and the run is lost). "
           "Use another platform instead, or carry on?";
}

const char *gb_rocm_report_line(int choice)
{
    if (choice == GB_ROCM_ALLOW) return "ROCm OpenCL on an RDNA4 card was used by the user's choice (it has hung the GPU on this PC before)";
    if (choice == GB_ROCM_AVOID) return "ROCm OpenCL on an RDNA4 card was not used, by the user's choice; another platform was used where there is one";
    return "";
}

const char *gb_rocm_refusal(void)
{
    static char b[700];
    snprintf(b, sizeof b, "%s\nNot started. To carry on with ROCm OpenCL pass %s; to use another platform pass %s (or leave OpenCL out).",
             gb_rocm_warning(), gb_rocm_flag_allow(), gb_rocm_flag_skip());
    return b;
}
