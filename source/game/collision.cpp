#include "collision.h"

#include <math.h>

namespace coll {

namespace {

// Keep traces this far from surfaces (Quake 3's SURFACE_CLIP_EPSILON, 1/32 unit), so the next
// trace does not start inside the plane it just hit.
constexpr float kEps = 0.03125f;

inline float dot3(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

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

void World::set_box_enabled(int i, bool on) {
    if (i >= 0 && i < static_cast<int>(boxes_.size())) boxes_[static_cast<size_t>(i)].enabled = on;
}

void World::clear() {
    boxes_.clear();
    brushes_ = nullptr;
    planes_ = nullptr;
    brush_count_ = 0;
    cell_start_.clear();
    cell_items_.clear();
    for (auto& st : stamp_) st.clear();
    models_.clear();
    model_of_.clear();
    moving_.clear();
    dims_[0] = dims_[1] = dims_[2] = 0;
}

void World::init(const vmapfmt::VmapView& v, float cell_size) {
    clear();
    brushes_ = v.coll_brushes;
    planes_ = v.coll_planes;
    brush_count_ = v.header->coll_brushes.count;
    cell_ = cell_size;
    for (int k = 0; k < par::kSlots; ++k) {
        stamp_[k].assign(brush_count_, 0);
        trace_id_[k] = 0;
    }
    if (!brush_count_) return;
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
}

void World::trace_brush(uint32_t bi, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const {
    const vmapfmt::CollisionBrush& b = brushes_[bi];
    trace_planes(planes_ + b.first_plane, b.plane_count, b.contents, bi, start, end, mins, maxs, tr);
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
            tr->contents = contents;
            tr->brush = static_cast<int>(bi);
        }
        return;
    }
    if (enter < leave && enter > -1.f && enter < tr->fraction && lead) {
        tr->fraction = enter < 0 ? 0.f : enter;
        tr->normal[0] = lead->n[0];
        tr->normal[1] = lead->n[1];
        tr->normal[2] = lead->n[2];
        tr->contents = contents;
        tr->brush = static_cast<int>(bi);
        // v0.50.1: which of the brush's planes was hit (the .vsurf material of that side).
        tr->plane = bi < brush_count_ ? static_cast<int>(brushes_[bi].first_plane + static_cast<uint32_t>(lead - planes)) : -1;
    }
}

void World::trace(const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                  Trace* tr) const {
    *tr = Trace();
    const int sl = par::slot();
    std::vector<uint32_t>& stamp = stamp_[sl];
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
                        if (mi >= 0 && (models_[mi].moved || !models_[mi].solid)) continue;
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
            for (const Box& bx : boxes_) {
                if (!bx.enabled || bx.trigger || !(bx.contents & mask)) continue;
                if (bx.mx[0] < lo[0] || bx.mn[0] > hi[0] || bx.mx[1] < lo[1] || bx.mn[1] > hi[1] || bx.mx[2] < lo[2] || bx.mn[2] > hi[2])
                    continue;
                trace_planes(bx.planes, 6, bx.contents, 0xFFFFFFFFu, start, end, mins, maxs, tr);
                if (tr->all_solid) goto done;
            }
        }
    }
done:
    tr->model = tr->brush >= 0 && !model_of_.empty() ? model_of_[static_cast<size_t>(tr->brush)] : -1;
    for (int a = 0; a < 3; ++a) tr->end[a] = start[a] + tr->fraction * (end[a] - start[a]);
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
        trace_planes(md.planes.data() + md.first_plane[k], brushes_[b].plane_count, brushes_[b].contents, b, start, end, mins, maxs, tr);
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

bool World::box_in_model(uint32_t m, const float pos[3], const float mins[3], const float maxs[3]) const {
    if (m >= models_.size()) return false;
    const Model& md = models_[m];
    Trace t;
    if (md.moved) {
        trace_moved(m, pos, pos, mins, maxs, 0, true, &t);
        return t.start_solid;
    }
    for (int a = 0; a < 3; ++a)
        if (pos[a] + maxs[a] < md.mn[a] || pos[a] + mins[a] > md.mx[a]) return false;
    for (uint32_t b = md.first; b < md.first + md.count; ++b) {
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
