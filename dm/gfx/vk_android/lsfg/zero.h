#pragma once
#include <vulkan/vulkan.h>
#ifdef __cplusplus
extern "C" {
#endif
void zero_device(int supported);
int zero_open(PFN_vkGetInstanceProcAddr get, VkInstance instance, VkPhysicalDevice pd,
              VkDevice device, VkExtent2D size, unsigned capacity, int paced);
void zero_close(void);
void zero_shown(uint64_t desired, uint64_t actual, int real);
void zero_duration(uint64_t start, uint64_t end);
uint64_t zero_deadline(unsigned index);
unsigned zero_plan(unsigned mult, unsigned available, uint64_t now, uint64_t refresh);
int zero_draw(VkCommandBuffer cb, unsigned slot, uint64_t sequence, VkImage *images,
              VkImageView *views, unsigned count);
#ifdef __cplusplus
}
#endif
