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
    view_ = vnavfmt::VnavView();
    grid_start_.clear();
    grid_items_.clear();
    for (Scratch& sc : scratch_) sc = Scratch();
    gw_ = gh_ = 0;
}

void NavMesh::init(const vnavfmt::VnavView& v) {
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
    for (Scratch& sc : scratch_) {  // all slots now: no allocation on a worker
        sc.g.assign(n, 0);
        sc.f.assign(n, 0);
        sc.parent.assign(n, -1);
        sc.stamp.assign(n, 0);
        sc.heap.reserve(n);
        sc.chain.reserve(256);
    }
}

float NavMesh::height(int i, float x, float y) const {
    const vnavfmt::VnavArea& a = view_.areas[i];
    const float u = a.x1 > a.x0 ? clampf((x - a.x0) / (a.x1 - a.x0), 0, 1) : 0;
    const float v = a.y1 > a.y0 ? clampf((y - a.y0) / (a.y1 - a.y0), 0, 1) : 0;
    const float north = a.z_nw + (a.z_ne - a.z_nw) * u, south = a.z_sw + (a.z_se - a.z_sw) * u;
    return north + (south - north) * v;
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
    // Nearest area (small meshes: a linear scan is cheap and rare).
    float best_d = max_dist;
    for (uint32_t i = 0; i < view_.area_count(); ++i) {
        const vnavfmt::VnavArea& a = view_.areas[i];
        const float qx = clampf(p[0], a.x0, a.x1), qy = clampf(p[1], a.y0, a.y1);
        const float dz = fabsf(p[2] - height(static_cast<int>(i), qx, qy));
        const float d = sqrtf((p[0] - qx) * (p[0] - qx) + (p[1] - qy) * (p[1] - qy)) + dz;
        if (d < best_d) {
            best_d = d;
            best = static_cast<int>(i);
        }
    }
    return best;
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

int NavMesh::random_reachable(int from, float radius, uint32_t* rng) const {
    if (!ok() || from < 0) return -1;
    int cur = from;
    float travelled = 0, c0[2], c1[2];
    for (int hop = 0; hop < 24 && travelled < radius; ++hop) {
        const vnavfmt::VnavArea& a = view_.areas[cur];
        if (a.conn_count == 0) break;
        const vnavfmt::VnavConnection& c = view_.connections[a.conn_first + xorshift(rng) % a.conn_count];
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

bool NavMesh::find_path(const float from[3], const float to[3], float max_step, float hull_radius, Path* out,
                        float max_climb) const {
    out->count = 0;
    memset(out->climb, 0, sizeof out->climb);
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
            float p0[3], p1[3];
            portal(cur, nb, c.dir, p0, p1);
            const float mx = 0.5f * (p0[0] + p1[0]), my = 0.5f * (p0[1] + p1[1]);
            const float up = height(nb, mx, my) - height(cur, mx, my);
            if (up > max_step && up > max_climb) continue;  // too high to climb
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
            f[nb] = ng + h(nb);
            S.heap.push_back(nb);
            std::push_heap(S.heap.begin(), S.heap.end(), cmp);
        }
    }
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

void NavMesh::compute_flow(int start) {
    flow_.assign(area_count(), -1.f);
    max_flow_ = 0;
    if (!ok() || start < 0 || static_cast<uint32_t>(start) >= area_count()) return;
    // Dijkstra over area centres.
    std::vector<std::pair<float, int>> heap;
    auto cmp = [](const std::pair<float, int>& a, const std::pair<float, int>& b) { return a.first > b.first; };
    flow_[static_cast<size_t>(start)] = 0;
    heap.push_back({0.f, start});
    while (!heap.empty()) {
        std::pop_heap(heap.begin(), heap.end(), cmp);
        const std::pair<float, int> top = heap.back();
        heap.pop_back();
        if (top.first > flow_[static_cast<size_t>(top.second)]) continue;
        const vnavfmt::VnavArea& a = view_.areas[top.second];
        float c0[2];
        center(a, c0);
        const float z0 = height(top.second, c0[0], c0[1]);
        for (uint32_t k = 0; k < a.conn_count; ++k) {
            const int b = static_cast<int>(view_.connections[a.conn_first + k].area);
            float c1[2];
            center(view_.areas[b], c1);
            const float dz = height(b, c1[0], c1[1]) - z0;
            const float d = top.first + sqrtf((c1[0] - c0[0]) * (c1[0] - c0[0]) + (c1[1] - c0[1]) * (c1[1] - c0[1]) + dz * dz);
            float& f = flow_[static_cast<size_t>(b)];
            if (f >= 0 && f <= d) continue;
            f = d;
            if (d > max_flow_) max_flow_ = d;
            heap.push_back({d, b});
            std::push_heap(heap.begin(), heap.end(), cmp);
        }
    }
}

}  // namespace navm
