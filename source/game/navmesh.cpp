// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "navmesh.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace navm {
namespace {

float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

void center(const vnavfmt::VnavArea& a, float c[2]) {
    c[0] = 0.5f * (a.x0 + a.x1);
    c[1] = 0.5f * (a.y0 + a.y1);
}

uint32_t xorshift(uint32_t* s) {
    uint32_t x = *s ? *s : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return *s = x;
}

}  // namespace

void NavMesh::clear() {
    start_room_.clear();
    lift_links_.clear();  // (v0.66.0 the last map's stayed)
    joint_.clear();
    spawn_.clear();
    mesh_.clear();
    in_first_.clear();
    in_.clear();
    flow_.clear();
    from_start_.clear();
    route_.clear();
    route_length_ = 0;
    start_ = goal_ = asked_ = exit_ = -1;
    max_flow_ = max_flow_outside_ = 0;
    view_ = vnavfmt::VnavView();
    grid_start_.clear();
    grid_items_.clear();
    for (Scratch& sc : scratch_) sc = Scratch();
    for (Reach& r : reaches_->r) r = Reach();
    up_.clear();
    up_at_.clear();
    gw_ = gh_ = 0;
}

void NavMesh::init(const vnavfmt::VnavView& v) {
    blocked_.clear();
    flow_shut_.clear();
    ++epoch_;
    links_.clear();
    clear();
    view_ = v;
    const uint32_t n = v.area_count();
    if (n == 0) return;
    const vnavfmt::VnavHeader& h = *v.header;
    gx0_ = h.bounds_min[0];
    gy0_ = h.bounds_min[1];
    gw_ = std::max(1, static_cast<int>(ceilf((h.bounds_max[0] - gx0_) / cell_)) + 1);
    gh_ = std::max(1, static_cast<int>(ceilf((h.bounds_max[1] - gy0_) / cell_)) + 1);
    std::vector<uint32_t> counts(static_cast<size_t>(gw_) * gh_ + 1, 0);
    auto cells = [&](const vnavfmt::VnavArea& a, int* cx0, int* cy0, int* cx1, int* cy1) {
        *cx0 = std::max(0, std::min(gw_ - 1, static_cast<int>((a.x0 - gx0_) / cell_)));
        *cy0 = std::max(0, std::min(gh_ - 1, static_cast<int>((a.y0 - gy0_) / cell_)));
        *cx1 = std::max(0, std::min(gw_ - 1, static_cast<int>((a.x1 - gx0_) / cell_)));
        *cy1 = std::max(0, std::min(gh_ - 1, static_cast<int>((a.y1 - gy0_) / cell_)));
    };
    for (uint32_t i = 0; i < n; ++i) {
        int x0, y0, x1, y1;
        cells(v.areas[i], &x0, &y0, &x1, &y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) ++counts[static_cast<size_t>(y) * gw_ + x];
    }
    grid_start_.assign(counts.size(), 0);
    for (size_t c = 1; c < counts.size(); ++c) grid_start_[c] = grid_start_[c - 1] + counts[c - 1];
    grid_items_.assign(grid_start_.back(), 0);
    std::vector<uint32_t> fill(grid_start_.begin(), grid_start_.end() - 1);
    for (uint32_t i = 0; i < n; ++i) {
        int x0, y0, x1, y1;
        cells(v.areas[i], &x0, &y0, &x1, &y1);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x) grid_items_[fill[static_cast<size_t>(y) * gw_ + x]++] = i;
    }
    reset_attributes();
    up_.resize(v.header->connections.count);
    up_at_.resize(up_.size());
    for (uint32_t i = 0; i < n; ++i)
        for (uint32_t k = 0; k < v.areas[i].conn_count; ++k) {
            const uint32_t l = v.areas[i].conn_first + k;
            const int from = static_cast<int>(i), to = static_cast<int>(v.connections[l].area);
            up_[l] = step_up(from, to);
            float p0[3], p1[3];
            portal(from, to, v.connections[l].dir, p0, p1);
            const float mx = 0.5f * (p0[0] + p1[0]), my = 0.5f * (p0[1] + p1[1]);
            up_at_[l] = height(to, mx, my) - height(from, mx, my);
        }
    // v0.66.0 [SDK] CNavArea::m_incomingConnect: the links with no way back, by where they lead.
    in_first_.assign(n + 1, 0);
    for (int pass = 0; pass < 2; ++pass) {
        if (pass == 1) {
            for (uint32_t i = 0; i < n; ++i) in_first_[i + 1] += in_first_[i];
            in_.assign(in_first_[n], 0);
            fill.assign(in_first_.begin(), in_first_.end() - 1);
        }
        for (uint32_t i = 0; i < n; ++i)
            for (uint32_t k = 0; k < v.areas[i].conn_count; ++k) {
                const int b = neighbour(static_cast<int>(i), k);
                if (linked(b, static_cast<int>(i))) continue;
                if (pass == 0) ++in_first_[static_cast<size_t>(b) + 1];
                else in_[fill[static_cast<size_t>(b)]++] = i;
            }
    }
    for (Scratch& sc : scratch_) {  // all slots now: no allocation on a worker
        sc.g.assign(n, 0);
        sc.f.assign(n, 0);
        sc.parent.assign(n, -1);
        sc.stamp.assign(n, 0);
        sc.heap.reserve(n);
        sc.chain.reserve(256);
    }
}

void NavMesh::reset_attributes() {
    const uint32_t n = area_count();
    spawn_.resize(n);
    mesh_.resize(n);
    for (uint32_t i = 0; i < n; ++i) {
        spawn_[i] = view_.areas[i].l4d2_flags;
        mesh_[i] = view_.areas[i].attributes;
    }
}

int NavMesh::apply_region(const float mins[3], const float maxs[3], uint32_t spawn, uint32_t mesh, bool remove,
                          const std::function<bool(const float mins[3], const float maxs[3])>& touches) {
    int n = 0;
    for (uint32_t i = 0; i < area_count(); ++i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        if (a.x1 < mins[0] || a.x0 > maxs[0] || a.y1 < mins[1] || a.y0 > maxs[1]) continue;
        const float lo[3] = {a.x0, a.y0, std::min(std::min(a.z_nw, a.z_ne), std::min(a.z_se, a.z_sw))};
        const float hi[3] = {a.x1, a.y1, std::max(std::max(a.z_nw, a.z_ne), std::max(a.z_se, a.z_sw)) + 1.f};
        if (hi[2] < mins[2] || lo[2] > maxs[2] || !touches(lo, hi)) continue;
        spawn_[i] = remove ? spawn_[i] & ~spawn : spawn_[i] | spawn;
        mesh_[i] = remove ? mesh_[i] & ~mesh : mesh_[i] | mesh;
        ++n;
    }
    if (n) ++epoch_;  // v0.67.0
    return n;
}

bool NavMesh::linked(int from, int to) const {
    const vnavfmt::VnavArea& a = view_.areas[from];
    for (uint32_t k = 0; k < a.conn_count; ++k)
        if (static_cast<int>(view_.connections[a.conn_first + k].area) == to) return true;
    return false;
}

float NavMesh::step_up(int from, int to) const {
    const vnavfmt::VnavArea& a = view_.areas[from];
    const vnavfmt::VnavArea& b = view_.areas[to];
    const float x = clampf(0.5f * (a.x0 + a.x1), b.x0, b.x1), y = clampf(0.5f * (a.y0 + a.y1), b.y0, b.y1);
    return height(to, x, y) - height(from, x, y);  // (height() keeps the point inside the area)
}

bool NavMesh::walkable(int from, int to) const {
    float lo[2], hi[2];
    for (int k = 0; k < 2; ++k) {
        const vnavfmt::VnavArea& a = view_.areas[k ? to : from];
        lo[k] = std::min(std::min(a.z_nw, a.z_ne), std::min(a.z_se, a.z_sw));
        hi[k] = std::max(std::max(a.z_nw, a.z_ne), std::max(a.z_se, a.z_sw));
    }
    if (hi[1] - lo[0] <= kFlowClimb && hi[0] - lo[1] <= kFlowDrop) return true;
    if (lo[1] - hi[0] > kFlowClimb || lo[0] - hi[1] > kFlowDrop) return false;
    const float up = step_up(from, to);
    return up <= kFlowClimb && -up <= kFlowDrop;
}

void NavMesh::search_around(int start, const float pos[3], float range, bool incoming, const std::function<bool(int)>& take) const {
    if (!ok() || start < 0 || static_cast<uint32_t>(start) >= area_count()) return;
    Scratch& S = scratch_[par::slot()];
    if (++S.search == 0) {
        std::fill(S.stamp.begin(), S.stamp.end(), 0u);
        S.search = 1;
    }
    std::vector<int>& open = S.chain;
    open.clear();
    open.push_back(start);
    S.stamp[static_cast<size_t>(start)] = S.search;
    S.g[static_cast<size_t>(start)] = 0;
    for (size_t q = 0; q < open.size(); ++q) {
        const int a = open[q];
        if (blocked(a) || !take(a)) continue;
        float ca[3];
        middle(a, ca);
        auto add = [&](int b) {
            if (b < 0 || S.stamp[static_cast<size_t>(b)] == S.search) return;
            S.stamp[static_cast<size_t>(b)] = S.search;  // [SDK] marked at the first touch, taken or not
            S.g[static_cast<size_t>(b)] = 0;
            if (range > 0) {
                const vnavfmt::VnavArea& r = view_.areas[b];
                const float dx = clampf(pos[0], r.x0, r.x1) - pos[0], dy = clampf(pos[1], r.y0, r.y1) - pos[1];
                if (dx * dx + dy * dy >= range * range) return;
                float cb[3];
                middle(b, cb);
                const float d = S.g[static_cast<size_t>(a)] + sqrtf((cb[0] - ca[0]) * (cb[0] - ca[0]) + (cb[1] - ca[1]) * (cb[1] - ca[1]) + (cb[2] - ca[2]) * (cb[2] - ca[2]));
                S.g[static_cast<size_t>(b)] = d;
                if (d > 1.5f * range) return;
            }
            open.push_back(b);
        };
        for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) add(neighbour(a, k));
        if (incoming)
            for (uint32_t k = in_first_[static_cast<size_t>(a)]; k < in_first_[static_cast<size_t>(a) + 1]; ++k) add(static_cast<int>(in_[k]));
        beyond(a, [&](int b, const LadderLink*) { add(b); });
    }
}

int NavMesh::rescue_area() const {
    int best = -1, deepest = -1;
    std::vector<int> open, step(area_count(), -1);
    for (uint32_t r = 0; r < area_count(); ++r) {
        if (!(spawn_attr(static_cast<int>(r)) & kNavRescueVehicle)) continue;
        open.assign(1, static_cast<int>(r));
        step[r] = 0;
        int depth = 0;
        for (size_t q = 0; q < open.size(); ++q) {
            const int a = open[q];
            if (!(spawn_attr(a) & kNavRescueVehicle)) {
                depth = step[static_cast<size_t>(a)];
                break;
            }
            auto add = [&](int b) {
                if (b < 0 || step[static_cast<size_t>(b)] >= 0) return;
                step[static_cast<size_t>(b)] = step[static_cast<size_t>(a)] + 1;
                open.push_back(b);
            };
            for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) add(neighbour(a, k));
            for (uint32_t k = in_first_[static_cast<size_t>(a)]; k < in_first_[static_cast<size_t>(a) + 1]; ++k) add(static_cast<int>(in_[k]));
        }
        for (int a : open) step[static_cast<size_t>(a)] = -1;
        if (depth > deepest) deepest = depth, best = static_cast<int>(r);
    }
    return best;
}

int NavMesh::rescue_wait(int rescue) const {
    if (rescue < 0) return -1;
    float at[3];
    middle(rescue, at);
    int found = -1;
    search_around(rescue, at, 2000.f, true, [&](int a) {
        if (found < 0 && !(spawn_attr(a) & kNavRescueVehicle)) found = a;
        return found < 0;
    });
    return found;
}

float NavMesh::height(int i, float x, float y) const {
    const vnavfmt::VnavArea& a = view_.areas[i];
    const float u = a.x1 > a.x0 ? clampf((x - a.x0) / (a.x1 - a.x0), 0, 1) : 0;
    const float v = a.y1 > a.y0 ? clampf((y - a.y0) / (a.y1 - a.y0), 0, 1) : 0;
    const float north = a.z_nw + (a.z_ne - a.z_nw) * u, south = a.z_sw + (a.z_se - a.z_sw) * u;
    return north + (south - north) * v;
}

template <class F>
void NavMesh::around(const float p[3], float r, F&& f) const {
    const int x0 = static_cast<int>(floorf((p[0] - r - gx0_) / cell_)), x1 = static_cast<int>(floorf((p[0] + r - gx0_) / cell_));
    const int y0 = static_cast<int>(floorf((p[1] - r - gy0_) / cell_)), y1 = static_cast<int>(floorf((p[1] + r - gy0_) / cell_));
    for (int y = y0 < 0 ? 0 : y0; y <= y1 && y < gh_; ++y)
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < gw_; ++x) {
            const size_t c = static_cast<size_t>(y) * gw_ + x;
            for (uint32_t k = grid_start_[c]; k < grid_start_[c + 1]; ++k) f(static_cast<int>(grid_items_[k]));
        }
}

int NavMesh::find_area(const float p[3], float max_dist) const {
    if (!ok()) return -1;
    const int cx = static_cast<int>((p[0] - gx0_) / cell_), cy = static_cast<int>((p[1] - gy0_) / cell_);
    int best = -1;
    float best_dz = 1e30f;
    if (cx >= 0 && cy >= 0 && cx < gw_ && cy < gh_) {
        const size_t c = static_cast<size_t>(cy) * gw_ + cx;
        for (uint32_t k = grid_start_[c]; k < grid_start_[c + 1]; ++k) {
            const int i = static_cast<int>(grid_items_[k]);
            const vnavfmt::VnavArea& a = view_.areas[i];
            if (p[0] < a.x0 || p[0] > a.x1 || p[1] < a.y0 || p[1] > a.y1) continue;
            const float dz = p[2] - height(i, p[0], p[1]);
            if (dz < -32.f || dz > 64.f) continue;
            if (fabsf(dz) < best_dz) {
                best_dz = fabsf(dz);
                best = i;
            }
        }
    }
    if (best >= 0) return best;
    // Nearest area. v0.66.5 only those within reach are looked at, by the grid; of two as near the first one
    // counts, as it did when all of them were gone through.
    float best_d = max_dist;
    auto look = [&](int i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        const float qx = clampf(p[0], a.x0, a.x1), qy = clampf(p[1], a.y0, a.y1);
        const float dz = fabsf(p[2] - height(i, qx, qy));
        const float d = sqrtf((p[0] - qx) * (p[0] - qx) + (p[1] - qy) * (p[1] - qy)) + dz;
        if (d < best_d || (d == best_d && best >= 0 && i < best)) {
            best_d = d;
            best = i;
        }
    };
    if (max_dist <= 512.f) around(p, max_dist, look);
    else
        for (uint32_t i = 0; i < view_.area_count(); ++i) look(static_cast<int>(i));
    return best;
}

int NavMesh::nearest_area(const float p[3], float max_dist) const {
    if (!ok()) return -1;
    int best = -1, near = -1;
    float best_z = -1e30f, best_d = max_dist * max_dist;
    auto look = [&](int i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        const float dx = p[0] - clampf(p[0], a.x0, a.x1), dy = p[1] - clampf(p[1], a.y0, a.y1);
        const float d2 = dx * dx + dy * dy;
        if (d2 > best_d && d2 > 0) return;
        const float z = height(i, p[0], p[1]);
        if (d2 == 0 && p[2] >= z - 5.f && p[2] <= z + 120.f && (z > best_z || (z == best_z && i < best))) {
            best_z = z;
            best = i;
        }
        const float d = d2 + (p[2] - z) * (p[2] - z);
        if (d < best_d || (d == best_d && near >= 0 && i < near)) {
            best_d = d;
            near = i;
        }
    };
    // v0.66.5 by the grid: what lies under it, then what is close by; all of them only when nothing is.
    constexpr float kClose = 256.f;
    around(p, 1.f, look);
    if (best >= 0) return best;
    if (max_dist <= 0) return -1;
    around(p, max_dist < kClose ? max_dist : kClose, look);
    if (max_dist <= kClose || (near >= 0 && best_d <= kClose * kClose)) return near;
    for (uint32_t i = 0; i < view_.area_count(); ++i) look(static_cast<int>(i));
    return near;
}

bool NavMesh::portal(int ai, int bi, uint32_t dir, float p0[3], float p1[3]) const {
    const vnavfmt::VnavArea& a = view_.areas[ai];
    const vnavfmt::VnavArea& b = view_.areas[bi];
    float lo, hi, fixed;
    const bool along_x = dir == vnavfmt::NAV_NORTH || dir == vnavfmt::NAV_SOUTH;
    if (along_x) {
        lo = std::max(a.x0, b.x0);
        hi = std::min(a.x1, b.x1);
        fixed = dir == vnavfmt::NAV_NORTH ? a.y0 : a.y1;
    } else {
        lo = std::max(a.y0, b.y0);
        hi = std::min(a.y1, b.y1);
        fixed = dir == vnavfmt::NAV_WEST ? a.x0 : a.x1;
    }
    if (hi < lo) lo = hi = 0.5f * (lo + hi);  // corner contact: a point
    if (along_x) {
        p0[0] = lo, p0[1] = fixed;
        p1[0] = hi, p1[1] = fixed;
    } else {
        p0[0] = fixed, p0[1] = lo;
        p1[0] = fixed, p1[1] = hi;
    }
    p0[2] = height(bi, p0[0], p0[1]);
    p1[2] = height(bi, p1[0], p1[1]);
    return true;
}

int NavMesh::random_reachable(int from, float radius, uint32_t* rng, int team) const {
    if (!ok() || from < 0) return -1;
    int cur = from;
    float travelled = 0, c0[2], c1[2];
    for (int hop = 0; hop < 24 && travelled < radius; ++hop) {
        const vnavfmt::VnavArea& a = view_.areas[cur];
        if (a.conn_count == 0) break;
        const vnavfmt::VnavConnection& c = view_.connections[a.conn_first + xorshift(rng) % a.conn_count];
        if (blocked(static_cast<int>(c.area), team)) continue;
        float p0[3], p1[3];
        portal(cur, static_cast<int>(c.area), c.dir, p0, p1);
        center(a, c0);
        if (p0[2] - height(cur, p0[0], p0[1]) > 18.f) continue;  // not up steps
        center(view_.areas[c.area], c1);
        travelled += sqrtf((c1[0] - c0[0]) * (c1[0] - c0[0]) + (c1[1] - c0[1]) * (c1[1] - c0[1]));
        cur = static_cast<int>(c.area);
    }
    return cur;
}

bool NavMesh::edge(int a, uint32_t dir) const {
    const vnavfmt::VnavArea& r = view_.areas[a];
    for (uint32_t k = 0; k < r.conn_count; ++k) {
        const vnavfmt::VnavConnection& c = view_.connections[r.conn_first + k];
        if (c.dir != dir) continue;
        const vnavfmt::VnavArea& o = view_.areas[c.area];
        for (uint32_t j = 0; j < o.conn_count; ++j) {
            const vnavfmt::VnavConnection& back = view_.connections[o.conn_first + j];
            if (static_cast<int>(back.area) == a && back.dir == ((dir + 2) & 3)) return false;
        }
    }
    return true;
}

bool NavMesh::lane(int a) const {
    const vnavfmt::VnavArea& r = view_.areas[a];
    bool to[4] = {false, false, false, false};
    for (uint32_t k = 0; k < r.conn_count; ++k) {
        const uint32_t d = view_.connections[r.conn_first + k].dir;
        if (d < 4) to[d] = true;
    }
    using namespace vnavfmt;
    if (!to[NAV_NORTH] && !to[NAV_SOUTH]) return to[NAV_EAST] && to[NAV_WEST] && r.y1 - r.y0 < 52.5f;
    return to[NAV_NORTH] && to[NAV_SOUTH] && !to[NAV_EAST] && !to[NAV_WEST] && r.x1 - r.x0 < 52.5f;
}

// v0.67.0 May link `k` of area `from` be taken? (the marks and the step; `r.walk`: find_path's rule)
bool NavMesh::takes(const Reach& r, int from, uint32_t k) const {
    const uint32_t l = view_.areas[from].conn_first + k;
    const int to = static_cast<int>(view_.connections[l].area);
    if (blocked(to, r.team)) return false;
    if (r.walk) return !(up_at_[l] > r.can.up);
    if (mesh_[static_cast<size_t>(to)] & (r.can.shut | r.can.shut_walk)) return false;
    return !(up_[l] > r.can.up || -up_[l] > r.can.down);
}

// Tarjan's strongly connected components, without recursion.
void NavMesh::join(Reach* r) const {
    const int n = static_cast<int>(area_count());
    r->part.assign(static_cast<size_t>(n), -1);
    std::vector<uint32_t> out, first(static_cast<size_t>(n) + 1, 0);  // the links that can be taken
    out.reserve(view_.header->connections.count);
    for (int a = 0; a < n; ++a) {
        first[static_cast<size_t>(a)] = static_cast<uint32_t>(out.size());
        for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k)
            if (takes(*r, a, k)) out.push_back(view_.connections[view_.areas[a].conn_first + k].area);
        if (r->walk || joint_.empty() || !joint_[static_cast<size_t>(a)]) continue;
        for (const LadderLink& l : links_) {
            if (l.ladder < 0) continue;
            const int to = l.bottom == a ? l.top : l.top == a ? l.bottom : -1;
            if (to >= 0 && !blocked(to, r->team) && !(mesh_[static_cast<size_t>(to)] & r->can.shut)) out.push_back(static_cast<uint32_t>(to));
        }
    }
    first[static_cast<size_t>(n)] = static_cast<uint32_t>(out.size());
    std::vector<int32_t> num(static_cast<size_t>(n), 0), low(static_cast<size_t>(n), 0), stack, call;
    std::vector<uint32_t> at(static_cast<size_t>(n), 0);
    int count = 0, parts = 0;
    for (int root = 0; root < n; ++root) {
        if (num[static_cast<size_t>(root)]) continue;
        call.push_back(root);
        while (!call.empty()) {
            const size_t a = static_cast<size_t>(call.back());
            if (!num[a]) {
                num[a] = low[a] = ++count;
                at[a] = first[a];
                stack.push_back(static_cast<int32_t>(a));
            }
            bool deeper = false;
            while (at[a] < first[a + 1]) {
                const size_t b = out[at[a]];
                if (!num[b]) {
                    call.push_back(static_cast<int32_t>(b));
                    deeper = true;
                    break;
                }
                if (r->part[b] < 0) low[a] = std::min(low[a], low[b]);
                ++at[a];
            }
            if (deeper) continue;
            if (low[a] == num[a]) {
                int32_t b;
                do {
                    b = stack.back();
                    stack.pop_back();
                    r->part[static_cast<size_t>(b)] = parts;
                } while (static_cast<size_t>(b) != a);
                ++parts;
            }
            call.pop_back();
        }
    }
    // The parts' own links, each once.
    std::vector<std::pair<uint32_t, uint32_t>> on;
    for (int a = 0; a < n; ++a)
        for (uint32_t k = first[static_cast<size_t>(a)]; k < first[static_cast<size_t>(a) + 1]; ++k) {
            const int32_t p = r->part[static_cast<size_t>(a)], q = r->part[out[k]];
            if (p != q) on.push_back({static_cast<uint32_t>(p), static_cast<uint32_t>(q)});
        }
    std::sort(on.begin(), on.end());
    on.erase(std::unique(on.begin(), on.end()), on.end());
    r->first.assign(static_cast<size_t>(parts) + 1, 0);
    r->next.resize(on.size());
    for (size_t i = 0; i < on.size(); ++i) ++r->first[on[i].first + 1], r->next[i] = on[i].second;
    for (size_t p = 1; p < r->first.size(); ++p) r->first[p] += r->first[p - 1];
    for (Reach::From& f : r->from) f = Reach::From();
}

const NavMesh::Reach::From& NavMesh::reach(const Can& can, int team, bool walk, int start, const Reach** of) const {
    Reaches& R = *reaches_;
    Reach* r = nullptr;
    Reach* oldest = &R.r[0];
    for (Reach& k : R.r) {
        if (k.epoch == epoch_ && k.team == team && k.walk == walk && k.can == can) r = &k;
        if (k.epoch != epoch_) k.used = 0;
        if (k.used < oldest->used) oldest = &k;
    }
    if (!r) {
        r = oldest;
        r->can = can;
        r->team = team;
        r->walk = walk;
        r->epoch = epoch_;
        join(r);
        ++scratch_[par::slot()].work.joins;
    }
    r->used = ++R.used;
    *of = r;
    const int part = r->part[static_cast<size_t>(start)];
    Reach::From* f = &r->from[0];
    for (Reach::From& k : r->from) {
        if (k.part == part) {
            k.used = R.used;
            return k;
        }
        if (k.used < f->used) f = &k;
    }
    f->part = part;
    f->used = R.used;
    f->to.assign((r->first.size() + 30) / 32, 0u);
    std::vector<uint32_t> open(1, static_cast<uint32_t>(part));
    f->to[static_cast<uint32_t>(part) >> 5] |= 1u << (part & 31);
    while (!open.empty()) {
        const uint32_t p = open.back();
        open.pop_back();
        for (uint32_t k = r->first[p]; k < r->first[p + 1]; ++k) {
            const uint32_t q = r->next[k];
            if (f->to[q >> 5] >> (q & 31) & 1u) continue;
            f->to[q >> 5] |= 1u << (q & 31);
            open.push_back(q);
        }
    }
    return *f;
}

int NavMesh::nearest_reached(const Can& can, int team, int start, int goal, const float at[3]) const {
    if (blocked(start, team)) return start;  // (search goes nowhere from there)
    std::lock_guard<plat::Mutex> hold(reaches_->lock);
    const Reach* r = nullptr;
    const Reach::From& f = reach(can, team, false, start, &r);
    auto in = [&](size_t a) {
        const uint32_t p = static_cast<uint32_t>(r->part[a]);
        return (f.to[p >> 5] >> (p & 31) & 1u) != 0;
    };
    if (goal >= 0 && in(static_cast<size_t>(goal))) return goal;
    auto left = [&](int a) {
        float m[3];
        middle(a, m);
        return (m[0] - at[0]) * (m[0] - at[0]) + (m[1] - at[1]) * (m[1] - at[1]) + (m[2] - at[2]) * (m[2] - at[2]);
    };
    int best = start;
    float nearest = left(start);
    for (size_t a = 0; a < r->part.size(); ++a) {
        if (!in(a)) continue;
        const float d = left(static_cast<int>(a));
        if (d < nearest) nearest = d, best = static_cast<int>(a);
    }
    return best;
}

// The area that `search` would end in, -1: none.
static bool holds(const vnavfmt::VnavArea& a, const float p[3]) { return p[0] >= a.x0 && p[0] <= a.x1 && p[1] >= a.y0 && p[1] <= a.y1; }

bool NavMesh::reachable(int start, int goal, const float goal_at[3], const Toll& toll, int team) const {
    if (!ok() || start < 0) return false;
    if (goal >= 0 && blocked(goal, team)) goal = -1;
    if (goal < 0) {
        goal = find_area(goal_at);
        if (goal < 0 || !holds(view_.areas[goal], goal_at) || blocked(goal, team)) return false;
    }
    if (blocked(start, team)) return false;
    Can can;
    if (!toll.can(&can)) {
        std::vector<Step> way;
        return search(start, goal, goal_at, toll, team, &way);
    }
    std::lock_guard<plat::Mutex> hold(reaches_->lock);
    const Reach* r = nullptr;
    const Reach::From& f = reach(can, team, false, start, &r);
    const uint32_t p = static_cast<uint32_t>(r->part[static_cast<size_t>(goal)]);
    return f.to[p >> 5] >> (p & 31) & 1u;
}

bool NavMesh::search(int start, int goal, const float goal_at[3], const Toll& toll, int team, std::vector<Step>* out) const {
    out->clear();
    if (!ok() || start < 0) return false;
    Scratch& S = scratch_[par::slot()];
    S.last_expanded = 0;
    if (goal >= 0 && blocked(goal, team)) goal = -1;
    // v0.67.0 where there is no way, straight to the area it would have ended in.
    bool there = true;
    Can can;
    if (toll.can(&can)) {
        if (goal < 0) {
            goal = find_area(goal_at);
            if (goal >= 0 && (!holds(view_.areas[goal], goal_at) || blocked(goal, team))) goal = -1;
        }
        const int to = nearest_reached(can, team, start, goal, goal_at);
        there = to == goal;
        goal = to;
    }
    if (++S.search == 0) {
        std::fill(S.stamp.begin(), S.stamp.end(), 0u);
        S.search = 1;
    }
    S.how.resize(view_.area_count());
    S.via.resize(view_.area_count());
    auto left = [&](int a) {
        float m[3];
        middle(a, m);
        return sqrtf((m[0] - goal_at[0]) * (m[0] - goal_at[0]) + (m[1] - goal_at[1]) * (m[1] - goal_at[1]) + (m[2] - goal_at[2]) * (m[2] - goal_at[2]));
    };
    auto worse = [](const std::pair<float, int32_t>& a, const std::pair<float, int32_t>& b) { return a.first > b.first; };
    auto& open = S.open;
    open.clear();
    auto reach = [&](int a, float g, int from, uint8_t how, int via, float h) {
        S.stamp[static_cast<size_t>(a)] = S.search;
        S.g[static_cast<size_t>(a)] = g;
        S.f[static_cast<size_t>(a)] = g + h;
        S.parent[static_cast<size_t>(a)] = from;
        S.how[static_cast<size_t>(a)] = how;
        S.via[static_cast<size_t>(a)] = static_cast<int16_t>(via);
        open.emplace_back(g + h, a);
        std::push_heap(open.begin(), open.end(), worse);
    };
    float nearest = left(start);
    int end = start;
    reach(start, 0.f, -1, kNoWay, -1, nearest);
    bool found = false;
    while (!open.empty()) {
        std::pop_heap(open.begin(), open.end(), worse);
        const std::pair<float, int32_t> top = open.back();
        open.pop_back();
        const int cur = top.second;
        if (top.first > S.f[static_cast<size_t>(cur)]) continue;  // a cheaper way there was found since
        if (blocked(cur, team)) continue;
        ++S.last_expanded;
        const vnavfmt::VnavArea& a = view_.areas[cur];
        if (goal >= 0 ? cur == goal : goal_at[0] >= a.x0 && goal_at[0] <= a.x1 && goal_at[1] >= a.y0 && goal_at[1] <= a.y1 && find_area(goal_at) == cur) {
            end = cur;
            found = true;
            break;
        }
        const float so_far = S.g[static_cast<size_t>(cur)];
        auto go = [&](int nb, uint8_t how, int via, float up) {
            if (nb == S.parent[static_cast<size_t>(cur)] || nb == cur || blocked(nb, team)) return;
            const float c = toll.cost(cur, nb, via >= 0 ? &links_[static_cast<size_t>(via)] : nullptr, up);
            if (c < 0) return;
            const float g = std::max(so_far + c, so_far * 1.00001f + 0.00001f);  // [SDK] every step costs something
            if (S.stamp[static_cast<size_t>(nb)] == S.search && S.g[static_cast<size_t>(nb)] <= g) return;
            const float h = left(nb);
            if (h < nearest) {
                nearest = h;
                end = nb;
            }
            reach(nb, g, cur, how, via, h);
        };
        for (uint32_t k = 0; k < a.conn_count; ++k) {
            const vnavfmt::VnavConnection& c = view_.connections[a.conn_first + k];
            go(static_cast<int>(c.area), static_cast<uint8_t>(c.dir), -1, up_[a.conn_first + k]);
        }
        if (!joint_.empty() && joint_[static_cast<size_t>(cur)])
            for (size_t l = 0; l < links_.size(); ++l) {
                if (links_[l].ladder < 0) continue;
                if (links_[l].bottom == cur) go(links_[l].top, kLadderUp, static_cast<int>(l), 0.f);
                if (links_[l].top == cur) go(links_[l].bottom, kLadderDown, static_cast<int>(l), 0.f);
            }
    }
    for (int a = end; a >= 0; a = S.parent[static_cast<size_t>(a)]) {
        Step st;
        st.area = a;
        st.how = S.how[static_cast<size_t>(a)];
        st.link = S.via[static_cast<size_t>(a)];
        out->push_back(st);
        if (a == start) break;
    }
    std::reverse(out->begin(), out->end());
    S.done(found && there);
    return found && there;
}

void NavMesh::ways_from(int start, const Toll& toll, int team, float limit, const std::vector<int>& goals, std::vector<Way>* out) const {
    out->assign(goals.size(), Way());
    if (!ok() || start < 0) return;
    Scratch& S = scratch_[par::slot()];
    if (++S.search == 0) {
        std::fill(S.stamp.begin(), S.stamp.end(), 0u);
        S.search = 1;
    }
    S.last_expanded = 0;
    auto worse = [](const std::pair<float, int32_t>& a, const std::pair<float, int32_t>& b) { return a.first > b.first; };
    auto& open = S.open;
    open.clear();
    // (S.f holds the way's length here.)
    auto reach = [&](int a, float g, float length, int from) {
        S.stamp[static_cast<size_t>(a)] = S.search;
        S.g[static_cast<size_t>(a)] = g;
        S.f[static_cast<size_t>(a)] = length;
        S.parent[static_cast<size_t>(a)] = from;
        open.emplace_back(g, a);
        std::push_heap(open.begin(), open.end(), worse);
    };
    size_t left = 0;
    for (int g : goals) left += g >= 0;
    reach(start, 0.f, 0.f, -1);
    while (!open.empty() && left) {
        std::pop_heap(open.begin(), open.end(), worse);
        const std::pair<float, int32_t> top = open.back();
        open.pop_back();
        const int cur = top.second;
        const float so_far = S.g[static_cast<size_t>(cur)], length = S.f[static_cast<size_t>(cur)];
        if (top.first > so_far || blocked(cur, team)) continue;
        ++S.last_expanded;
        const int from = S.parent[static_cast<size_t>(cur)];
        for (size_t k = 0; k < goals.size(); ++k) {
            Way& w = (*out)[k];
            if (goals[k] != cur || w.length >= 0) continue;
            w.length = length;
            w.before = from;
            w.so_far = from >= 0 ? S.f[static_cast<size_t>(from)] : 0.f;
            --left;
        }
        float at[3];
        middle(cur, at);
        auto go = [&](int nb, const LadderLink* ladder, float up) {
            if (nb == from || nb == cur || blocked(nb, team)) return;
            const float c = toll.cost(cur, nb, ladder, up);
            if (c < 0) return;
            const float g = std::max(so_far + c, so_far * 1.00001f + 0.00001f);  // [SDK] every step costs something
            if (S.stamp[static_cast<size_t>(nb)] == S.search && S.g[static_cast<size_t>(nb)] <= g) return;
            float m[3];
            middle(nb, m);
            const float l = length + sqrtf((m[0] - at[0]) * (m[0] - at[0]) + (m[1] - at[1]) * (m[1] - at[1]) + (m[2] - at[2]) * (m[2] - at[2]));
            if (l <= limit) reach(nb, g, l, cur);
        };
        const vnavfmt::VnavArea& a = view_.areas[cur];
        for (uint32_t k = 0; k < a.conn_count; ++k) go(static_cast<int>(view_.connections[a.conn_first + k].area), nullptr, up_[a.conn_first + k]);
        beyond(cur, [&](int nb, const LadderLink* ladder) { go(nb, ladder, 0.f); });
    }
    S.done(left == 0);
}

NavMesh::Work NavMesh::take_work() const {
    Work w;
    for (Scratch& s : scratch_) {
        w.searches += s.work.searches, w.vain += s.work.vain, w.areas += s.work.areas, w.joins += s.work.joins;
        w.most = std::max(w.most, s.work.most);
        s.work = Work();
    }
    return w;
}

bool NavMesh::find_path(const float from[3], const float to[3], float max_step, float hull_radius, Path* out,
                        float max_climb, bool ladders, int team) const {
    out->count = 0;
    memset(out->climb, 0, sizeof out->climb);
    memset(out->ladder, 0, sizeof out->ladder);
    out->goal_area = -1;
    Scratch& S = scratch_[par::slot()];
    S.last_expanded = 0;
    const int start = find_area(from), goal = find_area(to);
    if (start < 0 || goal < 0) return false;
    out->goal_area = goal;
    if (start == goal) {
        memcpy(out->pts[0], to, 12);
        out->count = 1;
        return true;
    }
    if (!ladders && !blocked(goal, team)) {  // v0.67.0 no way: known at once
        Can can;
        can.up = std::max(max_step, max_climb);
        std::lock_guard<plat::Mutex> hold(reaches_->lock);
        const Reach* r = nullptr;
        const Reach::From& f = reach(can, team, true, start, &r);
        const uint32_t p = static_cast<uint32_t>(r->part[static_cast<size_t>(goal)]);
        if (!(f.to[p >> 5] >> (p & 31) & 1u)) return false;
    }
    ++S.search;
    if (S.search == 0) {  // wrapped: reset stamps
        std::fill(S.stamp.begin(), S.stamp.end(), 0u);
        S.search = 1;
    }
    float gc[2];
    center(view_.areas[goal], gc);
    auto h = [&](int i) {
        float c[2];
        center(view_.areas[i], c);
        return sqrtf((c[0] - gc[0]) * (c[0] - gc[0]) + (c[1] - gc[1]) * (c[1] - gc[1]));
    };
    // Open list: binary heap of (f, area) packed as indices with f in a side table.
    std::vector<float>& f = S.f;
    auto cmp = [&](int32_t a, int32_t b) { return f[a] > f[b]; };
    S.heap.clear();
    S.stamp[start] = S.search;
    S.g[start] = 0;
    S.parent[start] = -1;
    const bool use_links = ladders && !links_.empty();
    if (use_links) {
        S.via.resize(view_.area_count());
        S.via[start] = 0;
    }
    f[start] = h(start);
    S.heap.push_back(start);
    bool found = false;
    while (!S.heap.empty()) {
        std::pop_heap(S.heap.begin(), S.heap.end(), cmp);
        const int cur = S.heap.back();
        S.heap.pop_back();
        ++S.last_expanded;
        if (cur == goal) {
            found = true;
            break;
        }
        const vnavfmt::VnavArea& a = view_.areas[cur];
        float ca[2];
        center(a, ca);
        for (uint32_t k = 0; k < a.conn_count; ++k) {
            const vnavfmt::VnavConnection& c = view_.connections[a.conn_first + k];
            const int nb = static_cast<int>(c.area);
            if (blocked(nb, team) && nb != goal) continue;  // v0.62.8
            const float up = up_at_[a.conn_first + k];
            if (up > max_step && up > max_climb) continue;  // too high to climb
            float p0[3], p1[3];
            portal(cur, nb, c.dir, p0, p1);
            const float mx = 0.5f * (p0[0] + p1[0]), my = 0.5f * (p0[1] + p1[1]);
            float cb[2];
            center(view_.areas[nb], cb);
            const float step = sqrtf((ca[0] - mx) * (ca[0] - mx) + (ca[1] - my) * (ca[1] - my)) +
                               sqrtf((cb[0] - mx) * (cb[0] - mx) + (cb[1] - my) * (cb[1] - my)) +
                               (up > max_step ? 2.f * up : 0.f);  // [Ours] a climb costs its height twice
            const float ng = S.g[cur] + step;
            if (S.stamp[nb] == S.search && ng >= S.g[nb]) continue;
            S.stamp[nb] = S.search;
            S.g[nb] = ng;
            S.parent[nb] = cur;
            if (use_links) S.via[nb] = 0;
            f[nb] = ng + h(nb);
            S.heap.push_back(nb);
            std::push_heap(S.heap.begin(), S.heap.end(), cmp);
        }
        if (use_links)
            for (size_t l = 0; l < links_.size(); ++l) {  // a few per map
                const LadderLink& L = links_[l];
                if (L.ladder < 0 || (L.bottom != cur && L.top != cur)) continue;
                const bool up = L.bottom == cur;
                const int nb = up ? L.top : L.bottom;
                if (blocked(nb, team) && nb != goal) continue;
                const float* on = up ? L.foot : L.head;
                const float* off = up ? L.head : L.foot;
                float cb[2];
                center(view_.areas[nb], cb);
                // [Ours] a ladder costs its height twice, like a climb.
                const float ng = S.g[cur] + sqrtf((ca[0] - on[0]) * (ca[0] - on[0]) + (ca[1] - on[1]) * (ca[1] - on[1])) +
                                 2.f * fabsf(off[2] - on[2]) +
                                 sqrtf((cb[0] - off[0]) * (cb[0] - off[0]) + (cb[1] - off[1]) * (cb[1] - off[1]));
                if (S.stamp[nb] == S.search && ng >= S.g[nb]) continue;
                S.stamp[nb] = S.search;
                S.g[nb] = ng;
                S.parent[nb] = cur;
                S.via[nb] = static_cast<int16_t>(l + 1);
                f[nb] = ng + h(nb);
                S.heap.push_back(nb);
                std::push_heap(S.heap.begin(), S.heap.end(), cmp);
            }
    }
    S.done(found);
    if (!found) return false;
    // Area chain, start .. goal. v0.47: the whole chain (it was cut at 256 areas from the goal
    // end, so a long path began part way along).
    std::vector<int>& chain_v = S.chain;
    chain_v.clear();
    for (int i = goal; i >= 0; i = S.parent[i]) chain_v.push_back(i);
    std::reverse(chain_v.begin(), chain_v.end());
    const int* chain = chain_v.data();
    const int n = static_cast<int>(chain_v.size());
    // Waypoints: on each portal, the point nearest the line from the previous waypoint to the
    // next area's centre, kept a hull radius inside the edge when it is wide enough.
    float prev[3] = {from[0], from[1], from[2]};
    for (int k = 0; k + 1 < n && out->count < kMaxPathPoints - 1; ++k) {
        const vnavfmt::VnavArea& a = view_.areas[chain[k]];
        if (use_links && S.via[chain[k + 1]]) {  // v0.62.8 to the ladder, then along it
            const LadderLink& L = links_[static_cast<size_t>(S.via[chain[k + 1]] - 1)];
            const bool up = L.bottom == chain[k];
            if (out->count + 2 >= kMaxPathPoints) break;
            memcpy(out->pts[out->count++], up ? L.foot : L.head, 12);
            out->ladder[out->count] = static_cast<int16_t>(L.ladder + 1);
            memcpy(out->pts[out->count++], up ? L.head : L.foot, 12);
            memcpy(prev, out->pts[out->count - 1], 12);
            continue;
        }
        uint32_t dir = 0;
        for (uint32_t j = 0; j < a.conn_count; ++j)
            if (static_cast<int>(view_.connections[a.conn_first + j].area) == chain[k + 1]) dir = view_.connections[a.conn_first + j].dir;
        float p0[3], p1[3];
        portal(chain[k], chain[k + 1], dir, p0, p1);
        const int ax = (dir == vnavfmt::NAV_NORTH || dir == vnavfmt::NAV_SOUTH) ? 0 : 1;
        float lo = p0[ax], hi = p1[ax];
        const float margin = 1.5f * hull_radius;  // clear of the edge's corners with some room
        if (hi - lo > 2.f * margin) {
            lo += margin;
            hi -= margin;
        } else {
            lo = hi = 0.5f * (lo + hi);
        }
        float target[2];
        if (k + 2 < n) center(view_.areas[chain[k + 2]], target);
        else target[0] = to[0], target[1] = to[1];
        // Where the segment prev -> target crosses the portal line, clamped to [lo, hi].
        const int fx = 1 - ax;  // the portal's fixed coordinate
        const float fixed = p0[fx];
        const float d = target[fx] - prev[fx];
        float t = fabsf(d) > 1e-3f ? (fixed - prev[fx]) / d : 0.5f;
        t = clampf(t, 0, 1);
        float along = clampf(prev[ax] + (target[ax] - prev[ax]) * t, lo, hi);
        const int wi = out->count++;
        float* w = out->pts[wi];
        w[ax] = along;
        w[fx] = fixed;
        w[2] = height(chain[k + 1], w[0], w[1]);
        out->climb[wi] = w[2] - height(chain[k], w[0], w[1]) > max_step ? 1 : 0;
        memcpy(prev, w, 12);
    }
    // v0.47: a path longer than kMaxPathPoints stops at its last portal (the walker asks again
    // on the way); before, the goal itself followed, a straight line through the walls between.
    if (out->count < kMaxPathPoints - 1 || n <= kMaxPathPoints) memcpy(out->pts[out->count++], to, 12);
    return true;
}

bool NavMesh::set_blockers(const std::vector<float>& boxes) {
    blocked_.clear();
    std::vector<uint8_t> was;
    was.swap(flow_shut_);
    ++epoch_;
    if (boxes.empty() || !ok()) return !was.empty();
    blocked_.assign(area_count(), 0);
    std::vector<uint8_t> flow;  // areas with a shut one that "affectsFlow" in them, whoever it is for
    for (uint32_t i = 0; i < area_count(); ++i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        for (size_t b = 0; b + 8 <= boxes.size(); b += 8) {
            const float* m = &boxes[b];
            const uint8_t bits = team_bits(static_cast<int>(m[6]));
            if ((blocked_[i] & bits) == bits && (m[7] == 0 || (!flow.empty() && flow[i]))) continue;
            if (a.x1 < m[0] || a.x0 > m[3] || a.y1 < m[1] || a.y0 > m[4]) continue;
            float lo = 1e30f, hi = -1e30f;
            for (int k = 0; k < 4; ++k) {
                const float z = height(static_cast<int>(i), k & 1 ? a.x1 : a.x0, k & 2 ? a.y1 : a.y0);
                lo = std::min(lo, z);
                hi = std::max(hi, z);
            }
            if (hi < m[2] || lo > m[5]) continue;
            blocked_[i] |= bits;
            if (m[7] == 0) continue;
            if (flow.empty()) flow.assign(area_count(), 0);
            flow[i] = 1;
        }
    }
    for (size_t i = 0; i < flow.size(); ++i) flow[i] = flow[i] && (blocked_[i] & team_bits(kSurvivors));
    if (std::find(flow.begin(), flow.end(), uint8_t{1}) != flow.end()) flow_shut_.swap(flow);
    return was != flow_shut_;
}

void NavMesh::remeasure(const uint8_t* light) {
    if (start_ < 0) return;
    compute_flow(start_, asked_);
    compute_route(light);
}

std::vector<NavMesh::Saferoom> NavMesh::saferooms(const GoalHints* h) const {
    std::vector<Saferoom> out;
    if (!ok()) return out;
    std::vector<uint8_t> in(area_count(), 0);
    for (uint32_t i = 0; i < area_count(); ++i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        in[i] = (spawn_[i] & kNavCheckpoint) && a.x1 > a.x0 && a.y1 > a.y0 && !(h && h->c4m4 && a.nav_id == 0x8140eu);
    }
    for (uint32_t i = 0; i < area_count(); ++i) {
        if (!in[i]) continue;
        Saferoom r;
        for (int k = 0; k < 3; ++k) r.mn[k] = 1e9f, r.mx[k] = -1e9f;
        r.areas.assign(1, static_cast<int>(i));
        in[i] = 0;
        for (size_t q = 0; q < r.areas.size(); ++q) {
            const int a = r.areas[q];
            const vnavfmt::VnavArea& ar = view_.areas[a];
            for (int c = 0; c < 4; ++c) {
                const float x = c & 1 ? ar.x1 : ar.x0, y = c & 2 ? ar.y1 : ar.y0;
                const float p[3] = {x, y, height(a, x, y)};
                for (int k = 0; k < 3; ++k) {
                    r.mn[k] = std::min(r.mn[k], p[k]);
                    r.mx[k] = std::max(r.mx[k], p[k]);
                }
            }
            auto add = [&](int b) {
                if (!in[static_cast<size_t>(b)]) return;
                in[static_cast<size_t>(b)] = 0;
                r.areas.push_back(b);
            };
            for (uint32_t k = 0; k < ar.conn_count; ++k) add(neighbour(a, k));
            for (uint32_t k = in_first_[static_cast<size_t>(a)]; k < in_first_[static_cast<size_t>(a) + 1]; ++k) add(static_cast<int>(in_[k]));
        }
        if (h) {
            float size2 = 0;
            for (int k = 0; k < 3; ++k) size2 += (r.mx[k] - r.mn[k]) * (r.mx[k] - r.mn[k]);
            for (size_t e = 0; e + 3 <= h->exits.size() && !r.exit; e += 3) {
                float d2 = 0;
                for (int k = 0; k < 3; ++k) {
                    const float d = h->exits[e + static_cast<size_t>(k)] - 0.5f * (r.mn[k] + r.mx[k]);
                    d2 += d * d;
                }
                r.exit = d2 <= size2;
            }
        }
        out.push_back(r);
    }
    return out;
}

int NavMesh::exit_area(const GoalHints& h) const {
    for (const Saferoom& r : saferooms(&h)) {
        if (!r.exit) continue;
        int best = -1;
        float size = 0;
        for (int a : r.areas)
            if (floor_area(a) > size) size = floor_area(a), best = a;
        if (best >= 0) return best;
    }
    return -1;
}

void NavMesh::find_exit(const GoalHints& h) {
    exit_ = exit_area(h);
    if (exit_ >= 0 && (spawn_attr(exit_) & kNavPlayerStart)) exit_ = -1;
}

int NavMesh::goal_area(const GoalHints& h) const {
    if (!ok()) return -1;
    constexpr float kNear = 200.f;
    if (h.target) {
        const int a = nearest_area(h.target, kNear);
        if (a >= 0) return a;
    }
    const int out = exit_area(h);
    if (out >= 0) return out;
    auto arena = [&](const std::vector<float>& at, bool every) {
        for (size_t k = 0; k + 3 <= at.size(); k += 3) {
            const int a = nearest_area(&at[k], kNear);
            if (a >= 0 && (spawn_[static_cast<size_t>(a)] & kNavFinale)) return a;
            if (!every) break;
        }
        return -1;
    };
    int a = arena(h.finales, false);  // [Bin] the first one alone
    if (a < 0) a = arena(h.cabinets, true);
    if (a >= 0) return a;
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    bool any = false;
    for (uint32_t i = 0; i < area_count(); ++i) {
        if (!(spawn_[i] & kNavFinale)) continue;
        if (spawn_[i] & kNavRescueCloset) return static_cast<int>(i);
        const vnavfmt::VnavArea& r = view_.areas[i];
        any = true;
        mn[0] = std::min(mn[0], r.x0), mx[0] = std::max(mx[0], r.x1);
        mn[1] = std::min(mn[1], r.y0), mx[1] = std::max(mx[1], r.y1);
        mn[2] = std::min(mn[2], std::min(std::min(r.z_nw, r.z_ne), std::min(r.z_se, r.z_sw)));
        mx[2] = std::max(mx[2], std::max(std::max(r.z_nw, r.z_ne), std::max(r.z_se, r.z_sw)));
    }
    if (any) {
        float best = 1e30f;
        for (uint32_t i = 0; i < area_count(); ++i) {
            if (!(spawn_[i] & kNavFinale)) continue;
            float c[3], d2 = 0;
            middle(static_cast<int>(i), c);
            for (int k = 0; k < 3; ++k) d2 += (c[k] - 0.5f * (mn[k] + mx[k])) * (c[k] - 0.5f * (mn[k] + mx[k]));
            if (d2 < best) best = d2, a = static_cast<int>(i);
        }
        return a;
    }
    return h.cordon ? nearest_area(h.cordon, kNear) : -1;
}

bool NavMesh::near_saferoom(const float mins[3], const float maxs[3], float margin) const {
    for (const Saferoom& r : saferooms()) {
        bool in = true;
        for (int k = 0; k < 3; ++k) in = in && mins[k] - margin <= r.mx[k] && maxs[k] + margin >= r.mn[k];
        if (in) return true;
    }
    return false;
}

void NavMesh::mark_start_room(int start) {
    start_room_.assign(area_count(), 0);
    if (!ok() || start < 0 || static_cast<uint32_t>(start) >= area_count()) return;
    if (!(spawn_[static_cast<size_t>(start)] & kNavCheckpoint)) return;
    std::vector<int> open(1, start);
    start_room_[static_cast<size_t>(start)] = 1;
    while (!open.empty()) {
        const int a = open.back();
        open.pop_back();
        for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) {
            const int b = neighbour(a, k);
            if (start_room_[static_cast<size_t>(b)] || !(spawn_[static_cast<size_t>(b)] & kNavCheckpoint)) continue;
            start_room_[static_cast<size_t>(b)] = 1;
            open.push_back(b);
        }
        auto add = [&](int b) {
            if (start_room_[static_cast<size_t>(b)] || !(spawn_[static_cast<size_t>(b)] & kNavCheckpoint)) return;
            start_room_[static_cast<size_t>(b)] = 1;
            open.push_back(b);
        };
        for (const auto& l : lift_links_)
            if (l.first == a) add(l.second);
        for (const LadderLink& L : links_)
            if (L.bottom == a || L.top == a) add(L.bottom == a ? L.top : L.bottom);
        // [Ours] some rooms are in pieces with no link between them (c5m5, c10m4): areas side by
        // side (within 50 units, at most a doorway's wall) are the same room, and so is the
        // floor above or below reached by its lift or ladder.
        const vnavfmt::VnavArea& ra = view_.areas[a];
        for (uint32_t b = 0; b < area_count(); ++b) {
            if (start_room_[b] || !(spawn_[static_cast<size_t>(b)] & kNavCheckpoint)) continue;
            const vnavfmt::VnavArea& rb = view_.areas[b];
            const float gx = fmaxf(rb.x0 - ra.x1, ra.x0 - rb.x1), gy = fmaxf(rb.y0 - ra.y1, ra.y0 - rb.y1);
            if (gx > 50.f || gy > 50.f) continue;
            start_room_[b] = 1;
            open.push_back(static_cast<int>(b));
        }
    }
}

void NavMesh::spread(int from, Spread how, std::vector<float>* dist) const {
    std::vector<float>& d = *dist;
    d.assign(area_count(), -1.f);
    std::vector<std::pair<float, int>> heap;
    auto cmp = [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first > b.first; };
    d[static_cast<size_t>(from)] = 0;
    heap.push_back({0.f, from});
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end(), cmp);
        const float so_far = heap.back().first;
        const int a = heap.back().second;
        heap.pop_back();
        if (so_far > d[static_cast<size_t>(a)]) continue;
        const bool game = how != Spread::Onward;
        // [Bin] areas for Tanks or mobs alone, and those survivors are kept out of, are not passed.
        if (game && (mesh_[static_cast<size_t>(a)] & (kMeshTankOnly | kMeshMobOnly | kMeshPlayerClip))) continue;
        if (game && !flow_shut_.empty() && flow_shut_[static_cast<size_t>(a)]) continue;  // v0.67.0 [Bin] 0x102ee1f6
        float ca[3];
        middle(a, ca);
        auto reach = [&](int b) {
            if (game && (mesh_[static_cast<size_t>(b)] & kMeshPlayerClip)) return;
            float cb[3];
            middle(b, cb);
            const float to = so_far + sqrtf((cb[0] - ca[0]) * (cb[0] - ca[0]) + (cb[1] - ca[1]) * (cb[1] - ca[1]) + (cb[2] - ca[2]) * (cb[2] - ca[2]));
            float& f = d[static_cast<size_t>(b)];
            if (f >= 0 && f <= to) return;
            f = to;
            heap.push_back({to, b});
            std::push_heap(heap.begin(), heap.end(), cmp);
        };
        for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) {
            const int b = neighbour(a, k);
            if (how == Spread::ToGoal && !(linked(b, a) && walkable(b, a))) continue;
            reach(b);
        }
        if (game)
            for (uint32_t k = in_first_[static_cast<size_t>(a)]; k < in_first_[static_cast<size_t>(a) + 1]; ++k) {
                const int b = static_cast<int>(in_[k]);
                if (how == Spread::ToGoal && !walkable(b, a)) continue;
                reach(b);
            }
        beyond(a, [&](int b, const LadderLink*) { reach(b); });
    }
}

void NavMesh::compute_flow(int start, int goal) {
    flow_.assign(area_count(), kNoFlow);
    from_start_.assign(area_count(), -1.f);
    route_.clear();
    route_length_ = max_flow_ = max_flow_outside_ = 0;
    start_ = goal_ = -1;
    mark_start_room(start);
    if (!ok() || start < 0 || static_cast<uint32_t>(start) >= area_count()) return;
    start_ = start;
    asked_ = goal;
    spread(start, Spread::EitherWay, &from_start_);
    std::vector<float> d;
    if (goal >= 0 && static_cast<uint32_t>(goal) < area_count()) {
        spread(goal, Spread::ToGoal, &d);
        if (d[static_cast<size_t>(start)] >= 0) goal_ = goal;
    }
    if (goal_ < 0) spread(start, Spread::Onward, &d);
    for (uint32_t i = 0; i < area_count(); ++i) {
        if (d[i] < 0) continue;
        flow_[i] = goal_ >= 0 ? d[static_cast<size_t>(start)] - d[i] : d[i];
        max_flow_ = std::max(max_flow_, flow_[i]);
        if (!(spawn_[i] & kNavCheckpoint)) max_flow_outside_ = std::max(max_flow_outside_, flow_[i]);
    }
}

void NavMesh::compute_route(const uint8_t* light) {
    route_.clear();
    route_length_ = 0;
    if (!ok() || start_ < 0 || goal_ < 0) return;
    std::vector<float> cost(area_count(), -1.f);
    std::vector<int> parent(area_count(), -1);
    std::vector<std::pair<float, int>> heap;
    auto cmp = [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first > b.first; };
    cost[static_cast<size_t>(start_)] = 0;
    heap.push_back({0.f, start_});
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end(), cmp);
        const float so_far = heap.back().first;
        const int a = heap.back().second;
        heap.pop_back();
        if (so_far > cost[static_cast<size_t>(a)]) continue;
        if (a == goal_) break;
        float ca[3];
        middle(a, ca);
        // [Bin] 0x103592e0. `ladder` > 0: over a ladder that long; `level`: a lift.
        auto go = [&](int b, float ladder, bool level) {
            if (mesh_[static_cast<size_t>(b)] & (kMeshTankOnly | kMeshMobOnly)) return;
            float cb[3];
            middle(b, cb);
            float way = sqrtf((cb[0] - ca[0]) * (cb[0] - ca[0]) + (cb[1] - ca[1]) * (cb[1] - ca[1]) + (cb[2] - ca[2]) * (cb[2] - ca[2]));
            if (ladder > 0) {
                way = 100.f * ladder;
            } else {
                if (!level) {
                    const float up = step_up(a, b);
                    if (up > kFlowClimb || -up > kFlowDrop) return;
                    if (up > 18.f) way *= 2.f;
                    else if (up < -18.f) way *= 1.f + (-up - 18.f) / 82.f;
                }
                const float bright = light ? light[b] / 255.f : 1.f;
                if (bright < 0.4f) way *= 1.f + (0.4f - bright) * 2.f * 2.5f;
            }
            float& c = cost[static_cast<size_t>(b)];
            if (c >= 0 && c <= so_far + way) return;
            c = so_far + way;
            parent[static_cast<size_t>(b)] = a;
            heap.push_back({c, b});
            std::push_heap(heap.begin(), heap.end(), cmp);
        };
        for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) go(neighbour(a, k), 0.f, false);
        beyond(a, [&](int b, const LadderLink* L) { go(b, L ? std::max(L->length, 1.f) : 0.f, !L); });
    }
    if (cost[static_cast<size_t>(goal_)] < 0) return;
    for (int a = goal_; a >= 0; a = parent[static_cast<size_t>(a)]) route_.push_back(a);
    std::reverse(route_.begin(), route_.end());
    for (size_t k = 1; k < route_.size(); ++k) {
        float p[3], q[3];
        middle(route_[k - 1], p);
        middle(route_[k], q);
        route_length_ += sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[1] - p[1]) * (q[1] - p[1]) + (q[2] - p[2]) * (q[2] - p[2]));
    }
}

int NavMesh::onward(int a) const {
    int best = -1;
    float best_f = -1e7f;
    auto look = [&](int b) {
        if ((mesh_[static_cast<size_t>(b)] & (kMeshTankOnly | kMeshMobOnly | kMeshPlayerClip)) || flow(b) <= best_f) return;
        best_f = flow(b);
        best = b;
    };
    for (uint32_t k = 0; k < view_.areas[a].conn_count; ++k) {
        const int b = neighbour(a, k);
        const float up = step_up(a, b);
        if (up <= kFlowClimb && -up <= kFlowDrop) look(b);
    }
    beyond(a, [&](int b, const LadderLink*) { look(b); });
    return best;
}

void NavMesh::mark_joints() {
    ++epoch_;  // v0.67.0 the ladders have changed
    joint_.assign(area_count(), 0);
    for (const LadderLink& L : links_) joint_[static_cast<size_t>(L.bottom)] = joint_[static_cast<size_t>(L.top)] = 1;
    for (const auto& l : lift_links_) joint_[static_cast<size_t>(l.first)] = 1;
}

void NavMesh::set_lifts(const std::vector<Lift>& lifts) {
    lift_links_.clear();
    if (!ok()) return;
    for (const Lift& l : lifts) {
        if (l.floors.size() < 2) continue;
        auto floor_of = [&](uint32_t i) {
            const vnavfmt::VnavArea& a = view_.areas[i];
            if (a.x0 > l.mx[0] || a.x1 < l.mn[0] || a.y0 > l.mx[1] || a.y1 < l.mn[1]) return -1;
            float c[2];
            center(a, c);
            const float z = height(static_cast<int>(i), c[0], c[1]);
            for (size_t f = 0; f < l.floors.size(); ++f)
                if (fabsf(z - l.floors[f]) <= 30.f) return static_cast<int>(f);
            return -1;
        };
        std::vector<int> largest(l.floors.size(), -1);
        std::vector<float> size(l.floors.size(), 0.f);
        std::vector<std::pair<int, int>> in;  // area, floor
        for (uint32_t i = 0; i < area_count(); ++i) {
            const int f = floor_of(i);
            if (f < 0) continue;
            in.push_back({static_cast<int>(i), f});
            const vnavfmt::VnavArea& a = view_.areas[i];
            const float s = (a.x1 - a.x0) * (a.y1 - a.y0);
            if (s > size[static_cast<size_t>(f)]) size[static_cast<size_t>(f)] = s, largest[static_cast<size_t>(f)] = static_cast<int>(i);
        }
        for (const auto& p : in)
            for (size_t f = 0; f < largest.size(); ++f)
                if (static_cast<int>(f) != p.second && largest[f] >= 0) lift_links_.push_back({p.first, largest[f]});
    }
    mark_joints();
}

void NavMesh::set_ladders(const Ladder* l, int n, const std::function<bool(const float from[3], const float to[3])>& clear) {
    links_.clear();
    for (int i = 0; i < n && ok(); ++i) {
        const Ladder& L = l[i];
        if (!L.usable) continue;
        // v0.62.9 the .nav file's own ladder in this volume, with the areas it joins.
        {
            const vnavfmt::VnavLadder* own = nullptr;
            float bd = 1e30f;
            for (uint32_t k = 0; k < view_.ladder_count; ++k) {
                const vnavfmt::VnavLadder& n = view_.ladders[k];
                const float x = (n.top[0] + n.bottom[0]) * 0.5f, y = (n.top[1] + n.bottom[1]) * 0.5f;
                const float away = fabsf(x - clampf(x, L.mn[0], L.mx[0])) + fabsf(y - clampf(y, L.mn[1], L.mx[1]));
                if (away > 16.f || n.bottom[2] > L.mx[2] || n.top[2] < L.mn[2]) continue;
                const float d = away + fabsf(n.top[2] - L.mx[2]) + fabsf(n.bottom[2] - L.mn[2]);
                if (d < bd) bd = d, own = &n;
            }
            if (own && own->bottom_area >= 0) {
                static const float kDir[4][2] = {{0, -1}, {1, 0}, {0, 1}, {-1, 0}};
                const float nx = kDir[own->dir][0], ny = kDir[own->dir][1];
                const float side[4][2] = {{-nx, -ny}, {-ny, nx}, {ny, -nx}, {nx, ny}};
                const float mid[2] = {(L.mn[0] + L.mx[0]) * 0.5f, (L.mn[1] + L.mx[1]) * 0.5f};
                const float half = 0.5f * (fabsf(nx) * (L.mx[0] - L.mn[0]) + fabsf(ny) * (L.mx[1] - L.mn[1]));
                auto on = [&](int area, float dx, float dy, float out, float in, float p[3]) {
                    const vnavfmt::VnavArea& a = view_.areas[area];
                    const float ix = fminf(in, (a.x1 - a.x0) * 0.5f), iy = fminf(in, (a.y1 - a.y0) * 0.5f);
                    p[0] = clampf(mid[0] + dx * (half + out), a.x0 + ix, a.x1 - ix);
                    p[1] = clampf(mid[1] + dy * (half + out), a.y0 + iy, a.y1 - iy);
                    p[2] = height(area, p[0], p[1]);
                };
                bool any = false;
                for (int s = 0; s < 4; ++s) {
                    const int t = own->top_area[s];
                    if (t < 0 || t == own->bottom_area) continue;
                    LadderLink k;
                    k.ladder = i;
                    k.bottom = own->bottom_area;
                    k.top = t;
                    on(k.bottom, nx, ny, 18.f, 0.f, k.foot);
                    on(k.top, side[s][0], side[s][1], 24.f, 16.f, k.head);
                    if (k.head[2] - k.foot[2] < 40.f) continue;
                    k.normal[0] = nx;
                    k.normal[1] = ny;
                    k.top_z = L.mx[2];
                    k.middle[0] = mid[0];
                    k.middle[1] = mid[1];
                    for (int c = 0; c < 3; ++c) k.length += (own->top[c] - own->bottom[c]) * (own->top[c] - own->bottom[c]);
                    k.length = sqrtf(k.length);
                    links_.push_back(k);
                    any = true;
                }
                if (any) continue;
            }
        }
        const float c[2] = {(L.mn[0] + L.mx[0]) * 0.5f, (L.mn[1] + L.mx[1]) * 0.5f};
        const float nl = sqrtf(L.normal[0] * L.normal[0] + L.normal[1] * L.normal[1]);
        // A normal pointing up: either side of its thin way ([Bin] CNavMesh::BuildLadders goes by
        // the volume's longer side too, server.dll 0x1049b8e2).
        float face[2][2] = {{L.normal[0] / (nl > 1e-3f ? nl : 1.f), L.normal[1] / (nl > 1e-3f ? nl : 1.f)}, {0, 0}};
        int faces = 1;
        if (nl < 0.1f) {
            const bool wide_x = L.mx[0] - L.mn[0] > L.mx[1] - L.mn[1];
            face[0][0] = wide_x ? 0.f : 1.f, face[0][1] = wide_x ? 1.f : 0.f;
            face[1][0] = -face[0][0], face[1][1] = -face[0][1];
            faces = 2;
        }
        LadderLink best_k;
        float best_off = 1e30f;
        for (int f = 0; f < faces; ++f) {
        const float nx = face[f][0], ny = face[f][1];
        // From the volume's middle to its face, along the normal.
        const float half = 0.5f * (fabsf(nx) * (L.mx[0] - L.mn[0]) + fabsf(ny) * (L.mx[1] - L.mn[1]));
        // The area `out` units from the face towards (dx, dy) whose ground is within [lo, hi].
        auto at = [&](float dx, float dy, float out, float lo, float hi, float in, float p[3]) {
            const float x = c[0] + dx * (half + out), y = c[1] + dy * (half + out);
            int best = -1;
            float bd = 1e30f;
            for (uint32_t k = 0; k < area_count(); ++k) {
                const vnavfmt::VnavArea& a = view_.areas[k];
                const float qx = clampf(x, a.x0, a.x1), qy = clampf(y, a.y0, a.y1);
                const float away = sqrtf((x - qx) * (x - qx) + (y - qy) * (y - qy));
                if (away > 40.f) continue;
                const float z = height(static_cast<int>(k), qx, qy);
                if (z < lo || z > hi) continue;
                const float d = away + 0.25f * fabsf(z - (lo + hi) * 0.5f);
                if (d < bd) {
                    bd = d;
                    best = static_cast<int>(k);
                    // `in` from the area's edges, where it is wide enough.
                    const float ix = fminf(in, (a.x1 - a.x0) * 0.5f), iy = fminf(in, (a.y1 - a.y0) * 0.5f);
                    p[0] = clampf(x, a.x0 + ix, a.x1 - ix), p[1] = clampf(y, a.y0 + iy, a.y1 - iy);
                    p[2] = height(static_cast<int>(k), p[0], p[1]);
                }
            }
            return best;
        };
        LadderLink k;
        k.ladder = i;
        k.bottom = at(nx, ny, 18.f, L.mn[2] - 72.f, L.mn[2] + 40.f, 0.f, k.foot);
        // Off the top: over it, then to either side, then back the way it faces ([SDK] a nav
        // ladder's top forward, left, right and behind areas).
        const float side[4][2] = {{-nx, -ny}, {-ny, nx}, {ny, -nx}, {nx, ny}};
        for (int d = 0; d < 4 && k.top < 0; ++d) k.top = at(side[d][0], side[d][1], 24.f, L.mx[2] - 80.f, L.mx[2] + 24.f, 16.f, k.head);
        if (k.bottom < 0 || k.top < 0 || k.bottom == k.top || k.head[2] - k.foot[2] < 40.f) continue;
        k.normal[0] = nx;
        k.normal[1] = ny;
        k.top_z = L.mx[2];
        k.middle[0] = c[0];
        k.middle[1] = c[1];
        k.length = k.head[2] - k.foot[2];
        // Of two sides, the one whose foot lies straight before it and whose top lies over it.
        auto off = [&](const float p[3], float dx, float dy, float out) {
            const float ex = c[0] + dx * (half + out) - p[0], ey = c[1] + dy * (half + out) - p[1];
            return sqrtf(ex * ex + ey * ey);
        };
        float d = off(k.foot, nx, ny, 18.f) + off(k.head, -nx, -ny, 24.f);
        if (faces == 2 && clear) {  // blocked going up that side: the other one
            const float out = half + 17.f;
            const float a0[3] = {c[0] + nx * out, c[1] + ny * out, k.foot[2] + 20.f}, a1[3] = {a0[0], a0[1], k.head[2] + 2.f};
            if (!clear(a0, a1)) d += 1000.f;
        }
        if (d < best_off) best_off = d, best_k = k;
        }
        if (best_k.bottom >= 0) links_.push_back(best_k);
    }
    // v0.66.0 [Bin] the file's ladders with no func_simpleladder in their place: what stands there is
    // a brush of the world, or of something that moves (c11m2's crane lowers one), and anyone may climb
    // it. They count for the flow and the route.
    for (uint32_t k = 0; k < view_.ladder_count && ok(); ++k) {
        const vnavfmt::VnavLadder& f = view_.ladders[k];
        const float x = (f.top[0] + f.bottom[0]) * 0.5f, y = (f.top[1] + f.bottom[1]) * 0.5f;
        bool known = f.bottom_area < 0;
        for (int i = 0; i < n && !known; ++i)
            known = fabsf(x - clampf(x, l[i].mn[0], l[i].mx[0])) <= 16.f && fabsf(y - clampf(y, l[i].mn[1], l[i].mx[1])) <= 16.f &&
                    f.bottom[2] <= l[i].mx[2] && f.top[2] >= l[i].mn[2];
        if (known) continue;
        for (int t : f.top_area) {
            if (t < 0 || t == f.bottom_area) continue;
            LadderLink j;
            j.bottom = f.bottom_area;
            j.top = t;
            for (int c = 0; c < 3; ++c) j.foot[c] = f.bottom[c], j.head[c] = f.top[c], j.length += (f.top[c] - f.bottom[c]) * (f.top[c] - f.bottom[c]);
            j.length = sqrtf(j.length);
            j.top_z = f.top[2];
            j.middle[0] = x, j.middle[1] = y;
            links_.push_back(j);
        }
    }
    mark_joints();
}

}  // namespace navm
