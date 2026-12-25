// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "collision.h"

#include <math.h>

#include <algorithm>

namespace coll {

namespace {

// Keep traces this far from surfaces ([Bin] engine.dll 0x103727d4, DIST_EPSILON: 1/32 unit), so the next
// trace does not start inside the plane it just hit.
constexpr float kEps = 0.03125f;

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
const float* zero3() {
    static const float z[3] = {0, 0, 0};
    return z;
}

}  // namespace

int World::add_box(const float mn[3], const float mx[3], uint32_t contents, bool enabled) {
    Box b;
    for (int a = 0; a < 3; ++a) {
        b.mn[a] = mn[a];
        b.mx[a] = mx[a];
        vmapfmt::Plane& p = b.planes[a * 2];
        vmapfmt::Plane& q = b.planes[a * 2 + 1];
        p = vmapfmt::Plane{{0, 0, 0}, mx[a]};
        p.n[a] = 1;
        q = vmapfmt::Plane{{0, 0, 0}, -mn[a]};
        q.n[a] = -1;
    }
    b.contents = contents;
    b.enabled = enabled;
    boxes_.push_back(b);
    return static_cast<int>(boxes_.size()) - 1;
}

int World::add_trigger(const float mn[3], const float mx[3], uint32_t kind) {
    const int i = add_box(mn, mx, 0, true);
    boxes_.back().trigger = kind;
    return i;
}

bool World::in_trigger(const float p[3], uint32_t kind) const {
    for (const Box& b : boxes_)
        if (b.trigger == kind && b.enabled && p[0] >= b.mn[0] && p[0] <= b.mx[0] && p[1] >= b.mn[1] && p[1] <= b.mx[1] &&
            p[2] >= b.mn[2] && p[2] <= b.mx[2])
            return true;
    return false;
}

void World::place_box(int i, const float xf[12], const float mn[3], const float mx[3]) {
    if (i < 0 || i >= static_cast<int>(boxes_.size())) return;
    Box& b = boxes_[static_cast<size_t>(i)];
    for (int a = 0; a < 3; ++a) b.mn[a] = b.mx[a] = xf[a * 4 + 3];
    bool turned = false;
    for (int a = 0; a < 3; ++a) {
        float n[3], off = 0;
        for (int r = 0; r < 3; ++r) {
            n[r] = xf[r * 4 + a];
            off += n[r] * xf[r * 4 + 3];
            const float p = n[r] * mn[a], q = n[r] * mx[a];
            b.mn[r] += p < q ? p : q;
            b.mx[r] += p < q ? q : p;
            turned = turned || fabsf(n[r] - (r == a ? 1.f : 0.f)) > 1e-5f;
        }
        b.planes[a * 2] = vmapfmt::Plane{{n[0], n[1], n[2]}, off + mx[a]};
        b.planes[a * 2 + 1] = vmapfmt::Plane{{-n[0], -n[1], -n[2]}, -(off + mn[a])};
    }
    b.plane_count = turned ? 12 : 6;
    for (int a = 0; turned && a < 3; ++a) {
        vmapfmt::Plane &p = b.planes[6 + a * 2], &q = b.planes[7 + a * 2];
        p = vmapfmt::Plane{{0, 0, 0}, b.mx[a]};
        p.n[a] = 1;
        q = vmapfmt::Plane{{0, 0, 0}, -b.mn[a]};
        q.n[a] = -1;
    }
}

void World::set_box_enabled(int i, bool on) {
    if (i >= 0 && i < static_cast<int>(boxes_.size())) boxes_[static_cast<size_t>(i)].enabled = on;
}

void World::clear() {
    boxes_.clear();
    brushes_ = nullptr;
    planes_ = nullptr;
    brush_count_ = 0;
    has_water_ = false;
    cell_start_.clear();
    cell_items_.clear();
    for (auto& st : stamp_) st.clear();
    models_.clear();
    model_of_.clear();
    moving_.clear();
    ladders_.clear();
    ladder_sides_.clear();
    terrain_.clear();
    terrain_first_ = terrain_count_ = 0;
    loose_.clear();
    loose_count_ = 0;
    dims_[0] = dims_[1] = dims_[2] = 0;
}

// v0.66.3 the hulls of such a prop lie within the bounds of its model, after the world's own brushes. [Ours]
// a static prop standing wholly in it is taken for a part of it.
void World::find_loose_props(const vmapfmt::VmapView& v) {
    if (!v.prop_instances || cell_items_.empty()) return;
    std::vector<uint32_t> apart;  // entities with a model of their own
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m) apart.push_back(v.brush_models[m].entity);
    std::sort(apart.begin(), apart.end());
    loose_.assign(brush_count_, false);
    for (uint32_t i = 0; i < v.header->prop_instances.count; ++i) {
        const vmapfmt::PropInstance& p = v.prop_instances[i];
        if (p.entity == vmapfmt::kNone || (p.flags & vmapfmt::PROP_BREAK_PIECE) || std::binary_search(apart.begin(), apart.end(), p.entity)) continue;
        int c0[3], c1[3];
        for (int a = 0; a < 3; ++a) {
            c0[a] = std::max(0, static_cast<int>((p.bounds_min[a] - origin_[a]) / cell_));
            c1[a] = std::min(dims_[a] - 1, static_cast<int>((p.bounds_max[a] - origin_[a]) / cell_));
        }
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) {
                    const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                    for (uint32_t k = cell_start_[c]; k < cell_start_[c + 1]; ++k) {
                        const uint32_t b = cell_items_[k];
                        const vmapfmt::CollisionBrush& br = brushes_[b];
                        if (b < terrain_first_ + terrain_count_ || model_of_[b] >= 0 || br.contents != vmapfmt::CONTENTS_SOLID || loose_[b]) continue;
                        bool within = true;
                        for (int a = 0; a < 3; ++a) within = within && br.bounds_min[a] > p.bounds_min[a] - 3.f && br.bounds_max[a] < p.bounds_max[a] + 3.f;
                        if (within) loose_[b] = true, ++loose_count_;
                    }
                }
    }
}

// v0.66.3 the converter writes each terrain triangle as a wedge of 11 planes: the surface, the back 4 units
// under it, the three edges, the six sides of its bounds; all of them one after another. A plate of a prop
// or of the world may look the same by chance, never so many in a row: a displacement has 32 at the least.
void World::find_terrain() {
    auto wedge = [&](uint32_t b) {
        const vmapfmt::CollisionBrush& br = brushes_[b];
        if (br.plane_count != 11 || br.contents != vmapfmt::CONTENTS_SOLID) return false;
        const vmapfmt::Plane *p = planes_ + br.first_plane, *q = p + 1;
        if (fabsf(p->n[0] + q->n[0]) > 1e-6f || fabsf(p->n[1] + q->n[1]) > 1e-6f || fabsf(p->n[2] + q->n[2]) > 1e-6f) return false;
        return fabsf(p->d + q->d - 4.f) < 0.02f;
    };
    for (uint32_t b = 0; b < brush_count_;) {
        uint32_t e = b;
        while (e < brush_count_ && wedge(e)) ++e;
        if (e - b > terrain_count_) terrain_first_ = b, terrain_count_ = e - b;
        b = e + 1;
    }
    if (terrain_count_ < 32) terrain_first_ = terrain_count_ = 0;
    terrain_.resize(terrain_count_);
    for (uint32_t k = 0; k < terrain_count_; ++k) {
        // Its corners: where the surface and two edges meet (edge e runs from corner e to the next).
        const vmapfmt::Plane* p = planes_ + brushes_[terrain_first_ + k].first_plane;
        for (int c = 0; c < 3; ++c) {
            const vmapfmt::Plane *q[3] = {p, p + 2 + c, p + 2 + (c + 2) % 3};
            double x[3][3], det = 0, at[3] = {0, 0, 0};
            for (int i = 0; i < 3; ++i) {
                const float *u = q[(i + 1) % 3]->n, *v = q[(i + 2) % 3]->n;
                for (int a = 0; a < 3; ++a) x[i][a] = double(u[(a + 1) % 3]) * v[(a + 2) % 3] - double(u[(a + 2) % 3]) * v[(a + 1) % 3];
            }
            for (int a = 0; a < 3; ++a) det += q[0]->n[a] * x[0][a];
            for (int i = 0; i < 3; ++i)
                for (int a = 0; a < 3; ++a) at[a] += q[i]->d * x[i][a];
            for (int a = 0; a < 3; ++a) terrain_[k].v[c][a] = det != 0 ? static_cast<float>(at[a] / det) : 0.f;
        }
    }
}

void World::init(const vmapfmt::VmapView& v, float cell_size) {
    clear();
    brushes_ = v.coll_brushes;
    planes_ = v.coll_planes;
    brush_count_ = v.header->coll_brushes.count;
    for (uint32_t b = 0; b < brush_count_ && !has_water_; ++b) has_water_ = (brushes_[b].contents & vmapfmt::CONTENTS_WATER) != 0;
    cell_ = cell_size;
    for (int k = 0; k < par::kSlots; ++k) {
        stamp_[k].assign(brush_count_, 0);
        trace_id_[k] = 0;
        found_[k].reserve(1024);  // v0.63.3: no allocation on the first long traces of a worker
    }
    if (!brush_count_) return;
    find_terrain();
    // Brush models: their brushes stay in the grid at their spawn position until they move
    // (most never do); trigger volumes are never in it.
    model_of_.assign(brush_count_, -1);
    std::vector<uint8_t> in_grid(brush_count_, 1);
    for (uint32_t m = 0; m < v.header->brush_models.count; ++m) {
        const vmapfmt::BrushModel& bm = v.brush_models[m];
        Model md;
        md.first = bm.first_brush;
        md.count = bm.brush_count;
        md.trigger = (bm.flags & vmapfmt::BM_TRIGGER) != 0;
        for (int a = 0; a < 3; ++a) { md.mn[a] = 1e30f; md.mx[a] = -1e30f; }
        for (uint32_t b = bm.first_brush; b < bm.first_brush + bm.brush_count; ++b) {
            model_of_[b] = static_cast<int>(m);
            if (md.trigger) in_grid[b] = 0;
            for (int a = 0; a < 3; ++a) {
                if (brushes_[b].bounds_min[a] < md.mn[a]) md.mn[a] = brushes_[b].bounds_min[a];
                if (brushes_[b].bounds_max[a] > md.mx[a]) md.mx[a] = brushes_[b].bounds_max[a];
            }
        }
        models_.push_back(md);
    }
    if (v.header->flags & vmapfmt::VMAP_LADDER_SIDES) {  // v0.66.0
        for (uint32_t b = 0; b < brush_count_; ++b)
            if ((brushes_[b].contents & vmapfmt::CONTENTS_LADDER) && (model_of_[b] < 0 || !models_[static_cast<size_t>(model_of_[b])].trigger)) ladders_.push_back(b);
        ladder_sides_.assign(v.ladder_sides, v.ladder_sides + v.header->ladder_sides.count);
    }

    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (uint32_t b = 0; b < brush_count_; ++b)
        for (int a = 0; a < 3; ++a) {
            if (brushes_[b].bounds_min[a] < lo[a]) lo[a] = brushes_[b].bounds_min[a];
            if (brushes_[b].bounds_max[a] > hi[a]) hi[a] = brushes_[b].bounds_max[a];
        }
    for (int a = 0; a < 3; ++a) {
        origin_[a] = lo[a];
        dims_[a] = static_cast<int>((hi[a] - lo[a]) / cell_) + 1;
        if (dims_[a] < 1) dims_[a] = 1;
        if (dims_[a] > 1024) dims_[a] = 1024;  // guard against absurd extents
    }
    for (auto& xs : slabs_) xs.reserve(static_cast<size_t>(2 * dims_[0]));
    const size_t ncells = static_cast<size_t>(dims_[0]) * dims_[1] * dims_[2];
    auto cell_range = [&](uint32_t b, int c0[3], int c1[3]) {
        for (int a = 0; a < 3; ++a) {
            c0[a] = static_cast<int>((brushes_[b].bounds_min[a] - origin_[a]) / cell_);
            c1[a] = static_cast<int>((brushes_[b].bounds_max[a] - origin_[a]) / cell_);
            if (c0[a] < 0) c0[a] = 0;
            if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
        }
    };
    // Two passes: count, then fill (compact CSR layout).
    std::vector<uint32_t> counts(ncells, 0);
    for (uint32_t b = 0; b < brush_count_; ++b) {
        if (!in_grid[b]) continue;
        int c0[3], c1[3];
        cell_range(b, c0, c1);
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) ++counts[(static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x];
    }
    cell_start_.assign(ncells + 1, 0);
    for (size_t c = 0; c < ncells; ++c) cell_start_[c + 1] = cell_start_[c] + counts[c];
    cell_items_.assign(cell_start_[ncells], 0);
    std::vector<uint32_t> fill(cell_start_.begin(), cell_start_.end() - 1);
    for (uint32_t b = 0; b < brush_count_; ++b) {
        if (!in_grid[b]) continue;
        int c0[3], c1[3];
        cell_range(b, c0, c1);
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) cell_items_[fill[(static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x]++] = b;
    }
    find_loose_props(v);
}

void World::trace_brush(uint32_t bi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const {
    if (bi - terrain_first_ < terrain_count_) return trace_triangle(bi, start, end, mins, maxs, tr);  // v0.66.3
    const vmapfmt::CollisionBrush& b = brushes_[bi];
    trace_planes(planes_ + b.first_plane, b.plane_count, b.contents, bi, start, end, mins, maxs, tr);
}

// v0.66.3 [SDK] public/dispcoll_common.cpp (SweepAABBTriIntersect, ResolveRayPlaneIntersect), [Bin] the same
// in engine.dll 0x10163060: the box against the planes that part a box and a triangle, those of the axes (z,
// y, x), of each edge with each axis, and of the surface. Going away from the surface it meets nothing, and
// what overlaps it already is let through: only a box that stands still is "in" it (0x1014fc34). Before, a
// box was swept against the converter's wedges, and stopped at the edges between two of them.
void World::trace_triangle(uint32_t bi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                           Trace* tr) const {
    const vmapfmt::CollisionBrush& br = brushes_[bi];
    const vmapfmt::Plane* face = planes_ + br.first_plane;
    const float delta[3] = {end[0] - start[0], end[1] - start[1], end[2] - start[2]};
    const float towards = dot3(face->n, delta);
    const float ext[3] = {0.5f * (maxs[0] - mins[0]), 0.5f * (maxs[1] - mins[1]), 0.5f * (maxs[2] - mins[2])};
    auto met = [&](float f, const float n[3]) {
        tr->fraction = f < 0 ? 0.f : f;
        tr->normal[0] = n[0];
        tr->normal[1] = n[1];
        tr->normal[2] = n[2];
        tr->contents = br.contents;
        tr->brush = static_cast<int>(bi);
        tr->plane = static_cast<int>(br.first_plane);
    };
    if (ext[0] == 0 && ext[1] == 0 && ext[2] == 0) {
        // A line. [SDK] IntersectRayWithTriangle: from the front alone, and it ends on the surface itself.
        if (towards >= 0) return;
        const float t = (dot3(face->n, start) - face->d) / -towards;
        if (t < -0.001f || t > 1.001f) return;
        const float f = t < 0 ? 0.f : t > 1 ? 1.f : t;
        if (f >= tr->fraction) return;
        const float at[3] = {start[0] + t * delta[0], start[1] + t * delta[1], start[2] + t * delta[2]};
        // [Ours] 1/32 over its edges: the corners are worked out from planes, so two neighbours' edges do not
        // meet to the last bit.
        for (int e = 2; e < 5; ++e)
            if (dot3(face[e].n, at) - face[e].d > kEps) return;
        met(f, face->n);
        return;
    }
    const bool still = delta[0] == 0 && delta[1] == 0 && delta[2] == 0;
    if (towards > kEps) return;
    const float mid[3] = {start[0] + 0.5f * (mins[0] + maxs[0]), start[1] + 0.5f * (mins[1] + maxs[1]), start[2] + 0.5f * (mins[2] + maxs[2])};
    // The surface, first for speed: beyond it for the whole way, it meets nothing.
    const float reach = fabsf(face->n[0]) * ext[0] + fabsf(face->n[1]) * ext[1] + fabsf(face->n[2]) * ext[2];
    const float s0 = dot3(face->n, mid) - face->d - reach;
    if (s0 > 0 && s0 + towards > 0) return;
    if (still && s0 + 2.f * reach < 0) return;  // all behind it
    const float(*v)[3] = terrain_[bi - terrain_first_].v;
    float in = -99999.9f, out = 1.f, hit[3] = {0, 0, 0};
    // A plane the box is at distance `a` from at the start and `b` at the end. False: it passes by.
    auto side = [&](float a, float b, float nx, float ny, float nz) {
        if (a > 0 && b > 0) return false;
        if (a < 0 && b < 0) return true;
        const float den = a - b;
        if (a >= 0 && b <= 0) {
            const float t = den != 0 ? (a - kEps) / den : 0.f;
            if (t > in) in = t, hit[0] = nx, hit[1] = ny, hit[2] = nz;
        } else {
            const float t = (a + kEps) / den;
            if (t < out) out = t;
        }
        return true;
    };
    for (int a = 2; a >= 0; --a) {
        const float lo = fminf(v[0][a], fminf(v[1][a], v[2][a])), hi = fmaxf(v[0][a], fmaxf(v[1][a], v[2][a]));
        const float under = lo - ext[a] - mid[a], over = mid[a] - hi - ext[a];
        if (!side(under, under - delta[a], a == 0 ? -1.f : 0.f, a == 1 ? -1.f : 0.f, a == 2 ? -1.f : 0.f)) return;
        if (!side(over, over + delta[a], a == 0 ? 1.f : 0.f, a == 1 ? 1.f : 0.f, a == 2 ? 1.f : 0.f)) return;
    }
    // The edges as the SDK runs them (its triangles are wound the other way): from, to, and the corner off it.
    static constexpr int kEdge[3][3] = {{0, 2, 1}, {2, 1, 0}, {1, 0, 2}};
    for (int a = 0; a < 3; ++a) {
        const int b = (a + 1) % 3, c = (a + 2) % 3;
        for (const int* e : kEdge) {
            float nb = v[e[1]][c] - v[e[0]][c], nc = v[e[0]][b] - v[e[1]][b];
            if (fabsf(nb) < 0.005f || fabsf(nc) < 0.005f) continue;  // along an axis: its plane is there already
            const float len = 1.f / sqrtf(nb * nb + nc * nc);
            nb *= len;
            nc *= len;
            float d = nb * v[e[0]][b] + nc * v[e[0]][c];
            if (nb * v[e[2]][b] + nc * v[e[2]][c] - d > kEps) nb = -nb, nc = -nc, d = -d;
            const float s = nb * mid[b] + nc * mid[c] - d - fabsf(nb) * ext[b] - fabsf(nc) * ext[c];
            float n[3];
            n[a] = 0;
            n[b] = nb;
            n[c] = nc;
            if (!side(s, s + nb * delta[b] + nc * delta[c], n[0], n[1], n[2])) return;
        }
    }
    if (still) {
        tr->start_solid = tr->all_solid = true;
        tr->fraction = 0.f;
        tr->contents = br.contents;
        tr->brush = static_cast<int>(bi);
        return;
    }
    side(s0, s0 + towards, face->n[0], face->n[1], face->n[2]);
    if ((in < out || fabsf(in - out) < 0.001f) && in != -99999.9f && (in < tr->fraction || (in == tr->fraction && before(bi, *tr)))) met(in, hit);
}

// v0.66.3 [Bin] the engine sweeps against the world first, and what an entity stops counts only when it stops it
// sooner. So where a platform is level with the floor the floor is what somebody stands on, until none of it is under them.
bool World::before(uint32_t bi, const Trace& tr) const {
    if (bi >= model_of_.size() || model_of_[bi] >= 0 || tr.brush < 0) return false;
    return static_cast<size_t>(tr.brush) >= model_of_.size() || model_of_[static_cast<size_t>(tr.brush)] >= 0;
}

void World::trace_planes(const vmapfmt::Plane* planes, uint32_t count, uint32_t contents, uint32_t bi, const float start[3],
                         const float end[3], const float mins[3], const float maxs[3], Trace* tr) const {
    float enter = -1.f, leave = 1.f;
    const vmapfmt::Plane* lead = nullptr;
    bool start_out = false, get_out = false;
    for (uint32_t k = 0; k < count; ++k) {
        const vmapfmt::Plane& p = planes[k];
        // Box corner that reaches furthest against the plane normal.
        const float ofs[3] = {p.n[0] < 0 ? maxs[0] : mins[0], p.n[1] < 0 ? maxs[1] : mins[1], p.n[2] < 0 ? maxs[2] : mins[2]};
        const float dist = p.d - dot3(ofs, p.n);
        const float d1 = dot3(start, p.n) - dist;
        const float d2 = dot3(end, p.n) - dist;
        // v0.66.3 [Bin] engine.dll 0x1014daad: in front of a plane at both ends, it passes by the brush. Before
        // it had to end 1/32 away from it (Quake 3's rule), so a walker gliding down over a floor that is not
        // quite level stood still on it.
        if (d1 > 0) {
            start_out = true;
            if (d2 > 0) return;
        } else {
            if (d2 <= 0) continue;  // completely behind it
            get_out = true;
        }
        if (d1 > d2) {                                     // entering
            float f = (d1 - kEps) / (d1 - d2);
            if (f < 0) f = 0;
            if (f > enter) { enter = f; lead = &p; }
        } else {                                           // leaving
            float f = (d1 + kEps) / (d1 - d2);
            if (f > 1) f = 1;
            if (f < leave) leave = f;
        }
    }
    if (!start_out) {  // origin box starts inside this brush
        tr->start_solid = true;
        if (!get_out) {
            tr->all_solid = true;
            tr->fraction = 0.f;
            tr->contents = contents;
            tr->brush = static_cast<int>(bi);
        }
        return;
    }
    if (enter < leave && enter > -1.f && lead && (enter < tr->fraction || (enter == tr->fraction && before(bi, *tr)))) {
        tr->fraction = enter < 0 ? 0.f : enter;
        tr->normal[0] = lead->n[0];
        tr->normal[1] = lead->n[1];
        tr->normal[2] = lead->n[2];
        tr->contents = contents;
        tr->brush = static_cast<int>(bi);
        // v0.50.1: which of the brush's planes was hit (the .vsurf material of that side).
        const uint32_t side = static_cast<uint32_t>(lead - planes);
        tr->plane = bi < brush_count_ && side < brushes_[bi].plane_count ? static_cast<int>(brushes_[bi].first_plane + side) : -1;
    }
}

void World::trace(const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                  Trace* tr) const {
    *tr = Trace();
    const int sl = par::slot();
    std::vector<uint32_t>& stamp = stamp_[sl];
    const Skip& skip = skip_[sl];  // v0.66.3
    uint32_t& trace_id = trace_id_[sl];
    uint32_t& last_tests = last_tests_[sl];
    last_tests = 0;
    if (brush_count_) {
        ++trace_id;
        if (trace_id == 0) {  // wrapped: reset stamps
            stamp.assign(brush_count_, 0);
            trace_id = 1;
        }
        // Swept AABB of the box.
        float lo[3], hi[3];
        for (int a = 0; a < 3; ++a) {
            lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
            hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
        }
        int c0[3], c1[3];
        for (int a = 0; a < 3; ++a) {
            c0[a] = static_cast<int>(floorf((lo[a] - origin_[a]) / cell_));
            c1[a] = static_cast<int>(floorf((hi[a] - origin_[a]) / cell_));
            if (c0[a] < 0) c0[a] = 0;
            if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
        }
        const bool line = mins[0] == 0 && mins[1] == 0 && mins[2] == 0 && maxs[0] == 0 && maxs[1] == 0 && maxs[2] == 0;
        if (line && !reference_) {
            if (scan_line(start, end, mask, lo, hi, c0, c1, tr)) goto done;
        } else
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) {
                    const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                    for (uint32_t i = cell_start_[c]; i < cell_start_[c + 1]; ++i) {
                        const uint32_t b = cell_items_[i];
                        if (stamp[b] == trace_id) continue;
                        stamp[b] = trace_id;
                        const vmapfmt::CollisionBrush& br = brushes_[b];
                        if (!(br.contents & mask)) continue;
                        const int mi = model_of_[b];
                        if (mi >= 0 && (models_[mi].moved || !models_[mi].solid || models_[mi].hidden || (skip.n && skip.has(mi)))) continue;
                        if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] ||
                            br.bounds_min[1] > hi[1] || br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
                            continue;
                        ++last_tests;
                        trace_brush(b, start, end, mins, maxs, tr);
                        if (tr->all_solid) goto done;
                    }
                }
        // Brush models away from their spawn position: their world-space planes.
        for (uint32_t mi : moving_) {
            if (models_[mi].hidden || (skip.n && skip.has(static_cast<int>(mi)))) continue;  // v0.66.0
            trace_moved(mi, start, end, mins, maxs, mask, false, tr);
            if (tr->all_solid) goto done;
        }
        // v0.53.4: the scripts' blocker boxes.
        if (!boxes_.empty()) {
            float lo[3], hi[3];
            for (int a = 0; a < 3; ++a) {
                lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
                hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
            }
            for (size_t i = 0; i < boxes_.size(); ++i) {
                trace_box(i, start, end, mins, maxs, lo, hi, mask, tr);
                if (tr->all_solid) goto done;
            }
        }
    }
done:
    ended(start, end, tr);
}

void World::trace_box(size_t i, const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3],
                      const float hi[3], uint32_t mask, Trace* tr) const {
    const Box& bx = boxes_[i];
    if (!bx.enabled || bx.trigger || !(bx.contents & mask)) return;
    if (bx.mx[0] < lo[0] || bx.mn[0] > hi[0] || bx.mx[1] < lo[1] || bx.mn[1] > hi[1] || bx.mx[2] < lo[2] || bx.mn[2] > hi[2]) return;
    trace_planes(bx.planes, bx.plane_count, bx.contents, 0xFFFFFFFFu, start, end, mins, maxs, tr);
}

void World::ended(const float start[3], const float end[3], Trace* tr) const {
    tr->model = tr->brush >= 0 && !model_of_.empty() ? model_of_[static_cast<size_t>(tr->brush)] : -1;
    for (int a = 0; a < 3; ++a) tr->end[a] = start[a] + tr->fraction * (end[a] - start[a]);
}

void World::gather(const float box_lo[3], const float box_hi[3], uint32_t mask, Near* out) const {
    memcpy(out->lo, box_lo, sizeof out->lo);
    memcpy(out->hi, box_hi, sizeof out->hi);
    out->brushes.clear();
    out->movers.clear();
    out->boxes = false;
    if (!brush_count_) return;
    const int sl = par::slot();
    std::vector<uint32_t>& stamp = stamp_[sl];
    const Skip& skip = skip_[sl];
    uint32_t& id = trace_id_[sl];
    if (++id == 0) {  // wrapped: reset stamps
        stamp.assign(brush_count_, 0);
        id = 1;
    }
    float lo[3], hi[3];
    int c0[3], c1[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = box_lo[a] - 1.f;
        hi[a] = box_hi[a] + 1.f;
        c0[a] = static_cast<int>(floorf((lo[a] - origin_[a]) / cell_));
        c1[a] = static_cast<int>(floorf((hi[a] - origin_[a]) / cell_));
        if (c0[a] < 0) c0[a] = 0;
        if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
    }
    auto apart = [&](const float mn[3], const float mx[3]) {
        return mx[0] < lo[0] || mn[0] > hi[0] || mx[1] < lo[1] || mn[1] > hi[1] || mx[2] < lo[2] || mn[2] > hi[2];
    };
    for (int z = c0[2]; z <= c1[2]; ++z)
        for (int y = c0[1]; y <= c1[1]; ++y)
            for (int x = c0[0]; x <= c1[0]; ++x) {
                const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                for (uint32_t i = cell_start_[c]; i < cell_start_[c + 1]; ++i) {
                    const uint32_t b = cell_items_[i];
                    if (stamp[b] == id) continue;
                    stamp[b] = id;
                    const vmapfmt::CollisionBrush& br = brushes_[b];
                    if (!(br.contents & mask) || apart(br.bounds_min, br.bounds_max)) continue;
                    const int mi = model_of_[b];
                    if (mi >= 0 && (models_[mi].moved || !models_[mi].solid || models_[mi].hidden || (skip.n && skip.has(mi)))) continue;
                    out->brushes.push_back(b);
                }
            }
    for (uint32_t mi : moving_)
        if (!models_[mi].hidden && !(skip.n && skip.has(static_cast<int>(mi))) && !apart(models_[mi].wmn, models_[mi].wmx)) out->movers.push_back(mi);
    for (const Box& bx : boxes_) out->boxes = out->boxes || !apart(bx.mn, bx.mx);
}

void World::narrow(const Near& from, const float box_lo[3], const float box_hi[3], Near* out) const {
    memcpy(out->lo, box_lo, sizeof out->lo);
    memcpy(out->hi, box_hi, sizeof out->hi);
    out->brushes.clear();
    out->movers.clear();
    out->boxes = from.boxes;
    const float lo[3] = {box_lo[0] - 1.f, box_lo[1] - 1.f, box_lo[2] - 1.f}, hi[3] = {box_hi[0] + 1.f, box_hi[1] + 1.f, box_hi[2] + 1.f};
    auto apart = [&](const float mn[3], const float mx[3]) {
        return mx[2] < lo[2] || mn[2] > hi[2] || mx[0] < lo[0] || mn[0] > hi[0] || mx[1] < lo[1] || mn[1] > hi[1];
    };
    for (uint32_t b : from.brushes)
        if (!apart(brushes_[b].bounds_min, brushes_[b].bounds_max)) out->brushes.push_back(b);
    for (uint32_t m : from.movers)
        if (!apart(models_[m].wmn, models_[m].wmx)) out->movers.push_back(m);
}

void World::trace_near(const Near& near, const float start[3], const float end[3], uint32_t mask, Trace* tr) const {
    trace_near(near, start, end, zero3(), zero3(), mask, tr);
}

void World::trace_near(const Near& near, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                       Trace* tr) const {
    *tr = Trace();
    float lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
        hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
    }
    for (size_t i = 0; i < near.brushes.size() && !tr->all_solid; ++i) {
        const vmapfmt::CollisionBrush& br = brushes_[near.brushes[i]];
        if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] || br.bounds_min[1] > hi[1] ||
            br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
            continue;
        trace_brush(near.brushes[i], start, end, mins, maxs, tr);
    }
    for (size_t i = 0; i < near.movers.size() && !tr->all_solid; ++i) trace_moved(near.movers[i], start, end, mins, maxs, mask, false, tr);
    for (size_t i = 0; near.boxes && i < boxes_.size() && !tr->all_solid; ++i) trace_box(i, start, end, mins, maxs, lo, hi, mask, tr);
    ended(start, end, tr);
}

// v0.63.3: the grid part of a line trace, without the cells and brushes the line cannot touch.
// The box scan above visits every cell of the line's bounding box, so a long diagonal line tested
// every brush in a block of the map (c8m1: 191 brushes for a 1,000-unit line). Here a cell or a
// brush is skipped when the line misses it grown by kPad on every side. That cannot change the
// result: trace_planes only reports a brush when some point of the line is within kEps of all its
// planes, and every converted brush is inside its bounds grown by 0.04 units at most (all 1.18
// million brushes of the converted maps checked by their corners, 2026-12-22; the 55 whose planes
// enclose nothing can never be hit). The brushes kept are then tested in the box scan's order,
// first the cell where the box scan meets them and then the brush number, so a tie between two
// brushes hit at the same fraction goes the same way. [Ours]
bool World::scan_line(const float start[3], const float end[3], uint32_t mask, const float lo[3], const float hi[3], const int c0[3],
                      const int c1[3], Trace* tr) const {
    constexpr float kPad = 1.f;
    const int sl = par::slot();
    std::vector<uint32_t>& stamp = stamp_[sl];
    const Skip& skip = skip_[sl];  // v0.66.3
    const uint32_t id = trace_id_[sl];
    uint32_t& last_tests = last_tests_[sl];
    std::vector<uint64_t>& found = found_[sl];
    std::vector<float>& xs = slabs_[sl];
    const int n[3] = {c1[0] - c0[0] + 1, c1[1] - c0[1] + 1, c1[2] - c0[2] + 1};
    if (n[0] <= 0 || n[1] <= 0 || n[2] <= 0) return false;
    float inv[3];
    bool flat[3];
    for (int a = 0; a < 3; ++a) {
        const float d = end[a] - start[a];
        flat[a] = fabsf(d) < 1e-6f;
        inv[a] = flat[a] ? 0.f : 1.f / d;
    }
    // The part of the line (0..1) inside [l, h] on axis a; false when none.
    auto span = [&](int a, float l, float h, float* t0, float* t1) {
        if (flat[a]) {
            *t0 = 0.f;
            *t1 = 1.f;
            return start[a] >= l && start[a] <= h;
        }
        float ta = (l - start[a]) * inv[a], tb = (h - start[a]) * inv[a];
        if (ta > tb) std::swap(ta, tb);
        *t0 = ta > 0.f ? ta : 0.f;
        *t1 = tb < 1.f ? tb : 1.f;
        return *t0 <= *t1;
    };
    // Cell i of axis a, grown by kPad; the outermost cells reach to infinity (they also hold
    // whatever the grid's size limit cut off).
    auto cell_span = [&](int a, int i, float* t0, float* t1) {
        const float l = i == 0 ? -INFINITY : origin_[a] + static_cast<float>(i) * cell_ - kPad;
        const float h = i == dims_[a] - 1 ? INFINITY : origin_[a] + static_cast<float>(i + 1) * cell_ + kPad;
        return span(a, l, h, t0, t1);
    };
    xs.resize(static_cast<size_t>(2 * n[0]));
    for (int x = 0; x < n[0]; ++x)
        if (!cell_span(0, c0[0] + x, &xs[2 * x], &xs[2 * x + 1])) xs[2 * x] = 2.f;  // never
    found.clear();
    for (int z = c0[2]; z <= c1[2]; ++z) {
        float z0, z1;
        if (!cell_span(2, z, &z0, &z1)) continue;
        for (int y = c0[1]; y <= c1[1]; ++y) {
            float y0, y1;
            if (!cell_span(1, y, &y0, &y1)) continue;
            const float zy0 = z0 > y0 ? z0 : y0, zy1 = z1 < y1 ? z1 : y1;
            if (zy0 > zy1) continue;
            for (int x = c0[0]; x <= c1[0]; ++x) {
                const float x0 = xs[2 * (x - c0[0])], x1 = xs[2 * (x - c0[0]) + 1];
                if ((x0 > zy0 ? x0 : zy0) > (x1 < zy1 ? x1 : zy1)) continue;
                const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                for (uint32_t i = cell_start_[c]; i < cell_start_[c + 1]; ++i) {
                    const uint32_t b = cell_items_[i];
                    if (stamp[b] == id) continue;
                    stamp[b] = id;
                    const vmapfmt::CollisionBrush& br = brushes_[b];
                    if (!(br.contents & mask)) continue;
                    const int mi = model_of_[b];
                    if (mi >= 0 && (models_[mi].moved || !models_[mi].solid || models_[mi].hidden || (skip.n && skip.has(mi)))) continue;
                    if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] ||
                        br.bounds_min[1] > hi[1] || br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
                        continue;
                    float t0 = 0.f, t1 = 1.f;
                    bool hit = true;
                    for (int a = 0; a < 3 && hit; ++a) {
                        float u0, u1;
                        hit = span(a, br.bounds_min[a] - kPad, br.bounds_max[a] + kPad, &u0, &u1);
                        if (u0 > t0) t0 = u0;
                        if (u1 < t1) t1 = u1;
                        hit = hit && t0 <= t1;
                    }
                    if (!hit) continue;
                    // Where the box scan meets it: its first cell inside the box (init's rounding).
                    int m[3];
                    for (int a = 0; a < 3; ++a) {
                        int k = static_cast<int>((br.bounds_min[a] - origin_[a]) / cell_);
                        if (k < 0) k = 0;
                        m[a] = k > c0[a] ? k : c0[a];
                    }
                    const uint64_t at = (static_cast<uint64_t>(m[2] - c0[2]) * static_cast<uint64_t>(n[1]) + static_cast<uint64_t>(m[1] - c0[1])) *
                                            static_cast<uint64_t>(n[0]) + static_cast<uint64_t>(m[0] - c0[0]);
                    found.push_back(at << 32 | b);
                }
            }
        }
    }
    std::sort(found.begin(), found.end());
    for (const uint64_t f : found) {
        ++last_tests;
        trace_brush(static_cast<uint32_t>(f), start, end, zero3(), zero3(), tr);
        if (tr->all_solid) return true;
    }
    return false;
}

void World::trace_moved(uint32_t mi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        uint32_t mask, bool any_contents, Trace* tr) const {
    const Model& md = models_[mi];
    uint32_t& last_tests = last_tests_[par::slot()];
    float lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
        hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
    }
    if (md.wmx[0] < lo[0] || md.wmn[0] > hi[0] || md.wmx[1] < lo[1] || md.wmn[1] > hi[1] || md.wmx[2] < lo[2] || md.wmn[2] > hi[2]) return;
    for (uint32_t k = 0; k < md.count; ++k) {
        const uint32_t b = md.first + k;
        if (!any_contents && !(brushes_[b].contents & mask)) continue;
        const float* bmn = &md.bmn[3 * k];
        const float* bmx = &md.bmx[3 * k];
        if (bmx[0] < lo[0] || bmn[0] > hi[0] || bmx[1] < lo[1] || bmn[1] > hi[1] || bmx[2] < lo[2] || bmn[2] > hi[2]) continue;
        ++last_tests;
        trace_planes(md.planes.data() + md.first_plane[k], brushes_[b].plane_count + md.box_planes, brushes_[b].contents, b, start, end, mins, maxs, tr);
        if (tr->all_solid) return;
    }
}

void World::set_model(uint32_t m, const float xf[12], bool solid) {
    if (m >= models_.size()) return;
    Model& md = models_[m];
    if (md.trigger) solid = false;
    const bool at_spawn = xf[0] == 1 && xf[1] == 0 && xf[2] == 0 && xf[3] == 0 && xf[4] == 0 && xf[5] == 1 && xf[6] == 0 &&
                          xf[7] == 0 && xf[8] == 0 && xf[9] == 0 && xf[10] == 1 && xf[11] == 0;
    md.solid = solid;
    if (!at_spawn || md.moved) {
        // Once moved, traced from the moving list with world-space planes instead of the grid.
        md.moved = true;
        // v0.67.0 The map's brushes have planes along the axes, without which a box beside a slanted corner counts as
        // inside. Those turn with the brush, so a turned one gets them anew, from its box. Before, a door half open was up to
        // half a body wider at its edge.
        md.box_planes = xf[0] == 1 && xf[5] == 1 && xf[10] == 1 ? 0 : 6;
        md.planes.clear();
        md.first_plane.assign(md.count, 0);
        md.bmn.assign(3 * md.count, 0.f);
        md.bmx.assign(3 * md.count, 0.f);
        for (int a = 0; a < 3; ++a) { md.wmn[a] = 1e30f; md.wmx[a] = -1e30f; }
        for (uint32_t k = 0; k < md.count; ++k) {
            const vmapfmt::CollisionBrush& br = brushes_[md.first + k];
            md.first_plane[k] = static_cast<uint32_t>(md.planes.size());
            for (uint32_t q = 0; q < br.plane_count; ++q) {
                // n.p <= d at spawn; world q = R p + t  =>  (R n).q <= d + (R n).t
                const vmapfmt::Plane& p = planes_[br.first_plane + q];
                vmapfmt::Plane w;
                for (int r = 0; r < 3; ++r) w.n[r] = xf[r * 4] * p.n[0] + xf[r * 4 + 1] * p.n[1] + xf[r * 4 + 2] * p.n[2];
                w.d = p.d + w.n[0] * xf[3] + w.n[1] * xf[7] + w.n[2] * xf[11];
                md.planes.push_back(w);
            }
            float* bmn = &md.bmn[3 * k];
            float* bmx = &md.bmx[3 * k];
            for (int a = 0; a < 3; ++a) { bmn[a] = 1e30f; bmx[a] = -1e30f; }
            for (int c = 0; c < 8; ++c) {  // the spawn box's corners, moved
                const float s[3] = {(c & 1) ? br.bounds_max[0] : br.bounds_min[0], (c & 2) ? br.bounds_max[1] : br.bounds_min[1],
                                    (c & 4) ? br.bounds_max[2] : br.bounds_min[2]};
                for (int r = 0; r < 3; ++r) {
                    const float v = xf[r * 4] * s[0] + xf[r * 4 + 1] * s[1] + xf[r * 4 + 2] * s[2] + xf[r * 4 + 3];
                    if (v < bmn[r]) bmn[r] = v;
                    if (v > bmx[r]) bmx[r] = v;
                }
            }
            for (uint32_t q = 0; q < md.box_planes; ++q) {
                vmapfmt::Plane w = {};
                const uint32_t a = q >> 1;
                w.n[a] = q & 1 ? -1.f : 1.f;
                w.d = q & 1 ? -bmn[a] : bmx[a];
                md.planes.push_back(w);
            }
            for (int a = 0; a < 3; ++a) {
                if (bmn[a] < md.wmn[a]) md.wmn[a] = bmn[a];
                if (bmx[a] > md.wmx[a]) md.wmx[a] = bmx[a];
            }
        }
    }
    bool listed = false;
    for (size_t i = 0; i < moving_.size(); ++i)
        if (moving_[i] == m) {
            if (!(md.moved && md.solid)) moving_.erase(moving_.begin() + static_cast<long>(i));
            listed = true;
            break;
        }
    if (!listed && md.moved && md.solid) moving_.push_back(m);
}

bool World::box_in_model(uint32_t m, const float pos[3], const float mins[3], const float maxs[3], uint32_t mask) const {
    if (m >= models_.size()) return false;
    const Model& md = models_[m];
    Trace t;
    if (md.moved) {
        trace_moved(m, pos, pos, mins, maxs, mask, mask == 0, &t);
        return t.start_solid;
    }
    for (int a = 0; a < 3; ++a)
        if (pos[a] + maxs[a] < md.mn[a] || pos[a] + mins[a] > md.mx[a]) return false;
    for (uint32_t b = md.first; b < md.first + md.count; ++b) {
        if (mask && !(brushes_[b].contents & mask)) continue;
        t = Trace();
        trace_brush(b, pos, pos, mins, maxs, &t);
        if (t.start_solid) return true;
    }
    return false;
}

void World::trace_model(uint32_t m, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const {
    *tr = Trace();
    if (m < models_.size()) {
        const Model& md = models_[m];
        if (md.moved) {
            trace_moved(m, start, end, mins, maxs, 0, true, tr);
        } else {
            for (uint32_t b = md.first; b < md.first + md.count; ++b) {
                trace_brush(b, start, end, mins, maxs, tr);
                if (tr->all_solid) break;
            }
        }
        if (tr->brush >= 0) tr->model = static_cast<int>(m);
    }
    for (int a = 0; a < 3; ++a) tr->end[a] = start[a] + tr->fraction * (end[a] - start[a]);
}

void World::trace_one(uint32_t b, const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const {
    *tr = Trace();
    const int m = b < brush_count_ ? brush_model(b) : -1;
    if (b < brush_count_ && (m < 0 || models_[static_cast<size_t>(m)].solid)) {
        if (m >= 0 && models_[static_cast<size_t>(m)].moved) {
            const Model& md = models_[static_cast<size_t>(m)];
            trace_planes(md.planes.data() + md.first_plane[b - md.first], brushes_[b].plane_count + md.box_planes, brushes_[b].contents, b, start, end, mins, maxs, tr);
        } else {
            trace_brush(b, start, end, mins, maxs, tr);
        }
        if (tr->brush >= 0) tr->model = m;
    }
    for (int a = 0; a < 3; ++a) tr->end[a] = start[a] + tr->fraction * (end[a] - start[a]);
}

void World::brush_bounds(uint32_t b, float mn[3], float mx[3]) const {
    if (b >= brush_count_) return;
    const int m = brush_model(b);
    const bool moved = m >= 0 && models_[static_cast<size_t>(m)].moved;
    const size_t k = moved ? 3 * (b - models_[static_cast<size_t>(m)].first) : 0;
    for (size_t a = 0; a < 3; ++a) {
        mn[a] = moved ? models_[static_cast<size_t>(m)].bmn[k + a] : brushes_[b].bounds_min[a];
        mx[a] = moved ? models_[static_cast<size_t>(m)].bmx[k + a] : brushes_[b].bounds_max[a];
    }
}

bool World::side_for_infected(uint32_t b, const float n[3]) const {
    if (b >= brush_count_) return false;
    const vmapfmt::Plane* p = planes_ + brushes_[b].first_plane;
    const int m = brush_model(b);
    if (m >= 0 && models_[static_cast<size_t>(m)].moved) p = models_[static_cast<size_t>(m)].planes.data() + models_[static_cast<size_t>(m)].first_plane[b - models_[static_cast<size_t>(m)].first];
    for (uint32_t s : ladder_sides_)
        if (s >= brushes_[b].first_plane && s < brushes_[b].first_plane + brushes_[b].plane_count) {
            const float* q = p[s - brushes_[b].first_plane].n;
            if (q[0] * n[0] + q[1] * n[1] + q[2] * n[2] > 0.999f) return true;
        }
    return false;
}

bool World::any_side_for_infected(uint32_t b) const {
    for (uint32_t s : ladder_sides_)
        if (b < brush_count_ && s >= brushes_[b].first_plane && s < brushes_[b].first_plane + brushes_[b].plane_count) return true;
    return false;
}

uint32_t World::model_contents(uint32_t m) const {
    uint32_t c = 0;
    if (m < models_.size())
        for (uint32_t b = models_[m].first; b < models_[m].first + models_[m].count; ++b) c |= brushes_[b].contents;
    return c;
}

void World::model_bounds(uint32_t m, float mn[3], float mx[3]) const {
    if (m >= models_.size()) return;
    const Model& md = models_[m];
    for (int a = 0; a < 3; ++a) {
        mn[a] = md.moved ? md.wmn[a] : md.mn[a];
        mx[a] = md.moved ? md.wmx[a] : md.mx[a];
    }
}

}  // namespace coll
