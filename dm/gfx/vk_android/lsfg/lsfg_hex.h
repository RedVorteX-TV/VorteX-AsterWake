// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
void lsfg_hex_close(void);
int lsfg_hex_hud(double period);
int lsfg_hex_ready(VkExtent2D size, int scale, double now);
void lsfg_hex_input(VkCommandBuffer cb, VkImage src);
int lsfg_hex_run(int generate);
void lsfg_hex_output(VkCommandBuffer cb, VkImage dst);
