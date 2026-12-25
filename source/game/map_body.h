// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the dead bodies a map lays out (prop_ragdoll): the pose one starts in, before it drops.
//
// [SDK] CRagdollProp (physics_prop_ragdoll.cpp); [Bin] the game's own does the same (server.dll Spawn
// 0x101545d0, InitRagdoll 0x10153b20): the model's first sequence at the entity's place, then
// "angleoverride": "<limb>,<pitch yaw roll>,<limb>,...", the world angles of its physics limbs (in the
// .phy's order) as the mapper saw them at rest; each limb's place then comes from its parent's. It starts
// awake and drops. All of the game's have spawnflag 4 (debris: nobody walks into them).
//
// Platform-independent and host-tested.
#pragma once

#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include "pose.h"
#include "ragdoll.h"
#include "vchr_reader.h"

namespace mapbody {

constexpr float kGravity = 800.f;  // [SDK] the server's physics fall at sv_gravity (a client's corpse at 386)

struct Limbs {
    int count = 0;
    int limb[ragdoll::kMaxBodies];
    float ang[ragdoll::kMaxBodies][3];
};

// "angleoverride", read as the engine reads it. Returns how many limbs it names.
inline int parse_limbs(const char* text, Limbs* out) {
    out->count = 0;
    const char* p = text ? text : "";
    while (*p && out->count < ragdoll::kMaxBodies) {
        const int limb = atoi(p);
        const char* c = strchr(p, ',');
        if (!c) break;
        ++c;
        char* e = nullptr;
        float a[3] = {0, 0, 0};
        const char* q = c;
        for (float& v : a) {
            v = strtof(q, &e);
            if (e == q) break;
            q = e;
        }
        if (limb >= 0 && limb < ragdoll::kMaxBodies) {
            out->limb[out->count] = limb;
            memcpy(out->ang[out->count++], a, sizeof a);
        }
        p = strchr(c, ',');
        if (!p) break;
        ++p;
    }
    return out->count;
}

// [SDK] AngleMatrix: pitch, yaw, roll in degrees, and a place, to a 3x4 row-major matrix.
inline void angle_matrix(const float ang[3], const float org[3], float m[12]) {
    const float d = 3.14159265f / 180.f;
    const float sp = sinf(ang[0] * d), cp = cosf(ang[0] * d), sy = sinf(ang[1] * d), cy = cosf(ang[1] * d), sr = sinf(ang[2] * d),
                cr = cosf(ang[2] * d);
    m[0] = cp * cy, m[1] = sr * sp * cy - cr * sy, m[2] = cr * sp * cy + sr * sy, m[3] = org[0];
    m[4] = cp * sy, m[5] = sr * sp * sy + cr * cy, m[6] = cr * sp * sy - sr * cy, m[7] = org[1];
    m[8] = -sp, m[9] = sr * cp, m[10] = cr * cp, m[11] = org[2];
}

namespace detail {
inline void inverse(const float* a, float* o) {  // of a rotation and a place
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) o[r * 4 + c] = a[c * 4 + r];
        o[r * 4 + 3] = -(a[r] * a[3] + a[4 + r] * a[7] + a[8 + r] * a[11]);
    }
}
inline void apply(const float* m, const float p[3], float out[3]) {
    for (int r = 0; r < 3; ++r) out[r] = m[r * 4] * p[0] + m[r * 4 + 1] * p[1] + m[r * 4 + 2] * p[2] + m[r * 4 + 3];
}
}  // namespace detail

// `world` (3x4 a bone): in, the first sequence at the entity's place; out, with the limbs' own angles.
// Bones that are no limb go with their parent.
inline void pose_limbs(const vchrfmt::VchrView& body, const Limbs& l, const float origin[3], float* world) {
    const uint32_t nb = body.header->bones.count, n = body.header->ragdoll.count;
    if (!l.count || !n || nb > anim::kMaxBones) return;
    static float was[anim::kMaxBones * 12];
    memcpy(was, world, nb * 12 * sizeof(float));
    bool limb[anim::kMaxBones] = {};
    for (uint32_t i = 0; i < n; ++i) limb[body.ragdoll[i].bone] = true;
    for (int k = 0; k < l.count; ++k) {
        if (static_cast<uint32_t>(l.limb[k]) >= n) continue;  // [SDK] "Bad ragdoll pose ... model changed?"
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[l.limb[k]];
        float at[3] = {origin[0], origin[1], origin[2]};
        if (rb.parent >= 0) {
            // [SDK] originParentSpace: this bone's origin in its parent's, in the bind pose.
            const int pb = body.ragdoll[rb.parent].bone;
            float bind[12], in_parent[3];
            detail::inverse(body.bones[rb.bone].pose_to_bone, bind);
            const float o[3] = {bind[3], bind[7], bind[11]};
            detail::apply(body.bones[pb].pose_to_bone, o, in_parent);
            detail::apply(world + pb * 12, in_parent, at);
        }
        angle_matrix(l.ang[k], at, world + rb.bone * 12);
    }
    const int root = body.ragdoll[0].bone;
    for (uint32_t b = 0; b < nb; ++b) {
        if (limb[b]) continue;
        const int p = body.bones[b].parent, from = p >= 0 ? p : root;
        float inv[12], rel[12];
        detail::inverse(was + from * 12, inv);
        anim::mul34(inv, was + b * 12, rel);
        if (p < 0) anim::mul34(world + root * 12, rel, world + b * 12);
        else anim::mul34(world + p * 12, rel, world + b * 12);
    }
}

// [SDK] a "body" number: each part's sub-model is (number / the product of the counts before it) % its
// count. Out: 4 bits a part, as the renderer takes them.
inline uint32_t groups(const vchrfmt::VchrView& body, int number) {
    int subs[8] = {1, 1, 1, 1, 1, 1, 1, 1}, base = 1;
    for (uint32_t k = 0; k < body.header->meshes.count; ++k) {
        const int part = vchrfmt::mesh_body_part(body.meshes[k]);
        if (part >= 0 && part < 8) subs[part] = std::max(subs[part], vchrfmt::mesh_submodel(body.meshes[k]) + 1);
    }
    uint32_t out = 0;
    for (int p = 0; p < 8; ++p) {
        if (number > 0) out |= static_cast<uint32_t>((number / base) % subs[p]) << (p * 4);
        base *= subs[p];
    }
    return out;
}

// The world box of its limbs' hulls ([SDK] a ragdoll's bounds are those of its solids).
inline void bounds(const ragdoll::Ragdoll& r, const vchrfmt::VchrView& body, const float* world, float mn[3], float mx[3]) {
    for (int a = 0; a < 3; ++a) mn[a] = 1e9f, mx[a] = -1e9f;
    for (int i = 0; i < r.count; ++i) {
        const vchrfmt::VchrRagdollBody& rb = body.ragdoll[i];
        for (uint32_t k = 0; k < rb.point_count; ++k) {
            float p[3];
            detail::apply(world + rb.bone * 12, rb.points[k], p);
            for (int a = 0; a < 3; ++a) mn[a] = std::min(mn[a], p[a]), mx[a] = std::max(mx[a], p[a]);
        }
    }
}

}  // namespace mapbody
