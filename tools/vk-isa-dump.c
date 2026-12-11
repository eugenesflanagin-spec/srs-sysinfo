/* tools/vk-isa-dump.c - show the machine code a Vulkan driver makes of SRS's GPU benchmark shaders, WITHOUT running them.
 * Pipeline-only: it creates a Vulkan instance and device, builds the compute pipelines from bench_gpu_spv.inc and reads the
 * driver's own disassembly through VK_KHR_pipeline_executable_properties. It never asks for a queue, never records or submits
 * a command buffer and never allocates GPU memory, so no shader ever runs.
 * Not built by the Makefile (a developer tool; it needs the Vulkan headers):
 *
 *   cc -std=c11 -O1 -Wall -Wextra -I. -o vk-isa-dump tools/vk-isa-dump.c -ldl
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
 * Output: per shader the driver's executables (subgroup size, statistics, every internal representation it offers - RADV/ACO
 * gives its IR and the disassembly), then one summary line per shader counting the FMA instructions that matter
 * (v_pk_fma_f16 = packed pairs, v_fma_f16 / v_fmac_f16 = one value at a time, v_dual_fmac_f32 = dual-issued FP32).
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

#define SH(n) { #n, spv_##n, sizeof spv_##n }
static const struct { const char *name; const uint32_t *spv; size_t bytes; } shaders[] = {
    SH(fma32), SH(fma16), SH(fma16s), SH(fma64), SH(imad32), SH(gemm32), SH(gemm16), SH(gemm64), SH(gemm32b), SH(gemm64b),
};
#define NSH ((int)(sizeof shaders / sizeof shaders[0]))

static PFN_vkGetInstanceProcAddr gipa;
#define IFN(n) PFN_##n f##n = (PFN_##n)gipa(inst, #n)

/* instructions counted in the summary (a word match: "v_fma_f16" does not count "v_pk_fma_f16") */
static const char *const watch[] = { "v_pk_fma_f16", "v_fma_f16", "v_fmac_f16", "v_fma_mix_f32", "v_dual_fmac_f32", "v_dual_fma_f32",
                                     "v_fma_f32", "v_fmac_f32", "v_pk_fma_f32", "v_fma_f64" };
#define NW ((int)(sizeof watch / sizeof watch[0]))

static int count_word(const char *text, const char *w)
{
    size_t l = strlen(w);
    int n = 0;
    const char *p = text;
    while ((p = strstr(p, w))) {
        char b = p > text ? p[-1] : ' ', a = p[l];
        if (!(b == '_' || (b >= 'a' && b <= 'z') || (b >= '0' && b <= '9')) && !(a == '_' || (a >= 'a' && a <= 'z') || (a >= '0' && a <= '9'))) n++;
        p += l;
    }
    return n;
}

int main(int argc, char **argv)
{
    const char *pre = getenv("LD_PRELOAD");
    int real = 0, i, j, want[NSH] = { 0 }, any = 0, rc = 0;
    void *lib;
    VkInstance inst;
    VkPhysicalDevice pd[8];
    uint32_t npd = 8, qf = 0;
    VkDevice dev;
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--real-device")) { real = 1; continue; }
        for (j = 0; j < NSH && strcmp(argv[i], shaders[j].name); j++) ;
        if (j == NSH) { fprintf(stderr, "vk-isa-dump: unknown shader '%s'\n", argv[i]); return 2; }
        want[j] = any = 1;
    }
    if (!any) { fprintf(stderr, "usage: vk-isa-dump [--real-device] SHADER...  (e.g. fma16 fma16s fma32)\n"); return 2; }
    if (!real && !(pre && strstr(pre, "drm_shim"))) {
        fprintf(stderr, "vk-isa-dump: refusing to start without Mesa's drm-shim in LD_PRELOAD (no real card); --real-device overrides\n");
        return 2;
    }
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
    IFN(vkGetPhysicalDeviceQueueFamilyProperties);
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
    {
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
        int s;
        for (i = 0; i < 3; i++) b[i] = (VkDescriptorSetLayoutBinding){ (uint32_t)i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        {
            VkDescriptorSetLayoutCreateInfo dci = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, b };
            VkPipelineLayoutCreateInfo pci = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &dsl, 1, &pcr };
            if (fvkCreateDescriptorSetLayout(dev, &dci, NULL, &dsl) || fvkCreatePipelineLayout(dev, &pci, NULL, &pl)) { fprintf(stderr, "vk-isa-dump: layout failed\n"); return 1; }
        }
        for (s = 0; s < NSH; s++) {
            VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, shaders[s].bytes, shaders[s].spv };
            VkShaderModule sm;
            VkComputePipelineCreateInfo cpi;
            VkPipeline p;
            VkPipelineInfoKHR pi;
            VkPipelineExecutablePropertiesKHR ep[8];
            uint32_t nep = 8, e;
            int cnt[NW] = { 0 }, k;
            if (!want[s]) continue;
            printf("\n================ %s\n", shaders[s].name);
            if (fvkCreateShaderModule(dev, &smi, NULL, &sm)) { printf("shader module failed\n"); rc = 1; continue; }
            memset(&cpi, 0, sizeof cpi);
            cpi.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
            cpi.flags = VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR | VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
            cpi.stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
            cpi.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
            cpi.stage.module = sm;
            cpi.stage.pName = "main";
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
                    printf("---- %s (%s)%s\n%s\n", ir[q].name, ir[q].description, ir[q].isText ? "" : " [binary, not shown]", txt);
                    if (strstr(ir[q].name, "ssembly") || strstr(ir[q].name, "ISA") || strstr(ir[q].name, "asm"))   /* "Assembly" in RADV */
                        for (k = 0; k < NW; k++) cnt[k] += count_word(txt, watch[k]);
                    free(ir[q].pData);
                }
                if (!nir) printf("(the driver gave no internal representation)\n");
            }
            printf("SUMMARY %s:", shaders[s].name);
            for (k = 0; k < NW; k++) if (cnt[k]) printf(" %s=%d", watch[k], cnt[k]);
            printf("%s\n", nep ? "" : " (no executables reported)");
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
