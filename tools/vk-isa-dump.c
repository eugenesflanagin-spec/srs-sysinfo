/* tools/vk-isa-dump.c - show the machine code a Vulkan driver makes of SRS's GPU benchmark shaders, WITHOUT running them.
 * Pipeline-only: it creates a Vulkan instance and device, builds the compute pipelines from bench_gpu_spv.inc (or from a
 * SPIR-V file) and reads the driver's own disassembly through VK_KHR_pipeline_executable_properties. It never asks for a
 * queue, never records or submits a command buffer and never allocates GPU memory, so no shader ever runs.
 * Not built by the Makefile (a developer tool; it needs the Vulkan headers; gpu_vk.c is SRS's own Vulkan layer, for --srs-gate):
 *
 *   cc -std=c11 -O1 -Wall -Wextra -I. -o vk-isa-dump tools/vk-isa-dump.c gpu_vk.c -ldl -pthread
 *
 * Safe way (no graphics card involved; how SRS 4.1 decided whether "FP16, one value at a time" is shown), with Mesa's
 * AMDGPU drm-shim (Mesa built with -Dtools=drm-shim; it fakes the amdgpu kernel driver, its command submission does nothing):
 *
 *   LD_PRELOAD=.../libamdgpu_noop_drm_shim.so AMDGPU_GPU_ID=gfx1201 VK_DRIVER_FILES=/usr/share/vulkan/icd.d/radeon_icd.x86_64.json \
 *   MESA_SHADER_CACHE_DISABLE=true ./vk-isa-dump fma16 fma16s fma32
 *
 * (SRS ran it inside a sandbox that also hides /dev/dri and /dev/kfd.) Without the drm-shim in LD_PRELOAD the tool refuses to
 * start unless --real-device is given: building pipelines on a real card still loads its driver, and that is the owner's call.
 *
 * Options (SRS 4.2, for the Vulkan matrix-unit row):
 *   --spv FILE NAME   also dump the SPIR-V file FILE, shown under NAME (its layout must fit SRS's: up to three storage
 *                     buffers at bindings 0..2 and up to 32 bytes of push constants);
 *   --spec M,N,K,L    pass specialization constants 0..3 (tile M, N, K and the workgroup size x) to every pipeline;
 *   --coopmat         create the device the way tests/coopmat_probe.c does (VK_KHR_cooperative_matrix, the Vulkan memory
 *                     model, 16-bit storage, FP16 and subgroup-size control, each extension only when the device lists it),
 *                     print the device's cooperative-matrix shapes as SHAPE|M|N|K|A|B|C|R|scope|sat lines, build every
 *                     pipeline with the full-subgroups flag (0x2) and pin the subgroup size to minSubgroupSize when the
 *                     device allows that for compute (PIN|1|sg=S), else use its subgroupSize (PIN|0|sg=S). Without
 *                     --spec it uses what SRS itself would (Task 5): the shape gpu_coopmat.h gk_cm_pick takes from the
 *                     driver's list and a workgroup of 4 x that subgroup size, printed as SPEC|auto|M,N,K,L (no shape it
 *                     takes: NOSHAPE line, exit 2). A --spec given must have L = 4 x that size: otherwise the tool prints
 *                     the SUBGROUP line with executable=none and stops (exit 2) without building anything.
 *                     After each build: SUBGROUP|property=P|min=A|max=B|pinned=S|executable=E (E = the size the driver
 *                     built that executable with).
 *
 *   examples (the 4.2 RADV gates):  ./vk-isa-dump --coopmat --spv probe.spv probe --spec 16,16,16,128
 *                                   ./vk-isa-dump --coopmat gemm16mx      (SRS's matrix-unit kernel, shape and L as SRS picks them)
 *   gemm16mx is refused without --coopmat (it needs the cooperative-matrix device set-up).
 *   --srs-gate        (final review of 4.2 part B) instead of dumping anything, open the device exactly as SRS's GPU Compute
 *                     does - gpu_vk.c gvk_open_ex(..., GVK_OPEN_COOPMAT, ...), so SRS's own checks (cm_check) decide - print
 *                     GVK|coopmat=C|MxNxK|sg=S|why=REASON and GVKDEV|NAME|pin=P|sg_max=X|max_local=L|local=W (W = the workgroup
 *                     size SRS's layout gives at 1024, 0 when coopmat=0), then close it. No pipeline, no memory, nothing
 *                     recorded or submitted (gvk_open_ex does make SRS's empty command pool, descriptor pool and fence).
 *                     Exit 0 when coopmat=1, 3 when SRS would show "not available". Takes no shaders and no other option
 *                     except --real-device; the drm-shim rule below applies as always.
 *
 * Output: per shader the driver's executables (subgroup size, statistics, every internal representation it offers - RADV/ACO
 * gives its IR and the disassembly), then one summary line per shader counting the FMA instructions that matter
 * (v_pk_fma_f16 = packed pairs, v_fma_f16 / v_fmac_f16 = one value at a time, v_dual_fmac_f32 = dual-issued FP32) and
 * always wmma=N, the number of instructions starting v_wmma_ (the matrix units). The summary counts only the final
 * assembly; a "wmma in <representation>" line per representation shows where else the word appears (IR text, for example).
 *
 * SRS is Copyright (C) 2026 by Eugene Flanagin. Licensed under GPL-3.0-or-later. */
#define _GNU_SOURCE
#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bench_gpu_spv.inc"
#include "gpu_coopmat.h"
#include "gpu_vk.h"   /* --srs-gate: SRS's own device opening (gvk_open_ex), linked from gpu_vk.c */

#define SH(n) { #n, spv_##n, sizeof spv_##n }
static const struct { const char *name; const uint32_t *spv; size_t bytes; } shaders[] = {
    SH(fma32), SH(fma16), SH(fma16s), SH(fma64), SH(imad32), SH(gemm32), SH(gemm16), SH(gemm64), SH(gemm32b), SH(gemm64b),
    SH(gemm16mx),   /* 4.2: SRS's matrix-unit kernel (needs --coopmat) */
};
#define NSH ((int)(sizeof shaders / sizeof shaders[0]))

/* what is dumped, in command-line order: built-in shaders and --spv files */
#define MAXJOB 32
static struct { const char *name; const uint32_t *spv; size_t bytes; } job[MAXJOB];
static int njob;

static PFN_vkGetInstanceProcAddr gipa;
#define IFN(n) PFN_##n f##n = (PFN_##n)gipa(inst, #n)

/* instructions counted in the summary (a word match: "v_fma_f16" does not count "v_pk_fma_f16") */
static const char *const watch[] = { "v_pk_fma_f16", "v_fma_f16", "v_fmac_f16", "v_fma_mix_f32", "v_dual_fmac_f32", "v_dual_fma_f32",
                                     "v_fma_f32", "v_fmac_f32", "v_pk_fma_f32", "v_fma_f64" };
#define NW ((int)(sizeof watch / sizeof watch[0]))

static int is_wordc(char c) { return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'); }

/* whole = 1: the word exactly; whole = 0: words that start with w (v_wmma_ counts v_wmma_f32_16x16x16_f16) */
static int count_word(const char *text, const char *w, int whole)
{
    size_t l = strlen(w);
    int n = 0;
    const char *p = text;
    while ((p = strstr(p, w))) {
        char b = p > text ? p[-1] : ' ', a = p[l];
        if (!is_wordc(b) && (!whole || !is_wordc(a))) n++;
        p += l;
    }
    return n;
}

static uint32_t *read_spv(const char *file, size_t *bytes)
{
    FILE *fp = fopen(file, "rb");
    long len;
    uint32_t *d;
    if (!fp) return NULL;
    if (fseek(fp, 0, SEEK_END) || (len = ftell(fp)) <= 0 || len % 4 || fseek(fp, 0, SEEK_SET)) { fclose(fp); return NULL; }
    if (!(d = malloc((size_t)len)) || fread(d, 1, (size_t)len, fp) != (size_t)len) { free(d); fclose(fp); return NULL; }
    fclose(fp);
    *bytes = (size_t)len;
    return d;
}

/* --srs-gate: SRS's own decision, on whatever device the loader shows (under the drm-shim: RADV for the faked card) */
static int srs_gate(void)
{
    gvk_dev g;
    gk_mx_layout lay;
    char why[256] = "";
    uint32_t local = 0;
    if (gvk_open_ex(&g, -1, NULL, 0, GVK_OPEN_COOPMAT, why, sizeof why)) { printf("GVKOPEN|%s\n", why); return 1; }
    if (g.coopmat && !gk_mx_layout_for(1024, &g.cm, g.mx_sg, g.mx_sg_max, g.mx_max_local, &lay)) local = lay.local;
    printf("GVK|coopmat=%d|%ux%ux%u|sg=%u|why=%s\n", g.coopmat, g.cm.m, g.cm.n, g.cm.k, g.mx_sg, g.cm_why);
    printf("GVKDEV|%s|pin=%u|sg_max=%u|max_local=%u|local=%u\n", g.info.name, g.mx_pin, g.mx_sg_max, g.mx_max_local, local);
    gvk_close(&g);
    return g.coopmat ? 0 : 3;
}

int main(int argc, char **argv)
{
    const char *pre = getenv("LD_PRELOAD");
    int real = 0, coop = 0, havespec = 0, gate = 0, i, j, rc = 0;
    uint32_t spec[4] = { 0 };
    uint32_t pin = 0, sg = 0, sgprop = 0, sgmin = 0, sgmax = 0;
    void *lib;
    VkInstance inst;
    VkPhysicalDevice pd[8];
    uint32_t npd = 8, qf = 0;
    VkDevice dev;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--real-device")) { real = 1; continue; }
        if (!strcmp(argv[i], "--coopmat")) { coop = 1; continue; }
        if (!strcmp(argv[i], "--srs-gate")) { gate = 1; continue; }
        if (!strcmp(argv[i], "--spec")) {
            char extra;
            if (i + 1 >= argc || sscanf(argv[i + 1], "%u,%u,%u,%u%c", &spec[0], &spec[1], &spec[2], &spec[3], &extra) != 4) {
                fprintf(stderr, "vk-isa-dump: --spec needs M,N,K,L (four whole numbers)\n");
                return 2;
            }
            havespec = 1;
            i++;
            continue;
        }
        if (njob == MAXJOB) { fprintf(stderr, "vk-isa-dump: too many shaders (at most %d)\n", MAXJOB); return 2; }
        if (!strcmp(argv[i], "--spv")) {
            size_t bytes = 0;
            const uint32_t *d;
            if (i + 2 >= argc) { fprintf(stderr, "vk-isa-dump: --spv needs FILE NAME\n"); return 2; }
            if (!(d = read_spv(argv[i + 1], &bytes))) { fprintf(stderr, "vk-isa-dump: cannot read SPIR-V file '%s' (missing, empty or not whole 32-bit words)\n", argv[i + 1]); return 2; }
            job[njob].name = argv[i + 2];
            job[njob].spv = d;
            job[njob++].bytes = bytes;
            i += 2;
            continue;
        }
        for (j = 0; j < NSH && strcmp(argv[i], shaders[j].name); j++) ;
        if (j == NSH) { fprintf(stderr, "vk-isa-dump: unknown shader '%s'\n", argv[i]); return 2; }
        job[njob].name = shaders[j].name;
        job[njob].spv = shaders[j].spv;
        job[njob++].bytes = shaders[j].bytes;
    }
    if (gate && (njob || coop || havespec)) {
        fprintf(stderr, "vk-isa-dump: --srs-gate takes no shaders and no other option except --real-device\n");
        return 2;
    }
    if (!njob && !gate) {
        fprintf(stderr, "usage: vk-isa-dump [--real-device] [--coopmat] [--spec M,N,K,L] [--spv FILE NAME]... [SHADER...]  (e.g. fma16 fma16s fma32)\n"
                        "       vk-isa-dump [--real-device] --srs-gate   (SRS's own matrix-unit checks: open the device as GPU Compute does, then close it)\n");
        return 2;
    }
    for (j = 0; j < njob && !coop; j++)
        if (job[j].spv == spv_gemm16mx) {   /* cooperative matrices, full subgroups and the spec constants exist only with --coopmat */
            fprintf(stderr, "vk-isa-dump: gemm16mx is SRS's matrix-unit kernel and needs --coopmat (the device set-up with cooperative matrices)\n");
            return 2;
        }
    if (!real && !(pre && strstr(pre, "drm_shim"))) {
        fprintf(stderr, "vk-isa-dump: refusing to start without Mesa's drm-shim in LD_PRELOAD (no real card); --real-device overrides\n");
        return 2;
    }
    if (gate) return srs_gate();
    if (!(lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)) || !(gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr"))) {
        fprintf(stderr, "vk-isa-dump: no Vulkan loader: %s\n", dlerror());
        return 2;
    }
    {
        PFN_vkCreateInstance fvkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
        VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "vk-isa-dump", 1, "SRS", 1, VK_API_VERSION_1_1 };
        VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &ai, 0, NULL, 0, NULL };
        if (fvkCreateInstance(&ici, NULL, &inst)) { fprintf(stderr, "vk-isa-dump: vkCreateInstance failed\n"); return 1; }
    }
    IFN(vkEnumeratePhysicalDevices);
    IFN(vkGetPhysicalDeviceProperties);
    IFN(vkGetPhysicalDeviceProperties2);
    IFN(vkGetPhysicalDeviceFeatures2);
    IFN(vkGetPhysicalDeviceQueueFamilyProperties);
    IFN(vkEnumerateDeviceExtensionProperties);
    IFN(vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR);   /* the loader does not export it: only vkGetInstanceProcAddr finds it */
    IFN(vkCreateDevice);
    IFN(vkGetDeviceProcAddr);
    IFN(vkDestroyInstance);
    if (fvkEnumeratePhysicalDevices(inst, &npd, pd) < 0 || !npd) { fprintf(stderr, "vk-isa-dump: no Vulkan device\n"); return 1; }
    {
        VkPhysicalDeviceProperties p;
        fvkGetPhysicalDeviceProperties(pd[0], &p);
        printf("device: %s (driver version 0x%x, Vulkan %u.%u.%u)\n", p.deviceName, p.driverVersion,
               VK_API_VERSION_MAJOR(p.apiVersion), VK_API_VERSION_MINOR(p.apiVersion), VK_API_VERSION_PATCH(p.apiVersion));
    }
    {   /* a compute queue family is needed to create a device; no queue is ever taken from it */
        VkQueueFamilyProperties q[16];
        uint32_t nq = 16;
        fvkGetPhysicalDeviceQueueFamilyProperties(pd[0], &nq, q);
        for (qf = 0; qf < nq && !(q[qf].queueFlags & VK_QUEUE_COMPUTE_BIT); qf++) ;
        if (qf == nq) { fprintf(stderr, "vk-isa-dump: no compute queue family\n"); return 1; }
    }
    if (!coop) {
        float prio = 1;
        const char *ext[] = { "VK_KHR_pipeline_executable_properties", "VK_KHR_shader_float16_int8" };
        VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pe = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR, NULL, VK_TRUE };
        VkPhysicalDeviceShaderFloat16Int8Features f16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES, &pe, VK_TRUE, VK_FALSE };
        VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &f16, { 0 } };
        VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, qf, 1, &prio };
        VkDeviceCreateInfo dci = { VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2, 0, 1, &qci, 0, NULL, 2, ext, NULL };
        f2.features.shaderFloat64 = VK_TRUE;
        if (fvkCreateDevice(pd[0], &dci, NULL, &dev)) {
            f2.features.shaderFloat64 = VK_FALSE;   /* a device without FP64: the fma64 / gemm64 pipelines then fail on their own */
            if (fvkCreateDevice(pd[0], &dci, NULL, &dev)) { fprintf(stderr, "vk-isa-dump: vkCreateDevice failed (pipeline executable properties / FP16?)\n"); return 1; }
        }
    } else {
        /* --coopmat: the device set-up of tests/coopmat_probe.c, plus pipeline executable properties */
        VkPhysicalDeviceSubgroupSizeControlProperties ssp = { (VkStructureType)1000225000, NULL, 0, 0, 0, 0 };
        VkPhysicalDeviceSubgroupProperties sgp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &ssp, 0, 0, 0, 0 };
        VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sgp, { 0 } };
        VkPhysicalDevicePipelineExecutablePropertiesFeaturesKHR pe = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PIPELINE_EXECUTABLE_PROPERTIES_FEATURES_KHR, NULL, 0 };
        VkPhysicalDeviceSubgroupSizeControlFeatures sf = { (VkStructureType)1000225002, &pe, 0, 0 };
        VkPhysicalDeviceShaderFloat16Int8Features f16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES, &sf, 0, 0 };
        VkPhysicalDevice16BitStorageFeatures st16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES, &f16, 0, 0, 0, 0 };
        VkPhysicalDeviceVulkanMemoryModelFeatures mm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES, &st16, 0, 0, 0 };
        VkPhysicalDeviceCooperativeMatrixFeaturesKHR cmf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR, &mm, 0, 0 };
        VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &cmf, { 0 } };
        static const char *const want[] = { "VK_KHR_pipeline_executable_properties", "VK_KHR_cooperative_matrix", "VK_KHR_vulkan_memory_model",
                                            "VK_EXT_subgroup_size_control", "VK_KHR_shader_float16_int8", "VK_KHR_16bit_storage" };
        const char *ext[6];
        uint32_t ne = 0, nx = 0, w, nshape = 0;
        VkExtensionProperties *xp;
        VkCooperativeMatrixPropertiesKHR *shp;
        float prio = 1;
        VkDeviceQueueCreateInfo qci = { VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, qf, 1, &prio };
        VkDeviceCreateInfo dci;
        gk_cm_shape *gks;
        int pick;
        if (!fvkGetPhysicalDeviceCooperativeMatrixPropertiesKHR) { printf("NOCOOPMAT|the loader has no vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR\n"); return 2; }
        if (fvkEnumerateDeviceExtensionProperties(pd[0], NULL, &nx, NULL) < 0 || !(xp = calloc(nx + 1, sizeof *xp)) ||
            fvkEnumerateDeviceExtensionProperties(pd[0], NULL, &nx, xp) < 0) { fprintf(stderr, "vk-isa-dump: cannot list device extensions\n"); return 1; }
        for (w = 0; w < 6; w++) {
            uint32_t x;
            for (x = 0; x < nx && strcmp(xp[x].extensionName, want[w]); x++) ;
            if (x < nx) ext[ne++] = want[w];
            else if (w <= 1) { printf("NOCOOPMAT|%s is not listed\n", want[w]); return 2; }
        }
        /* the shape list: ask for the count first, so a long list is never cut short */
        if (fvkGetPhysicalDeviceCooperativeMatrixPropertiesKHR(pd[0], &nshape, NULL) < 0) { fprintf(stderr, "vk-isa-dump: cannot count cooperative-matrix shapes\n"); return 1; }
        if (!(shp = calloc(nshape + 1, sizeof *shp))) return 1;
        for (w = 0; w < nshape; w++) shp[w].sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR;
        if (fvkGetPhysicalDeviceCooperativeMatrixPropertiesKHR(pd[0], &nshape, shp) != VK_SUCCESS) { fprintf(stderr, "vk-isa-dump: cannot read cooperative-matrix shapes\n"); return 1; }
        printf("SHAPES|%u\n", nshape);
        if (!(gks = calloc(nshape + 1, sizeof *gks))) return 1;
        for (w = 0; w < nshape; w++) {
            printf("SHAPE|%u|%u|%u|%d|%d|%d|%d|%d|%d\n", shp[w].MSize, shp[w].NSize, shp[w].KSize, (int)shp[w].AType, (int)shp[w].BType,
                   (int)shp[w].CType, (int)shp[w].ResultType, (int)shp[w].scope, (int)shp[w].saturatingAccumulation);
            /* the same numbers SRS's Vulkan layer gives gk_cm_pick (VkComponentTypeKHR FLOAT16 = 0, FLOAT32 = 1; VkScopeKHR SUBGROUP = 3) */
            gks[w] = (gk_cm_shape){ shp[w].MSize, shp[w].NSize, shp[w].KSize, (int)shp[w].AType, (int)shp[w].BType, (int)shp[w].CType,
                                    (int)shp[w].ResultType, (int)shp[w].scope, shp[w].saturatingAccumulation != 0 };
        }
        pick = gk_cm_pick(gks, (int)nshape);
        free(shp);
        fvkGetPhysicalDeviceProperties2(pd[0], &p2);
        fvkGetPhysicalDeviceFeatures2(pd[0], &f2);
        if (!cmf.cooperativeMatrix) { printf("NOCOOPMAT|cooperativeMatrix is not supported\n"); return 2; }
        if (!pe.pipelineExecutableInfo || !mm.vulkanMemoryModel || !st16.storageBuffer16BitAccess || !f16.shaderFloat16 || !sf.computeFullSubgroups) {
            printf("NOFEATURE|pipeline executable info %u, memory model %u, 16-bit storage %u, shaderFloat16 %u, full subgroups %u\n",
                   pe.pipelineExecutableInfo, mm.vulkanMemoryModel, st16.storageBuffer16BitAccess, f16.shaderFloat16, sf.computeFullSubgroups);
            return 2;
        }
        /* switch on exactly what is needed (the rest of each structure stays off) */
        cmf.cooperativeMatrixRobustBufferAccess = 0;
        mm.vulkanMemoryModelDeviceScope = 0; mm.vulkanMemoryModelAvailabilityVisibilityChains = 0;
        st16.uniformAndStorageBuffer16BitAccess = 0; st16.storagePushConstant16 = 0; st16.storageInputOutput16 = 0;
        f16.shaderInt8 = 0;
        /* R1: pinning the size needs subgroupSizeControl enabled (VUID-VkPipelineShaderStageCreateInfo-pNext-02755), the full-subgroups flag needs computeFullSubgroups */
        pin = sf.subgroupSizeControl && (ssp.requiredSubgroupSizeStages & VK_SHADER_STAGE_COMPUTE_BIT) && ssp.minSubgroupSize ? 1 : 0;
        sf.subgroupSizeControl = pin;
        sg = pin ? ssp.minSubgroupSize : sgp.subgroupSize;
        sgprop = sgp.subgroupSize; sgmin = ssp.minSubgroupSize; sgmax = ssp.maxSubgroupSize;
        memset(&f2.features, 0, sizeof f2.features);
        printf("PIN|%u|sg=%u\n", pin, sg);
        if (!havespec) {   /* 4.2 Task 5: what SRS itself builds - gk_cm_pick's shape, a workgroup of GK_MX_SUBGROUPS x the subgroup size */
            if (pick < 0) { printf("NOSHAPE|the driver lists no shape gk_cm_pick takes (FP16 x FP16 -> FP32, subgroup scope)\n"); free(gks); return 2; }
            spec[0] = gks[pick].m; spec[1] = gks[pick].n; spec[2] = gks[pick].k; spec[3] = GK_MX_SUBGROUPS * sg;
            havespec = 1;
            printf("SPEC|auto|%u,%u,%u,%u\n", spec[0], spec[1], spec[2], spec[3]);
        }
        free(gks);
        if (spec[3] != 4 * sg) {
            printf("SUBGROUP|property=%u|min=%u|max=%u|pinned=%u|executable=none\n", sgprop, sgmin, sgmax, sg);
            fprintf(stderr, "vk-isa-dump: with --coopmat, --spec's L must be 4 x the pinned subgroup size = %u (L given: %u); nothing was built\n",
                    4 * sg, spec[3]);
            return 2;
        }
        dci = (VkDeviceCreateInfo){ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2, 0, 1, &qci, 0, NULL, ne, ext, NULL };
        if (fvkCreateDevice(pd[0], &dci, NULL, &dev)) { fprintf(stderr, "vk-isa-dump: vkCreateDevice failed (--coopmat features)\n"); return 1; }
        free(xp);
    }
#define DFN(n) PFN_##n f##n = (PFN_##n)fvkGetDeviceProcAddr(dev, #n)
    {
        DFN(vkCreateShaderModule);
        DFN(vkDestroyShaderModule);
        DFN(vkCreateDescriptorSetLayout);
        DFN(vkDestroyDescriptorSetLayout);
        DFN(vkCreatePipelineLayout);
        DFN(vkDestroyPipelineLayout);
        DFN(vkCreateComputePipelines);
        DFN(vkDestroyPipeline);
        DFN(vkGetPipelineExecutablePropertiesKHR);
        DFN(vkGetPipelineExecutableStatisticsKHR);
        DFN(vkGetPipelineExecutableInternalRepresentationsKHR);
        DFN(vkDestroyDevice);
        VkDescriptorSetLayoutBinding b[3];
        VkDescriptorSetLayout dsl;
        VkPipelineLayout pl;
        VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 32 };
        VkSpecializationMapEntry se[4] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 } };
        VkSpecializationInfo si = { 4, se, sizeof spec, spec };
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rs = { (VkStructureType)1000225001, NULL, sg };
        int s;
        for (i = 0; i < 3; i++) b[i] = (VkDescriptorSetLayoutBinding){ (uint32_t)i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        {
            VkDescriptorSetLayoutCreateInfo dci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, b };
            VkPipelineLayoutCreateInfo pci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 1, &pcr };
            if (fvkCreateDescriptorSetLayout(dev, &dci, NULL, &dsl) || fvkCreatePipelineLayout(dev, &pci, NULL, &pl)) { fprintf(stderr, "vk-isa-dump: layout failed\n"); return 1; }
        }
        for (s = 0; s < njob; s++) {
            VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, job[s].bytes, job[s].spv };
            VkShaderModule sm;
            VkComputePipelineCreateInfo cpi;
            VkPipeline p;
            VkPipelineInfoKHR pi;
            VkPipelineExecutablePropertiesKHR ep[8];
            uint32_t nep = 8, e;
            int cnt[NW] = { 0 }, k, wmma = 0;
            printf("\n================ %s\n", job[s].name);
            if (fvkCreateShaderModule(dev, &smi, NULL, &sm)) { printf("shader module failed\n"); rc = 1; continue; }
            memset(&cpi, 0, sizeof cpi);
            cpi.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            cpi.flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR | VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
            cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            cpi.stage.module = sm;
            cpi.stage.pName = "main";
            if (havespec) cpi.stage.pSpecializationInfo = &si;
            if (coop) {
                cpi.stage.flags = 0x2;   /* VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT */
                if (pin) cpi.stage.pNext = &rs;
            }
            cpi.layout = pl;
            if (fvkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &p)) { printf("pipeline failed\n"); fvkDestroyShaderModule(dev, sm, NULL); rc = 1; continue; }
            pi = (VkPipelineInfoKHR){ VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, NULL, p };
            for (e = 0; e < 8; e++) ep[e] = (VkPipelineExecutablePropertiesKHR){ VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR, NULL, 0, "", "", 0 };
            if (fvkGetPipelineExecutablePropertiesKHR(dev, &pi, &nep, ep) < 0) nep = 0;
            for (e = 0; e < nep; e++) {
                VkPipelineExecutableInfoKHR ei = { VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, NULL, p, e };
                VkPipelineExecutableStatisticKHR st[64];
                VkPipelineExecutableInternalRepresentationKHR ir[16];
                uint32_t nst = 64, nir = 16, q;
                printf("executable %u: %s - %s, subgroup size %u\n", e, ep[e].name, ep[e].description, ep[e].subgroupSize);
                if (coop)
                    printf("SUBGROUP|property=%u|min=%u|max=%u|pinned=%u|executable=%u\n", sgprop, sgmin, sgmax, sg, ep[e].subgroupSize);
                for (q = 0; q < 64; q++) st[q] = (VkPipelineExecutableStatisticKHR){ VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR, NULL, "", "", 0, { 0 } };
                if (fvkGetPipelineExecutableStatisticsKHR(dev, &ei, &nst, st) < 0) nst = 0;
                for (q = 0; q < nst; q++) {
                    if (st[q].format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR) printf("  stat %s = %llu\n", st[q].name, (unsigned long long)st[q].value.u64);
                    else if (st[q].format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR) printf("  stat %s = %lld\n", st[q].name, (long long)st[q].value.i64);
                    else if (st[q].format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR) printf("  stat %s = %g\n", st[q].name, st[q].value.f64);
                    else printf("  stat %s = %s\n", st[q].name, st[q].value.b32 ? "true" : "false");
                }
                for (q = 0; q < 16; q++) ir[q] = (VkPipelineExecutableInternalRepresentationKHR){ VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INTERNAL_REPRESENTATION_KHR, NULL, "", "", 0, 0, NULL };
                if (fvkGetPipelineExecutableInternalRepresentationsKHR(dev, &ei, &nir, ir) < 0) nir = 0;
                for (q = 0; q < nir; q++) ir[q].pData = ir[q].dataSize ? calloc(1, ir[q].dataSize + 1) : NULL;
                if (nir && fvkGetPipelineExecutableInternalRepresentationsKHR(dev, &ei, &nir, ir) < 0) nir = 0;
                for (q = 0; q < nir; q++) {
                    const char *txt = ir[q].pData && ir[q].isText ? ir[q].pData : "";
                    int wm = count_word(txt, "v_wmma_", 0);
                    printf("---- %s (%s)%s\n%s\n", ir[q].name, ir[q].description, ir[q].isText ? "" : " [binary, not shown]", txt);
                    if (wm) printf("wmma in %s (%s): %d\n", ir[q].name, ir[q].description, wm);
                    if (strstr(ir[q].name, "ssembly") || strstr(ir[q].name, "ISA") || strstr(ir[q].name, "asm")) {   /* "Assembly" in RADV */
                        for (k = 0; k < NW; k++) cnt[k] += count_word(txt, watch[k], 1);
                        wmma += wm;
                    }
                    free(ir[q].pData);
                }
                if (!nir) printf("(the driver gave no internal representation)\n");
            }
            printf("SUMMARY %s:", job[s].name);
            for (k = 0; k < NW; k++) if (cnt[k]) printf(" %s=%d", watch[k], cnt[k]);
            printf(" wmma=%d%s\n", wmma, nep ? "" : " (no executables reported)");
            fvkDestroyPipeline(dev, p, NULL);
            fvkDestroyShaderModule(dev, sm, NULL);
        }
        fvkDestroyPipelineLayout(dev, pl, NULL);
        fvkDestroyDescriptorSetLayout(dev, dsl, NULL);
        fvkDestroyDevice(dev, NULL);
    }
    fvkDestroyInstance(inst, NULL);
    return rc;
}
