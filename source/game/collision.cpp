#include "collision.h"

#include <math.h>

namespace coll {

namespace {

// Keep traces this far from surfaces (Quake 3's SURFACE_CLIP_EPSILON, 1/32 unit), so the next
// trace does not start inside the plane it just hit.
constexpr float kEps = 0.03125f;

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

}  // namespace

void World::clear() {
    brushes_ = nullptr;
    planes_ = nullptr;
    brush_count_ = 0;
    cell_start_.clear();
    cell_items_.clear();
    stamp_.clear();
    dims_[0] = dims_[1] = dims_[2] = 0;
}

void World::init(const vmapfmt::VmapView& v, float cell_size) {
    clear();
    brushes_ = v.coll_brushes;
    planes_ = v.coll_planes;
    brush_count_ = v.header->coll_brushes.count;
    cell_ = cell_size;
    stamp_.assign(brush_count_, 0);
    if (!brush_count_) return;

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
        int c0[3], c1[3];
        cell_range(b, c0, c1);
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) cell_items_[fill[(static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x]++] = b;
    }
}

void World::trace_brush(uint32_t bi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const {
    const vmapfmt::CollisionBrush& b = brushes_[bi];
    float enter = -1.f, leave = 1.f;
    const vmapfmt::Plane* lead = nullptr;
    bool start_out = false, get_out = false;
    for (uint32_t k = 0; k < b.plane_count; ++k) {
        const vmapfmt::Plane& p = planes_[b.first_plane + k];
        // Box corner that reaches furthest against the plane normal.
        const float ofs[3] = {p.n[0] < 0 ? maxs[0] : mins[0], p.n[1] < 0 ? maxs[1] : mins[1], p.n[2] < 0 ? maxs[2] : mins[2]};
        const float dist = p.d - dot3(ofs, p.n);
        const float d1 = dot3(start, p.n) - dist;
        const float d2 = dot3(end, p.n) - dist;
        if (d2 > 0) get_out = true;
        if (d1 > 0) start_out = true;
        if (d1 > 0 && (d2 >= kEps || d2 >= d1)) return;  // completely in front of this plane
        if (d1 <= 0 && d2 <= 0) continue;                 // completely behind it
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
            tr->contents = b.contents;
            tr->brush = static_cast<int>(bi);
        }
        return;
    }
    if (enter < leave && enter > -1.f && enter < tr->fraction && lead) {
        tr->fraction = enter < 0 ? 0.f : enter;
        tr->normal[0] = lead->n[0];
        tr->normal[1] = lead->n[1];
        tr->normal[2] = lead->n[2];
        tr->contents = b.contents;
        tr->brush = static_cast<int>(bi);
    }
}

void World::trace(const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                  Trace* tr) const {
    *tr = Trace();
    last_tests_ = 0;
    if (brush_count_) {
        ++trace_id_;
        if (trace_id_ == 0) {  // wrapped: reset stamps
            stamp_.assign(brush_count_, 0);
            trace_id_ = 1;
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
        for (int z = c0[2]; z <= c1[2]; ++z)
            for (int y = c0[1]; y <= c1[1]; ++y)
                for (int x = c0[0]; x <= c1[0]; ++x) {
                    const size_t c = (static_cast<size_t>(z) * dims_[1] + y) * dims_[0] + x;
                    for (uint32_t i = cell_start_[c]; i < cell_start_[c + 1]; ++i) {
                        const uint32_t b = cell_items_[i];
                        if (stamp_[b] == trace_id_) continue;
                        stamp_[b] = trace_id_;
                        const vmapfmt::CollisionBrush& br = brushes_[b];
                        if (!(br.contents & mask)) continue;
                        if (br.bounds_max[0] < lo[0] || br.bounds_min[0] > hi[0] || br.bounds_max[1] < lo[1] ||
                            br.bounds_min[1] > hi[1] || br.bounds_max[2] < lo[2] || br.bounds_min[2] > hi[2])
                            continue;
                        ++last_tests_;
                        trace_brush(b, start, end, mins, maxs, tr);
                        if (tr->all_solid) goto done;
                    }
                }
    }
done:
    for (int a = 0; a < 3; ++a) tr->end[a] = start[a] + tr->fraction * (end[a] - start[a]);
}

}  // namespace coll
