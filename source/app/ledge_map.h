// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0 what the rules of hanging from ledges (game/ledge.h) ask of the map, answered by its
// entities: for the player's survivor and for the bots alike.
#pragma once

#include "../game/entities.h"
#include "../game/ledge.h"
#include "../game/player.h"

namespace demo {

struct LedgeMap {
    const ent::System* ents = nullptr;
    const coll::World* world = nullptr;
    const navm::NavMesh* nav = nullptr;

    // For survivor `character` ([Bin] its number) with `p`'s body. `standing`: the team's on their
    // feet, this one counted; `able`: nothing but a tongue or a Jockey has it, and its hands are
    // free. Keep this object while the result is used.
    ledge::Env env(const player::Player& p, int character, int standing, bool able) {
        ledge::Env e;
        e.nav = nav;
        e.ctx = this;
        e.holds = [](void* c, int model) { return static_cast<LedgeMap*>(c)->ents->can_hang_from(model); };
        // Whatever moves or turns has other bounds.
        e.placed = [](void* c, int model, float at[6]) {
            static_cast<LedgeMap*>(c)->world->model_bounds(static_cast<uint32_t>(model), at, at + 3);
            return true;
        };
        e.standing = standing;
        e.able = able;
        e.enabled = !ents->no_ledges_here(p.mv.pos, p.mp.hull_mins, p.mp.hull_maxs);
        e.raise = character == 1 ? 8.f : character == 3 ? 3.f : 0.f;  // [Bin] Rochelle, Ellis
        return e;
    }
};

}  // namespace demo
