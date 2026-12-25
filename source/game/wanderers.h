// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the infected that wander about a map before anyone is there, and the places where a Witch or
// a Tank waits. A clean-room version of server.dll's TerrorNavMesh (PlaceWanderingPopulation
// 0x1035f480, MaintainWanderingPopulation 0x102f0ba0, the area's share 0x102ef010, the threat areas)
// and of the director's threats (0x10274ce0). [Bin] unless marked:
//
// - When a round starts, the length of the map's main route (navmesh.h) times z_wandering_density
//   0.03 infected are dealt out, each to any area of the mesh, all as likely whatever their size: not
//   to CROUCH, JUMP, TANK_ONLY or MOB_ONLY parts, blocked ones, EMPTY areas, the start, saferooms and
//   rescue closets, nor to areas not joined to the start.
// - They are put down when their area is in a survivor's active set (area_state.h) and nobody has any
//   sight of it: those of newly reached areas soon after, and each second those of the next survivor's
//   whole set. A point that turns out to be in a survivor's view clears the area: its infected are
//   gone for good. One that finds no room moves on to a neighbouring area.
// - Not while an event runs, in survival, or when the director allows no wanderers; never more than
//   CommonLimit.
// - Threat areas: along the main route, the first one 2 * ZombieSpawnRange and up to 5000 from the
//   start, then 4000..6000 apart (director_threat_min/max_separation 5000, in co-op 0.8..1 and 1..1.2
//   of it), at most about four (director_max_threat_areas). When one enters an active set the director
//   deals a card (director.h); the Witch or Tank goes to the first area on the way on from there where
//   nobody would see it.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <vector>

#include "area_state.h"
#include "mob_areas.h"
#include "navmesh.h"

namespace wander {

constexpr float kDensity = 0.03f;          // z_wandering_density
constexpr float kEnteredEvery = 0.1f;      // (3 ticks)
constexpr float kSweepEvery = 1.f;
constexpr int kMostAreas = 100;            // worked on in one pass
constexpr int kAreasAFrame = 4;            // [Ours] ... of them in one frame

bool valid(const navm::NavMesh& nav, int a);  // may wanderers be dealt to it

class Population {
public:
    // A round starts: deals them out. `st` must have been reset. Returns how many there are.
    int place(const navm::NavMesh& nav, areas::State* st, float density, uint32_t* rng);
    // Every frame. `on`: they may appear now (no event, not survival, wanderers allowed); `room`: how
    // many more commons there may be; `all`: a pass over a survivor's whole set now. Returns how many
    // were put down.
    int step(const navm::NavMesh& nav, areas::State* st, const areas::Team& team, bool on, int room, bool in_fog, float now, uint32_t* rng,
             const areas::Host& host, bool all = false);
    int total() const { return total_; }   // as dealt out
    int left(const areas::State& st, const navm::NavMesh& nav) const;

private:
    int pass(int most, const navm::NavMesh& nav, areas::State* st, const areas::Team& team, int room, bool in_fog, uint32_t* rng,
             const areas::Host& host);
    int total_ = 0, turn_ = 0;
    std::vector<int> work_;    // the areas of the pass going on, from at_ on; worked_ of them had infected
    size_t at_ = 0;
    int worked_ = 0;
    float entered_at_ = 0, sweep_at_ = 0;
};

// Where the map's threats wait: marks areas along the route kNavThreat (and takes the last round's
// marks off). Returns how many. `coop`: the mode is based on co-op.
int mark_threats(navm::NavMesh* nav, bool coop, float spawn_range, uint32_t* rng);

// [Bin] where the threat of an area goes: on from it towards the goal, up to 100 areas, the first that
// is big enough and where nobody would see the box; there, or at a random point of it where the hull
// fits. A Tank without room goes wherever a special infected would. False: nowhere.
bool threat_place(const navm::NavMesh& nav, areas::State* st, const areas::Team& team, const mobarea::Ask& ask, mobarea::Places* places,
                  special::Class c, int from, float now, uint32_t* rng, const areas::Host& host, float at[3], int* area);
// [Bin] a Witch keeps the wanderers away: the areas within 500 (director_threat_clear_radius) of her
// are cleared.
void clear_around(const navm::NavMesh& nav, areas::State* st, int area, const float at[3], float radius = 500.f);

}  // namespace wander
