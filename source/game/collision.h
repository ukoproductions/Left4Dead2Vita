// Box-sweep collision against the convex brushes of a .vmap (Source CONTENTS_* bits, planes
// including bevels). Platform-independent: used by the Vita viewer and the host tests.
//
// Method (as in the Quake/Source "trace through brush" family): for an axis-aligned box
// [mins, maxs] around the moving origin, each brush plane is pushed out by the box's support
// distance, then the swept origin segment is clipped against the brush's half-spaces.
// Bevel planes in the data make box corners stop correctly at brush edges.
#pragma once

#include "thread_slot.h"

#include <stdint.h>

#include <vector>

#include "vmap_reader.h"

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
    // v0.53.4: boxes made at run time (the game scripts' env_physics_blocker, anv_mapfixes'
    // clips), world-space, with the contents they block. Returns its index.
    int add_box(const float mn[3], const float mx[3], uint32_t contents, bool enabled);
    void set_box_enabled(int i, bool on);
    void clear_boxes() { boxes_.clear(); }
    // v0.53.5: trigger volumes made by scripts (not solid to any trace), e.g. trigger_auto_crouch.
    int add_trigger(const float mn[3], const float mx[3], uint32_t kind);
    bool in_trigger(const float p[3], uint32_t kind) const;
    uint32_t box_count() const { return static_cast<uint32_t>(boxes_.size()); }
    // Does a box at `pos` overlap any brush of model m (at its offset), whatever their
    // contents? For trigger volumes.
    bool box_in_model(uint32_t m, const float pos[3], const float mins[3], const float maxs[3]) const;
    // Sweep against model m's brushes only, whatever their contents (use traces).
    void trace_model(uint32_t m, const float start[3], const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
    // Current world bounds of model m's brushes.
    void model_bounds(uint32_t m, float mn[3], float mx[3]) const;
    uint32_t model_contents(uint32_t m) const;  // v0.62.8 of all its brushes
    // Number of brush tests done by the last trace (broadphase effectiveness, for stats).
    uint32_t last_tests() const { return last_tests_[par::slot()]; }

private:
    void trace_brush(uint32_t b, const float start[3], const float end[3], const float mins[3], const float maxs[3],
                     Trace* tr) const;
    // The same against explicit planes (a moved model's world-space copy).
    void trace_planes(const vmapfmt::Plane* planes, uint32_t count, uint32_t contents, uint32_t brush, const float start[3],
                      const float end[3], const float mins[3], const float maxs[3], Trace* tr) const;
    void trace_moved(uint32_t m, const float start[3], const float end[3], const float mins[3], const float maxs[3], uint32_t mask,
                     bool any_contents, Trace* tr) const;

    struct Model {
        uint32_t first = 0, count = 0;
        float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};  // spawn bounds of its brushes
        bool solid = true, trigger = false, moved = false;
        // While moved: world-space planes (brush by brush, same order) and bounds.
        std::vector<vmapfmt::Plane> planes;
        std::vector<uint32_t> first_plane;  // per brush, into planes
        std::vector<float> bmn, bmx;        // per brush, 3 floats each
        float wmn[3] = {0, 0, 0}, wmx[3] = {0, 0, 0};
    };
    std::vector<Model> models_;
    std::vector<int> model_of_;        // per brush: model index or -1
    std::vector<uint32_t> moving_;     // solid models that have left their spawn position

    const vmapfmt::CollisionBrush* brushes_ = nullptr;
    const vmapfmt::Plane* planes_ = nullptr;
    uint32_t brush_count_ = 0;

    // Uniform grid over brush AABBs: cell -> list of brush indices.
    float cell_ = 256.f;
    float origin_[3] = {0, 0, 0};
    int dims_[3] = {0, 0, 0};
    std::vector<uint32_t> cell_start_;  // size cells + 1
    std::vector<uint32_t> cell_items_;
    // v0.49: per thread slot (thread_slot.h), so workers can trace at the same time.
    mutable std::vector<uint32_t> stamp_[par::kSlots];  // per brush: last trace id that tested it
    mutable uint32_t trace_id_[par::kSlots] = {};
    mutable uint32_t last_tests_[par::kSlots] = {};
    struct Box {
        vmapfmt::Plane planes[6];
        float mn[3], mx[3];
        uint32_t contents;
        bool enabled;
        uint32_t trigger = 0;  // v0.53.5: nonzero: a trigger volume of this kind, never solid
    };
    std::vector<Box> boxes_;  // v0.53.4
};

}  // namespace coll
