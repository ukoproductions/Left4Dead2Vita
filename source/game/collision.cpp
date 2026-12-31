// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "collision.h"

#include <math.h>
#include <string.h>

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
// The next number above f (0 <= f < 1; nearly nothing for 0).
inline float just_above(float f) {
    if (!(f > 0.f)) return 1e-30f;
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    ++u;
    memcpy(&f, &u, sizeof f);
    return f;
}

}  // namespace

int World::add_box(const float mn[3], const float mx[3], uint32_t contents, bool enabled) {
    changing();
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
    changing();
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
    changing();
    if (i >= 0 && i < static_cast<int>(boxes_.size())) boxes_[static_cast<size_t>(i)].enabled = on;
}

void World::set_team_walls(const vteamfmt::View& v) {
    changing();
    clips_.clear();
    clip_planes_.assign(v.planes, v.planes + v.plane_count);
    charge_boxes_.assign(v.boxes, v.boxes + v.box_count);
    for (uint32_t i = 0; i < v.brush_count; ++i) {
        Clip c;
        static_cast<vteamfmt::Brush&>(c) = v.brushes[i];
        clips_.push_back(c);
    }
}

void World::check_team_walls(bool (*there)(void*, int), void* ctx) {
    for (Clip& c : clips_)
        if (c.on && c.entity >= 0) c.on = there(ctx, c.entity);
}

void World::trace_clips(const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const {
    float lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
        hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
    }
    for (const Clip& c : clips_) {
        if (tr->all_solid) return;
        if (!c.on || c.mx[0] < lo[0] || c.mn[0] > hi[0] || c.mx[1] < lo[1] || c.mn[1] > hi[1] || c.mx[2] < lo[2] || c.mn[2] > hi[2]) continue;
        trace_planes(clip_planes_.data() + c.first_plane, c.plane_count, vmapfmt::CONTENTS_TEAM1, 0xFFFFFFFFu, start, end, mins, maxs, tr);
    }
}

bool World::charge_blocked(const float a[3], const float b[3]) const {
    for (const vteamfmt::Box& x : charge_boxes_) {
        float in = 0.f, out = 1.f;
        bool meets = true;
        for (int k = 0; k < 3 && meets; ++k) {
            const float d = b[k] - a[k];
            if (d > -1e-6f && d < 1e-6f) {
                meets = a[k] >= x.mn[k] && a[k] <= x.mx[k];
                continue;
            }
            float t0 = (x.mn[k] - a[k]) / d, t1 = (x.mx[k] - a[k]) / d;
            if (t0 > t1) std::swap(t0, t1);
            in = t0 > in ? t0 : in;
            out = t1 < out ? t1 : out;
            meets = in <= out;
        }
        if (meets) return true;
    }
    return false;
}

void World::clear() {
    changing();
    boxes_.clear();
    clips_.clear();
    clip_planes_.clear();
    charge_boxes_.clear();
    brushes_ = nullptr;
    planes_ = nullptr;
    brush_count_ = plane_count_ = 0;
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
    wide_.clear();
    for (auto& of_slot : places_)
        for (Place& p : of_slot) p = Place();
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
            c0[a] = std::max(0, static_cast<int>((p.bounds_min[a] - origin_[a]) * per_cell_));
            c1[a] = std::min(dims_[a] - 1, static_cast<int>((p.bounds_max[a] - origin_[a]) * per_cell_));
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
    plane_count_ = v.header->coll_planes.count;
    for (uint32_t b = 0; b < brush_count_ && !has_water_; ++b) has_water_ = (brushes_[b].contents & vmapfmt::CONTENTS_WATER) != 0;
    cell_ = cell_size;
    per_cell_ = 1.f / cell_;
    for (int k = 0; k < par::kSlots; ++k) {
        stamp_[k].assign(brush_count_, 0);
        trace_id_[k] = 0;
        met_[k].reserve(1024);  // no allocation on the first long traces of a worker
        for (Place& p : places_[k]) p.near.reserve(24);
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
        dims_[a] = static_cast<int>((hi[a] - lo[a]) * per_cell_) + 1;
        if (dims_[a] < 1) dims_[a] = 1;
        if (dims_[a] > 1024) dims_[a] = 1024;  // guard against absurd extents
    }
    const size_t ncells = static_cast<size_t>(dims_[0]) * dims_[1] * dims_[2];
    auto cell_range = [&](uint32_t b, int c0[3], int c1[3]) {
        for (int a = 0; a < 3; ++a) {
            c0[a] = static_cast<int>((brushes_[b].bounds_min[a] - origin_[a]) * per_cell_);
            c1[a] = static_cast<int>((brushes_[b].bounds_max[a] - origin_[a]) * per_cell_);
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
    // v1.0.6 [Data] every brush has planes along all six directions, but about one in ten has one beyond what is left
    // of it (a side the map's compiler cut away whole). Beside a slanted corner a box is "in" such a brush a little
    // further out than the bounds say.
    wide_.assign(brush_count_, false);
    for (uint32_t b = 0; b < brush_count_; ++b) {
        const vmapfmt::CollisionBrush& br = brushes_[b];
        for (uint32_t k = 0; k < br.plane_count && !wide_[b]; ++k) {
            const vmapfmt::Plane& p = planes_[br.first_plane + k];
            for (int a = 0; a < 3; ++a)
                if ((p.n[a] > 0.9999f && p.d > br.bounds_max[a] + 0.04f) || (p.n[a] < -0.9999f && -p.d < br.bounds_min[a] - 0.04f)) wide_[b] = true;
        }
    }
}

void World::trace_brush(uint32_t bi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const {
    if (bi - terrain_first_ < terrain_count_) return trace_triangle(bi, start, end, mins, maxs, tr);  // v0.66.3
    const vmapfmt::CollisionBrush& b = brushes_[bi];
    trace_planes(planes_ + b.first_plane, b.plane_count, b.contents, bi, start, end, mins, maxs, tr);
}

// v1.0.6 The same sums as trace_planes in the same order, on four planes at a time: the result is the same to the bit.
struct World::Way {
    const float *start, *end, *mins, *maxs;
    bool box;
    four::V s[3], e[3], mn[3], mx[3];
    Way(const float a[3], const float b[3], const float lo[3], const float hi[3], bool sized) : start(a), end(b), mins(lo), maxs(hi), box(sized) {
        for (int k = 0; k < 3; ++k) {
            s[k] = four::all(a[k]);
            e[k] = four::all(b[k]);
            mn[k] = four::all(lo[k]);
            mx[k] = four::all(hi[k]);
        }
    }
};

void World::test(uint32_t bi, const Way& w, Trace* tr) const {
    if (bi - terrain_first_ < terrain_count_) return trace_triangle(bi, w.start, w.end, w.mins, w.maxs, tr);
    const vmapfmt::CollisionBrush& br = brushes_[bi];
    const uint32_t n = br.plane_count;
    if (br.first_plane + ((n + 3) & ~3u) > plane_count_)  // the last ones of the map: nothing may be read after them
        return trace_planes(planes_ + br.first_plane, n, br.contents, bi, w.start, w.end, w.mins, w.maxs, tr);
    float enter = -1.f, leave = 1.f;
    uint32_t lead = 0, outside = 0, comes_out = 0;
    const float* p = planes_[br.first_plane].n;
    for (uint32_t k = 0; k < n; k += 4, p += 16) {
        four::V pn[3], dist;
        four::planes(p, pn, &dist);
        if (w.box) {  // the corner that reaches furthest against each plane
            four::V o = four::mul(four::by_sign(pn[0], w.mx[0], w.mn[0]), pn[0]);
            o = four::add_mul(o, four::by_sign(pn[1], w.mx[1], w.mn[1]), pn[1]);
            o = four::add_mul(o, four::by_sign(pn[2], w.mx[2], w.mn[2]), pn[2]);
            dist = four::sub(dist, o);
        }
        const four::V d1 = four::sub(four::add_mul(four::add_mul(four::mul(w.s[0], pn[0]), w.s[1], pn[1]), w.s[2], pn[2]), dist);
        const four::V d2 = four::sub(four::add_mul(four::add_mul(four::mul(w.e[0], pn[0]), w.e[1], pn[1]), w.e[2], pn[2]), dist);
        uint32_t a, z;
        four::above(d1, d2, &a, &z);
        if (n - k < 4) {
            const uint32_t have = (1u << ((n - k) * four::kLane)) - 1u;
            a &= have;
            z &= have;
        }
        if (a & z) return;  // in front of one at both ends
        if (!(a | z)) continue;
        outside |= a;
        comes_out |= z;
        float f1[4], f2[4];
        four::store(f1, d1);
        four::store(f2, d2);
        for (uint32_t l = 0; l < 4; ++l) {
            const uint32_t bit = 1u << (l * four::kLane);
            if (a & bit) {
                float f = (f1[l] - kEps) / (f1[l] - f2[l]);
                if (f < 0) f = 0;
                if (f > enter) enter = f, lead = k + l;
            } else if (z & bit) {
                float f = (f1[l] + kEps) / (f1[l] - f2[l]);
                if (f > 1) f = 1;
                if (f < leave) leave = f;
            }
        }
    }
    if (!outside) {
        tr->start_solid = true;
        if (!comes_out) {
            tr->all_solid = true;
            tr->fraction = 0.f;
            tr->contents = br.contents;
            tr->brush = static_cast<int>(bi);
        }
        return;
    }
    if (enter < leave && enter > -1.f && (enter < tr->fraction || (enter == tr->fraction && before(bi, *tr)))) {
        const vmapfmt::Plane& at = planes_[br.first_plane + lead];
        tr->fraction = enter;
        memcpy(tr->normal, at.n, sizeof tr->normal);
        tr->contents = br.contents;
        tr->brush = static_cast<int>(bi);
        tr->plane = static_cast<int>(br.first_plane + lead);
    }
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
    const Skip& skip = skip_[sl];  // v0.66.3
    last_tests_[sl] = 0;
    if (brush_count_) {
        // Swept AABB of the box.
        float lo[3], hi[3];
        for (int a = 0; a < 3; ++a) {
            lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
            hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
        }
        const bool line = mins[0] == 0 && mins[1] == 0 && mins[2] == 0 && maxs[0] == 0 && maxs[1] == 0 && maxs[2] == 0;
        ++swept_[sl][line ? 0 : 2];
        // v1.0.6 Lines and boxes that go far only look at what lies along their way, boxes that stay near at what stands there.
        const bool done = !reference_ && (line ? walk<false>(sl, start, end, zero3(), zero3(), mask, false, tr) != Line::Again
                                               : sweep_near(sl, start, end, mins, maxs, lo, hi, mask, tr));
        if (!done) scan_box(start, end, mins, maxs, lo, hi, mask, tr);
        // Brush models away from their spawn position: their world-space planes.
        for (size_t i = 0; i < moving_.size() && !tr->all_solid; ++i) {
            const uint32_t mi = moving_[i];
            if (models_[mi].hidden || (skip.n && skip.has(static_cast<int>(mi)))) continue;  // v0.66.0
            trace_moved(mi, start, end, mins, maxs, mask, false, tr);
        }
        // v0.53.4: the scripts' blocker boxes.
        for (size_t i = 0; i < boxes_.size() && !tr->all_solid; ++i) trace_box(i, start, end, mins, maxs, lo, hi, mask, tr);
        if ((mask & vmapfmt::CONTENTS_TEAM1) && !clips_.empty()) trace_clips(start, end, mins, maxs, tr);  // v1.1.0
    }
    ended(start, end, tr);
}

// The grid part: every brush of the cells the swept box touches, until it is all solid.
void World::scan_box(const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3], const float hi[3],
                     uint32_t mask, Trace* tr) const {
    const int sl = par::slot();
    uint32_t* const stamp = stamp_[sl].data();
    const uint32_t id = next_stamp(sl);
    const Skip& skip = skip_[sl];  // v0.66.3
    uint32_t& last_tests = last_tests_[sl];
    int c0[3], c1[3];
    for (int a = 0; a < 3; ++a) {
        c0[a] = cell_of(a, lo[a]);
        c1[a] = cell_of(a, hi[a]);
        if (c0[a] < 0) c0[a] = 0;
        if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
    }
    for (int z = c0[2]; z <= c1[2]; ++z)
        for (int y = c0[1]; y <= c1[1]; ++y)
            for (int x = c0[0]; x <= c1[0]; ++x) {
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
                    ++last_tests;
                    trace_brush(b, start, end, mins, maxs, tr);
                    if (tr->all_solid) return;
                }
            }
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
    uint32_t* const stamp = stamp_[sl].data();
    const Skip& skip = skip_[sl];
    const uint32_t id = next_stamp(sl);
    float lo[3], hi[3];
    int c0[3], c1[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = box_lo[a] - 1.f;
        hi[a] = box_hi[a] + 1.f;
        c0[a] = cell_of(a, lo[a]);
        c1[a] = cell_of(a, hi[a]);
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
    ++swept_[par::slot()][3];
    *tr = Trace();
    float lo[3], hi[3];
    for (int a = 0; a < 3; ++a) {
        lo[a] = (start[a] < end[a] ? start[a] : end[a]) + mins[a] - 1.f;
        hi[a] = (start[a] > end[a] ? start[a] : end[a]) + maxs[a] + 1.f;
    }
    const Way way(start, end, mins, maxs, true);
    for (size_t i = 0; i < near.brushes.size() && !tr->all_solid; ++i) {
        const vmapfmt::CollisionBrush& br = brushes_[near.brushes[i]];
        if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] || br.bounds_min[1] > hi[1] ||
            br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
            continue;
        test(near.brushes[i], way, tr);
    }
    for (size_t i = 0; i < near.movers.size() && !tr->all_solid; ++i) trace_moved(near.movers[i], start, end, mins, maxs, mask, false, tr);
    for (size_t i = 0; near.boxes && i < boxes_.size() && !tr->all_solid; ++i) trace_box(i, start, end, mins, maxs, lo, hi, mask, tr);
    ended(start, end, tr);
}

// v1.0.6: the grid part of a line trace, from its start on. One layer of cells after the other, along the axis on
// which the line crosses the most of them; in each layer the cells it comes near (kPad); and it is over once it has
// met something nearer than the next layer. Before (v0.63.3) every brush along the whole line was looked up, put in
// order and tested: on the Vita a look at a lamp far away took 0.3 ms.
// That cannot change the result: trace_planes only reports a brush when some point of the line is within kEps of all
// its planes, and every converted brush is inside its bounds grown by 0.04 units at most (all 1.18 million brushes of
// the converted maps checked by their corners, 2026-12-22; the 55 whose planes enclose nothing can never be hit).
// Which of two brushes met at the very same place counts is a matter of the plain scan's order (first the cell where
// it meets them, then the brush's number): when it comes to that, those met are gone through again in that order.
// A line that never leaves a brush is short: the plain scan has it. [Ours]
uint32_t World::next_stamp(int sl) const {
    uint32_t& id = trace_id_[sl];
    if (++id == 0) {  // wrapped: reset stamps
        stamp_[sl].assign(brush_count_, 0);
        id = 1;
    }
    return id;
}

template <bool kBox>
World::Line World::walk(int sl, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask, bool any,
                        Trace* tr) const {
    constexpr float kPad = 1.f;
    uint32_t* const stamp = stamp_[sl].data();
    const Skip& skip = skip_[sl];  // v0.66.3
    uint32_t& last_tests = last_tests_[sl];
    const uint32_t id = next_stamp(sl);
    float lo[3], hi[3], d[3], inv[3], below[3], above[3];
    int c0[3], c1[3];
    for (int a = 0; a < 3; ++a) {
        below[a] = kBox ? kPad - mins[a] : kPad;  // how far what is swept reaches from its origin
        above[a] = kBox ? kPad + maxs[a] : kPad;
        lo[a] = (start[a] < end[a] ? start[a] : end[a]) - below[a];
        hi[a] = (start[a] > end[a] ? start[a] : end[a]) + above[a];
        c0[a] = cell_of(a, lo[a]);
        c1[a] = cell_of(a, hi[a]);
        if (c0[a] < 0) c0[a] = 0;
        if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
        if (c0[a] > c1[a]) return Line::Done;
        d[a] = end[a] - start[a];
        inv[a] = fabsf(d[a]) < 1e-6f ? 0.f : 1.f / d[a];
    }
    int m = 0;
    for (int a = 1; a < 3; ++a)
        if (c1[a] - c0[a] > c1[m] - c0[m]) m = a;
    const int u = (m + 1) % 3, w = (m + 2) % 3;
    const size_t stride[3] = {1, static_cast<size_t>(dims_[0]), static_cast<size_t>(dims_[0]) * static_cast<size_t>(dims_[1])};
    // Cell k of axis u or w that `p` lies in, no further than it goes at all.
    auto cell_at = [&](int a, float p) {
        const int k = cell_of(a, p);
        return k < c0[a] ? c0[a] : k > c1[a] ? c1[a] : k;
    };
    std::vector<uint32_t>& met = met_[sl];
    met.clear();
    bool again = false;
    const Way way(start, end, mins, maxs, kBox);
    const int step = d[m] < 0 ? -1 : 1, last = step > 0 ? c1[m] : c0[m];
    for (int k = step > 0 ? c0[m] : c1[m];; k += step) {
        // The part of the way in this layer (the outermost ones hold whatever the grid's size limit cut off).
        float t0 = 0.f, t1 = 1.f;
        if (inv[m] != 0.f) {
            const float from = k == 0 ? -1e30f : origin_[m] + static_cast<float>(k) * cell_ - above[m];
            const float to = k == dims_[m] - 1 ? 1e30f : origin_[m] + static_cast<float>(k + 1) * cell_ + below[m];
            const float a = ((step > 0 ? from : to) - start[m]) * inv[m], b = ((step > 0 ? to : from) - start[m]) * inv[m];
            if (a > 0.f) t0 = a;
            if (b < 1.f) t1 = b;
        }
        if (t0 > tr->fraction) break;  // nothing further on can be nearer
        if (t0 <= t1) {
            const float u0 = start[u] + d[u] * t0, u1 = start[u] + d[u] * t1, w0 = start[w] + d[w] * t0, w1 = start[w] + d[w] * t1;
            const int uk0 = cell_at(u, (u0 < u1 ? u0 : u1) - below[u]), uk1 = cell_at(u, (u0 > u1 ? u0 : u1) + above[u]);
            const int wk0 = cell_at(w, (w0 < w1 ? w0 : w1) - below[w]), wk1 = cell_at(w, (w0 > w1 ? w0 : w1) + above[w]);
            for (int wk = wk0; wk <= wk1; ++wk)
                for (int uk = uk0; uk <= uk1; ++uk) {
                    const size_t c = static_cast<size_t>(k) * stride[m] + static_cast<size_t>(uk) * stride[u] + static_cast<size_t>(wk) * stride[w];
                    for (uint32_t i = cell_start_[c], n = cell_start_[c + 1]; i < n; ++i) {
                        const uint32_t b = cell_items_[i];
                        if (stamp[b] == id) continue;
                        stamp[b] = id;
                        const vmapfmt::CollisionBrush& br = brushes_[b];
                        if (!(br.contents & mask)) continue;
                        if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] || br.bounds_min[1] > hi[1] ||
                            br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
                            continue;
                        // Where on the way it is within kPad of its bounds, if anywhere as near as what it has met.
                        float in = 0.f, out = tr->fraction;
                        for (int a = 0; a < 3; ++a) {
                            if (inv[a] == 0.f) continue;  // (its box above has said it)
                            const float ta = (br.bounds_min[a] - above[a] - start[a]) * inv[a], tb = (br.bounds_max[a] + below[a] - start[a]) * inv[a];
                            const float n0 = ta < tb ? ta : tb, n1 = ta < tb ? tb : ta;
                            if (n0 > in) in = n0;
                            if (n1 < out) out = n1;
                        }
                        if (in > out && !(kBox && wide_[b])) continue;
                        const int mi = model_of_[b];
                        if (mi >= 0 && (models_[mi].moved || !models_[mi].solid || models_[mi].hidden || (skip.n && skip.has(mi)))) continue;
                        ++last_tests;
                        met.push_back(b);
                        Trace one;  // by itself; at the same place as another it counts too
                        if (tr->fraction < 1.f) one.fraction = just_above(tr->fraction);
                        test(b, way, &one);
                        if (one.all_solid) {
                            if (!any) *tr = Trace();
                            return any ? Line::Solid : Line::Again;
                        }
                        if (any && one.brush >= 0) return Line::Solid;
                        again = !take(b, one, c0, tr) || again;
                    }
                }
        }
        if (k == last) break;
    }
    if (again) in_order(sl, c0, way, tr);
    return Line::Done;
}

// The first cell a box from `lo` on lies in.
void World::first_cell(const float lo[3], int c[3]) const {
    for (int a = 0; a < 3; ++a) {
        c[a] = cell_of(a, lo[a]);
        if (c[a] < 0) c[a] = 0;
    }
}

// Would the plain scan come to brush b before a? By the first cell of its box (which begins in `first`) that each lies
// in, then by number.
bool World::earlier(uint32_t b, uint32_t a, const int first[3]) const {
    for (int x = 2; x >= 0; --x) {
        const int kb = static_cast<int>((brushes_[b].bounds_min[x] - origin_[x]) * per_cell_), ka = static_cast<int>((brushes_[a].bounds_min[x] - origin_[x]) * per_cell_);
        const int fb = kb > first[x] ? kb : first[x], fa = ka > first[x] ? ka : first[x];
        if (fb != fa) return fb < fa;
    }
    return b < a;
}

// `one`, what brush b gives by itself, added to what was met before it. False: all has to be tested again, in order (a
// triangle of the terrain that overlaps by a hair stands in for whatever else is met at the very start). `first` null:
// they come in the plain scan's order.
bool World::take(uint32_t b, const Trace& one, const int* first, Trace* tr) const {
    const bool started = tr->start_solid || one.start_solid;
    bool sure = true;
    if (one.brush >= 0) {
        if (one.fraction < tr->fraction) {
            *tr = one;
        } else {  // at the very same place: the world counts before an entity (`before`), else what the scan meets first
            const uint32_t a = static_cast<uint32_t>(tr->brush);
            if (one.fraction <= 0.f && (b - terrain_first_ < terrain_count_ || a - terrain_first_ < terrain_count_)) sure = false;
            const bool wb = model_of_[b] < 0, wa = model_of_[a] < 0;
            if (wb != wa ? wb : first && earlier(b, a, first)) *tr = one;
        }
    }
    tr->start_solid = started;
    return sure;
}

void World::in_order(int sl, const int* first, const Way& way, Trace* tr) const {
    std::vector<uint32_t>& met = met_[sl];
    if (first) std::sort(met.begin(), met.end(), [&](uint32_t x, uint32_t y) { return earlier(x, y, first); });
    const bool started = tr->start_solid;
    *tr = Trace();
    for (size_t i = 0; i < met.size() && !tr->all_solid; ++i) test(met[i], way, tr);
    tr->start_solid = tr->start_solid || started;
}

// v1.0.6 Whoever walks sweeps their box ten or twenty times a frame within a few units, and each time all brushes of
// those cells were looked up all over memory. What stands round the last few places is kept instead, for each
// thread, until a sweep leaves them. Nothing in it depends on time: which models are solid is asked at every sweep.
// The result is the plain scan's, ties and all. [Ours]
const World::Place& World::look_round(int sl, const float lo[3], const float hi[3]) const {
    constexpr float kRound = 48.f;
    Place* at = nullptr;
    for (Place& p : places_[sl]) {
        if (lo[0] >= p.lo[0] && hi[0] <= p.hi[0] && lo[1] >= p.lo[1] && hi[1] <= p.hi[1] && lo[2] >= p.lo[2] && hi[2] <= p.hi[2]) {
            p.used = ++place_clock_[sl];
            return p;
        }
        if (!at || p.used < at->used) at = &p;
    }
    at->used = ++place_clock_[sl];
    at->near.clear();
    at->count = 0;
    int c1[3];
    int* const c0 = at->first;
    first_cell(lo, c0);
    for (int a = 0; a < 3; ++a) {
        const float edge = origin_[a] + static_cast<float>(c0[a]) * cell_;  // (not into the cell before: see `first`)
        at->lo[a] = lo[a] - kRound > edge || lo[a] <= edge ? lo[a] - kRound : edge;
        at->hi[a] = hi[a] + kRound;
        c1[a] = cell_of(a, at->hi[a]);
        if (c1[a] >= dims_[a]) c1[a] = dims_[a] - 1;
    }
    uint32_t* const stamp = stamp_[sl].data();
    const uint32_t id = next_stamp(sl);
    for (int z = c0[2]; z <= c1[2]; ++z)
        for (int y = c0[1]; y <= c1[1]; ++y)
            for (int x = c0[0]; x <= c1[0]; ++x) {
                const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                for (uint32_t i = cell_start_[c], n = cell_start_[c + 1]; i < n; ++i) {
                    const uint32_t b = cell_items_[i];
                    if (stamp[b] == id) continue;
                    stamp[b] = id;
                    const vmapfmt::CollisionBrush& br = brushes_[b];
                    if (br.bounds_max[0] < at->lo[0] || br.bounds_min[0] > at->hi[0] || br.bounds_max[1] < at->lo[1] || br.bounds_min[1] > at->hi[1] ||
                        br.bounds_max[2] < at->lo[2] || br.bounds_min[2] > at->hi[2])
                        continue;
                    const uint32_t l = at->count++ & 3u;
                    if (l == 0) {
                        four::Boxes none;
                        for (int k = 0; k < 4; ++k) {
                            for (int a = 0; a < 3; ++a) none.mn[a][k] = 1e30f, none.mx[a][k] = -1e30f;
                            none.bits[k] = none.id[k] = 0;
                        }
                        at->near.push_back(none);
                    }
                    four::Boxes& g = at->near.back();
                    for (int a = 0; a < 3; ++a) g.mn[a][l] = br.bounds_min[a], g.mx[a][l] = br.bounds_max[a];
                    g.bits[l] = br.contents;
                    g.id[l] = b;
                }
            }
    return *at;
}

// False: the plain scan has to say (it goes far, and never leaves a brush).
bool World::sweep_near(int sl, const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3],
                       const float hi[3], uint32_t mask, Trace* tr) const {
    constexpr float kFar = 256.f;
    if (hi[0] - lo[0] > kFar || hi[1] - lo[1] > kFar || hi[2] - lo[2] > kFar) return walk<true>(sl, start, end, mins, maxs, mask, false, tr) != Line::Again;
    const Place& at = look_round(sl, lo, hi);
    const Skip& skip = skip_[sl];
    std::vector<uint32_t>& met = met_[sl];
    met.clear();
    bool again = false, stuck = false, over = false;
    const bool still = start[0] == end[0] && start[1] == end[1] && start[2] == end[2];
    const Way way(start, end, mins, maxs, true);
    int first[3];
    first_cell(lo, first);
    const int* const order = first[0] == at.first[0] && first[1] == at.first[1] && first[2] == at.first[2] ? nullptr : first;
    const four::V l[3] = {four::all(lo[0]), four::all(lo[1]), four::all(lo[2])}, h[3] = {four::all(hi[0]), four::all(hi[1]), four::all(hi[2])};
    for (size_t i = 0; i < at.near.size() && !over; ++i) {
        const four::Boxes& g = at.near[i];
        uint32_t in = four::touching(g, l, h, mask);
        for (int k = 0; in && !over; ++k, in >>= four::kLane) {
            if (!(in & 1u)) continue;
            const uint32_t b = g.id[k];
            const int mi = model_of_[b];
            if (mi >= 0 && (models_[mi].moved || !models_[mi].solid || models_[mi].hidden || (skip.n && skip.has(mi)))) continue;
            met.push_back(b);
            if (stuck) continue;
            ++last_tests_[sl];
            Trace one;
            if (tr->fraction < 1.f && !still) one.fraction = just_above(tr->fraction);
            test(b, way, &one);
            if (one.all_solid) {  // it never leaves this one: the first such ends it, with what was met before that one
                if (!still) stuck = true;
                else if (!tr->all_solid || earlier(b, static_cast<uint32_t>(tr->brush), first)) *tr = one;
                over = !order;  // (in order, none after it can be the first)
                continue;
            }
            again = !take(b, one, order, tr) || again;
        }
    }
    if (again || stuck) in_order(sl, order, way, tr);
    return true;
}

bool World::clear(const float start[3], const float end[3], uint32_t mask, bool outside) const {
    if (!brush_count_) return true;
    Trace tr;
    if (reference_) {
        trace(start, end, zero3(), zero3(), mask, &tr);
        return tr.fraction >= 1.f && !(outside && tr.start_solid);
    }
    const int sl = par::slot();
    last_tests_[sl] = 0;
    ++swept_[sl][1];
    if (walk<false>(sl, start, end, zero3(), zero3(), mask, true, &tr) == Line::Solid) return false;
    const Skip& skip = skip_[sl];
    for (uint32_t mi : moving_) {
        if (models_[mi].hidden || (skip.n && skip.has(static_cast<int>(mi)))) continue;
        trace_moved(mi, start, end, zero3(), zero3(), mask, false, &tr);
        if (tr.fraction < 1.f) return false;
    }
    if (!boxes_.empty()) {
        float lo[3], hi[3];
        for (int a = 0; a < 3; ++a) {
            lo[a] = (start[a] < end[a] ? start[a] : end[a]) - 1.f;
            hi[a] = (start[a] > end[a] ? start[a] : end[a]) + 1.f;
        }
        for (size_t i = 0; i < boxes_.size(); ++i) {
            trace_box(i, start, end, zero3(), zero3(), lo, hi, mask, &tr);
            if (tr.fraction < 1.f) return false;
        }
    }
    return !(outside && tr.start_solid);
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
    changing();
    Model& md = models_[m];
    if (md.trigger) solid = false;
    const bool at_spawn = xf[0] == 1 && xf[1] == 0 && xf[2] == 0 && xf[3] == 0 && xf[4] == 0 && xf[5] == 1 && xf[6] == 0 &&
                          xf[7] == 0 && xf[8] == 0 && xf[9] == 0 && xf[10] == 1 && xf[11] == 0;
    md.solid = solid;
    if (!at_spawn || md.moved) {
        // Once moved, traced from the moving list with world-space planes instead of the grid.
        md.moved = true;
        memcpy(md.xf, xf, sizeof md.xf);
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
