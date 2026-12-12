// Task 14e: navigation-mesh queries and pathfinding over a .vnav (the game's own .nav areas,
// cropped to the region). Platform-independent; host-tested. See
// docs/SPEC_infected_behaviour.md section 2.
#pragma once

#include "thread_slot.h"

#include <stdint.h>
#include <string.h>

#include <vector>

#include "vnav_reader.h"

namespace navm {

constexpr int kMaxPathPoints = 48;

// L4D spawn attributes, the extra 4 bytes per area in L4D2's .nav (VnavArea::l4d2_flags). Bit
// values [Data]: checked on c1m1 (PLAYER_START covers the start room, CHECKPOINT both
// saferooms); names and meaning from Valve's L4D nav-editing documentation.
enum SpawnAttr : uint32_t {
    kNavEmpty = 0x2,          // no wandering infected here
    kNavBattlestation = 0x20, // v0.48: where survivors make a stand
    kNavFinale = 0x40,        // v0.48: a finale's arena ([Bin] the bots' battle-station test reads 0x40 as FINALE)
    kNavPlayerStart = 0x80,   // the survivors' start
    kNavBattlefield = 0x100,  // v0.48: a crescendo event's arena ([Bin] the same test, 0x100)
    kNavCheckpoint = 0x800,   // a saferoom
    kNavNoMobs = 0x2000,      // no mobs spawn here
    kNavThreat = 0x4000,      // where the director may place a threat (Witch, Tank)
    kNavRescueVehicle = 0x8000,  // v0.48: where a finale's rescue arrives
    kNavNoThreat = 0x80000,   // v0.51.3 [Bin] NOTHREAT (server.dll's attribute name table)
};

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
    uint32_t spawn_attr(int i) const { return view_.areas[i].l4d2_flags; }
    // v0.43: the area's place name ("" if none or an older file) and the mesh's region name
    // (the .nav's L4D2 header string, e.g. "c1streets"). Population sets go by these.
    const char* place(int i) const {
        if (!view_.area_places || i < 0 || static_cast<uint32_t>(i) >= area_count()) return "";
        return name_at(view_.area_places[i]);
    }
    const char* region() const { return view_.place_names ? view_.place_names : ""; }
    const char* name_at(uint32_t k) const {
        if (!view_.place_names || k == 0) return "";
        uint32_t o = 0;
        for (uint32_t n = 0; n < k && o < view_.place_names_size; ++n) o += static_cast<uint32_t>(strlen(view_.place_names + o)) + 1;
        return o < view_.place_names_size ? view_.place_names + o : "";
    }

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
    // unreachable. A path through more than kMaxPathPoints areas ends at its last portal short of
    // the goal (the caller paths again from there).
    bool find_path(const float from[3], const float to[3], float max_step, float hull_radius, Path* out,
                   float max_climb = 0.f) const;

    // Flow: walking distance along the mesh from the map's start (the director's measure of
    // progress [Obs], here the area-centre graph distance from `start`, steps of any height
    // allowed). Areas not reached get -1. Call once per map.
    void compute_flow(int start);
    float flow(int a) const { return a >= 0 && static_cast<size_t>(a) < flow_.size() ? flow_[static_cast<size_t>(a)] : -1.f; }
    float max_flow() const { return max_flow_; }

    // Stats of the last find_path (for the overlay / tests).
    uint32_t last_expanded() const { return scratch_[par::slot()].last_expanded; }

private:
    // Shared edge between areas a and b (b lies in direction `dir` from a): segment endpoints.
    bool portal(int a, int b, uint32_t dir, float p0[3], float p1[3]) const;
    vnavfmt::VnavView view_;
    // Uniform XY grid of area lists for find_area.
    float cell_ = 128.f, gx0_ = 0, gy0_ = 0;
    int gw_ = 0, gh_ = 0;
    std::vector<uint32_t> grid_start_, grid_items_;
    // A* scratch, sized to the area count. v0.49: one set per thread slot (thread_slot.h), so
    // workers can search at the same time.
    struct Scratch {
        std::vector<float> g, f;
        std::vector<int32_t> parent;
        std::vector<uint32_t> stamp;
        std::vector<int32_t> heap;
        std::vector<int> chain;
        uint32_t search = 0;
        uint32_t last_expanded = 0;
    };
    mutable Scratch scratch_[par::kSlots];
    std::vector<float> flow_;
    float max_flow_ = 0;
};

}  // namespace navm
