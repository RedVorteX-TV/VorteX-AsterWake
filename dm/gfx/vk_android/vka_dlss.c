// NVN2's DLSS (OP_DLSS) on Vulkan: the network has no Vulkan counterpart, so the replay writes the evaluation's output texture with an upscaler of its own
// (vka_exec.c dlss_eval picks it, DM_VK_DLSS, live):
//   2 = FSR 1: the input colour tonemapped (c / (1 + max(c)), the colour is the scene's linear HDR) into a render-size work image, AMD's EASU to the output size,
//       AMD's RCAS, the tonemap undone. EASU's sampling position follows the frame's sub-pixel jitter (nvnDlssParametersSetJitterOffset; DM_VK_DLSS_UNJITTER,
//       default 1), so a still edge lands on the same output pixels every frame instead of crawling.
//   3 = Snapdragon GSR2 3-pass (the default; BSD-3-Clause shaders in gsr2/, LICENSE there): convert, activate (depth clip, luma history), upscale (history
//       accumulation: the temporal anti-aliasing DLSS did), then RCAS and the tonemap undone. DM_VK_GSR2_CLARITY 0..4 (default 2) picks the row c0..c4 of G_TUNES (c2 is m2),
//       from more history (steadier) to less ghosting; DM_VK_GSR2_TUNE (0..7) forces a row; DM_VK_GSR2_VREJ / _VLO / _VK / _SFCAP / _MVNEAR / _BOXMOTW / _BSMOV override fields.
// The colour is read through the input texture's own view format (sfmt; vka_exec.c dlss_eval takes it from the texture, as an image may be shared by a texture and
// its sRGB twin), so an sRGB input arrives linear; RCAS sRGB-encodes for an sRGB output (enc), which the replay stores as its UNORM twin.
// Both end in a 1:1 blit of an RGBA16F work image into the output texture, whose alpha RCAS takes from the input colour (bilinear, where the output pixel lies in the
// input rectangle): NVN2's DLSS keeps the colour's alpha and games composite by it; the upscalers themselves keep colour only.
// DM_VK_DLSS_SHARP (0..100, default 15) is RCAS's strength; DM_VK_DLSS_JX / _JY and
// DM_VK_GSR2_MV are the jitter's and the motion vectors' signs. Every switch is read at every evaluation; DM_VK_GPUPROF lists the passes.
// 0 = not done (no push descriptors, a pipeline or work image failed, no depth or motion for GSR2, the output format cannot be blitted): the caller's bilinear blit
#if defined(__ANDROID__)
#include <stddef.h>
#include "vka.h"
#include "vka_dlss_fsr.h"
#include "gsr2/vka_gsr2_spv.h"
#include "vka_vela_in_spv.h"
#include <time.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum { P_PREP, P_EASU, P_RCAS, P_GCONV, P_GACT, P_GUP, P_COPY, P_VIN, NPIPE };
typedef struct { VkImage img; VkDeviceMemory mem; VkImageView view; uint32_t w, h; VkFormat f; } wimg;
// GSR2's tunes: motion -> current weight, motion -> box shrink, history weight scale, 3-pass box tolerance, the motion ramp (lo, hi; hi <= lo = off), history
// weight scale on the ramp (-1 = hscale), anti-flicker fade and box shrink on the ramp, Catmull-Rom history (1 everywhere, 2 along the ramp), the cap of the
// still-pixel box size (upstream 20), velocity rejection (strength, threshold and slope in pixels of a 640x360 grid), the motion of the output pixel's render
// texel (1) in place of the bilinear one (0)
typedef struct { const char *name; float motw, boxmotw, hscale, boxtol3, mlo, mhi, hsmov, afmot, bsmov, hcr, sfcap, vrej, vlo, vk, mvnear; } g_tune;
static const g_tune G_TUNES[] = {
    {"m1", 0.05f, 0.12f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 0,     2, 20, 0,    0,     0,     0},
    {"r3", 0.03f, 0.02f, 1.25f, 0.03f, 0,    0,    -1, 0, 0,     0, 20, 0,    0,     0,     0},   // dev A/B only
    {"up", 0.05f, 0.05f, 1.0f,  0.05f, 0,    0,    -1, 0, 0,     0, 20, 0,    0,     0,     0},
    {"c0", 0.05f, 0.15f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 0.5f,  2, 12, 0,    0,     0,     1},   // the clarity steps, DM_VK_GSR2_CLARITY 0..4
    {"c1", 0.05f, 0.20f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 0.75f, 2, 8,  0.25f, 0.5f, 1,     1},
    {"m2", 0.05f, 0.30f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 1,     2, 4,  0.5f, 0.5f,  1,     1},   // c2, the default
    {"c3", 0.05f, 0.50f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 1,     2, 2,  0.9f, 0.5f,  1,     1},
    {"c4", 0.05f, 0.50f, 1.25f, 0.03f, 2.0f, 8.0f, -1, 0, 1,     2, 2,  1.0f, 0.75f, 0.75f, 1},
};
enum { G_NT = sizeof G_TUNES / sizeof G_TUNES[0], G_CLARITY0 = 3 };
static float ovr(float v, float o) { return isnan(o) ? v : o; }
static struct {
    int state; VkDescriptorSetLayout dsl; VkPipelineLayout lay; VkPipeline p[NPIPE]; VkSampler ns, ls; int blit_ok; VkFormat blit_fmt;
    wimg t, e, r, ycc, mda[2], mdc, luma[2], h[2];   // FSR 1: t (render size); both: e (scene colour), r (RCAS); GSR2: ycc, mda, mdc, luma (render size), h (history)
    wimg vc, vd, vm, vo, vx;   // Vela FSR 4: colour RGBA16F, depth R32F, motion RG16F (render size), output RGBA16F (1920x1080), exposure R32F 1x1 (1.0)
    double vt;
    int m, hc, lmode; uint64_t n; float lsig[20];
} D;

static int dl_ready(void) {
    if (D.state) return D.state > 0;
    D.state = -1;
    if (!V.push_desc) { VRED("DLSS stand-in: no push descriptors: the bilinear blit instead"); return 0; }
    VkDescriptorSetLayoutBinding b[6];
    for (uint32_t i = 0; i < 6; i++) b[i] = (VkDescriptorSetLayoutBinding){i, i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
    VkDescriptorSetLayoutCreateInfo dl = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, .bindingCount = 6, .pBindings = b};
    VkPushConstantRange pc = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 128};
    VkResult r = vk.vkCreateDescriptorSetLayout(V.dev, &dl, NULL, &D.dsl);
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &D.dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pc};
    if (!r) r = vk.vkCreatePipelineLayout(V.dev, &li, NULL, &D.lay);
    VkSamplerCreateInfo si = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_NEAREST, .minFilter = VK_FILTER_NEAREST, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                              .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f};
    if (!r) r = vk.vkCreateSampler(V.dev, &si, NULL, &D.ns);
    si.magFilter = si.minFilter = VK_FILTER_LINEAR;
    if (!r) r = vk.vkCreateSampler(V.dev, &si, NULL, &D.ls);
    const uint32_t *code[NPIPE] = {vka_dlss_prep, vka_dlss_easu, vka_dlss_rcas, vka_gsr2_convert, vka_gsr2_activate, vka_gsr2_upscale, vka_dlss_copy, vka_vela_in};
    size_t size[NPIPE] = {sizeof vka_dlss_prep, sizeof vka_dlss_easu, sizeof vka_dlss_rcas, sizeof vka_gsr2_convert, sizeof vka_gsr2_activate, sizeof vka_gsr2_upscale, sizeof vka_dlss_copy, sizeof vka_vela_in};
    for (int k = 0; k < NPIPE && !r; k++) {
        VkShaderModuleCreateInfo mi = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size[k], .pCode = code[k]}; VkShaderModule m = VK_NULL_HANDLE;
        r = vk.vkCreateShaderModule(V.dev, &mi, NULL, &m);
        VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}, .layout = D.lay};
        if (!r) r = vk.vkCreateComputePipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &D.p[k]);
        if (m) vk.vkDestroyShaderModule(V.dev, m, NULL);
    }
    if (r) { VRED("DLSS stand-in: pipelines %d: the bilinear blit instead", r); return 0; }
    VkFormatProperties fp; vk.vkGetPhysicalDeviceFormatProperties(V.pd, VK_FORMAT_R16G16B16A16_SFLOAT, &fp);
    if (!(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || !(fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT)) { VRED("DLSS stand-in: RGBA16F is no storage image / blit source here: the bilinear blit instead"); return 0; }
    VLOGQ(present, "DLSS stand-in: FSR 1 and Snapdragon GSR2 3-pass pipelines ready (GSR2: BSD-3-Clause, dm/gfx/vk_android/gsr2/LICENSE)");
    D.state = 1; return 1;
}
static void wimg_free(void *p) { wimg *w = p; vk.vkDestroyImageView(V.dev, w->view, NULL); vk.vkDestroyImage(V.dev, w->img, NULL); vk.vkFreeMemory(V.dev, w->mem, NULL); free(p); }
// An RGBA16F work image of w x h (storage, sampled, blit source, clear target) in GENERAL; a new one is cleared to zeros (a history's first read has weight 0, and 0 * NaN
// is NaN). Returns 2 when it was made now (the history starts again), 1 when it was there, 0 on failure. The old one goes once the GPU is past it
static int wimg_getf(VkCommandBuffer cb, wimg *w, uint32_t width, uint32_t height, VkFormat fmt) {
    if (w->img && w->w == width && w->h == height && w->f == fmt) return 1;
    if (w->img) { wimg *o = malloc(sizeof *o); if (o) { *o = *w; vka_after(vka_fence_last(), wimg_free, o); } }
    memset(w, 0, sizeof *w);
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt, .extent = {width, height, 1}, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    VkResult r = vk.vkCreateImage(V.dev, &ci, NULL, &w->img);
    VkMemoryRequirements mr = {0}; if (!r) vk.vkGetImageMemoryRequirements(V.dev, w->img, &mr);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
    if (!r && ai.memoryTypeIndex == UINT32_MAX) r = VK_ERROR_OUT_OF_DEVICE_MEMORY;
    if (!r) r = vk.vkAllocateMemory(V.dev, &ai, NULL, &w->mem);
    if (!r) r = vk.vkBindImageMemory(V.dev, w->img, w->mem, 0);
    VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = w->img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    if (!r) r = vk.vkCreateImageView(V.dev, &vi, NULL, &w->view);
    if (r) {
        VRED_ONCE("DLSS stand-in: work image %ux%u: %d", width, height, r);
        if (w->view) vk.vkDestroyImageView(V.dev, w->view, NULL);
        if (w->img) vk.vkDestroyImage(V.dev, w->img, NULL);
        if (w->mem) vk.vkFreeMemory(V.dev, w->mem, NULL);
        memset(w, 0, sizeof *w); return 0;
    }
    vka_img_barrier(cb, w->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    VkClearColorValue z = {{0, 0, 0, 0}}; VkImageSubresourceRange rg = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vk.vkCmdClearColorImage(cb, w->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg);
    w->w = width; w->h = height; w->f = fmt; return 2;
}
static int wimg_get(VkCommandBuffer cb, wimg *w, uint32_t width, uint32_t height) { return wimg_getf(cb, w, width, height, VK_FORMAT_R16G16B16A16_SFLOAT); }
// One compute pass: inputs in[0..3] (sampled, GENERAL; missing ones repeat in[0]) with samplers sm, outputs out[0..1] (storage; a missing second repeats the first)
static void dpass(VkCommandBuffer cb, int pipe, const VkImageView in[4], const VkSampler sm[4], VkImageView o0, VkImageView o1, const void *pc, uint32_t w, uint32_t h) {
    VkDescriptorImageInfo ii[6]; VkWriteDescriptorSet wr[6];
    for (int i = 0; i < 6; i++) {
        ii[i] = i < 4 ? (VkDescriptorImageInfo){sm[i] ? sm[i] : D.ns, in[i] ? in[i] : in[0], VK_IMAGE_LAYOUT_GENERAL} : (VkDescriptorImageInfo){VK_NULL_HANDLE, i == 4 || !o1 ? o0 : o1, VK_IMAGE_LAYOUT_GENERAL};
        wr[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = (uint32_t)i, .descriptorCount = 1,
                                       .descriptorType = i < 4 ? VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, .pImageInfo = &ii[i]};
    }
    vk.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.p[pipe]);
    vk.vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, D.lay, 0, 6, wr);
    vk.vkCmdPushConstants(cb, D.lay, VK_SHADER_STAGE_COMPUTE_BIT, 0, 128, pc);
    vk.vkCmdDispatch(cb, (w + 7) / 8, (h + 7) / 8, 1);
    vka_barrier(cb);
    vka_compute_push_invalidate();
}
static uint32_t fbits(float f) { uint32_t u; memcpy(&u, &f, 4); return u; }
// A sampled view of im in fmt (the texture's view format: an sRGB texture's view decodes, see vka_dlss_run), else in the image's own view format
static VkImageView src_view(vka_img *im, uint32_t lv, VkImageAspectFlags asp, VkFormat fmt) {
    if (im->samples > 1 || !(im->usage & VK_IMAGE_USAGE_SAMPLED_BIT)) return VK_NULL_HANDLE;
    return vka_view(im, fmt ? fmt : im->f.view ? im->f.view : im->f.vk, VK_IMAGE_VIEW_TYPE_2D, asp, lv, 1, 0, 1, NULL);
}
static int blit_dst_ok(vka_img *d) {
    if (D.blit_fmt != d->f.vk) {
        VkFormatProperties fp; vk.vkGetPhysicalDeviceFormatProperties(V.pd, d->f.vk, &fp); D.blit_fmt = d->f.vk; D.blit_ok = (fp.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_DST_BIT) != 0;
        if (!D.blit_ok) VRED("DLSS stand-in: the output's VkFormat %d is no blit destination: the bilinear blit instead", d->f.vk);
    }
    return D.blit_ok;
}

// The scaling copy (fsr/dlss_copy.comp): the rectangle sx, sy, iw x ih of the colour view in (an image of tw x th) scaled bilinearly to ow x oh, sRGB-encoded when enc,
// through the RGBA16F work image r into d's rectangle dx, dy (level dl). For an input and an output texture that differ in sRGB, where a blit would move the encoded
// values as they are (vka_exec.c dlss_eval), and for FSR 3.1's linear result into an sRGB output (vka_fsr3.c). 0 = not done
int vka_dlss_scale_alpha(VkCommandBuffer cb, VkImageView in, int sx, int sy, int iw, int ih, uint32_t tw, uint32_t th,
                         VkImageView alpha_in, float jx, float jy, int aw, int ah, uint32_t atw, uint32_t ath,
                         vka_img *d, uint32_t dl, int dx, int dy, int ow, int oh, int enc) {
    if (!in || !dl_ready() || d->f.kind || !blit_dst_ok(d) || !wimg_get(cb, &D.r, ow, oh)) return 0;
    vka_barrier(cb);
    // enc_pad: the shader's vec2 abase starts on an 8-byte boundary (offset 40), not right after enc (36); without it every alpha constant read one float late
    struct { float base[2], scale[2], rcp[2]; int32_t size[2], enc, enc_pad; float abase[2], ascale[2], arcp[2]; int32_t pad[16]; } pc = {
        {(float)sx, (float)sy}, {(float)iw / ow, (float)ih / oh}, {1.0f / tw, 1.0f / th}, {ow, oh}, enc, 0,
        {jx, jy}, {(float)aw / ow, (float)ah / oh}, {1.0f / atw, 1.0f / ath}, {0}};
    _Static_assert(sizeof pc == 128, "push constants");
    _Static_assert(offsetof(__typeof__(pc), abase) == 40, "dlss_copy.comp's push constant block (vec2 abase at offset 40)");
    { VkImageView v[4] = {in, alpha_in}; VkSampler sm[4] = {D.ls, D.ls}; dpass(cb, P_COPY, v, sm, D.r.view, VK_NULL_HANDLE, &pc, ow, oh); }
    VkImageBlit bl = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {ow, oh, 1}}, {VK_IMAGE_ASPECT_COLOR_BIT, dl, 0, 1}, {{dx, dy, 0}, {dx + ow, dy + oh, 1}}};
    vk.vkCmdBlitImage(cb, D.r.img, VK_IMAGE_LAYOUT_GENERAL, d->img, VK_IMAGE_LAYOUT_GENERAL, 1, &bl, VK_FILTER_NEAREST);
    vka_barrier(cb);
    return 1;
}
int vka_dlss_scale(VkCommandBuffer cb, VkImageView in, int sx, int sy, int iw, int ih, uint32_t tw, uint32_t th, vka_img *d, uint32_t dl, int dx, int dy, int ow, int oh, int enc) {
    return vka_dlss_scale_alpha(cb, in, sx, sy, iw, ih, tw, th, in, (float)sx, (float)sy, iw, ih, tw, th, d, dl, dx, dy, ow, oh, enc);
}
int vka_dlss_ready(void) { return dl_ready(); }

// Vela's NPU frame generation with the game's own motion (DM_VK_VELAFG, live; AppRun NX_VELA_FG=1 sets it with VELA_NPUFG=1 and VELA_NPUFG_GAMEMV=1). Vela's
// implicit layer VK_LAYER_VELA_npufg (zrprod9-cmyk/vela, GPL-3.0; only its published 256-byte interface is followed here, no code of it) watches vkCmdUpdateBuffer
// calls of exactly 256 bytes that start with "VELAFGM1" (ABI 1, npu-layer/npufg/vela_fg_abi.h): it copies the named motion and depth images into its own ring in
// that command buffer and generates its frames from them in place of the optical flow it otherwise estimates. Without the layer the write lands in our own
// 256-byte buffer and nothing else happens. The images are this evaluation's DLSS inputs, in GENERAL, the render rectangle iw x ih at their origin (as GSR2 reads
// them); the motion scale is GSR2's (raw vector -> UV delta to the previous frame, Vela's MV_NORM_UV), the depth reversed (near = 1, as GSR2 reads it),
// DM_VK_VELAFG_JMV=1 says the vectors carry the jitter, DM_VK_VELAFG_DINV=0 a depth that is not reversed. Level 0 of layer 0 only (what the layer copies)
enum { VFG_DEPTH_INV = 1u << 0, VFG_JITTERED_MV = 1u << 2, VFG_RESET = 1u << 4, VFG_MV_NORM_UV = 1u << 7 };
typedef struct {
    uint64_t magic; uint32_t ver, op, flags, seq;
    uint64_t mv_img, depth_img, hudless_img, ui_img;
    uint32_t mv_fmt, depth_fmt, mv_w, mv_h, depth_w, depth_h, render_w, render_h, display_w, display_h, mv_layout, depth_layout;
    float mv_scale[2], jitter[2];
    uint32_t hudless_fmt, hudless_layout, hudless_w, hudless_h, reserved[30];
} vela_fg_mark;
_Static_assert(sizeof(vela_fg_mark) == 256 && offsetof(vela_fg_mark, mv_img) == 24 && offsetof(vela_fg_mark, mv_fmt) == 56 && offsetof(vela_fg_mark, mv_scale) == 104,
               "Vela's VelaFgMetaCmd layout (ABI 1)");
static struct { int state; VkBuffer buf; VkDeviceMemory mem; uint32_t seq; } VF;
#ifdef NX_FSR4
// linux/host/vka_vela_fsr4.cpp (Vela's FSR 4 provider through libawvela.so)
typedef struct {
    VkInstance inst; VkPhysicalDevice pd; VkDevice dev; uint32_t api; PFN_vkGetDeviceProcAddr gdpa;
    VkImage color, depth, motion, output, exposure;
    uint32_t rw, rh, ow, oh;
    float jitter[2], mv_scale[2], sharpness, frame_ms;
    int reset, lite, npu, hdr;
} vka_vela_frame;
int vka_vela_fsr4_record(VkCommandBuffer cb, const vka_vela_frame *f);
const char *vka_vela_fsr4_error(void);
#endif
static void vela_fg_mark_emit(VkCommandBuffer cb, const p_dlss *o, vka_img *di, uint32_t dlv, vka_img *mi, uint32_t mlv, int iw, int ih, float mvx, float mvy, float jx, float jy) {
    if (!VKA_ENV("DM_VK_VELAFG", 0) || VF.state < 0 || !di || !mi) return;
    if (dlv || mlv || iw < 320 || ih < 180) { VRED_ONCE("Vela FrameGen: depth / motion at level %u / %u, input %dx%d: no motion mark (level 0, at least 320x180)", dlv, mlv, iw, ih); return; }
    if (!VF.state) {
        VF.state = -1;
        VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = sizeof(vela_fg_mark), .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        VkMemoryRequirements mr = {0};
        if (vk.vkCreateBuffer(V.dev, &bi, NULL, &VF.buf)) { VF.buf = VK_NULL_HANDLE; VRED("Vela FrameGen: no marker buffer"); return; }
        vk.vkGetBufferMemoryRequirements(V.dev, VF.buf, &mr);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0)};
        if (ai.memoryTypeIndex == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &VF.mem) || vk.vkBindBufferMemory(V.dev, VF.buf, VF.mem, 0)) {
            if (VF.mem) vk.vkFreeMemory(V.dev, VF.mem, NULL);
            vk.vkDestroyBuffer(V.dev, VF.buf, NULL); VF.buf = VK_NULL_HANDLE; VF.mem = VK_NULL_HANDLE; VRED("Vela FrameGen: no marker buffer memory"); return;
        }
        VF.state = 1;
    }
    vela_fg_mark m = {.magic = 0x314D4746414C4556ull, .ver = 1, .op = 1, .seq = ++VF.seq};
    m.flags = VFG_MV_NORM_UV | (VKA_ENV("DM_VK_VELAFG_DINV", 1) ? VFG_DEPTH_INV : 0) | (VKA_ENV("DM_VK_VELAFG_JMV", 0) ? VFG_JITTERED_MV : 0) | (o->reset ? VFG_RESET : 0);
    m.mv_img = (uint64_t)(uintptr_t)mi->img; m.depth_img = (uint64_t)(uintptr_t)di->img;
    m.mv_fmt = (uint32_t)mi->f.vk; m.depth_fmt = (uint32_t)di->f.vk;
    m.mv_w = mi->w; m.mv_h = mi->h; m.depth_w = di->w; m.depth_h = di->h;
    m.render_w = (uint32_t)iw; m.render_h = (uint32_t)ih; m.display_w = mi->w; m.display_h = mi->h;   // the targets' full size (1920x1080 in Elden Ring)
    m.mv_layout = m.depth_layout = VK_IMAGE_LAYOUT_GENERAL;
    float sgn = VKA_ENVF("DM_VK_VELAFG_MV", 1); m.mv_scale[0] = mvx * sgn; m.mv_scale[1] = mvy * sgn; m.jitter[0] = jx; m.jitter[1] = jy;
    vk.vkCmdUpdateBuffer(cb, VF.buf, 0, sizeof m, &m);
    if (VF.seq == 1) VLOG("Vela FrameGen: motion marks on (motion VkFormat %d %ux%u, depth VkFormat %d %ux%u, render %dx%d, display %ux%u, scale %.6f %.6f, flags %#x)",
                          mi->f.vk, mi->w, mi->h, di->f.vk, di->w, di->h, iw, ih, m.display_w, m.display_h, mvx, mvy, m.flags);
}

// DM_VK_VELAFG_HUDLESS (live, with DM_VK_VELAFG): a second mark (op VELA_FG_OP_HUDLESS = 2 of the same ABI) names a picture of the frame without its interface, which
// Vela's layer copies into its HUD-less ring and compares with the presented frame to keep the HUD (health bars, text, compass) out of the generated frames' motion.
// Its matte needs that picture at the swapchain's size. 1: the game's own full-size picture before its interface (vka_draw.c, the draw named by vka_velafg_preui_key,
// Elden Ring's scene copy into its 1920x1080 RGBA8 interface target); 2: the DLSS stand-in's output (smaller than the swapchain: the layer copies it, its matte does not
// engage). Level 0 at the origin, at least 320x180 (what the layer takes). The motion mark's buffer is reused: the layer consumes each 256-byte write as it is recorded
void vka_velafg_hudless(VkCommandBuffer cb, struct vka_img *d, int w, int h, const char *what) {
    if (!VKA_ENV("DM_VK_VELAFG", 0) || VF.state != 1 || !d) return;
    if (w < 320 || h < 180) { VRED_ONCE("Vela FrameGen: HUD-less picture %dx%d: no mark (at least 320x180)", w, h); return; }
    vela_fg_mark m = {.magic = 0x314D4746414C4556ull, .ver = 1, .op = 2, .seq = ++VF.seq};
    m.hudless_img = (uint64_t)(uintptr_t)d->img; m.hudless_fmt = (uint32_t)d->f.vk; m.hudless_layout = VK_IMAGE_LAYOUT_GENERAL; m.hudless_w = (uint32_t)w; m.hudless_h = (uint32_t)h;
    vk.vkCmdUpdateBuffer(cb, VF.buf, 0, sizeof m, &m);
    static int once; if (!once) { once = 1; VLOG("Vela FrameGen: HUD-less marks on (%s, VkFormat %d, %dx%d of %ux%u)", what, d->f.vk, w, h, d->w, d->h); }
}
uint64_t vka_velafg_preui_key(void) {   // the pixel shader of the draw that leaves the frame's picture without its interface: DM_VK_VELAFG_HUDLESS_PS=<16 hex>, default per game
    static uint64_t k; static int init;
    if (!init) { init = 1; const char *e = getenv("DM_VK_VELAFG_HUDLESS_PS"); k = e && *e ? strtoull(e, NULL, 16) : 0;
#ifdef DM_GAME_ID
        // Elden Ring 1.0.1: after the DLSS op and the game's post passes on its A2B10G10R10 target, a pass on a 1920x1080 RGBA8 target opens with this full-screen
        // draw (the scene scaled to 1920x1080), then draws the HUD; text atlases (416x64) and a second HUD pass follow (DM_VK_PASSLOG, 2026-12-22)
        if (!e && !strcmp(DM_GAME_ID, "0400F5802371E000")) k = 0x985125954dcd8a70ull;
#endif
    }
    return VKA_ENV("DM_VK_VELAFG", 0) && VKA_ENV("DM_VK_VELAFG_HUDLESS", 0) == 1 ? k : 0;
}

int vka_dlss_run(VkCommandBuffer cb, const p_dlss *o, int mode, vka_img *s, uint32_t sl, VkFormat sfmt, int sx, int sy, int iw, int ih, vka_img *d, uint32_t dl, int enc, int dx, int dy, int ow, int oh) {
    if (mode < 2 || mode == 4 || mode > 6 || !dl_ready()) return 0;
    if (d->f.kind) { VRED_ONCE("DLSS stand-in: an integer or depth output (VkFormat %d): the bilinear path instead", d->f.vk); return 0; }
    if (!blit_dst_ok(d)) return 0;
    VkImageView cv = src_view(s, sl, VK_IMAGE_ASPECT_COLOR_BIT, sfmt);
    if (!cv) { VRED_ONCE("DLSS stand-in: no sampled view of the input colour (VkFormat %d): the bilinear blit instead", s->f.vk); return 0; }
    float sharp = VKA_ENVF("DM_VK_DLSS_SHARP", 15); sharp = sharp < 0 ? 0 : sharp > 100 ? 100 : sharp; sharp /= 100;
    float jsx = VKA_ENVF("DM_VK_DLSS_JX", 1), jsy = VKA_ENVF("DM_VK_DLSS_JY", 1);
    float jx = o->jitter[0] * jsx, jy = o->jitter[1] * jsy;
    const char *how = "";
    if (mode >= 5) {
#ifdef NX_FSR4
        // Vela's FSR 4 (5 = FSR 4.1.1, 6 = FSR 4.1.2 Lite "FSR 4 Fast"; dm/games/0400F5802371E000/VELA.md phase 2), its network on the NPU with VELA_NPU=1 (AppRun). The
        // provider takes exact render-size inputs at their origin: the colour rectangle and the depth go through vela_in.comp, the motion through a copy. It draws
        // 1920x1080 (the size Vela's NPU graphs and FSR 4.1.2 Lite know; ow x oh when larger), then the scaling copy brings it to the output with the input's alpha.
        // Anything missing or failing: GSR2 (mode 3) for this evaluation
        const tex_t *dt = o->tex[DLSS_DEPTH], *mt = o->tex[DLSS_MOTION];
        vka_img *di = dt ? vka_tex_get(dt, cb) : NULL, *mi = mt ? vka_tex_get(mt, cb) : NULL;
        uint32_t dlv = 0, mlv = 0;
        VkImageView dv = di && (di->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) && vka_img_lv(di, &dlv) ? src_view(di, dlv, VK_IMAGE_ASPECT_DEPTH_BIT, 0) : VK_NULL_HANDLE;
        int mok = mi && (mi->aspect & VK_IMAGE_ASPECT_COLOR_BIT) && vka_img_lv(mi, &mlv) && mi->f.vk == VK_FORMAT_R16G16_SFLOAT && (mi->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        int fw = ow <= 1920 && oh <= 1080 ? 1920 : ow, fh = ow <= 1920 && oh <= 1080 ? 1080 : oh;
        // DM_VK_VELA_OUT=900|720 (FSR 4.1.1 only): the network draws 1600x900 / 1280x720 instead of 1920x1080 when the output fits (Vela's NPU has graphs for
        // both with the 1080p capacity the context keeps); cheaper on the GPU's pre/post passes, then the same scaling copy to the output
        int vo_h = mode == 5 ? VKA_ENV("DM_VK_VELA_OUT", 1080) : 1080;
        if ((vo_h == 900 || vo_h == 720) && fw == 1920 && fh == 1080) { int w = vo_h == 900 ? 1600 : 1280; if (ow <= w && oh <= vo_h) { fw = w; fh = vo_h; } }
        if (!V.fsr4) { VRED_ONCE("Vela FSR 4: the device was made without its extensions (AppRun sets DM_VK_FSR4_DEV=1 with the option): GSR2 instead"); mode = 3; }
        else if (!dv || !mok) { VRED_ONCE("Vela FSR 4: no sampled depth (%s) or RG16F motion copyable (%s): GSR2 instead", dv ? "ok" : "none", mok ? "ok" : "none"); mode = 3; }
        else if (iw < 64 || ih < 64 || iw > fw || ih > fh) { VRED_ONCE("Vela FSR 4: input %dx%d outside 64..%dx%d: GSR2 instead", iw, ih, fw, fh); mode = 3; }
        else {
            int g, f = 0;
            if (!wimg_getf(cb, &D.vc, iw, ih, VK_FORMAT_R16G16B16A16_SFLOAT) || !wimg_getf(cb, &D.vd, iw, ih, VK_FORMAT_R32_SFLOAT) ||
                !wimg_getf(cb, &D.vm, iw, ih, VK_FORMAT_R16G16_SFLOAT) || !(g = wimg_getf(cb, &D.vo, fw, fh, VK_FORMAT_R16G16B16A16_SFLOAT))) return 0;
            f |= g == 2;
            if (!(g = wimg_getf(cb, &D.vx, 1, 1, VK_FORMAT_R32_SFLOAT))) return 0;
            if (g == 2) { VkClearColorValue one = {{1, 1, 1, 1}}; VkImageSubresourceRange rg = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}; vk.vkCmdClearColorImage(cb, D.vx.img, VK_IMAGE_LAYOUT_GENERAL, &one, 1, &rg); }
            vka_barrier(cb);
            float sg0 = VKA_ENVF("DM_VK_GSR2_MV", 1), mvx = (o->mv[0] ? o->mv[0] : 1.0f) * sg0, mvy = (o->mv[1] ? o->mv[1] : 1.0f) * sg0;
            // (no VELAFGM1 mark of ours here: with VELA_NPUFG=1 Vela's provider writes its own, with the one-frame delay of its NPU path)
            struct { int32_t size[2], cbase[2], pad[28]; } pv = {{iw, ih}, {sx, sy}, {0}};
            { VkImageView in[4] = {cv, dv}; VkSampler sm[4] = {D.ns, D.ns}; dpass(cb, P_VIN, in, sm, D.vc.view, D.vd.view, &pv, iw, ih); }
            VkImageCopy mc = {{VK_IMAGE_ASPECT_COLOR_BIT, mlv, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {(uint32_t)iw, (uint32_t)ih, 1}};
            vk.vkCmdCopyImage(cb, mi->img, VK_IMAGE_LAYOUT_GENERAL, D.vm.img, VK_IMAGE_LAYOUT_GENERAL, 1, &mc);
            vka_barrier(cb);
            struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); double now = ts.tv_sec * 1e3 + ts.tv_nsec / 1e6, dt_ms = D.vt > 0 && now - D.vt < 200 ? now - D.vt : 25; D.vt = now;
            vka_vela_frame vf = {V.inst, V.pd, V.dev, VK_API_VERSION_1_3, vk.vkGetDeviceProcAddr, D.vc.img, D.vd.img, D.vm.img, D.vo.img, D.vx.img, (uint32_t)iw, (uint32_t)ih,
                                 (uint32_t)fw, (uint32_t)fh, {jx, jy}, {mvx, mvy}, VKA_ENVF("DM_VK_VELA_SHARP", 0) / 100.0f, (float)dt_ms,
                                 o->reset || f || D.lmode != mode, mode == 6, VKA_ENV("DM_VK_VELA_NPU", 1), VKA_ENV("DM_VK_VELA_HDR", 0)};
            vka_enc_sync();   // the provider records into cb directly: every call the encoder thread still holds must land first
            if (!vka_vela_fsr4_record(cb, &vf)) { VRED_ONCE("Vela FSR 4: %s: GSR2 instead", vka_vela_fsr4_error()); mode = 3; }
            else {
                vka_barrier(cb);
                uint32_t tw = s->w >> sl ? s->w >> sl : 1, th = s->h >> sl ? s->h >> sl : 1;
                if (!vka_dlss_scale_alpha(cb, D.vo.view, 0, 0, fw, fh, (uint32_t)fw, (uint32_t)fh, cv, sx + jx, sy + jy, iw, ih, tw, th, d, dl, dx, dy, ow, oh, enc)) return 0;
                if (D.lmode != mode) VLOGQ(present, "DLSS stand-in: Vela %s, %dx%d -> %dx%d -> %dx%d (depth VkFormat %d, motion scale %.1f %.1f, NPU %d)", mode == 6 ? "FSR 4.1.2 Lite" : "FSR 4.1.1",
                                          iw, ih, fw, fh, ow, oh, di->f.vk, mvx, mvy, vf.npu);
                D.lmode = mode; D.n++;
                if (D.n == 1 || (!(D.n & (D.n - 1)) && D.n <= 4096) || D.n % 18000 == 0)
                    VLOGQ(present, "DLSS stand-in (Vela FSR 4): %dx%d → %dx%d, reset %u, jitter %.3f %.3f (%llu evaluations)", iw, ih, ow, oh, o->reset, o->jitter[0], o->jitter[1], (unsigned long long)D.n);
                return mode;
            }
        }
#else
        VRED_ONCE("DLSS stand-in: mode %d (Vela FSR 4) is in Linux builds with Vela's provider only: GSR2 instead", mode); mode = 3;
#endif
    }
    if (mode == 3) {
        const tex_t *dt = o->tex[DLSS_DEPTH], *mt = o->tex[DLSS_MOTION];
        vka_img *di = dt ? vka_tex_get(dt, cb) : NULL, *mi = mt ? vka_tex_get(mt, cb) : NULL;
        uint32_t dlv = 0, mlv = 0;
        VkImageView dv = di && (di->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) && vka_img_lv(di, &dlv) ? src_view(di, dlv, VK_IMAGE_ASPECT_DEPTH_BIT, 0) : VK_NULL_HANDLE;
        VkImageView mv = mi && (mi->aspect & VK_IMAGE_ASPECT_COLOR_BIT) && vka_img_lv(mi, &mlv) ? src_view(mi, mlv, VK_IMAGE_ASPECT_COLOR_BIT, 0) : VK_NULL_HANDLE;
        if (!dv || !mv) { VRED_ONCE("DLSS stand-in: GSR2 without a sampled depth (%s) or motion (%s) image: FSR 1 instead", dv ? "ok" : "none", mv ? "ok" : "none"); mode = 2; }
        else {
            if (o->base[DLSS_DEPTH][0] || o->base[DLSS_DEPTH][1] || o->base[DLSS_MOTION][0] || o->base[DLSS_MOTION][1]) VRED_ONCE("DLSS stand-in: depth / motion rectangles away from the origin: read from the origin");
            float sg0 = VKA_ENVF("DM_VK_GSR2_MV", 1);   // GSR2's motion scale (mvs below): Vela's frame generation takes the same UV delta
            vela_fg_mark_emit(cb, o, di, dlv, mi, mlv, iw, ih, (o->mv[0] ? o->mv[0] : 1.0f) / (float)iw * sg0, (o->mv[1] ? o->mv[1] : 1.0f) / (float)ih * sg0, jx, jy);
            int f = 0, g;
            if (!(g = wimg_get(cb, &D.ycc, iw, ih)) || !(g = wimg_get(cb, &D.mdc, iw, ih))) return 0;
            for (int k = 0; k < 2; k++) {
                if (!(g = wimg_get(cb, &D.mda[k], iw, ih))) return 0; f |= g == 2;
                if (!(g = wimg_get(cb, &D.luma[k], iw, ih))) return 0; f |= g == 2;
                if (!(g = wimg_get(cb, &D.h[k], ow, oh))) return 0; f |= g == 2;
            }
            if (!wimg_get(cb, &D.e, ow, oh) || !wimg_get(cb, &D.r, ow, oh)) return 0;
            if (D.lmode != 3) f = 1;   // a switch back into GSR2 starts the history again
            vka_barrier(cb);
            if (D.lmode != 3) VLOGQ(present, "DLSS stand-in: GSR2 depth VkFormat %d %ux%u, motion VkFormat %d %ux%u, colour VkFormat %d %ux%u, mv scale %.1f %.1f, flags %#x",
                                    di->f.vk, di->w, di->h, mi->f.vk, mi->w, mi->h, s->f.vk, s->w, s->h, o->mv[0], o->mv[1], o->flags);
            // The tune: DM_VK_GSR2_TUNE when set (0..7, dev A/B), else the clarity step (the launcher's Motion clarity slider, DM_VK_GSR2_CLARITY 0..4, default 2 = m2)
            int ti = VKA_ENV("DM_VK_GSR2_TUNE", -1), cl = VKA_ENV("DM_VK_GSR2_CLARITY", 2); cl = cl < 0 ? 0 : cl > 4 ? 4 : cl;
            if (ti < 0 || ti >= G_NT) ti = G_CLARITY0 + cl;
            g_tune T = G_TUNES[ti];
            T.vrej = ovr(T.vrej, VKA_ENVF("DM_VK_GSR2_VREJ", NAN)); T.vlo = ovr(T.vlo, VKA_ENVF("DM_VK_GSR2_VLO", NAN)); T.vk = ovr(T.vk, VKA_ENVF("DM_VK_GSR2_VK", NAN));
            T.sfcap = ovr(T.sfcap, VKA_ENVF("DM_VK_GSR2_SFCAP", NAN)); T.mvnear = ovr(T.mvnear, VKA_ENVF("DM_VK_GSR2_MVNEAR", NAN));
            T.boxmotw = ovr(T.boxmotw, VKA_ENVF("DM_VK_GSR2_BOXMOTW", NAN)); T.bsmov = ovr(T.bsmov, VKA_ENVF("DM_VK_GSR2_BSMOV", NAN));
            float sg = VKA_ENVF("DM_VK_GSR2_MV", 1), kfov = VKA_ENVF("DM_VK_GSR2_KFOV", 1), minlerp = VKA_ENVF("DM_VK_GSR2_MINLERP", 0.3f), hmin = VKA_ENVF("DM_VK_GSR2_HMIN", 0.1f);
            float hsmov = T.hsmov < 0 ? T.hscale : T.hsmov;
            float sig[20] = {sg, jsx, jsy, kfov, minlerp, hmin, (float)ti, sharp, 0, (float)cl, T.sfcap, T.vrej, T.vlo, T.vk, T.mvnear, T.boxmotw, T.bsmov, 0, 0, 0};
            if (memcmp(sig, D.lsig, sizeof sig) || D.lmode != 3) { memcpy(D.lsig, sig, sizeof sig);
                VLOGQ(present, "DLSS stand-in: GSR2 3-pass, tune %s (clarity %d; motw %.2f boxmotw %.2f bsmov %.2f hscale %.2f boxtol %.2f ramp %.0f..%.0f hcr %.0f sfcap %.0f vrej %.2f/%.2f/%.2f mvnear %.0f), RCAS %.0f, "
                     "signs: motion %+.0f, jitter x %+.0f y %+.0f; Kfov %.2f, min lerp %.2f, hmin %.2f",
                     T.name, cl, T.motw, T.boxmotw, T.bsmov, T.hscale, T.boxtol3, T.mlo, T.mhi, T.hcr, T.sfcap, T.vrej, T.vlo, T.vk, T.mvnear, sharp * 100, sg, jsx, jsy, kfov, minlerp, hmin); }
            float mvs[2] = {(o->mv[0] ? o->mv[0] : 1.0f) / (float)iw * sg, (o->mv[1] ? o->mv[1] : 1.0f) / (float)ih * sg};
            float rst = (o->reset || f) ? 1.0f : 0.0f;
            struct { float rs[2], rr[2], mvs[2], kfov, reset; int32_t cbase[2]; float vrej, vlo, vk, pad[19]; } pc3 = {{(float)iw, (float)ih}, {1.0f / iw, 1.0f / ih}, {mvs[0], mvs[1]}, kfov, rst, {sx, sy},
                T.vrej, T.vlo, T.vk, {0}};
            int m = D.m ^ 1;
            { VkImageView in[4] = {dv, cv, mv, dv}; VkSampler sm[4] = {D.ns, D.ns, D.ns, D.ns}; dpass(cb, P_GCONV, in, sm, D.ycc.view, D.mda[m].view, &pc3, iw, ih); }
            { VkImageView in[4] = {D.luma[m ^ 1].view, D.mda[m].view, D.ycc.view, D.mda[m ^ 1].view}; VkSampler sm[4] = {D.ns, D.ns, D.ns, D.ns}; dpass(cb, P_GACT, in, sm, D.mdc.view, D.luma[m].view, &pc3, iw, ih); }
            D.m = m;
            int cur = D.hc ^ 1; float area = (float)ow * oh / ((float)iw * ih), sr = area * area * area;
            struct { float rs[2], os[2], rr[2], orr[2], jit[2], scale[2], minlerp, reset; int32_t tm, tap9; float hmin, motw, boxtol, boxmotw, hscale, mlo, mrcp, hsmov, afmot, bsmov, hcr, mvnear, pad[4]; } pc1 = {
                {(float)iw, (float)ih}, {(float)ow, (float)oh}, {1.0f / iw, 1.0f / ih}, {1.0f / ow, 1.0f / oh}, {jx, jy}, {(float)ow / iw, sr < T.sfcap ? sr : T.sfcap}, minlerp, rst, 1, 1,
                hmin, T.motw, T.boxtol3, T.boxmotw, T.hscale, T.mlo, T.mhi > T.mlo ? 1.0f / (T.mhi - T.mlo) : 0.0f, hsmov, T.afmot, T.bsmov, T.hcr, T.mvnear, {0}};
            _Static_assert(sizeof pc1 == 128 && sizeof pc3 == 128, "push constants");
            { VkImageView in[4] = {D.h[D.hc].view, D.mdc.view, D.ycc.view, D.ycc.view}; VkSampler sm[4] = {D.ls, D.ls, D.ns, D.ns}; dpass(cb, P_GUP, in, sm, D.h[cur].view, D.e.view, &pc1, ow, oh); }
            D.hc = cur;
            how = "GSR2 3-pass + RCAS";
        }
    }
    if (mode == 2 && VKA_ENV("DM_VK_VELAFG", 0)) {   // FSR 1 needs no depth or motion, Vela's frame generation does
        const tex_t *dt = o->tex[DLSS_DEPTH], *mt = o->tex[DLSS_MOTION];
        vka_img *di = dt ? vka_tex_get(dt, cb) : NULL, *mi = mt ? vka_tex_get(mt, cb) : NULL;
        uint32_t dlv = 0, mlv = 0;
        if (di && mi && (di->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) && (mi->aspect & VK_IMAGE_ASPECT_COLOR_BIT) && vka_img_lv(di, &dlv) && vka_img_lv(mi, &mlv)) {
            float sg0 = VKA_ENVF("DM_VK_GSR2_MV", 1);
            vela_fg_mark_emit(cb, o, di, dlv, mi, mlv, iw, ih, (o->mv[0] ? o->mv[0] : 1.0f) / (float)iw * sg0, (o->mv[1] ? o->mv[1] : 1.0f) / (float)ih * sg0, jx, jy);
        }
    }
    if (mode == 2) {
        if (!wimg_get(cb, &D.t, iw, ih) || !wimg_get(cb, &D.e, ow, oh) || !wimg_get(cb, &D.r, ow, oh)) return 0;
        vka_barrier(cb);
        float un = VKA_ENVF("DM_VK_DLSS_UNJITTER", 1);
        if (D.lmode != 2 || D.lsig[8] != un || D.lsig[7] != sharp || D.lsig[1] != jsx || D.lsig[2] != jsy) { D.lsig[8] = un; D.lsig[7] = sharp; D.lsig[1] = jsx; D.lsig[2] = jsy;
            VLOGQ(present, "DLSS stand-in: FSR 1 (EASU + RCAS %.0f), un-jitter x%.2f (jitter signs x %+.0f y %+.0f)", sharp * 100, un, jsx, jsy); }
        struct { int32_t size[2], base[2], tm; int32_t pad[27]; } pp = {{iw, ih}, {sx, sy}, 1, {0}};
        { VkImageView in[4] = {cv}; VkSampler sm[4] = {D.ns}; dpass(cb, P_PREP, in, sm, D.t.view, VK_NULL_HANDLE, &pp, iw, ih); }
        // AMD's FsrEasuCon for the whole work image, its sampling position moved by the frame's jitter: the game drew the point that belongs at input position p at
        // p + jitter (GSR2 reads the colour at its output UV + jitter / render size the same way), so output pixel o reads (o + 0.5) * scale - 0.5 + jitter
        float sxr = (float)iw / ow, syr = (float)ih / oh, rw = 1.0f / iw, rh = 1.0f / ih;
        float easu[16] = {sxr, syr, 0.5f * sxr - 0.5f + jx * un, 0.5f * syr - 0.5f + jy * un, rw, rh, rw, -rh, -rw, 2 * rh, rw, 2 * rh, 0, 4 * rh, 0, 0};
        uint32_t pe[32] = {0}; for (int i = 0; i < 16; i++) pe[i] = fbits(easu[i]); pe[16] = (uint32_t)ow; pe[17] = (uint32_t)oh;
        { VkImageView in[4] = {D.t.view}; VkSampler sm[4] = {D.ls}; dpass(cb, P_EASU, in, sm, D.e.view, VK_NULL_HANDLE, pe, ow, oh); }
        how = "FSR 1 EASU + RCAS";
    }
    {   // RCAS on the scene colour (tonemapped), the tonemap undone, sRGB-encoded for an sRGB output; the alpha is the input colour's, read bilinearly where the output pixel
        // lies in the input rectangle (plus the jitter, as EASU and GSR2 read the colour): NVN2's DLSS keeps the colour's alpha, and a game may composite its output by it
        // (Fast Fusion's main menu: the 3D layer drawn over the menu with SRC_ALPHA blending); the upscalers above keep colour only
        uint32_t tw = s->w >> sl ? s->w >> sl : 1, th = s->h >> sl ? s->h >> sl : 1;
        struct { uint32_t con0[4]; int32_t size[2], itm, enc; float abase[2], ascale[2], arcp[2]; int32_t pad[18]; } pr = {{fbits(sharp), 0, 0, 0}, {ow, oh}, 1, enc,
            {sx + jx, sy + jy}, {(float)iw / ow, (float)ih / oh}, {1.0f / tw, 1.0f / th}, {0}};
        _Static_assert(sizeof pr == 128, "push constants");
        VkImageView in[4] = {D.e.view, cv}; VkSampler sm[4] = {D.ns, D.ls}; dpass(cb, P_RCAS, in, sm, D.r.view, VK_NULL_HANDLE, &pr, ow, oh);
    }
    VkImageBlit bl = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {ow, oh, 1}}, {VK_IMAGE_ASPECT_COLOR_BIT, dl, 0, 1}, {{dx, dy, 0}, {dx + ow, dy + oh, 1}}};
    vk.vkCmdBlitImage(cb, D.r.img, VK_IMAGE_LAYOUT_GENERAL, d->img, VK_IMAGE_LAYOUT_GENERAL, 1, &bl, VK_FILTER_NEAREST);
    vka_barrier(cb);
    if (VKA_ENV("DM_VK_VELAFG_HUDLESS", 0) == 2 && !dl && !dx && !dy) vka_velafg_hudless(cb, d, ow, oh, "the DLSS output");
    D.lmode = mode; D.n++;
    if (D.n == 1 || (!(D.n & (D.n - 1)) && D.n <= 4096) || D.n % 18000 == 0)
        VLOGQ(present, "DLSS stand-in (%s): %dx%d → %dx%d, reset %u, jitter %.3f %.3f (%llu evaluations)", how, iw, ih, ow, oh, o->reset, o->jitter[0], o->jitter[1], (unsigned long long)D.n);
    return mode;
}
#endif
