// Task 14e: navigation-mesh queries and pathfinding over a .vnav (the game's own .nav areas,
// cropped to the region). Platform-independent; host-tested. See
// docs/SPEC_infected_behaviour.md section 2.
#pragma once

#include <stdint.h>

#include <vector>

#include "vnav_reader.h"

namespace navm {

constexpr int kMaxPathPoints = 48;

struct Path {
    float pts[kMaxPathPoints][3];  // waypoints, the last one the goal
    uint8_t climb[kMaxPathPoints] = {};  // 1: reaching this waypoint needs a climb up
    int count = 0;
    int goal_area = -1;
};

class NavMesh {
public:
    // Keeps pointers into the view; the buffer must outlive the mesh.
    void init(const vnavfmt::VnavView& v);
    void clear();
    bool ok() const { return view_.header != nullptr; }
    uint32_t area_count() const { return view_.area_count(); }
    const vnavfmt::VnavArea& area(int i) const { return view_.areas[i]; }

    // Height of area `a`'s surface at (x, y) (bilinear over its corners; clamped inside).
    float height(int a, float x, float y) const;
    // The area under `p` (feet): contains p in XY with surface within 64 below to 32 above p;
    // if none, the nearest area within `max_dist` (XY distance to its rectangle, plus height
    // difference). -1 if none.
    int find_area(const float p[3], float max_dist = 128.f) const;
    // Area index for a random walk target: an area reachable from `from` within about
    // `radius` units of graph distance. `rng` is xorshift32 state.
    int random_reachable(int from, float radius, uint32_t* rng) const;

    // A* from `from` (feet) to `to`. Connections whose step up is more than `max_step` are climbs:
    // used up to `max_climb` (costing extra), and their waypoints are flagged. Returns false if
    // unreachable or the path is longer than kMaxPathPoints areas.
    bool find_path(const float from[3], const float to[3], float max_step, float hull_radius, Path* out,
                   float max_climb = 0.f) const;

    // Flow: walking distance along the mesh from the map's start (the director's measure of
    // progress [Obs], here the area-centre graph distance from `start`, steps of any height
    // allowed). Areas not reached get -1. Call once per map.
    void compute_flow(int start);
    float flow(int a) const { return a >= 0 && static_cast<size_t>(a) < flow_.size() ? flow_[static_cast<size_t>(a)] : -1.f; }
    float max_flow() const { return max_flow_; }

    // Stats of the last find_path (for the overlay / tests).
    uint32_t last_expanded() const { return last_expanded_; }

private:
    // Shared edge between areas a and b (b lies in direction `dir` from a): segment endpoints.
    bool portal(int a, int b, uint32_t dir, float p0[3], float p1[3]) const;
    vnavfmt::VnavView view_;
    // Uniform XY grid of area lists for find_area.
    float cell_ = 128.f, gx0_ = 0, gy0_ = 0;
    int gw_ = 0, gh_ = 0;
    std::vector<uint32_t> grid_start_, grid_items_;
    // A* scratch, sized to the area count.
    mutable std::vector<float> g_;
    mutable std::vector<int32_t> parent_;
    mutable std::vector<uint32_t> stamp_;
    mutable std::vector<int32_t> heap_;
    mutable uint32_t search_ = 0;
    mutable uint32_t last_expanded_ = 0;
    std::vector<float> flow_;
    float max_flow_ = 0;
};

}  // namespace navm
