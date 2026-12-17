// Elden Native Vulkan adapter for ZeroFG v1.3.0. All frame calls run on the present thread.
#include "zero.h"
#include <zerofg/zerofg.h>
#include <zerofg/inline_pacer.h>
#ifdef NX_LINUX
#include <cstdio>
#define ZERO_LOG(...) (std::fprintf(stderr, __VA_ARGS__), std::fputc('\n', stderr))
#else
#include <android/log.h>
#define ZERO_LOG(...) __android_log_print(ANDROID_LOG_INFO, "EldenNative", __VA_ARGS__)
#endif

namespace {
using namespace zerofg;
constexpr VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
std::unique_ptr<Interpolator> engine;
InlinePacer pacer;
InlineReadiness readiness;
InlinePacer::Plan plan;
VkExtent2D extent;
unsigned stride;
bool supported, pacing, anchored;
uint64_t lastIssue, lastRefresh;
}

void zero_device(int ok) { supported = ok; }
void zero_close() {
    engine.reset();
    pacing = anchored = false;
    pacer = {};
    readiness = {};
    plan = {};
    lastIssue = lastRefresh = 0;
}

int zero_open(PFN_vkGetInstanceProcAddr get, VkInstance instance, VkPhysicalDevice pd,
              VkDevice device, VkExtent2D size, unsigned capacity, int paced) {
    if (!supported || !capacity || capacity > 3) return 0;
    CreateInfo config{};
    config.vulkan.instance = instance;
    config.vulkan.physical_device = pd;
    config.vulkan.device = device;
    config.vulkan.get_instance_proc_addr = get;
    config.mode = Mode::kReallyZero;
    // Two fence-protected submission slots, one context per phase.
    config.frame_context_count = 2 * capacity + 1;
    auto &caps = config.capabilities;
    caps.effective_api_version = VK_API_VERSION_1_3;
    caps.synchronization2_enabled = true;
    caps.shader_storage_image_extended_formats_enabled = true;
    VkPhysicalDeviceVulkan13Properties features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_PROPERTIES};
    VkPhysicalDeviceSubgroupProperties group{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_PROPERTIES, &features};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &group};
    auto query = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(get(instance, "vkGetPhysicalDeviceProperties2"));
    if (query) query(pd, &props);
    caps.subgroup_size = group.subgroupSize;
    caps.subgroup_supported_operations = group.supportedOperations;
    caps.subgroup_supported_stages = group.supportedStages;
    caps.subgroup_min_size = features.minSubgroupSize;
    caps.subgroup_max_size = features.maxSubgroupSize;
    for (auto backend : {Backend::kAuto, Backend::kCompat}) {
        config.backend = backend;
        Status status{};
        engine = Interpolator::Create(config, &status);
        if (engine) status = engine->Resize(size.width, size.height, format, format);
        if (engine && status == Status::kSuccess) {
            extent = size;
            stride = capacity;
            pacing = paced;
            ZERO_LOG("ZeroFG %ux%u backend %s ZeroPacer %d",
                size.width, size.height, backend == Backend::kAuto ? "Auto" : "Compat", paced);
            return 1;
        }
        engine.reset();
    }
    return 0;
}

void zero_shown(uint64_t desired, uint64_t actual, int real) {
    if (!pacing || !actual) return;
    anchored = true;
    if (real && desired) pacer.ObserveRealShown(desired, actual);
    else pacer.ObserveVsync(0, actual);
}

void zero_duration(uint64_t start, uint64_t end) {
    // Query timestamps measure the generation pass, excluding CPU fence polling delays.
    if (pacing && end > start) readiness.ObserveCompleted(start, end);
}

unsigned zero_plan(unsigned mult, unsigned available, uint64_t now, uint64_t refresh) {
    plan = {};
    if (!pacing || !refresh || !anchored) return available;
    auto delta = refresh > lastRefresh ? refresh - lastRefresh : lastRefresh - refresh;
    if (delta > refresh / 100 || now - lastIssue > 250000000) pacer.Reset();
    lastIssue = now;
    lastRefresh = refresh;
    pacer.SetMultiplier(mult);
    pacer.ObserveVsync(refresh, 0);
    plan = pacer.PlanPair(now, now + readiness.MarginNs(refresh), available + 1);
    return plan.count ? plan.count - 1 : 0;
}

uint64_t zero_deadline(unsigned index) {
    return index < plan.count ? plan.outputs[index].present_ns : 0;
}

int zero_draw(VkCommandBuffer cb, unsigned slot, uint64_t sequence, VkImage *images,
              VkImageView *views, unsigned count) {
    if (!engine || slot >= 2 || count > stride) return 0;
    auto image = [&](unsigned i, uint64_t seq) {
        Image im{};
        im.image = images[i];
        im.view = views[i];
        im.width = extent.width;
        im.height = extent.height;
        im.format = format;
        im.layout = VK_IMAGE_LAYOUT_GENERAL;
        im.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT |
                   VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        im.sequence = seq;
        return im;
    };
    for (unsigned i = 0; i < count; ++i) {
        float phase = plan.count ? std::clamp(plan.outputs[i].phase, 0.01f, 0.99f) : float(i + 1) / (count + 1);
        auto result = engine->Interpolate(cb, slot * stride + i, image(0, sequence - 1),
                                           image(1, sequence), phase, image(2 + i, 0));
        if (result != Status::kSuccess) return 0;
    }
    return 1;
}
