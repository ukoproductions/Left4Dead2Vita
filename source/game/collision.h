// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Box-sweep collision against the convex brushes of a .vmap (Source CONTENTS_* bits, planes
// including bevels). Platform-independent: used by the Vita viewer and the host tests.
//
// Method (as in the Quake/Source "trace through brush" family): for an axis-aligned box
// [mins, maxs] around the moving origin, each brush plane is pushed out by the box's support
// distance, then the swept origin segment is clipped against the brush's half-spaces.
// Bevel planes in the data make box corners stop correctly at brush edges.
// v0.66.3: the terrain (displacements) is triangles, not brushes ([SDK] dispcoll_common.cpp): see
// trace_triangle.
#pragma once

#include "thread_slot.h"

#include <stdint.h>

#include <vector>

#include "vmap_reader.h"
#include "vteam_format.h"
#include "four.h"

namespace coll {

struct Trace {
    float fraction = 1.f;       // 0..1 of the way from start to end
    float end[3] = {0, 0, 0};   // start + fraction * (end - start)
    float normal[3] = {0, 0, 0};  // plane hit (valid if fraction < 1)
    uint32_t contents = 0;      // contents of the brush hit
    int brush = -1;
    int model = -1;             // brush model of the brush hit (task 24), -1 = static world
    int plane = -1;             // v0.50.1: the collision plane hit (VmapHeader::coll_planes index)
    bool start_solid = false;   // started inside a brush
    bool all_solid = false;     // never left it
};

class World {
public:
    // Keeps pointers into the view; the .vmap buffer must outlive the World.
    void init(const vmapfmt::VmapView& v, float cell_size = 256.f);
    void clear();

    // Sweep a box (mins/maxs relative to the origin) from start to end, against brushes with
    // (contents & mask) != 0. mins = maxs = 0 gives a point/ray trace.
    void trace(const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
               Trace* tr) const;
    // v1.0.6 is nothing between the two points? The same as a trace without a size that gets all the way
    // (fraction 1), but it is over with the first thing it meets. `outside`: nor may it begin in something (start_solid).
    bool clear(const float start[3], const float end[3], uint32_t mask, bool outside = false) const;

    // v0.66.6 many short lines in one small place (the corners of a falling piece): what stands in a box, looked up
    // once, and then lines that stay inside that box against that alone. The same as trace() without a size, but
    // for which of two brushes met at the very same place counts.
    struct Near {
        float lo[3] = {0, 0, 0}, hi[3] = {0, 0, 0};
        std::vector<uint32_t> brushes, movers;
        bool boxes = false;
        bool holds(const float a[3], const float b[3]) const {  // a box lies in it
            return a[0] >= lo[0] && a[1] >= lo[1] && a[2] >= lo[2] && b[0] <= hi[0] && b[1] <= hi[1] && b[2] <= hi[2];
        }
        bool empty() const { return brushes.empty() && movers.empty() && !boxes; }
    };
    void gather(const float lo[3], const float hi[3], uint32_t mask, Near* out) const;
    void trace_near(const Near& near, const float start[3], const float end[3], uint32_t mask, Trace* tr) const;
    // v0.67.0 with a size; and of what was looked up, the part that stands in a smaller box.
    void trace_near(const Near& near, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                    Trace* tr) const;
    void narrow(const Near& from, const float lo[3], const float hi[3], Near* out) const;

    uint32_t brush_count() const { return brush_count_; }
    // v0.50.2: brush `b`'s planes (the static world's position), for clipping decals to its sides.
    const vmapfmt::Plane* brush_planes(int b, uint32_t* count) const {
        if (b < 0 || static_cast<uint32_t>(b) >= brush_count_) return *count = 0, nullptr;
        *count = brushes_[b].plane_count;
        return planes_ + brushes_[b].first_plane;
    }

    // Task 24: brush models (VmapView::brush_models). Their brushes are traced at the model's
    // offset from its spawn position, and only while solid; triggers never block traces.
    uint32_t model_count() const { return static_cast<uint32_t>(models_.size()); }
    // xf: rigid transform from the model's spawn position to where it is now, rows {R | t}
    // (world point = R * spawn point + t). Task 24b: rotation for doors.
    void set_model(uint32_t m, const float xf[12], bool solid);
    // v1.1.0 asked before anything of the world changes: whoever reads it on another thread is waited for (prop_physics.h).
    void set_before_change(void (*fn)(void*), void* ctx) { before_change_ = fn, before_ctx_ = ctx; }
    // v0.66.0 traces go through it for now (a mover looking whether there is room for what it pushes).
    void set_hidden(uint32_t m, bool on) { if (changing(); m < models_.size()) models_[m].hidden = on; }
    // v0.66.3 this thread's traces pass through these models (up to kMaxSkip) until told otherwise: what a
    // walker looking ahead does not count as in its way.
    static constexpr int kMaxSkip = 12;
    void skip(const int* models, int n) const {
        Skip& k = skip_[par::slot()];
        k.n = 0;
        for (int i = 0; i < n && k.n < kMaxSkip; ++i) k.model[k.n++] = models[i];
    }
    // v0.53.4: boxes made at run time (the game scripts' env_physics_blocker, anv_mapfixes'
    // clips), world-space, with the contents they block. Returns its index.
    int add_box(const float mn[3], const float mx[3], uint32_t contents, bool enabled);
    void set_box_enabled(int i, bool on);
    // v0.67.0 box i, from mn to mx, where `xf` ({R | t} rows) puts it: turned, or along with what it hangs on.
    void place_box(int i, const float xf[12], const float mn[3], const float mx[3]);
    void clear_boxes() { changing(); boxes_.clear(); }
    // v1.1.0 the walls that stand in the way of some only (.vteam): copied. Of the traces only those whose mask has
    // CONTENTS_TEAM1 meet a clip.
    void set_team_walls(const vteamfmt::View& v);
    void check_team_walls(bool (*there)(void* ctx, int entity), void* ctx);  // those whose entity is gone let everybody through
    uint32_t team_walls() const { return static_cast<uint32_t>(clips_.size()); }
    // [Bin] 0x10431160 does the line from a to b go through the box of a func_block_charge?
    bool charge_blocked(const float a[3], const float b[3]) const;
    // v0.53.5: trigger volumes made by scripts (not solid to any trace), e.g. trigger_auto_crouch.
    int add_trigger(const float mn[3], const float mx[3], uint32_t kind);
    bool in_trigger(const float p[3], uint32_t kind) const;
    uint32_t box_count() const { return static_cast<uint32_t>(boxes_.size()); }
    // Does a box at `pos` overlap any brush of model m (at its offset), whatever their
    // contents? For trigger volumes.
    // v0.66.0 `mask`: only its brushes with one of these contents (0: any).
    bool box_in_model(uint32_t m, const float pos[3], const float mins[3], const float maxs[3], uint32_t mask = 0) const;
    // Sweep against model m's brushes only, whatever their contents (use traces).
    void trace_model(uint32_t m, const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
    // Current world bounds of model m's brushes.
    void model_bounds(uint32_t m, float mn[3], float mx[3]) const;
    uint32_t model_contents(uint32_t m) const;  // v0.62.8 of all its brushes
    bool has_water() const { return has_water_; }  // v0.65.0 any brush of water
    // v0.66.0 the brushes made to be climbed (CONTENTS_LADDER) that are no func_simpleladder's: of the static
    // world, or of another entity. None in a map converted before v0.66.0, which does not say for whom.
    const std::vector<uint32_t>& ladder_brushes() const { return ladders_; }
    int brush_model(uint32_t b) const { return b < model_of_.size() ? model_of_[b] : -1; }
    // Is the side of brush b that looks along n one that only the infected climb?
    bool side_for_infected(uint32_t b, const float n[3]) const;
    bool any_side_for_infected(uint32_t b) const;
    // Brush b by itself, where its model is now; nothing is met while that is not solid.
    void trace_one(uint32_t b, const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
    void brush_bounds(uint32_t b, float mn[3], float mx[3]) const;
    bool model_solid(uint32_t m) const { return m < models_.size() && models_[m].solid && !models_[m].trigger; }
    uint32_t terrain_triangles() const { return terrain_count_; }  // v0.66.3
    // v1.1.0 for the physics (rigid.h), which compares solids with each other instead of moving a box: a brush as the map
    // has it, the corners of one that is a triangle of the terrain (else null), whether it is solid and still where the map
    // has it, the models that are not, and where they are.
    const vmapfmt::CollisionBrush& brush(uint32_t b) const { return brushes_[b]; }
    const float (*terrain_corners(uint32_t b) const)[3] { return b - terrain_first_ < terrain_count_ ? terrain_[b - terrain_first_].v : nullptr; }
    bool in_place(uint32_t b) const {
        const int m = model_of_[b];
        return m < 0 || (!models_[static_cast<size_t>(m)].moved && models_[static_cast<size_t>(m)].solid && !models_[static_cast<size_t>(m)].hidden);
    }
    const std::vector<uint32_t>& moving() const { return moving_; }
    bool model_hidden(uint32_t m) const { return models_[m].hidden; }
    bool model_moved(uint32_t m) const { return m < models_.size() && models_[m].moved; }
    const float* model_place(uint32_t m) const { return models_[m].xf; }  // {R | t} rows, from where the map has it
    void model_brushes(uint32_t m, uint32_t* first, uint32_t* count) const { *first = models_[m].first, *count = models_[m].count; }
    // v0.66.3 is brush b of the static world a prop_physics or prop_dynamic that the converter laid down with
    // it (one without a name that nothing breaks)? To the game it is an entity still: bots climb over it.
    bool loose_prop(int b) const { return b >= 0 && static_cast<size_t>(b) < loose_.size() && loose_[static_cast<size_t>(b)]; }
    uint32_t loose_props() const { return loose_count_; }
    // v1.0.6 How many lines (0), looks (1), boxes (2) and boxes near by (3) thread slot `sl` has swept so far (reports).
    uint32_t swept(int sl, int kind) const { return swept_[sl][kind]; }
    // Number of brush tests done by the last trace (broadphase effectiveness, for stats).
    uint32_t last_tests() const { return last_tests_[par::slot()]; }
    // v0.63.3: tests only. Line traces normally visit only the cells and brushes the line can
    // touch; this turns that off, so the plain scan of every cell in the trace's box can be
    // compared with it.
    void set_reference_broadphase(bool on) { reference_ = on; }

private:
    void changing() { if (before_change_) before_change_(before_ctx_); }
    void (*before_change_)(void*) = nullptr;
    void* before_ctx_ = nullptr;
    // v1.0.6 the grid part of a line trace (mins = maxs = 0); `any`: up to the first thing met.
    uint32_t next_stamp(int slot) const;
    void scan_box(const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3], const float hi[3],
                  uint32_t mask, Trace* tr) const;
    enum class Line { Done, Solid, Again };  // Again: the plain scan has to say
    template <bool kBox>  // (a line has no size: mins = maxs = 0)
    Line walk(int slot, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask, bool any, Trace* tr) const;
    // v1.0.6 what stands round one of the last few places a box was swept at, bounds beside each other.
    struct Place {
        float lo[3] = {1, 1, 1}, hi[3] = {0, 0, 0};  // (nothing lies in it)
        uint32_t used = 0, count = 0;
        int first[3] = {0, 0, 0};       // the first cell it lies in: a sweep that begins in the same one meets them in this order
        std::vector<four::Boxes> near;  // (id: the brush; bits: its contents)
    };
    static constexpr int kPlaces = 8;
    const Place& look_round(int slot, const float lo[3], const float hi[3]) const;
    bool sweep_near(int slot, const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3], const float hi[3],
                    uint32_t mask, Trace* tr) const;
    struct Way;  // a sweep, made ready for four planes at a time
    void test(uint32_t b, const Way& way, Trace* tr) const;  // trace_brush
    void first_cell(const float lo[3], int c[3]) const;
    bool take(uint32_t b, const Trace& one, const int* first, Trace* tr) const;
    bool earlier(uint32_t b, uint32_t a, const int first[3]) const;
    void in_order(int slot, const int* first, const Way& way, Trace* tr) const;
    // The cell of axis a that p lies in, for ranges cut to the grid: below its first cell it may say that one.
    int cell_of(int a, float p) const { return static_cast<int>((p - origin_[a]) * per_cell_); }
    void trace_brush(uint32_t b, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                     Trace* tr) const;
    // v0.66.3 brush b is a triangle of the terrain: the same against its surface alone.
    void trace_triangle(uint32_t b, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                        Trace* tr) const;
    void find_terrain();
    void find_loose_props(const vmapfmt::VmapView& v);
    // The same against explicit planes (a moved model's world-space copy).
    bool before(uint32_t bi, const Trace& tr) const;  // of the two at the same place, this one is met
    void trace_planes(const vmapfmt::Plane* planes, uint32_t count, uint32_t contents, uint32_t brush, const float start[3],
                      const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
    void trace_box(size_t i, const float start[3], const float end[3], const float mins[3], const float maxs[3], const float lo[3],
                   const float hi[3], uint32_t mask, Trace* tr) const;  // v0.66.6 boxes_[i]
    void ended(const float start[3], const float end[3], Trace* tr) const;  // v0.66.6 what follows from fraction and brush
    void trace_moved(uint32_t m, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                     bool any_contents, Trace* tr) const;

    struct Skip {
        int n = 0, model[kMaxSkip];
        bool has(int m) const {
            for (int i = 0; i < n; ++i)
                if (model[i] == m) return true;
            return false;
        }
    };
    mutable Skip skip_[par::kSlots];  // v0.66.3
    struct Model {
        uint32_t first = 0, count = 0;
        float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};  // spawn bounds of its brushes
        bool solid = true, trigger = false, moved = false, hidden = false;
        float xf[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};  // v1.1.0
        // While moved: world-space planes (brush by brush, same order; turned, each brush has the six of its box after
        // its own) and bounds.
        std::vector<vmapfmt::Plane> planes;
        uint32_t box_planes = 0;
        std::vector<uint32_t> first_plane;  // per brush, into planes
        std::vector<float> bmn, bmx;        // per brush, 3 floats each
        float wmn[3] = {0, 0, 0}, wmx[3] = {0, 0, 0};
    };
    std::vector<Model> models_;
    std::vector<int> model_of_;        // per brush: model index or -1
    std::vector<uint32_t> moving_;     // solid models that have left their spawn position

    const vmapfmt::CollisionBrush* brushes_ = nullptr;
    const vmapfmt::Plane* planes_ = nullptr;
    uint32_t brush_count_ = 0, plane_count_ = 0;
    // v0.66.3 the terrain's triangles among the brushes (one run of them), with their corners.
    struct Triangle { float v[3][3]; };
    std::vector<Triangle> terrain_;
    uint32_t terrain_first_ = 0, terrain_count_ = 0;
    std::vector<bool> loose_;  // v0.66.3 per brush: loose_prop
    uint32_t loose_count_ = 0;
    bool has_water_ = false;
    std::vector<uint32_t> ladders_;        // v0.66.0 ladder_brushes
    std::vector<uint32_t> ladder_sides_;   // their planes only the infected climb

    // Uniform grid over brush AABBs: cell -> list of brush indices.
    float cell_ = 256.f, per_cell_ = 1.f / 256.f;
    float origin_[3] = {0, 0, 0};
    int dims_[3] = {0, 0, 0};
    std::vector<uint32_t> cell_start_;  // size cells + 1
    std::vector<uint32_t> cell_items_;
    // v0.49: per thread slot (thread_slot.h), so workers can trace at the same time.
    mutable std::vector<uint32_t> stamp_[par::kSlots];  // per brush: last trace id that tested it
    mutable uint32_t trace_id_[par::kSlots] = {};
    mutable uint32_t last_tests_[par::kSlots] = {};
    mutable uint32_t swept_[par::kSlots][4] = {};
    mutable std::vector<uint32_t> met_[par::kSlots];  // v1.0.6 what a walk or a sweep near by tested
    mutable Place places_[par::kSlots][kPlaces];
    mutable uint32_t place_clock_[par::kSlots] = {};
    std::vector<bool> wide_;  // v1.0.6 per brush: a plane along an axis lies outside its bounds
    bool reference_ = false;
    struct Box {
        vmapfmt::Plane planes[12];  // its sides, and for a turned one those of the box round it
        uint32_t plane_count = 6;
        float mn[3], mx[3];
        uint32_t contents;
        bool enabled;
        uint32_t trigger = 0;  // v0.53.5: nonzero: a trigger volume of this kind, never solid
    };
    std::vector<Box> boxes_;  // v0.53.4
    struct Clip : vteamfmt::Brush { bool on = true; };  // v1.1.0
    std::vector<Clip> clips_;
    std::vector<vmapfmt::Plane> clip_planes_;
    std::vector<vteamfmt::Box> charge_boxes_;
    void trace_clips(const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
};

}  // namespace coll
