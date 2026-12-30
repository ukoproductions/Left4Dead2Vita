// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 where the director's infected appear and disappear, on the host: the rules of game/director,
// game/area_state, game/mob_areas and game/wanderers put to work on the app's map, survivors and crowd.
//
// A round: prepare() works out the map's way (regions, goal, flow, route) once the ladders and lifts
// are known; start() deals out the wanderers and marks the threats; step() runs every frame after the
// director's: what the survivors see, the threats that came near, wanderers, the mob, a special
// infected, a Tank or a Witch, and what may go again.
#pragma once

#include <stdint.h>

#include <functional>

#include "../game/area_state.h"
#include "../game/collision.h"
#include "../game/director.h"
#include "../game/entities.h"
#include "../game/mob_areas.h"
#include "../game/navmesh.h"
#include "../game/player.h"
#include "../game/wanderers.h"
#include "../platform/file.h"
#include "infected_crowd.h"

namespace demo {

class Spawning {
public:
    ~Spawning() { unload(); }
    // A map's visibility file (vvis_format.h); without one it is guessed by line tests. [Ours] up to 4 MB
    // is kept in memory (no reads from the card in play). A larger one (c14m1's 10 MB) stays on the
    // card: a list, at most 1.4 KB, is read when a survivor steps into another area.
    static constexpr size_t kKeepWhole = 4u << 20;
    void load(const char* vvis_path, uint32_t nav_size, const navm::NavMesh& nav);
    void unload();

    // The mesh as this round's entities make it: the marks they put on it, the way from `feet` to the
    // map's end and how far along it every area is.
    void prepare(navm::NavMesh* nav, ent::System& ents, const coll::World& world, const char* map, const float feet[3]);
    // More of the map's marking volumes, when an input asks for them later in the round.
    void apply_regions(navm::NavMesh* nav, ent::System& ents, const coll::World& world);
    // v0.67.0 the map's walk blockers as they are now (ent::System::take_nav_blockers). Where one of them bars the way to
    // the end, remeasure measures it anew a while later, asked every frame. True: it just did.
    void set_blockers(navm::NavMesh* nav, const std::vector<float>& boxes);
    bool remeasure(navm::NavMesh* nav, float dt);

    struct Scene {
        InfectedCrowd* crowd;
        const coll::World* world;
        navm::NavMesh* nav;
        ent::System* ents;
        director::Director* dir;
    };
    // `coop`: the mode is based on co-op; `threats`: Witches and Tanks wait along the way (not in the
    // modes based on versus, whose director plans them).
    void start(const Scene& s, bool coop, bool threats, uint32_t seed);

    // A survivor this frame, by its slot (0 the player, 1 + b bot b); null: nobody there.
    void set_survivor(int slot, const player::Player* p, const navm::NavMesh& nav);
    void set_survivors(int n) { team_.n = n < areas::kMaxSlots ? n : areas::kMaxSlots; }
    const areas::Team& team() const { return team_; }
    // [Bin] (0x10349cb0) every half second each survivor looks for an infected that is up and near: it
    // keeps its intensity from falling, and counts as an enemy seen.
    void look_out(int slot, player::Player* p, const Scene& s, float dt);
    // What the director wants to know of where they are. Returns the slot of the one furthest on, -1: not known.
    int tell(director::Events* ev, const navm::NavMesh& nav) const;

    struct Did {
        int mob = 0, wanderers = 0, gone = 0;
        bool tank = false;  // a Tank came
    };
    Did step(const Scene& s, const director::Orders& o, float fog_end, bool left_start, float dt);

    const areas::State& state() const { return state_; }
    const uint8_t* light() const { return sights_.light(); }  // v0.66.3 each area's brightness, 255 = 1; null: not known
    const wander::Population& population() const { return population_; }
    uint8_t take_vistas() { return state_.take_vistas(); }  // the survivors before whom much of the map opened up
    // v1.0.6 [Bin] 0x1028fa60: does a survivor see `p`, a point in `area` (which way they look, the fog, how far one
    // sees in that area, and what stands between)?
    bool watched(const Scene& s, const float p[3], int area, float most = 0) const;  // `most` v1.0.6: from less far away
    // Can anything in area `to` be seen from anywhere in area `from`? -1: this map has no list of that.
    int in_sight(int from, int to);

private:
    struct Ctx {  // what the rules' questions about a place need
        const Scene* s;
        bool mob;
    };
    areas::Host host(Ctx* c) const;
    bool at_flow(const Scene& s, const areas::Host& h, float flow, float at[3], int* area) const;
    plat::FileData file_;
    plat::FileAt on_card_;
    areas::Sights sights_;
    areas::State state_;
    areas::Team team_;
    mobarea::Places places_;
    wander::Population population_;
    uint32_t rng_ = 1;
    float remeasure_in_ = -1.f;  // v0.67.0 seconds; below 0: nothing to measure
    float now_ = 0;
    float look_in_[areas::kMaxSlots] = {};
    float lines_in_ = 0;       // (without a visibility file)
    int area_turn_ = 0;        // whose area is looked up this frame
    bool first_ = true, threats_ = false, visible_file_ = false;
    int seen_from_ = -1;       // the area whose list in_sight() keeps
    std::vector<uint32_t> seen_;
    const coll::World* world_ = nullptr;
    const navm::NavMesh* nav_ = nullptr;
};

}  // namespace demo
