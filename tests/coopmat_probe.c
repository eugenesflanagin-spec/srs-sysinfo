/* tests/coopmat_probe.c - SRS 4.2 part B, toolchain gate: runs tests/coopmat_probe.comp (a cooperative-matrix multiply) on
 * lavapipe and checks every element of the result exactly against a host sum. LAVAPIPE ONLY: it exits with REFUSED|name
 * unless device 0 is llvmpipe. Started by tests/coopmat-probe-test.sh:
 *
 *   coopmat_probe SPIRV-FILE N [--spoil]       (N a multiple of 4 x the tile width and of the tile height)
 *
 * Output: SHAPES|count, one SHAPE|M|N|K|A|B|C|R|scope|sat line per shape the device offers, PICK|M|N|K, PIN|0or1|sg=S
 * (1 = the subgroup size was pinned with the required-subgroup-size structure), RESULT|N|wrong=W.
 * Exit 0 normally; 3 when W > 0 without --spoil; 2 for a setup problem; 4 for REFUSED.
 * Needs the real Vulkan headers; the loader is opened with dlopen, as tools/vk-isa-dump.c does.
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

#include "gpu_coopmat.h"
#include "gpu_fill.h"

static PFN_vkGetInstanceProcAddr gipa;
static VkInstance inst;
static VkDevice dev;
#define IFN(n) PFN_##n f##n = (PFN_##n)gipa(inst, #n)
#define DFN(n) PFN_##n f##n = (PFN_##n)fvkGetDeviceProcAddr(dev, #n)
#define CK(x) do { VkResult r_ = (x); if (r_ < 0) { fprintf(stderr, "coopmat_probe: %s failed (%d)\n", #x, (int)r_); exit(2); } } while (0)

static uint32_t find_mem(const VkPhysicalDeviceMemoryProperties *mp, uint32_t bits)
{
    VkMemoryPropertyFlags want = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t i;
    for (i = 0; i < mp->memoryTypeCount; i++)
        if ((bits & (1u << i)) && (mp->memoryTypes[i].propertyFlags & want) == want) return i;
    fprintf(stderr, "coopmat_probe: no host-visible coherent memory\n");
    exit(2);
}

int main(int argc, char **argv)
{
    const char *spvfile = argc > 1 ? argv[1] : NULL;
    size_t n = argc > 2 ? (size_t)strtoul(argv[2], NULL, 10) : 0;
    int spoil = argc > 3 && !strcmp(argv[3], "--spoil");
    void *lib;
    VkPhysicalDevice pd[8];
    uint32_t npd = 8, qf, i, nshape = 0, M = 0, N = 0, K = 0;
    VkPhysicalDeviceProperties prop;
    VkCooperativeMatrixPropertiesKHR shp[64];
    gk_cm_shape pshape = { 0 };
    gk_mx_layout lay;
    if (!spvfile || n < 16) { fprintf(stderr, "usage: coopmat_probe SPIRV-FILE N [--spoil]\n"); return 2; }
    if (!(lib = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL)) || !(gipa = (PFN_vkGetInstanceProcAddr)dlsym(lib, "vkGetInstanceProcAddr"))) {
        fprintf(stderr, "coopmat_probe: no Vulkan loader: %s\n", dlerror());
        return 2;
    }
    {
        PFN_vkCreateInstance fvkCreateInstance = (PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance");
        VkApplicationInfo ai = { VK_STRUCTURE_TYPE_APPLICATION_INFO, NULL, "coopmat-probe", 1, "SRS", 1, VK_API_VERSION_1_1 };
        VkInstanceCreateInfo ici = { VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, NULL, 0, &ai, 0, NULL, 0, NULL };
        CK(fvkCreateInstance(&ici, NULL, &inst));
    }
    IFN(vkEnumeratePhysicalDevices);
    IFN(vkGetPhysicalDeviceProperties);
    IFN(vkGetPhysicalDeviceProperties2);
    IFN(vkGetPhysicalDeviceFeatures2);
    IFN(vkGetPhysicalDeviceMemoryProperties);
    IFN(vkGetPhysicalDeviceQueueFamilyProperties);
    IFN(vkEnumerateDeviceExtensionProperties);
    IFN(vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR);   /* the loader does not export it: only vkGetInstanceProcAddr finds it */
    IFN(vkCreateDevice);
    IFN(vkGetDeviceProcAddr);
    if (!fvkGetPhysicalDeviceCooperativeMatrixPropertiesKHR) { printf("NOCOOPMAT|the loader has no vkGetPhysicalDeviceCooperativeMatrixPropertiesKHR\n"); return 2; }
    CK(fvkEnumeratePhysicalDevices(inst, &npd, pd));
    if (!npd) { fprintf(stderr, "coopmat_probe: no Vulkan device\n"); return 2; }
    fvkGetPhysicalDeviceProperties(pd[0], &prop);
    if (!strstr(prop.deviceName, "llvmpipe")) { printf("REFUSED|%s\n", prop.deviceName); return 4; }

    /* the shapes the device offers; gk_cm_pick (gpu_coopmat.h) chooses: 16x16x16 FP16 x FP16 -> FP32 at subgroup scope, else the largest allowed shape */
    {
        uint32_t cnt = 64;
        int pick;
        gk_cm_shape gl[64];
        for (i = 0; i < 64; i++) { memset(&shp[i], 0, sizeof shp[i]); shp[i].sType = VK_STRUCTURE_TYPE_COOPERATIVE_MATRIX_PROPERTIES_KHR; }
        CK(fvkGetPhysicalDeviceCooperativeMatrixPropertiesKHR(pd[0], &cnt, shp));
        nshape = cnt;
        printf("SHAPES|%u\n", nshape);
        for (i = 0; i < nshape; i++) {
            const VkCooperativeMatrixPropertiesKHR *s = &shp[i];
            printf("SHAPE|%u|%u|%u|%d|%d|%d|%d|%d|%d\n", s->MSize, s->NSize, s->KSize, (int)s->AType, (int)s->BType, (int)s->CType,
                   (int)s->ResultType, (int)s->scope, (int)s->saturatingAccumulation);
            gl[i] = (gk_cm_shape){ s->MSize, s->NSize, s->KSize, (int)s->AType, (int)s->BType, (int)s->CType, (int)s->ResultType, (int)s->scope,
                                   (int)s->saturatingAccumulation };
        }
        pick = gk_cm_pick(gl, (int)nshape);
        if (pick < 0) { printf("NOSHAPE|no FP16 x FP16 -> FP32 shape at subgroup scope that SRS can use\n"); return 2; }
        pshape = gl[pick];
        M = pshape.m; N = pshape.n; K = pshape.k;
        printf("PICK|%u|%u|%u\n", M, N, K);
    }

    /* subgroup sizes and the features to switch on */
    VkPhysicalDeviceSubgroupSizeControlProperties ssp = { (VkStructureType)1000225000, NULL, 0, 0, 0, 0 };
    VkPhysicalDeviceSubgroupProperties sgp = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &ssp, 0, 0, 0, 0 };
    VkPhysicalDeviceProperties2 p2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &sgp, { 0 } };
    VkPhysicalDeviceSubgroupSizeControlFeatures sf = { (VkStructureType)1000225002, NULL, 0, 0 };
    VkPhysicalDeviceShaderFloat16Int8Features f16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES, &sf, 0, 0 };
    VkPhysicalDevice16BitStorageFeatures st16 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES, &f16, 0, 0, 0, 0 };
    VkPhysicalDeviceVulkanMemoryModelFeatures mm = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES, &st16, 0, 0, 0 };
    VkPhysicalDeviceCooperativeMatrixFeaturesKHR cmf = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_COOPERATIVE_MATRIX_FEATURES_KHR, &mm, 0, 0 };
    VkPhysicalDeviceFeatures2 f2 = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &cmf, { 0 } };
    uint32_t sg, pin;
    {   /* extensions: the ones the plan names, whenever the device lists them */
        static const char *const want[] = { "VK_KHR_cooperative_matrix", "VK_KHR_vulkan_memory_model", "VK_EXT_subgroup_size_control",
                                            "VK_KHR_shader_float16_int8", "VK_KHR_16bit_storage" };
        const char *ext[5];
        uint32_t ne = 0, nx = 0, w;
        VkExtensionProperties *xp;
        float prio = 1;
        VkQueueFamilyProperties q[16];
        uint32_t nq = 16;
        VkDeviceQueueCreateInfo qci;
        VkDeviceCreateInfo dci;
        fvkGetPhysicalDeviceProperties2(pd[0], &p2);
        fvkGetPhysicalDeviceFeatures2(pd[0], &f2);
        if (!cmf.cooperativeMatrix) { printf("NOCOOPMAT|cooperativeMatrix is not supported\n"); return 2; }
        if (!mm.vulkanMemoryModel || !st16.storageBuffer16BitAccess || !f16.shaderFloat16 || !sf.computeFullSubgroups) {
            printf("NOFEATURE|memory model %u, 16-bit storage %u, shaderFloat16 %u, full subgroups %u\n", mm.vulkanMemoryModel,
                   st16.storageBuffer16BitAccess, f16.shaderFloat16, sf.computeFullSubgroups);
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
        memset(&f2.features, 0, sizeof f2.features);
        printf("PIN|%u|sg=%u\n", pin, sg);
        /* gk_mx_layout_for gives the local size (4 x the subgroup size) and refuses a size the device cannot run; the probe's own
           dispatch keeps one subgroup per tile (not the 2 x 2 tiles per subgroup of the real layout), so only .local is used here */
        if (gk_mx_layout_for(n, &pshape, sg, pin ? sg : sgp.subgroupSize, prop.limits.maxComputeWorkGroupInvocations, &lay)) {
            printf("NOSHAPE|no workgroup layout for %ux%ux%u at subgroup size %u\n", pshape.m, pshape.n, pshape.k, sg);
            return 2;
        }
        CK(fvkEnumerateDeviceExtensionProperties(pd[0], NULL, &nx, NULL));
        xp = calloc(nx + 1, sizeof *xp);
        CK(fvkEnumerateDeviceExtensionProperties(pd[0], NULL, &nx, xp));
        for (w = 0; w < 5; w++) {
            uint32_t x;
            for (x = 0; x < nx && strcmp(xp[x].extensionName, want[w]); x++) ;
            if (x < nx) ext[ne++] = want[w];
            else if (w == 0) { printf("NOCOOPMAT|VK_KHR_cooperative_matrix is not listed\n"); return 2; }
        }
        fvkGetPhysicalDeviceQueueFamilyProperties(pd[0], &nq, q);
        for (qf = 0; qf < nq && !(q[qf].queueFlags & VK_QUEUE_COMPUTE_BIT); qf++) ;
        if (qf == nq) { fprintf(stderr, "coopmat_probe: no compute queue family\n"); return 2; }
        qci = (VkDeviceQueueCreateInfo){ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, NULL, 0, qf, 1, &prio };
        dci = (VkDeviceCreateInfo){ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &f2, 0, 1, &qci, 0, NULL, ne, ext, NULL };
        CK(fvkCreateDevice(pd[0], &dci, NULL, &dev));
        free(xp);
    }
    {
        DFN(vkGetDeviceQueue); DFN(vkCreateBuffer); DFN(vkGetBufferMemoryRequirements); DFN(vkAllocateMemory); DFN(vkBindBufferMemory);
        DFN(vkMapMemory); DFN(vkCreateShaderModule); DFN(vkCreateDescriptorSetLayout); DFN(vkCreatePipelineLayout);
        DFN(vkCreateComputePipelines); DFN(vkCreateDescriptorPool); DFN(vkAllocateDescriptorSets); DFN(vkUpdateDescriptorSets);
        DFN(vkCreateCommandPool); DFN(vkAllocateCommandBuffers); DFN(vkBeginCommandBuffer); DFN(vkCmdBindPipeline);
        DFN(vkCmdBindDescriptorSets); DFN(vkCmdPushConstants); DFN(vkCmdDispatch); DFN(vkEndCommandBuffer); DFN(vkQueueSubmit);
        DFN(vkQueueWaitIdle);
        VkPhysicalDeviceMemoryProperties mp;
        VkQueue queue;
        VkBuffer buf[3];
        void *map[3];
        size_t bytes = n * n * 2, x, y, k, wrong = 0;
        uint32_t *spv, spvlen;
        FILE *fp;
        int b;
        if (n % (4 * N) || n % M || n % K) { fprintf(stderr, "coopmat_probe: N must be a multiple of %u (4 x tile width), %u and %u\n", 4 * N, M, K); return 2; }
        if (!(fp = fopen(spvfile, "rb"))) { fprintf(stderr, "coopmat_probe: cannot open %s\n", spvfile); return 2; }
        fseek(fp, 0, SEEK_END);
        spvlen = (uint32_t)ftell(fp);
        fseek(fp, 0, SEEK_SET);
        spv = malloc(spvlen);
        if (!spv || fread(spv, 1, spvlen, fp) != spvlen) { fprintf(stderr, "coopmat_probe: cannot read %s\n", spvfile); return 2; }
        fclose(fp);
        fvkGetPhysicalDeviceMemoryProperties(pd[0], &mp);
        fvkGetDeviceQueue(dev, qf, 0, &queue);
        for (b = 0; b < 3; b++) {
            VkBufferCreateInfo bi = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, NULL, 0, bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, VK_SHARING_MODE_EXCLUSIVE, 0, NULL };
            VkMemoryRequirements mr;
            VkDeviceMemory mem;
            CK(fvkCreateBuffer(dev, &bi, NULL, &buf[b]));
            fvkGetBufferMemoryRequirements(dev, buf[b], &mr);
            VkMemoryAllocateInfo mai = { VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, NULL, mr.size, find_mem(&mp, mr.memoryTypeBits) };
            CK(fvkAllocateMemory(dev, &mai, NULL, &mem));
            CK(fvkBindBufferMemory(dev, buf[b], mem, 0));
            CK(fvkMapMemory(dev, mem, 0, VK_WHOLE_SIZE, 0, &map[b]));
        }
        gk_fill(map[0], n, 2, 0);
        gk_fill(map[1], n, 2, 1);
        memset(map[2], 0xFF, bytes);   /* NaN halves: an untouched output cannot pass for a result */

        VkDescriptorSetLayoutBinding lb[3];
        for (b = 0; b < 3; b++) lb[b] = (VkDescriptorSetLayoutBinding){ (uint32_t)b, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL };
        VkDescriptorSetLayoutCreateInfo dsl = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, NULL, 0, 3, lb };
        VkDescriptorSetLayout setl;
        CK(fvkCreateDescriptorSetLayout(dev, &dsl, NULL, &setl));
        VkPushConstantRange pcr = { VK_SHADER_STAGE_COMPUTE_BIT, 0, 4 };
        VkPipelineLayoutCreateInfo pli = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, NULL, 0, 1, &setl, 1, &pcr };
        VkPipelineLayout pl;
        CK(fvkCreatePipelineLayout(dev, &pli, NULL, &pl));
        VkShaderModuleCreateInfo smi = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, NULL, 0, spvlen, spv };
        VkShaderModule sm;
        CK(fvkCreateShaderModule(dev, &smi, NULL, &sm));

        /* spec constants: 0 = TM, 1 = TN, 2 = TK, 3 = local size x (four subgroups); full subgroups flag (0x2); the size pinned when pin = 1 */
        uint32_t sd[4] = { M, N, K, lay.local };
        VkSpecializationMapEntry se[4] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 } };
        VkSpecializationInfo si = { 4, se, sizeof sd, sd };
        VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rs = { (VkStructureType)1000225001, NULL, sg };
        VkComputePipelineCreateInfo cpi = { VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, NULL, 0,
            { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, pin ? &rs : NULL, 0x2, VK_SHADER_STAGE_COMPUTE_BIT, sm, "main", &si }, pl, VK_NULL_HANDLE, 0 };
        VkPipeline pipe;
        CK(fvkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, NULL, &pipe));

        VkDescriptorPoolSize dps = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 };
        VkDescriptorPoolCreateInfo dpi = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, NULL, 0, 1, 1, &dps };
        VkDescriptorPool dp;
        CK(fvkCreateDescriptorPool(dev, &dpi, NULL, &dp));
        VkDescriptorSetAllocateInfo dai = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, NULL, dp, 1, &setl };
        VkDescriptorSet ds;
        CK(fvkAllocateDescriptorSets(dev, &dai, &ds));
        VkDescriptorBufferInfo dbi[3];
        VkWriteDescriptorSet wr[3];
        for (b = 0; b < 3; b++) {
            dbi[b] = (VkDescriptorBufferInfo){ buf[b], 0, VK_WHOLE_SIZE };
            wr[b] = (VkWriteDescriptorSet){ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, ds, (uint32_t)b, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &dbi[b], NULL };
        }
        fvkUpdateDescriptorSets(dev, 3, wr, 0, NULL);

        VkCommandPoolCreateInfo cpci = { VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, NULL, 0, qf };
        VkCommandPool cp;
        CK(fvkCreateCommandPool(dev, &cpci, NULL, &cp));
        VkCommandBufferAllocateInfo cbai = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, NULL, cp, VK_COMMAND_BUFFER_LEVEL_PRIMARY, 1 };
        VkCommandBuffer cb;
        CK(fvkAllocateCommandBuffers(dev, &cbai, &cb));
        VkCommandBufferBeginInfo cbbi = { VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, NULL, VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT, NULL };
        uint32_t pc = (uint32_t)n;
        CK(fvkBeginCommandBuffer(cb, &cbbi));
        fvkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pipe);
        fvkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 1, &ds, 0, NULL);
        fvkCmdPushConstants(cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 4, &pc);
        fvkCmdDispatch(cb, (uint32_t)(n / (4 * N)), (uint32_t)(n / M), 1);   /* 2-D: x = tile columns / 4, y = tile rows */
        CK(fvkEndCommandBuffer(cb));
        VkSubmitInfo sub = { VK_STRUCTURE_TYPE_SUBMIT_INFO, NULL, 0, NULL, NULL, 1, &cb, 0, NULL };
        CK(fvkQueueSubmit(queue, 1, &sub, VK_NULL_HANDLE));
        CK(fvkQueueWaitIdle(queue));

        /* every element against the host sum (whole numbers only, so the double sum is exact) */
        {
            const uint16_t *A = map[0], *B = map[1], *C = map[2];
            for (y = 0; y < n; y++)
                for (x = 0; x < n; x++) {
                    double s = 0;
                    for (k = 0; k < n; k++) s += gk_half_to_d(A[y * n + k]) * gk_half_to_d(B[k * n + x]);
                    if (spoil && y == n / 2 && x == n / 3) s += 1.0;
                    if (gk_half_to_d(C[y * n + x]) != s) wrong++;
                }
        }
        printf("RESULT|%zu|wrong=%zu\n", n, wrong);
        return wrong > 0 && !spoil ? 3 : 0;
    }
}
