// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the rescue closets (game/rescue.h) in the running game: the map's places and their doors when a round begins,
// and on the host, each frame, how the team stands for the rule. What it decides goes to the players as net::ClosetMsg;
// main.cpp carries it out.
#pragma once

#include <vector>

#include "../game/entities.h"
#include "../game/navmesh.h"
#include "../game/player.h"
#include "../game/rescue.h"
#include "spawning.h"
#include "survivor_bots.h"

namespace demo {

class RescueClosets {
public:
    // A round begins, its entities stand and the ways are known (Spawning::prepare). The doors that are shut now are
    // rescue doors. `allowed`: the mode has rescues; without them the places are gone at once ([Bin] 0x102cf920).
    void start(ent::System& ents, navm::NavMesh& nav, bool allowed);
    void clear();

    struct Frame {
        const Spawning* spawning = nullptr;
        const Spawning::Scene* scene = nullptr;
        const SurvivorBots* bots = nullptr;
        const player::Player* self = nullptr;
        bool allowed = true, left_start = false;
    };
    // The host's step, after the director's. What happened is added to *out.
    void update(float dt, const Frame& f, std::vector<rescue::Event>* out);
    const rescue::Spot& spot(int i) const { return closets_.spots()[static_cast<size_t>(i)]; }
    int count() const { return static_cast<int>(closets_.spots().size()); }

    // Who waits and where, for the bots.
    int trapped(SurvivorBots::Context::Trapped* out, int most) const;

    // The rule's number of a survivor: 0 the player, 1 + b bot b. Ours elsewhere: -1 the player, 0.. a bot.
    static int number(int who) { return who + 1; }
    static int who(int number) { return number == rescue::kNobody ? kNobody : number - 1; }
    static constexpr int kNobody = -100;

    // For a test's round: the dead have been dead for long enough, and the director looks now.
    void hurry();

private:
    rescue::Closets closets_;
    float dead_for_[1 + SurvivorBots::kMax] = {};
};

}  // namespace demo
