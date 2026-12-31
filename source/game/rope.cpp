// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "rope.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace rope {

namespace {
float len2(const float v[3]) { return v[0] * v[0] + v[1] * v[1] + v[2] * v[2]; }
}  // namespace

Def def_of(const std::function<std::string(const char*)>& key, uint32_t spawnflags) {
    Def d;
    auto num = [&](const char* k, float none) {
        const std::string t = key(k);
        return t.empty() ? none : static_cast<float>(atof(t.c_str()));
    };
    d.slack = static_cast<int>(num("Slack", 0));
    d.width = num("Width", 2);
    d.texture_scale = num("TextureScale", 4);
    d.subdiv = static_cast<int>(num("Subdiv", 2));
    d.subdiv = std::min(8, std::max(0, d.subdiv));
    if (!key("Type").empty()) {
        const int t = static_cast<int>(num("Type", 0));
        d.nodes = t == 0 ? 10 : t == 1 ? 4 : 2;
    }
    d.dangling = num("Dangling", 0) == 1;
    d.breakable = num("Breakable", 0) == 1;
    d.collide = num("Collide", 0) == 1;
    d.wind = num("NoWind", 0) != 1;
    d.resize = (spawnflags & 1u) != 0;
    d.material = key("RopeMaterial");
    if (d.material.empty()) {
        const int s = static_cast<int>(num("RopeShader", 0));
        d.material = s == 0 ? "cable/cable" : s == 1 ? "cable/rope" : "cable/chain";
    }
    for (char& c : d.material) c = c == '\\' ? '/' : c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    if (d.material.size() > 4 && d.material.compare(d.material.size() - 4, 4, ".vmt") == 0) d.material.resize(d.material.size() - 4);
    if (d.material.rfind("materials/", 0) == 0) d.material.erase(0, 10);
    return d;
}

float Rope::link() const { return static_cast<float>((length + def.slack - 100) / (def.nodes - 1)); }

void Ropes::clear() {
    ropes_.clear();
    moving_ = 0;
}

int Ropes::add(const Def& d, int from, int to, const float a[3], const float* b) {
    Rope r;
    r.def = d;
    r.ends[0] = from, r.ends[1] = b ? to : -1;
    r.held[1] = !d.dangling;
    r.lives = b || d.dangling;
    const float* e = b ? b : a;
    for (int k = 0; k < 3; ++k) r.at[0][k] = a[k], r.at[1][k] = e[k];
    if (b) {
        const float v[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        r.length = static_cast<int>(sqrtf(len2(v)));
    }
    for (int i = 0; i < d.nodes; ++i)
        for (int k = 0; k < 3; ++k) r.pos[i][k] = r.was[i][k] = a[k] + (e[k] - a[k]) * static_cast<float>(i) / static_cast<float>(d.nodes - 1);
    r.gust_next = rng_.in(1.f, 3.f);
    r.still = 10;
    look(r);
    ropes_.push_back(r);
    return count() - 1;
}

// One step. [SDK] CSimplePhysics::Simulate, CBaseRopePhysics::ApplyConstraints; the delegate's: the locked ends, and with
// Collide a box of 2 units around each node against the world.
void Ropes::step(Rope& r, const float force[3], const coll::World* w) const {
    const int n = r.def.nodes;
    for (int i = 0; i < n; ++i) {
        const bool free = !((r.touching >> i) & 1u);  // [Bin] no wind where it lies on something
        const float a[3] = {(free ? force[0] : 0.f) + r.shock[0] * 20.f, (free ? force[1] : 0.f) + r.shock[1] * 20.f,
                            (free ? force[2] : 0.f) + r.shock[2] * 20.f - kGravity};
        for (int k = 0; k < 3; ++k) {
            const float p = r.pos[i][k];
            r.pos[i][k] = p + (p - r.was[i][k]) * 0.98f + a[k] * (kStep * kStep * 0.5f);
            r.was[i][k] = p;
        }
        for (float& s : r.shock) s *= 0.95f;  // [Bin] once a node
        if (len2(r.shock) < 0.1f) r.shock[0] = r.shock[1] = r.shock[2] = 0;
    }
    const float link = r.link(), link2 = link * link;
    r.touching = 0;
    for (int round = 0; round < 3; ++round) {
        for (int i = 1; i < n; ++i) {
            float* a = r.pos[i - 1];
            float* b = r.pos[i];
            const float to[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
            const float d2 = len2(to);
            if (d2 <= link2) continue;
            const float half = (1.f - link / sqrtf(d2)) * 0.5f;
            for (int k = 0; k < 3; ++k) a[k] -= to[k] * half, b[k] += to[k] * half;
        }
        if (r.def.collide && w)
            for (int i = 0; i < n; ++i) {
                static const float lo[3] = {-2, -2, -2}, hi[3] = {2, 2, 2};
                int tries = 0;
                for (; tries < 10; ++tries) {
                    coll::Trace t;
                    w->trace(r.was[i], r.pos[i], lo, hi, 0x400b, &t);  // MASK_SOLID_BRUSHONLY
                    if (t.fraction == 1.f && !t.start_solid) break;
                    r.touching |= 1u << i;
                    if (t.fraction == 0.f || t.start_solid || t.all_solid) {
                        tries = 10;
                        break;
                    }
                    float out = 2.f * (fabsf(t.normal[0]) + fabsf(t.normal[1]) + fabsf(t.normal[2]));  // its middle, off the face
                    for (int k = 0; k < 3; ++k) {
                        r.pos[i][k] -= (r.pos[i][k] - r.was[i][k]) * 0.3f;
                        out += (r.pos[i][k] - t.end[k]) * t.normal[k];
                    }
                    for (int k = 0; k < 3; ++k) r.pos[i][k] += t.normal[k] * (2.2f - out);
                }
                if (tries == 10) memcpy(r.pos[i], r.was[i], sizeof r.pos[i]);
            }
        if (r.held[0]) memcpy(r.pos[0], r.at[0], sizeof r.pos[0]);
        if (r.held[1]) memcpy(r.pos[n - 1], r.at[1], sizeof r.pos[0]);
    }
}

void Ropes::look(Rope& r) const {
    const float f = r.time / kStep;  // [SDK] drawn between the last step and the one before
    for (int k = 0; k < 3; ++k) r.mn[k] = 1e9f, r.mx[k] = -1e9f;
    for (int i = 0; i < r.def.nodes; ++i)
        for (int k = 0; k < 3; ++k) {
            const float p = r.was[i][k] + (r.pos[i][k] - r.was[i][k]) * f;
            r.seen[i][k] = p;
            r.mn[k] = fminf(r.mn[k], p - r.def.width), r.mx[k] = fmaxf(r.mx[k], p + r.def.width);
        }
    ++r.version;
}

void Ropes::simulate(Rope& r, float dt, const float* blows, const coll::World* w) {
    float force[3] = {0, 0, 0};
    if (blows)
        for (int k = 0; k < 3; ++k) force[k] = blows[k] * 10.f;
    else if (r.gust_for > 0 && r.gust_t < r.gust_for) {
        const float a = 1.f - cosf(3.14159265f * r.gust_t / r.gust_for);
        for (int k = 0; k < 3; ++k) force[k] = r.gust[k] * a;
    }
    // [SDK] `time`: how far into the last step it is, (0, 1] of one.
    for (r.time += dt; r.time > kStep; r.time -= kStep) step(r, force, w);
    look(r);
}

void Ropes::hang(int i, const coll::World* w) {
    Rope& r = edit(i);
    if (!r.lives) return;
    const float none[3] = {0, 0, 0};
    for (int k = 0; k < 250; ++k) step(r, none, w);
    r.time = kStep;
    look(r);
}

void Ropes::end_at(int i, int end, const float p[3]) {
    Rope& r = edit(i);
    float* at = r.at[end];
    // [Bin] 0x10091190: more than a tenth of a unit on an axis
    if (fabsf(p[0] - at[0]) <= 0.1f && fabsf(p[1] - at[1]) <= 0.1f && fabsf(p[2] - at[2]) <= 0.1f) return;
    memcpy(at, p, sizeof r.at[end]);
    r.still = std::max(r.still, 1);
    if (r.def.resize && r.ends[1] >= 0) {
        const float v[3] = {r.at[1][0] - r.at[0][0], r.at[1][1] - r.at[0][1], r.at[1][2] - r.at[0][2]};
        r.length = static_cast<int>(sqrtf(len2(v))) + r.def.slack;
    }
}

void Ropes::let_go(int i, int end) {
    Rope& r = edit(i);
    if (!r.held[end]) return;
    r.held[end] = false;
    r.still = 10;  // [Bin] 0x10091250
}

void Ropes::shake(const float at[3], float radius, float strength) {
    for (Rope& r : ropes_) {
        if (!r.lives) continue;
        for (int i = 0; i < r.def.nodes; ++i) {
            const float v[3] = {r.seen[i][0] - at[0], r.seen[i][1] - at[1], r.seen[i][2] - at[2]};
            const float d = sqrtf(len2(v));
            if (d < radius) r.shock[2] += (1.f - d / radius) * strength;
        }
        if (len2(r.shock) > 0) r.still = std::max(r.still, 1);
    }
}

void Ropes::update(float dt, const float (*eyes)[3], int eye_count, const wind::Wind* winds, int wind_count, const coll::World* w, Which which) {
    if (which != Which::Free) moving_ = 0;
    dt = fminf(dt, 0.1f);
    for (Rope& r : ropes_) {
        if (!r.lives || (which != Which::All && r.def.collide != (which == Which::Colliding))) continue;
        bool windy = false;
        if (r.def.wind) {
            float best = 1e30f;
            for (int e = 0; e < eye_count; ++e)
                for (const float* p : {r.seen[0], r.seen[r.def.nodes - 1]}) {
                    const float v[3] = {p[0] - eyes[e][0], p[1] - eyes[e][1], p[2] - eyes[e][2]};
                    best = fminf(best, len2(v));
                }
            // [Bin] 0x10091250: fewer than half of the links on something, and near
            windy = best < kWindReach * kWindReach && __builtin_popcount(r.touching) < r.def.nodes / 2;
        }
        if (!windy && r.still <= 0) continue;
        ++moving_;
        const wind::Wind* b = windy && wind_count ? wind::at(winds, wind_count, r.at[0]) : nullptr;
        if (b && len2(b->v) <= 0) b = nullptr;
        float before[kMaxNodes][3];
        memcpy(before, r.seen, sizeof before);
        if (!windy) r.gust_for = 0;
        simulate(r, dt, b ? b->v : nullptr, w);
        // [Bin] 0x1008fac0: while a node moves more than half a unit in a frame, five more frames at least.
        bool moved = false;
        for (int i = 0; i < r.def.nodes; ++i) {
            const float v[3] = {r.seen[i][0] - before[i][0], r.seen[i][1] - before[i][1], r.seen[i][2] - before[i][2]};
            moved = moved || len2(v) > 0.25f;
        }
        r.still = moved ? 5 : r.still - 1;
        if (!windy) continue;
        // [Bin] 0x10091b40: the next gust.
        r.gust_t += dt;
        r.gust_next -= dt;
        if (r.gust_next > 0) continue;
        float d[3] = {rng_.in(-1, 1), rng_.in(-1, 1), rng_.in(-1, 1)};
        const float l = sqrtf(len2(d)), s = l > 1e-4f ? 50.f * rng_.in(-1, 1) / l : 0.f;
        for (int k = 0; k < 3; ++k) r.gust[k] = d[k] * s;
        r.gust_t = 0;
        r.gust_for = rng_.in(2, 3);
        r.gust_next = rng_.in(3, 4);
    }
}

int curve(const Rope& r, float texture_height, Point out[kMaxPoints]) {
    const int n = r.def.nodes, pieces = r.def.subdiv + 1;
    // [Bin] 0x10092400: a point before the first and one after the last, as far on as the next is.
    float p[kMaxNodes + 2][3] = {};
    for (int k = 0; k < 3; ++k) {
        for (int i = 0; i < n; ++i) p[i + 1][k] = r.seen[i][k];
        p[0][k] = 2 * p[1][k] - p[2][k];
        p[n + 1][k] = 2 * p[n][k] - p[n - 1][k];
    }
    const float each = r.hangs() * 4.f / (r.def.texture_scale > 0 ? r.def.texture_scale : 4.f) / static_cast<float>(r.def.subdiv * (n - 1) + 1) / texture_height;
    int c = 0;
    for (int i = 0; i < n - 1; ++i)
        for (int s = 0; s < pieces + (i == n - 2 ? 1 : 0); ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(pieces), t2 = t * t, t3 = t2 * t;
            Point& o = out[c];
            for (int k = 0; k < 3; ++k) {
                const float a = p[i][k], b = p[i + 1][k], q = p[i + 2][k], d = p[i + 3][k];
                const float c1 = q - a, c2 = 2 * a - 5 * b + 4 * q - d, c3 = 3 * b - a - 3 * q + d;
                o.p[k] = b + 0.5f * (c1 * t + c2 * t2 + c3 * t3);
                o.along[k] = 0.5f * (c1 + 2 * c2 * t + 3 * c3 * t2);
            }
            o.v = each * static_cast<float>(c);
            o.node = static_cast<float>(i) + t;
            ++c;
        }
    return c;
}

}  // namespace rope
