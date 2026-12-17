// The Snapdragon NPU backend of frame generation (dm/gfx/vk_android/lsfg/lsfg_hex.c) on Linux: not available. It hands images to the DSP as Android
// hardware buffers through FastRPC; ArmadaOS has neither, so lsfg_hex_ready always declines and vka_framegen.c generates on the GPU (LSFG or ZeroFG)
#include <vulkan/vulkan_core.h>
#include "../../dm/gfx/vk_android/lsfg/lsfg_hex.h"

void lsfg_hex_close(void) {}
int lsfg_hex_hud(double period) { (void)period; return 0; }
int lsfg_hex_ready(VkExtent2D size, int scale, double now) { (void)size; (void)scale; (void)now; return 0; }
void lsfg_hex_input(VkCommandBuffer cb, VkImage src) { (void)cb; (void)src; }
int lsfg_hex_run(int generate) { (void)generate; return 0; }
void lsfg_hex_output(VkCommandBuffer cb, VkImage dst) { (void)cb; (void)dst; }
