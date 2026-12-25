// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "retreat.h"

#include <math.h>
#include <string.h>

namespace sbot {

namespace {

constexpr float kDangerRange = 500.f, kDanger = 1000.f;  // [SDK] and [Bin]
constexpr float kLevel = 10.f;                           // [SDK] each unit up or down counts as ten
constexpr float kDrop = 200.f;                           // [Ours] no drop deeper than this
constexpr int kMaxNodes = 192;                           // [Ours] areas looked at

float length(float x, float y, float z) { return sqrtf(x * x + y * y + z * z); }

float danger(float d) { return d < kDangerRange ? kDanger * (1.f - d / kDangerRange) : 0.f; }

}  // namespace

bool retreat_path(const navm::NavMesh& nav, const float me[3], const float threat[3], float range, float step, float max_climb,
                  navm::Path* out) {
    out->count = 0;
    if (!nav.ok()) return false;
    const int start = nav.find_area(me);
    const int from = nav.find_area(threat, 10000.f);
    if (start < 0) return false;
    float dir[3] = {threat[0] - me[0], threat[1] - me[1], threat[2] - me[2]};
    const float away = length(dir[0], dir[1], dir[2]);
    if (away > 1e-3f)
        for (float& v : dir) v /= away;

    struct Node {
        int area, parent;
        float at[3], cost;
        bool closed;
    };
    static Node node[par::kSlots][kMaxNodes];
    Node* nd = node[par::slot()];
    int n = 0;
    auto centre = [&](int a, float o[3]) {
        const vnavfmt::VnavArea& r = nav.area(a);
        o[0] = (r.x0 + r.x1) * 0.5f;
        o[1] = (r.y0 + r.y1) * 0.5f;
        o[2] = nav.height(a, o[0], o[1]);
    };
    nd[n] = {start, -1, {0, 0, 0}, start == from ? kDanger : danger(away), false};
    centre(start, nd[n++].at);

    int best = -1;
    float farthest = 0;
    for (;;) {
        int cur = -1;
        for (int i = 0; i < n; ++i)
            if (!nd[i].closed && (cur < 0 || nd[i].cost < nd[cur].cost)) cur = i;
        if (cur < 0) break;
        nd[cur].closed = true;
        const vnavfmt::VnavArea& ar = nav.area(nd[cur].area);
        for (uint32_t k = 0; k < ar.conn_count; ++k) {
            const int b = nav.neighbour(nd[cur].area, k);
            if (b < 0 || b == from || nav.blocked(b, navm::NavMesh::kSurvivors)) continue;
            float at[3];
            centre(b, at);
            if (length(at[0] - me[0], at[1] - me[1], at[2] - me[2]) > range) continue;
            if (dir[0] * (at[0] - threat[0]) + dir[1] * (at[1] - threat[1]) + dir[2] * (at[2] - threat[2]) > 0) continue;  // past the threat
            // The step between the two where they meet.
            const vnavfmt::VnavArea& br = nav.area(b);
            const float mx = fminf(fmaxf(nd[cur].at[0], br.x0), br.x1), my = fminf(fmaxf(nd[cur].at[1], br.y0), br.y1);
            const float ox = fminf(fmaxf(at[0], ar.x0), ar.x1), oy = fminf(fmaxf(at[1], ar.y0), ar.y1);
            const float dz = nav.height(b, mx, my) - nav.height(nd[cur].area, ox, oy);
            if (dz > max_climb || -dz > kDrop) continue;
            // The danger of the leg: its closest point to the threat.
            const float u[3] = {at[0] - nd[cur].at[0], at[1] - nd[cur].at[1], at[2] - nd[cur].at[2]};
            const float uu = u[0] * u[0] + u[1] * u[1] + u[2] * u[2];
            float t = uu > 1e-3f ? ((threat[0] - nd[cur].at[0]) * u[0] + (threat[1] - nd[cur].at[1]) * u[1] + (threat[2] - nd[cur].at[2]) * u[2]) / uu : 0.f;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            const float cost = nd[cur].cost + sqrtf(uu) + kLevel * fabsf(dz) +
                               danger(length(threat[0] - nd[cur].at[0] - u[0] * t, threat[1] - nd[cur].at[1] - u[1] * t,
                                             threat[2] - nd[cur].at[2] - u[2] * t));
            int j = 0;
            while (j < n && nd[j].area != b) ++j;
            if (j < n && (nd[j].closed || nd[j].cost <= cost)) continue;
            if (j == n) {
                if (n == kMaxNodes) continue;
                nd[n++].area = b;
            }
            nd[j].parent = cur;
            memcpy(nd[j].at, at, sizeof at);
            nd[j].cost = cost;
            nd[j].closed = false;
            const float d = length(at[0] - threat[0], at[1] - threat[1], at[2] - threat[2]);
            if (d > farthest) {
                farthest = d;
                best = j;
            }
        }
    }
    if (best < 0) return false;

    int chain[navm::kMaxPathPoints];
    int c = 0;
    for (int i = best; nd[i].parent >= 0; i = nd[i].parent) {
        if (c == navm::kMaxPathPoints) {  // too long for one path: its first part
            memmove(chain, chain + 1, sizeof chain - sizeof chain[0]);
            --c;
        }
        chain[c++] = i;
    }
    float prev[3] = {me[0], me[1], me[2]};
    for (int k = c - 1; k >= 0; --k) {
        const Node& a = nd[chain[k]];
        const vnavfmt::VnavArea& r = nav.area(a.area);
        float* p = out->pts[out->count];
        if (k == 0) {
            memcpy(p, a.at, sizeof a.at);
        } else {  // where the way enters the area, half a hull inside
            const float ix = fminf(16.f, (r.x1 - r.x0) * 0.5f), iy = fminf(16.f, (r.y1 - r.y0) * 0.5f);
            p[0] = fminf(fmaxf(prev[0], r.x0 + ix), r.x1 - ix);
            p[1] = fminf(fmaxf(prev[1], r.y0 + iy), r.y1 - iy);
            p[2] = nav.height(a.area, p[0], p[1]);
        }
        out->climb[out->count] = p[2] - prev[2] > step;
        out->ladder[out->count] = 0;
        memcpy(prev, p, sizeof prev);
        ++out->count;
    }
    out->goal_area = nd[best].area;
    return out->count > 0;
}

bool nearest_area(const navm::NavMesh& nav, const float me[3], float range, float max_climb, const std::function<bool(int area)>& safe,
                  float to[3]) {
    if (!nav.ok()) return false;
    const int start = nav.find_area(me);
    if (start < 0) return false;
    struct Node {
        int area;
        float at[3], cost;
        bool closed;
    };
    static Node node[par::kSlots][kMaxNodes];
    Node* nd = node[par::slot()];
    int n = 0;
    nd[n++] = {start, {me[0], me[1], me[2]}, 0, false};
    for (;;) {
        int cur = -1;
        for (int i = 0; i < n; ++i)
            if (!nd[i].closed && (cur < 0 || nd[i].cost < nd[cur].cost)) cur = i;
        if (cur < 0) return false;
        nd[cur].closed = true;
        if (safe(nd[cur].area)) {
            const vnavfmt::VnavArea& r = nav.area(nd[cur].area);
            to[0] = (r.x0 + r.x1) * 0.5f;
            to[1] = (r.y0 + r.y1) * 0.5f;
            to[2] = nav.height(nd[cur].area, to[0], to[1]);
            return true;
        }
        const vnavfmt::VnavArea& ar = nav.area(nd[cur].area);
        for (uint32_t k = 0; k < ar.conn_count; ++k) {
            const int b = nav.neighbour(nd[cur].area, k);
            if (b < 0 || nav.blocked(b, navm::NavMesh::kSurvivors)) continue;
            const vnavfmt::VnavArea& br = nav.area(b);
            // To the nearest point of the next area: the length actually walked.
            float at[3] = {fminf(fmaxf(nd[cur].at[0], br.x0), br.x1), fminf(fmaxf(nd[cur].at[1], br.y0), br.y1), 0};
            at[2] = nav.height(b, at[0], at[1]);
            const float dz = at[2] - nav.height(nd[cur].area, fminf(fmaxf(at[0], ar.x0), ar.x1), fminf(fmaxf(at[1], ar.y0), ar.y1));
            if (dz > max_climb || -dz > kDrop) continue;
            const float cost = nd[cur].cost + length(at[0] - nd[cur].at[0], at[1] - nd[cur].at[1], at[2] - nd[cur].at[2]);
            if (cost > range) continue;
            int j = 0;
            while (j < n && nd[j].area != b) ++j;
            if (j < n && nd[j].cost <= cost) continue;
            if (j == n) {
                if (n == kMaxNodes) continue;
                nd[n++].area = b;
            }
            memcpy(nd[j].at, at, sizeof at);
            nd[j].cost = cost;
            nd[j].closed = false;
        }
    }
}

}  // namespace sbot
