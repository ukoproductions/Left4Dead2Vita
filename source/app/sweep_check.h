// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 test programs only (L4D2VITA_ONLINE_TEST): sweeps through the map that is loaded, by the code that works on four at
// once (game/four.h, whose NEON half no PC test runs) and by the plain scan of every brush. Both must say the same to the
// last bit. Its line goes to the log. [Ours]
#pragma once

#include <math.h>
#include <string.h>

#include "../game/collision.h"
#include "../platform/log.h"
#include "../platform/timer.h"
#include "../shared/vmap_format.h"

namespace demo {

inline void check_sweeps(coll::World& w, const vmapfmt::VmapView& v, int boxes = 6000, int lines = 6000) {
    const uint32_t nb = v.header->coll_brushes.count;
    if (!nb) return;
    uint32_t r = 4321;
    auto u = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f;
    };
    const uint32_t masks[4] = {vmapfmt::MASK_PLAYERSOLID, vmapfmt::MASK_SOLID, vmapfmt::MASK_NPCSOLID, vmapfmt::MASK_SHOT};
    int differ[4] = {0, 0, 0, 0}, hit[4] = {0, 0, 0, 0}, shown = 0;
    float s[3] = {0, 0, 0};
    uint64_t took[2] = {0, 0};
    for (int i = 0; i < boxes + lines; ++i) {
        const bool line = i >= boxes;
        if (i % 6 == 0) {  // a new place; the five after it are near
            const vmapfmt::CollisionBrush& br = v.coll_brushes[static_cast<uint32_t>(u() * static_cast<float>(nb - 1))];
            for (int a = 0; a < 3; ++a) s[a] = br.bounds_min[a] + u() * (br.bounds_max[a] - br.bounds_min[a]);
            if (i % 4) s[2] = br.bounds_max[2] + (i % 12 == 0 ? 0.03f : 30.f * u());
        } else {
            for (int a = 0; a < 3; ++a) s[a] += 16.f * (u() - 0.5f);
        }
        const int kind = line ? 3 : i % 13 == 0 ? 2 : i % 3 == 0 ? 0 : 1;  // still, near, far, a line
        const float len = kind == 0 ? 0.f : kind == 1 ? 90.f * u() * u() : 1500.f * u(), th = 6.2831853f * u(), ph = (u() - 0.5f) * (i % 4 ? 0.8f : 3.1f);
        float e[3] = {s[0] + len * cosf(th) * cosf(ph), s[1] + len * sinf(th) * cosf(ph), s[2] + len * sinf(ph)};
        if (i % 7 == 0) e[0] = s[0], e[1] = s[1];
        const float half = line ? 0.f : i % 5 == 0 ? 1.5f : i % 5 == 1 ? 40.f * u() : 16.f, tall = line ? 0.f : i % 5 == 0 ? 1.5f : 71.f;
        const float mn[3] = {-half, -half, line ? 0.f : i % 5 == 0 ? -1.5f : 0.f}, mx[3] = {half, half, tall};
        coll::Trace fast, full;
        const uint64_t t0 = plat::now_us();
        w.set_reference_broadphase(false);
        w.trace(s, e, mn, mx, masks[i % 4], &fast);
        const uint64_t t1 = plat::now_us();
        w.set_reference_broadphase(true);
        w.trace(s, e, mn, mx, masks[i % 4], &full);
        took[0] += t1 - t0;
        took[1] += plat::now_us() - t1;
        hit[kind] += full.fraction < 1.f;
        if (memcmp(&fast.fraction, &full.fraction, sizeof fast.fraction) || memcmp(fast.end, full.end, sizeof fast.end) || memcmp(fast.normal, full.normal, sizeof fast.normal) ||
            fast.contents != full.contents || fast.brush != full.brush || fast.model != full.model || fast.plane != full.plane || fast.start_solid != full.start_solid ||
            fast.all_solid != full.all_solid) {
            ++differ[kind];
            if (shown++ < 3)
                LOGI("sweeps: %d from (%.4f %.4f %.4f) to (%.4f %.4f %.4f), %.2f wide: %.7f against %.7f, brush %d against %d", i, s[0], s[1], s[2], e[0], e[1], e[2], half * 2.f, fast.fraction,
                     full.fraction, static_cast<int>(fast.brush), static_cast<int>(full.brush));
        }
    }
    w.set_reference_broadphase(false);
    LOGI("sweeps: %d boxes and %d lines by four at once and one by one: still %d in something, %d differ; near %d hit, %d differ; far %d hit, %d differ; lines %d hit, %d differ; %.0f ms against %.0f",
         boxes, lines, hit[0], differ[0], hit[1], differ[1], hit[2], differ[2], hit[3], differ[3], took[0] / 1000.0, took[1] / 1000.0);
}

}  // namespace demo
