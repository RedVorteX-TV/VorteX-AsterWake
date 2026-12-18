// SPDX-License-Identifier: GPL-3.0-or-later
// Asterwake: interface of libawvela.so, Vela's FSR 4 provider for Vulkan (fsr4vk + Vela's changes, GPL-3.0; built from
// dm/third_party/fsr4vk by linux/tools/fetch-vela-provider.sh) compiled as a native library. The host loads it with
// dlopen (linux/host/vka_vela_fsr4.cpp).
//
// FFX API (ffx_api.h / ffx_upscale.h): ffxCreateContext, ffxDestroyContext, ffxConfigure, ffxQuery, ffxDispatch.
// Extra entry points of this library:
#pragma once
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/// NPU work of the context created last (Vela's fv::Bridge): frames recorded, frames the NPU answered (htp_ok),
/// frames that ran the network on the GPU (fallbacks), layer state (0 not probed, 1 probing, 2 up, -1 no layer,
/// -2 refused). Returns 0 when that context has no NPU bridge (NPU not requested or failed).
typedef int (*PFN_awvelaNpuStats)(uint64_t* frames, uint64_t* npu, uint64_t* gpu, int* layer);
#define AWVELA_NPU_STATS "awvelaNpuStats"

/// Messages of Vela's NPU code since the last call ("Vela NPU: ..."), one per line, NUL-terminated in `out`
/// (truncated to `size`). Returns the number of lines.
typedef int (*PFN_awvelaTakeMessages)(char* out, uint32_t size);
#define AWVELA_TAKE_MESSAGES "awvelaTakeMessages"

#ifdef __cplusplus
}
#endif

// Descriptor types the provider reads in the create chain (ffx_vk_provider.cpp).
#define AWVELA_DESC_TYPE_BACKEND_VK 3u                       // { header, VkDevice, VkPhysicalDevice, PFN_vkGetDeviceProcAddr }
#define AWVELA_DESC_TYPE_API_VERSION 0x46535234564b4150ull    // { header, uint32_t apiVersion }
#define AWVELA_DESC_TYPE_NPU 0x56454C414E505531ull            // "VELANPU1" { header, uint32_t mode }: mode 1 = NPU requested
