// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "handover.h"

#include <math.h>

namespace handover {
namespace {

uint32_t next(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9E3779B9u;
    x ^= x << 13, x ^= x >> 17, x ^= x << 5;
    return *s = x;
}
float upto(uint32_t* s, float most) { return static_cast<float>(next(s) >> 8) / 16777216.f * most; }

}  // namespace

int room_at(const Rooms& rooms, const float landmark[3]) {
    int best = -1;
    float least = 0;
    for (size_t i = 0; i < rooms.size(); ++i) {
        float d2 = 0;
        for (int k = 0; k < 3; ++k) {
            const float d = landmark[k] - 0.5f * (rooms[i].mn[k] + rooms[i].mx[k]);
            d2 += d * d;
        }
        if (best < 0 || d2 < least) best = static_cast<int>(i), least = d2;
    }
    return best;
}

Box around(const navm::NavMesh::Saferoom& room, float margin) {
    Box b;
    for (int k = 0; k < 3; ++k) b.lo[k] = room.mn[k] - margin, b.hi[k] = room.mx[k] + margin;
    return b;
}

bool near_spot(const navm::NavMesh& nav, const float want[3], bool ducked, const Free& free, const Free& floor, uint32_t* rng, float out[3]) {
    const float w[3] = {want[0], want[1], want[2]};
    memcpy(out, w, sizeof w);
    if (free(w, ducked)) return true;
    const int from = nav.nearest_area(w, 10000.f);
    if (from < 0) return false;
    for (int wide = 0; wide < 2; ++wide) {
        const float range = wide ? 1000.f : 150.f;
        std::vector<int> areas;
        nav.search_around(from, w, range, true, [&](int a) {
            const vnavfmt::VnavArea& r = nav.area(a);
            if (!nav.blocked(a) && r.x0 <= w[0] + range && r.x1 >= w[0] - range && r.y0 <= w[1] + range && r.y1 >= w[1] - range) areas.push_back(a);
            return true;
        });
        for (int tries = 0; tries < 100 && !areas.empty(); ++tries) {
            const int a = areas[next(rng) % areas.size()];
            const vnavfmt::VnavArea& r = nav.area(a);
            const float x0 = fmaxf(r.x0, w[0] - range), x1 = fminf(r.x1, w[0] + range), y0 = fmaxf(r.y0, w[1] - range), y1 = fminf(r.y1, w[1] + range);
            float p[3] = {x0 + upto(rng, x1 - x0), y0 + upto(rng, y1 - y0), 0};
            p[2] = nav.height(a, p[0], p[1]);
            if (p[2] < w[2] - range || p[2] > w[2] + range || !free(p, ducked) || !floor(p, ducked)) continue;
            memcpy(out, p, sizeof p);
            return true;
        }
    }
    return false;
}

bool room_spot(const navm::NavMesh& nav, const navm::NavMesh::Saferoom& room, const std::vector<float>& doors, const Free& free, uint32_t* rng, float out[3]) {
    std::vector<int> areas;
    float total = 0;
    for (int a : room.areas) {
        if (nav.blocked(a)) continue;
        const vnavfmt::VnavArea& r = nav.area(a);
        bool door = false;
        for (size_t d = 0; d + 3 <= doors.size() && !door; d += 3)
            door = doors[d] >= r.x0 && doors[d] <= r.x1 && doors[d + 1] >= r.y0 && doors[d + 1] <= r.y1 && doors[d + 2] >= nav.height(a, doors[d], doors[d + 1]);
        if (door) continue;
        areas.push_back(a);
        total += nav.floor_area(a);
    }
    for (int tries = 0; tries < 100 && !areas.empty(); ++tries) {
        float at = upto(rng, fmaxf(0.f, total - 0.1f));
        size_t i = 0;
        while (i + 1 < areas.size() && nav.floor_area(areas[i]) <= at) at -= nav.floor_area(areas[i++]);
        const vnavfmt::VnavArea& r = nav.area(areas[i]);
        float p[3] = {r.x0 + upto(rng, r.x1 - r.x0), r.y0 + upto(rng, r.y1 - r.y0), 0};
        p[2] = nav.height(areas[i], p[0], p[1]);
        if (!free(p, false)) continue;
        memcpy(out, p, sizeof p);
        return true;
    }
    return false;
}

}  // namespace handover
