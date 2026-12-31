// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "player_zombie.h"

#include <math.h>

namespace pz {

float ghost_delay(const Numbers& n, bool left_start, float near, float line, int players, int most, const Runner& r) {
    if (!left_start) return 0;  // [Bin] 0x10321150: at once, to look at the map while the survivors get ready
    // The longest wait for who died among them, the shortest from `line` on.
    const float part = line > 0 ? (near <= 0 ? 0.f : near >= line ? 1.f : near / line) : 1.f;
    float t = n.delay_max + (n.delay_min - n.delay_max) * part;
    if (most > 0 && players < most) t = fmaxf(t * static_cast<float>(players < 1 ? 1 : players) / static_cast<float>(most), n.delay_least);
    if (n.runner != 0 && r.free && r.ahead >= n.runner_flow && r.away * r.away >= kRunnerAway * kRunnerAway) t = fmaxf(t * n.runner, n.delay_least);
    return t;
}

uint16_t blocks(const Numbers& n, const Ghost& g) {
    uint16_t b = 0;
    if (g.disabled) b |= kDisabled;
    if (!g.left_start) b |= kStart;
    if (!g.begun) b |= kFinale;
    if (g.tank) b |= kTank;
    if (g.escaped) b |= kEscaped;
    if (g.stampede) b |= kStampede;
    if (g.seen) b |= kSeen;
    if (g.flat < n.safety && g.up < 2.f * n.safety && g.walk < n.travel) b |= kClose;
    if (g.restricted) b |= kRestricted;
    if (g.inside) b |= kInside;
    return b;
}

bool Frustration::update(const Numbers& n, float dt, bool in_sight, bool counts) {
    if (!n.frustration || control <= 0) return false;
    if (wait > 0) {
        wait -= dt;
        return false;
    }
    if (in_sight || !counts) {
        if (in_sight) unseen = 0;
        return false;
    }
    unseen += dt;
    if (unseen <= n.los_delay || n.lifetime <= 0) return false;
    control -= 100.f / n.lifetime * dt;
    if (control > 0) return false;
    control = 0;
    return true;
}

int lottery(const float tickets[4], const bool may[4], float r) {
    float all = 0;
    int n = 0;
    for (int s = 0; s < 4; ++s)
        if (may[s]) all += tickets[s] > 0 ? tickets[s] : 0.f, ++n;
    if (!n) return -1;
    r = r < 0 ? 0.f : r > 0.99999f ? 0.99999f : r;
    if (all <= 0) {
        int k = static_cast<int>(r * static_cast<float>(n));
        for (int s = 0; s < 4; ++s)
            if (may[s] && k-- == 0) return s;
        return -1;
    }
    float at = r * all;
    int last = -1;
    for (int s = 0; s < 4; ++s) {
        if (!may[s] || !(tickets[s] > 0)) continue;
        last = s;
        if ((at -= tickets[s]) < 0) return s;
    }
    return last;
}

special::Class next_class(const int about[special::kClassCount], const int limit[special::kClassCount], special::Class last, float r) {
    int free[special::kClassCount], n = 0;
    for (int pass = 0; pass < 2 && !n; ++pass)
        for (int c = static_cast<int>(special::Class::Smoker); c <= static_cast<int>(special::Class::Charger); ++c)
            if (about[c] < limit[c] && (pass || c != static_cast<int>(last))) free[n++] = c;
    if (!n) return special::Class::None;
    int k = static_cast<int>(r * static_cast<float>(n));
    return static_cast<special::Class>(free[k < 0 ? 0 : k >= n ? n - 1 : k]);
}

float claw_range(float pitch_deg) {
    const float down = pitch_deg <= 0 ? 0.f : pitch_deg >= 90.f ? 1.f : pitch_deg / 90.f;
    return kClawRange + (kClawRangeDown - kClawRange) * down;
}

float pounce_bonus(float distance, float from, float to, float most) {
    if (distance <= from) return 0;
    return distance >= to ? most : most * (distance - from) / (to - from);
}

}  // namespace pz
