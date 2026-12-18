// SPDX-License-Identifier: GPL-3.0-or-later
// Asterwake: Vela's FSR 4 provider for Vulkan as a native library (libawvela.so); see awvela.h.
// The whole provider is one translation unit, as Vela's aarch64 bench builds it (provider/build/build_bench_prv.sh).
#include "provider/ffx_vk_provider.cpp"

#include <algorithm>
#include <cstring>

#include "awvela.h"

extern "C" __attribute__((visibility("default"))) int awvelaNpuStats(uint64_t* frames, uint64_t* npu,
                                                                      uint64_t* gpu, int* layer) {
    std::lock_guard<std::mutex> lock(fv::g_mu);
    if (fv::g_bridges.empty()) {
        return 0;
    }
    const auto& bridge = *fv::g_bridges.begin()->second;
    if (frames) *frames = bridge.frame;
    if (npu) *npu = bridge.ok;
    if (gpu) *gpu = bridge.fb;
    if (layer) *layer = bridge.layer;
    return 1;
}

extern "C" __attribute__((visibility("default"))) int awvelaTakeMessages(char* out, uint32_t size) {
    const auto lines = fv::take_lines();
    std::string text;
    for (const auto& line : lines) {
        text += line;
        text += '\n';
    }
    if (out && size) {
        const size_t n = std::min<size_t>(text.size(), size - 1);
        std::memcpy(out, text.data(), n);
        out[n] = '\0';
    }
    return int(lines.size());
}
