// SPDX-License-Identifier: GPL-3.0-or-later
// Optional 2x path. The NPU reads two RGBA buffers and writes one intermediate.
// All Vulkan state here belongs to the present thread. The local service owns
// DSP calls and parameter extraction, including the first (slow) DLL decode.
#include "../vka.h"
#include "hexagon/lsfg_npu_local.h"
#include "lsfg_hex.h"
#include "lsfg_budget.h"
#include <android/hardware_buffer.h>
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

typedef struct {
    AHardwareBuffer *ahb;
    VkDeviceMemory memory;
    VkBuffer buffer;
    int slot;
} surface;

static struct {
    lsfg_npu *client;
    surface planes[3];
    unsigned stride, frame;
    int ready, failed, last_slot;
    int hud_supported, hud_active, hud_reported;
    double hud_ms;
    uint64_t total_us;
    unsigned samples;
    double started;
    VkExtent2D size;
    float ratio;
} H;

static void log_line(void *ctx, const char *msg) {
    (void)ctx;
    VLOG("LSFG NPU: %s", msg);
}

// Called after the queue drains, including on a flow or resolution change.
void lsfg_hex_close(void) {
    if (H.client) lsfg_npu_close(H.client);
    for (int i = 0; i < 3; i++) {
        surface *p = H.planes + i;
        if (p->buffer) vk.vkDestroyBuffer(V.dev, p->buffer, NULL);
        if (p->memory) vk.vkFreeMemory(V.dev, p->memory, NULL);
        if (p->ahb) AHardwareBuffer_release(p->ahb);
    }
    int failed = H.failed;
    memset(&H, 0, sizeof H);
    H.failed = failed;
}

static int fail(const char *why) {
    VLOG("LSFG NPU: %s, using Vulkan", why);
    H.failed = 1;
    if (H.client) { lsfg_npu_close(H.client); H.client = NULL; }
    H.ready = 0;
    return 0;
}

static int shared_surface(surface *p, uint32_t bytes, VkBufferUsageFlags usage) {
    typedef struct { int version, numFds, numInts, data[]; } handle;
    const handle *(*native_handle)(const AHardwareBuffer *) = dlsym(RTLD_DEFAULT, "AHardwareBuffer_getNativeHandle");
    PFN_vkGetAndroidHardwareBufferPropertiesANDROID properties = (PFN_vkGetAndroidHardwareBufferPropertiesANDROID)
        vk.vkGetDeviceProcAddr(V.dev, "vkGetAndroidHardwareBufferPropertiesANDROID");
    if (!native_handle || !properties) return fail("hardware buffer sharing unavailable");
    AHardwareBuffer_Desc desc = {.width = bytes, .height = 1, .layers = 1, .format = AHARDWAREBUFFER_FORMAT_BLOB,
        .usage = AHARDWAREBUFFER_USAGE_GPU_DATA_BUFFER};
    if (AHardwareBuffer_allocate(&desc, &p->ahb)) return fail("buffer allocation failed");
    const handle *h = native_handle(p->ahb);
    if (!h || h->numFds < 1) return fail("no DMA buffer");
    VkAndroidHardwareBufferPropertiesANDROID props = {VK_STRUCTURE_TYPE_ANDROID_HARDWARE_BUFFER_PROPERTIES_ANDROID};
    if (properties(V.dev, p->ahb, &props) || props.allocationSize < bytes) return fail("incompatible hardware buffer");
    VkExternalMemoryBufferCreateInfo ext = {VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO,
        .handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_ANDROID_HARDWARE_BUFFER_BIT_ANDROID};
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .pNext = &ext, .size = bytes, .usage = usage};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &p->buffer)) return fail("Vulkan buffer creation failed");
    VkMemoryRequirements req;
    vk.vkGetBufferMemoryRequirements(V.dev, p->buffer, &req);
    uint32_t types = req.memoryTypeBits & props.memoryTypeBits;
    if (!types || req.size > props.allocationSize) return fail("no shared memory type");
    VkImportAndroidHardwareBufferInfoANDROID imp = {VK_STRUCTURE_TYPE_IMPORT_ANDROID_HARDWARE_BUFFER_INFO_ANDROID, .buffer = p->ahb};
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &imp,
        .allocationSize = props.allocationSize, .memoryTypeIndex = (uint32_t)__builtin_ctz(types)};
    if (vk.vkAllocateMemory(V.dev, &ai, NULL, &p->memory) || vk.vkBindBufferMemory(V.dev, p->buffer, p->memory, 0))
        return fail("Vulkan import failed");
    p->slot = lsfg_npu_t2_map(H.client, h->data[0], bytes, 150);
    return p->slot > 0 || fail("DSP buffer mapping refused");
}

int lsfg_hex_ready(VkExtent2D size, int scale, double now) {
    const char *dir = getenv("DM_LSFG_DSP_DIR");
    if (!dir || !*dir || H.failed || size.width > 1920 || size.height > 1080) return 0;
    if (H.ready) return 1;
    if (!H.client) {
        lsfg_npu_local_config cfg;
        lsfg_npu_local_config_init(&cfg);
        cfg.dsp_dir = dir; cfg.params_dir = dir; cfg.dll_path = getenv("DM_LSFG_DLL"); cfg.log = log_line;
        unsigned w = size.width * scale / 100, h = size.height * scale / 100;
        if (!w || !h || !cfg.dll_path) return 0;
        H.size = size; H.stride = (size.width * 4 + 127u) & ~127u;
        H.ratio = (float)size.width / w;
        H.started = now;
        H.client = lsfg_npu_local_open(&cfg, w, h);
        if (!H.client) return fail("could not start the local service");
    }
    int status = lsfg_npu_ready(H.client);
    if (!status && now - H.started < 20) return 0;
    if (status != 1 || !(lsfg_npu_layout(H.client)->plan & (1u << LSFG_NPU_PLAN_TIER2))) return fail("Tier 2 unavailable");
    H.hud_supported = !!(lsfg_npu_layout(H.client)->plan & (1u << LSFG_NPU_PLAN_BACTERIA));
    H.hud_ms = lsfg_hud_cost_ms(size.width, size.height, size.width * scale / 100,
                                size.height * scale / 100, lsfg_npu_layout(H.client)->t2[0]);
    uint32_t bytes = (H.stride * size.height + 16383u) & ~16383u;
    for (int i = 0; i < 3; i++)
        if (!shared_surface(H.planes + i, bytes, i == 2 ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT : VK_BUFFER_USAGE_TRANSFER_DST_BIT)) return 0;
    VLOG("LSFG NPU: ready for %ux%u, %d%% flow", size.width, size.height, scale);
    return H.ready = 1;
}

int lsfg_hex_hud(double period) {
    if (!H.ready) return 0;
    int requested = VKA_ENV("DM_LSFG_BACTERIA", 0);
    int active = lsfg_hud_allowed(requested, H.hud_supported, H.size.width, H.size.height, H.hud_ms, period);
    if (!H.hud_reported || H.hud_active != active) {
        const char *mode = active ? "enabled" : !requested ? "off" : !H.hud_supported ? "unsupported" :
                           ((H.size.width | H.size.height) & 3u) ? "unaligned size" : "over budget";
        VLOG("LSFG NPU: BacterIA %s (estimated pair %.2f ms, budget %.2f ms)", mode, H.hud_ms, period * 800);
        H.hud_active = active;
        H.hud_reported = 1;
        H.total_us = H.samples = 0;
    }
    return active;
}

static void transfer_owner(VkCommandBuffer cb, surface *p, int acquire, VkAccessFlags access) {
    VkBufferMemoryBarrier b = {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
        .srcAccessMask = acquire ? 0 : access, .dstAccessMask = acquire ? access : 0,
        .srcQueueFamilyIndex = acquire ? VK_QUEUE_FAMILY_FOREIGN_EXT : V.qf,
        .dstQueueFamilyIndex = acquire ? V.qf : VK_QUEUE_FAMILY_FOREIGN_EXT,
        .buffer = p->buffer, .size = VK_WHOLE_SIZE};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 1, &b, 0, NULL);
}

static VkBufferImageCopy region(void) {
    return (VkBufferImageCopy){.bufferRowLength = H.stride / 4,
        .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {H.size.width, H.size.height, 1}};
}

void lsfg_hex_input(VkCommandBuffer cb, VkImage src) {
    surface *p = &H.planes[H.frame % 2];
    VkBufferImageCopy copy = region();
    transfer_owner(cb, p, 1, VK_ACCESS_TRANSFER_WRITE_BIT);
    vk.vkCmdCopyImageToBuffer(cb, src, VK_IMAGE_LAYOUT_GENERAL, p->buffer, 1, &copy);
    transfer_owner(cb, p, 0, VK_ACCESS_TRANSFER_WRITE_BIT);
}

int lsfg_hex_run(int generate) {
    int gen = generate && H.frame > 0;
    int32_t args[TFG_ARGS_N] = {0};
    args[TFG_ARG_FLAGS] = TFG_DO_MIPMAPS | TFG_CACHE_INV_CUR;
    args[TFG_ARG_PREV_SLOT] = gen ? H.planes[1 - H.frame % 2].slot : -1;
    if (gen) {
        args[TFG_ARG_FLAGS] |= TFG_DO_GENERATE | TFG_CACHE_FLUSH_OUT;
        // The last successful input remains DSP-owned until reused by Vulkan.
        if (args[TFG_ARG_PREV_SLOT] != H.last_slot) args[TFG_ARG_FLAGS] |= TFG_CACHE_INV_PREV;
        if (H.hud_active) args[TFG_ARG_FLAGS] |= TFG_DO_BACTERIA;
    }
    args[TFG_ARG_CUR_SLOT] = H.planes[H.frame % 2].slot;
    args[TFG_ARG_OUT_SLOT] = gen ? H.planes[2].slot : -1;
    args[TFG_ARG_REAL_ROT_SLOT] = -1;
    args[TFG_ARG_PREV_STRIDE] = args[TFG_ARG_CUR_STRIDE] = args[TFG_ARG_OUT_STRIDE] = H.stride;
    args[TFG_ARG_IMG_W] = H.size.width;
    args[TFG_ARG_IMG_H] = H.size.height;
    memcpy(args + TFG_ARG_RIS_F32, &H.ratio, sizeof(float));
    lsfg_npu_msg done;
    if (!lsfg_npu_t2_send(H.client, LSFG_NPU_PLAN_MOTION, ++H.frame, 0, args, 0, 0) ||
        !lsfg_npu_recv(H.client, 150, &done) || done.status) return fail("no valid answer for this frame");
    H.last_slot = args[TFG_ARG_CUR_SLOT];
    if (gen) {
        H.total_us += done.exec_us[0] + done.exec_us[1];
        if (++H.samples == 120) {
            VLOG("LSFG NPU: BacterIA %s, 120 generated frames averaged %.2f ms on DSP",
                 H.hud_active ? "on" : "off", H.total_us / 120000.0);
            H.samples = 0;
            H.total_us = 0;
        }
    }
    return gen;
}

void lsfg_hex_output(VkCommandBuffer cb, VkImage dst) {
    surface *p = &H.planes[2];
    VkBufferImageCopy copy = region();
    transfer_owner(cb, p, 1, VK_ACCESS_TRANSFER_READ_BIT);
    vk.vkCmdCopyBufferToImage(cb, p->buffer, dst, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
    transfer_owner(cb, p, 0, VK_ACCESS_TRANSFER_READ_BIT);
}
