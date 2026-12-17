// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <math.h>

// DroidDeck Tier 2 cost model, one generated frame and no DSP rotation.
// Rotation is handled by Vulkan here. Keep 20% of each pair interval free.
static inline double lsfg_hud_cost_ms(unsigned w, unsigned h, unsigned fw, unsigned fh, int threads) {
    double pixels = (double)w * h / (1920 * 1080);
    double flow = (double)fw * fh / (1920 * 1080);
    double scale = 4.0 / (threads > 0 ? threads : 4);
    return fmax(9.08, (14.5 * pixels + 8.5 * pow(flow, 0.8)) * scale + 0.36)
           + 5.3 * pixels * scale;
}
static inline int lsfg_hud_allowed(int requested, int supported, unsigned w, unsigned h,
                                   double cost_ms, double period) {
    return requested && supported && w && h && !((w | h) & 3u) &&
           cost_ms > 0 && cost_ms <= period * 800.0;
}


// Keep the player's choice as a ceiling. Prefer 80/60 on the way down
// from full scale and preserve the original 75% setting on recovery.
static inline int lsfg_flow_step(int scale, int limit, double share, int budget, int thermal) {
    if (budget <= 0) return limit;
    if (share > budget) {
        if (scale > 80) return 80;
        if (scale > 60) return 60;
        if (scale > 50) return 50;
        return 25;
    }
    if (thermal >= 3 || scale >= limit) return scale;
    int next = scale < 50 ? 50 : scale < 60 ? 60 : scale < 80 ? 80 : 100;
    if (next > limit) next = limit;
    double ratio = (double)next / scale;
    return share * ratio * ratio < budget * 0.8 ? next : scale;
}

// Android SEVERE blocks growth. CRITICAL pauses generation until two
// consecutive polls below SEVERE. An unavailable reading cannot clear a pause.
typedef struct { int status, paused, cool; } lsfg_heat;
static inline void lsfg_heat_update(lsfg_heat *h, int status) {
    h->status = status;
    if (status >= 4) h->paused = 1;
    if (!h->paused || status < 0 || status >= 3) h->cool = 0;
    else if (++h->cool >= 2) h->paused = h->cool = 0;
}
