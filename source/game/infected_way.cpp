// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "infected_way.h"

#include <math.h>

#include "area_state.h"

namespace iway {

// v0.67.0 the same rules as `cost` has.
bool Cost::can(navm::NavMesh::Can* out) const {
    const bool player = cls != special::Class::None && cls != special::Class::Witch;
    out->up = climb;
    if (cls != special::Class::Tank) out->shut |= navm::kMeshTankOnly;
    if (!player && !enraged) out->shut |= navm::kMeshMobOnly;
    if (player) out->shut_walk = navm::kMeshCrouch;
    return true;
}

float Cost::cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const {
    // [Bin] 0x103f8850, IsAreaTraversable (the search itself keeps out of what is blocked for their team).
    const uint32_t attr = nav->mesh_attr(to);
    const bool tank = cls == special::Class::Tank, player = cls != special::Class::None && cls != special::Class::Witch;
    if ((attr & navm::kMeshTankOnly) && !tank) return -1.f;
    if ((attr & navm::kMeshMobOnly) && !player && !enraged) return -1.f;
    const vnavfmt::VnavArea& r = nav->area(to);
    const float timid = 1.f - bold;
    const bool smoker = cls == special::Class::Smoker;
    float c;
    if (ladder) {
        const bool up = to == ladder->top;
        c = smoker && up ? ladder->length : ladder->length * 5.f * (timid + 1.f) * (up ? 1.f : 3.f);
    } else {
        if (up > climb) return -1.f;
        float a[3], b[3];
        nav->middle(from, a);
        nav->middle(to, b);
        c = sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        if (smoker) up = up < 0 ? 2.f * up : 0.f;
        else up = up < 0 ? 0.f : up >= 24.f ? up * (3.f * timid + 1.f) : up;
        if (fabsf(up) > 3.f) c += fabsf(up);
        if (player) {
            const int seen = watched ? watched[to] : 0;
            switch (cls) {
            case special::Class::Smoker:
            case special::Class::Boomer:
            case special::Class::Spitter: c *= seen == 2 ? 10.f : seen == 1 ? 5.f : 1.f; break;
            case special::Class::Hunter:
            case special::Class::Tank: c *= seen == 2 ? 3.f : seen == 1 ? 2.f : 1.f; break;
            default: break;
            }
            if (attr & navm::kMeshCrouch) return -1.f;
        }
        if (attr & navm::kMeshBreakableWall) c *= 10.f;
    }
    const float size = 0.5f * ((r.x1 - r.x0) + (r.y1 - r.y0));
    if (crowd && crowd[to] && size >= 1.f) c += static_cast<float>(crowd[to]) * 50000.f / size;
    return c;
}

float Away::cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const {
    const uint32_t attr = nav->mesh_attr(to);
    if (attr & (navm::kMeshTankOnly | navm::kMeshMobOnly)) return -1.f;  // [Bin] 0x103f8850, IsAreaTraversable
    if (ladder) return ladder->length * (to == ladder->top ? 20.f : 3.f);
    if ((attr & navm::kMeshCrouch) || up > climb) return -1.f;
    float a[3], b[3];
    nav->middle(from, a);
    nav->middle(to, b);
    float times = up > 18.f ? 20.f : 1.f;  // [SDK] GetStepHeight
    // [Ours] what they might see for what they do (the game: ten times for the one, five for the other).
    if (areas && areas->potentially_visible(to)) times *= 5.f;
    if (attr & navm::kMeshBreakableWall) times *= 10.f;
    return (sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])) + fabsf(up)) * times;
}

}  // namespace iway
