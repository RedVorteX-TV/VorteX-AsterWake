// SPDX-License-Identifier: GPL-3.0-or-later
// Vela's FSR 4 as the DLSS stand-in's upscaler on Linux (vka_dlss.c modes 5 and 6; dm/games/0400F5802371E000/VELA.md phase 2). Vela's provider
// (zrprod9-cmyk/vela provider/ = dvj5411/fsr4vk + Vela's changes, GPL-3.0) is libawvela.so (linux/host/vela, linux/tools/fetch-vela-provider.sh), loaded
// here with dlopen (DM_VELA_LIB, else libawvela.so next to the host's lib/vela): without it nothing here runs and vka_dlss.c falls back to GSR2.
// The FFX API structures are AMD's own (MIT, the provider's amd-fidelityfx-sdk headers). With VELA_NPU=1 Vela's layer VK_LAYER_VELA_npu runs the network
// on the Hexagon NPU through fsr4npud; the provider falls back to the GPU per frame when the NPU is late or absent. FSR4_VK_ASSET_ROOT names AMD's
// FSR 4.1.1 weights (AppRun: the AppImage's usr/share/fsr4vk); FSR 4.1.2 Lite (mode 6) reads none.
// Adapted from the Bloodborne port's vk_fsr4_vela.cpp (the same provider on the same device).
#include <vulkan/vulkan.h>
#include <dlfcn.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#ifndef __declspec
#define __declspec(x)
#endif
#include "ffx_api.h"
#include "ffx_upscale.h"
#include "vela/awvela.h"

extern "C" {
typedef struct {
    VkInstance inst; VkPhysicalDevice pd; VkDevice dev; uint32_t api; PFN_vkGetDeviceProcAddr gdpa;
    VkImage color, depth, motion, output, exposure;   // RGBA16F, R32F, RG16F (render size), RGBA16F storage (output size), R32F 1x1; all in GENERAL
    uint32_t rw, rh, ow, oh;
    float jitter[2], mv_scale[2], sharpness, frame_ms;
    int reset, lite, npu, hdr;
} vka_vela_frame;
int vka_vela_fsr4_record(VkCommandBuffer cb, const vka_vela_frame *f);
const char *vka_vela_fsr4_error(void);
}

namespace {
struct ApiVersionDesc { ffxApiHeader header; uint32_t apiVersion; };
struct NpuDesc { ffxApiHeader header; uint32_t mode; };
struct BackendVkDesc { ffxCreateContextDescHeader header; VkDevice device; VkPhysicalDevice physicalDevice; PFN_vkGetDeviceProcAddr getDeviceProcAddr; };
constexpr uint64_t kVersionLite = (0xF5A5CA1Eull << 32) | ((4ull << 22) | (1ull << 12) | 2ull);   // " 4.1.2 VK INT8 Lite" (ffx_vk_provider.cpp)

struct Lib {
    void *h = nullptr; bool tried = false; std::string err;
    PfnFfxCreateContext create = nullptr; PfnFfxDestroyContext destroy = nullptr; PfnFfxDispatch dispatch = nullptr;
    PFN_awvelaNpuStats stats = nullptr; PFN_awvelaTakeMessages messages = nullptr;
} L;
struct Ctx {
    ffxContext c = nullptr; uint32_t rw = 0, rh = 0, ow = 0, oh = 0; int lite = -1, npu = -1, hdr = -1;
    PFN_vkCmdPipelineBarrier barrier = nullptr; uint64_t frames = 0;
} C;
std::string g_err;
std::mutex g_mu;

void msg(uint32_t type, const wchar_t *text) {
    std::string s; for (const wchar_t *p = text; p && *p; ++p) s.push_back(*p < 128 ? char(*p) : '?');
    fprintf(stderr, "[dm] [vk] Vela FSR 4 %s: %s\n", type == FFX_API_MESSAGE_TYPE_ERROR ? "error" : "note", s.c_str());
}
bool load() {
    if (L.tried) return L.h != nullptr;
    L.tried = true;
    std::string path;
    if (const char *e = getenv("DM_VELA_LIB"); e && *e) path = e; else path = "libawvela.so";
    L.h = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
    if (!L.h) { const char *w = dlerror(); L.err = "cannot load " + path + ": " + (w ? w : "?"); return false; }
    L.create = (PfnFfxCreateContext)dlsym(L.h, "ffxCreateContext"); L.destroy = (PfnFfxDestroyContext)dlsym(L.h, "ffxDestroyContext");
    L.dispatch = (PfnFfxDispatch)dlsym(L.h, "ffxDispatch");
    L.stats = (PFN_awvelaNpuStats)dlsym(L.h, AWVELA_NPU_STATS); L.messages = (PFN_awvelaTakeMessages)dlsym(L.h, AWVELA_TAKE_MESSAGES);
    if (!L.create || !L.destroy || !L.dispatch) { L.err = path + " lacks the FFX entry points"; dlclose(L.h); L.h = nullptr; return false; }
    fprintf(stderr, "[dm] [vk] Vela FSR 4: provider loaded from %s (assets %s)\n", path.c_str(), getenv("FSR4_VK_ASSET_ROOT") ? getenv("FSR4_VK_ASSET_ROOT") : "(FSR4_VK_ASSET_ROOT unset)");
    return true;
}
void destroy() { if (C.c) { L.destroy(&C.c, nullptr); C.c = nullptr; } }
bool create(const vka_vela_frame *f) {
    destroy();
    NpuDesc npu{}; npu.header.type = AWVELA_DESC_TYPE_NPU; npu.mode = 1;
    ffxOverrideVersion ver{}; ver.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; ver.versionId = kVersionLite;
    ApiVersionDesc api{}; api.header.type = AWVELA_DESC_TYPE_API_VERSION; api.apiVersion = f->api;
    ffxApiHeader *tail = &api.header;
    if (f->npu) { tail->pNext = &npu.header; tail = &npu.header; }
    if (f->lite) { tail->pNext = &ver.header; tail = &ver.header; }
    BackendVkDesc be{}; be.header.type = AWVELA_DESC_TYPE_BACKEND_VK; be.header.pNext = &api.header; be.device = f->dev; be.physicalDevice = f->pd; be.getDeviceProcAddr = f->gdpa;
    ffxCreateContextDescUpscale d{};
    d.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; d.header.pNext = &be.header;
    d.flags = FFX_UPSCALE_ENABLE_DEPTH_INVERTED | (f->hdr ? FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE : 0u);
    // Vela's NPU graphs and FSR 4.1.2 Lite need the 1080p model: the context is made for 1920x1080 whatever the output (vka_dlss.c draws 1920x1080 anyway)
    d.maxUpscaleSize = {f->ow <= 1920 && f->oh <= 1080 ? 1920u : f->ow, f->ow <= 1920 && f->oh <= 1080 ? 1080u : f->oh};
    d.maxRenderSize = {f->rw, f->rh};
    d.fpMessage = msg;
    ffxReturnCode_t r = L.create(&C.c, &d.header, nullptr);
    if (r != FFX_API_RETURN_OK) { C.c = nullptr; g_err = "context creation failed (" + std::to_string(r) + ")"; return false; }
    C.rw = f->rw; C.rh = f->rh; C.ow = f->ow; C.oh = f->oh; C.lite = f->lite; C.npu = f->npu; C.hdr = f->hdr; C.frames = 0;
    fprintf(stderr, "[dm] [vk] Vela FSR 4: %s context %ux%u -> %ux%u%s%s\n", f->lite ? "4.1.2 Lite" : "4.1.1", f->rw, f->rh, f->ow, f->oh,
            f->npu ? ", network on the NPU when it is in time (VK_LAYER_VELA_npu)" : ", network on the GPU", f->hdr ? ", HDR input" : "");
    return true;
}
void barrier(VkCommandBuffer cb, const VkImage *im, int n, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b[4] = {};
    for (int i = 0; i < n; i++) {
        b[i].sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b[i].srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
        b[i].dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT;
        b[i].oldLayout = from; b[i].newLayout = to; b[i].srcQueueFamilyIndex = b[i].dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b[i].image = im[i]; b[i].subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    }
    C.barrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, (uint32_t)n, b);
}
FfxApiResource res(VkImage im, uint32_t fmt, uint32_t w, uint32_t h, uint32_t state) {
    FfxApiResource r{}; r.resource = (void *)im; r.description.type = FFX_API_RESOURCE_TYPE_TEXTURE2D; r.description.format = fmt;
    r.description.width = w; r.description.height = h; r.description.depth = 1; r.description.mipCount = 1; r.state = state; return r;
}
}

extern "C" const char *vka_vela_fsr4_error(void) { return g_err.empty() ? (L.err.empty() ? "" : L.err.c_str()) : g_err.c_str(); }

extern "C" int vka_vela_fsr4_record(VkCommandBuffer cb, const vka_vela_frame *f) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!load()) { g_err = L.err; return 0; }
    if (!C.barrier) C.barrier = (PFN_vkCmdPipelineBarrier)f->gdpa(f->dev, "vkCmdPipelineBarrier");
    // Output size, render size, the model and the NPU request are fixed per context: a change makes a new one (the history starts again anyway).
    // The previous context's frames may still be in flight: the provider keeps 8 slots and the caller waited for nothing, so its destruction waits for the device
    if (!C.c || f->rw != C.rw || f->rh != C.rh || f->ow != C.ow || f->oh != C.oh || f->lite != C.lite || f->npu != C.npu || f->hdr != C.hdr) {
        if (C.c) { PFN_vkDeviceWaitIdle wi = (PFN_vkDeviceWaitIdle)f->gdpa(f->dev, "vkDeviceWaitIdle"); if (wi) wi(f->dev); }
        if (!create(f)) return 0;
    }
    ffxDispatchDescUpscale d{};
    d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE; d.commandList = cb;
    d.color = res(f->color, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT, f->rw, f->rh, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.depth = res(f->depth, FFX_API_SURFACE_FORMAT_R32_FLOAT, f->rw, f->rh, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.motionVectors = res(f->motion, FFX_API_SURFACE_FORMAT_R16G16_FLOAT, f->rw, f->rh, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.exposure = res(f->exposure, FFX_API_SURFACE_FORMAT_R32_FLOAT, 1, 1, FFX_API_RESOURCE_STATE_COMPUTE_READ);
    d.output = res(f->output, FFX_API_SURFACE_FORMAT_R16G16B16A16_FLOAT, f->ow, f->oh, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
    d.jitterOffset = {f->jitter[0], f->jitter[1]};
    d.motionVectorScale = {f->mv_scale[0], f->mv_scale[1]};
    d.renderSize = {f->rw, f->rh}; d.upscaleSize = {f->ow, f->oh};
    d.enableSharpening = f->sharpness > 0; d.sharpness = f->sharpness;
    d.frameTimeDelta = f->frame_ms; d.preExposure = 1.0f; d.reset = f->reset;
    d.cameraNear = 0.1f; d.cameraFar = 10000.0f; d.cameraFovAngleVertical = 1.0f; d.viewSpaceToMetersFactor = 1.0f;
    const VkImage in[4] = {f->color, f->depth, f->motion, f->exposure};
    barrier(cb, in, 4, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    ffxReturnCode_t r = L.dispatch(&C.c, &d.header);
    barrier(cb, in, 4, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL);
    if (L.messages) { char t[2048]; if (L.messages(t, sizeof t) > 0) fprintf(stderr, "%s", t); }
    if (r != FFX_API_RETURN_OK) { g_err = "dispatch failed (" + std::to_string(r) + ")"; return 0; }
    C.frames++;
    if (L.stats && (C.frames == 60 || C.frames % 1800 == 0)) {
        uint64_t fr = 0, npu = 0, gpu = 0; int layer = 0;
        if (L.stats(&fr, &npu, &gpu, &layer)) fprintf(stderr, "[dm] [vk] Vela FSR 4: %llu frames, NPU answered %llu, GPU fallback %llu, NPU layer %d (2 up, -1 none)\n",
                                                      (unsigned long long)fr, (unsigned long long)npu, (unsigned long long)gpu, layer);
        else fprintf(stderr, "[dm] [vk] Vela FSR 4: %llu frames, no NPU bridge (network on the GPU)\n", (unsigned long long)C.frames);
    }
    g_err.clear();
    return 1;
}
