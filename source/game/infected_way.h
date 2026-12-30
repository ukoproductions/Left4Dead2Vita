// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.6: what a way over the nav mesh costs the infected ([Bin] server.dll InfectedPathCost, 0x103fe500):
// the commons and the Witch as they are bold or timid, the special ones by who might see them there, and all
// of them by how many of their own are in that area already, so that a mob comes by more than one way.
// docs/SPEC_infected_behaviour.md section 2. Platform-independent; host-tested (zombie_loco_test).
#pragma once

#include <stdint.h>

#include "navmesh.h"
#include "special_class.h"

namespace areas {
class State;
}

namespace iway {

struct Cost : navm::NavMesh::Toll {
    const navm::NavMesh* nav = nullptr;
    special::Class cls = special::Class::None;
    float climb = 180.f;               // [SDK] GetMaxJumpHeight: 180, a Tank 200, the other special ones 57
    float bold = 1.f;                  // a common's own taste, 0 to 1 ([Bin] Infected +0x1cf0); the others 1
    bool enraged = true;               // ways kept for a mob are open to it
    const uint8_t* crowd = nullptr;    // how many of the infected are in each area (null: nobody counts)
    const uint8_t* watched = nullptr;  // of each area: 2 a survivor sees it, 1 one might (null: not known)
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const override;
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder) const { return cost(from, to, ladder, ladder ? 0.f : nav->step_up(from, to)); }
    bool can(navm::NavMesh::Can* out) const override;
};

// v1.0.6 [Bin] InfectedFleePathCost (0x104169e0): a way out of the survivors' sight; it never stoops, and climbs only if it must.
struct Away : navm::NavMesh::Toll {
    const navm::NavMesh* nav = nullptr;
    const areas::State* areas = nullptr;  // what the survivors might see (null: not known)
    float climb = 180.f;
    float cost(int from, int to, const navm::NavMesh::LadderLink* ladder, float up) const override;
};

}  // namespace iway
