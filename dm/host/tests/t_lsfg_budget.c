// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../gfx/vk_android/lsfg/lsfg_budget.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    int presets[] = {25, 50, 60, 75, 80, 100};
    for (int i = 0; i < 6; i++) {
        int limit = presets[i], scale = limit;
        for (int j = 0; j < 6; j++) {
            int next = lsfg_flow_step(scale, limit, 30, 25, 0);
            assert(next >= 25 && next <= scale);
            scale = next;
        }
        assert(scale == 25);
        for (int j = 0; j < 6; j++) {
            int next = lsfg_flow_step(scale, limit, 1, 25, 0);
            assert(next >= scale && next <= limit);
            scale = next;
        }
        assert(scale == limit);
    }
    assert(lsfg_flow_step(100, 100, 26, 25, 0) == 80);
    assert(lsfg_flow_step(80, 80, 27, 25, 0) == 60);
    assert(lsfg_flow_step(60, 80, 12, 25, 0) == 60);
    assert(lsfg_flow_step(60, 80, 10, 25, 3) == 60);
    assert(lsfg_flow_step(60, 80, 10, 25, 0) == 80);
    assert(lsfg_flow_step(60, 80, 99, 0, 0) == 80);
    lsfg_heat h = {0};
    lsfg_heat_update(&h, -1);
    assert(!h.paused);
    lsfg_heat_update(&h, 4);
    assert(h.paused);
    lsfg_heat_update(&h, 2);
    lsfg_heat_update(&h, -1);
    lsfg_heat_update(&h, 2);
    assert(h.paused);
    lsfg_heat_update(&h, 1);
    assert(!h.paused);
    double cost = lsfg_hud_cost_ms(1920, 1080, 960, 540, 6);
    assert(cost > 14 && cost < 17);
    assert(lsfg_hud_allowed(1, 1, 1920, 1080, cost, 1.0/30));
    assert(!lsfg_hud_allowed(0, 1, 1920, 1080, cost, 1.0/30));
    assert(!lsfg_hud_allowed(1, 0, 1920, 1080, cost, 1.0/30));
    assert(!lsfg_hud_allowed(1, 1, 1920, 1078, cost, 1.0/30));
    assert(!lsfg_hud_allowed(1, 1, 1918, 1080, cost, 1.0/30));
    assert(!lsfg_hud_allowed(1, 1, 1920, 1080, cost, 1.0/60));
    assert(!lsfg_hud_allowed(1, 1, 1920, 1080, lsfg_hud_cost_ms(1920,1080,1920,1080,4), 1.0/30));
    puts("LSFG budget tests passed");
}
