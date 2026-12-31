// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the survivors' outlines through walls (game/survivor_glow.h), for the one whose view the picture shows: the
// teammates, the survivors of The Passing, one's own body while one watches the others, and the special infected that
// have hold of a teammate or stand in a jar's bile.
#pragma once

#include <stdint.h>

#include "../game/collision.h"
#include "../game/music.h"
#include "../game/survivor_glow.h"
#include "../render/character_renderer.h"
#include "infected_crowd.h"
#include "survivor_bots.h"

namespace demo {

class TeamGlow {
public:
    static constexpr int kTeam = InfectedCrowd::kSurvivors;  // 0 the player, 1.. the others
    static constexpr int kGuests = 4;                        // the L4D1 survivors
    bool init() { return renderer_.init(); }
    void reset();  // a new map
    void rest();   // nothing glows now
    // [Bin] the survivor's input SetGlowEnabled (m_bSurvivorGlowEnabled).
    void enable(int who, bool guest, bool on) { (guest ? guest_on_ : team_on_)[who < 0 || who >= kTeam ? 0 : who] = on; }

    struct Frame {
        sglow::Looker by;
        int whose = 0;  // whose view it is, a number of the team
        float dt = 0;
        const SurvivorBots *bots = nullptr, *guests = nullptr;
        InfectedCrowd* crowd = nullptr;
        const coll::World* world = nullptr;
        const player::Player* self = nullptr;
        const music::Fate* fate = nullptr;  // the team's, by number: who holds them, whether they are covered in bile
        int team = 1;                       // how many
        // v1.1.0 one of the infected looks: how loud each survivor is (noise::Level::outline), and which infected that one is.
        const float* loud = nullptr;
        uint32_t own = 0;
        float now = 0;
    };
    void update(const Frame& f);
    // After all of the world and before the weapon in the hands. `eye`: where the picture is taken from.
    void draw(const rmath::Mat4& vp, const Frame& f, render::CharacterDrawStats* stats);
    int shown() const { return shown_; }

private:
    // The special that has hold of survivor `who` and shows itself by it, -1 none. On a joined player's Vita, which knows
    // what holds somebody but not which one: the nearest of that kind.
    static int holder(const InfectedCrowd& c, int who, const music::Fate& f);

    render::CharacterRenderer renderer_;
    sglow::Glow team_[kTeam], guest_[kGuests];
    float team_rgb_[kTeam][3] = {}, guest_rgb_[kGuests][3] = {};
    bool team_on_[kTeam], guest_on_[kTeam];
    struct Special {
        int agent = -1;
        float rgb[3] = {0, 0, 0};
    };
    Special special_[8];
    struct Fellow {                          // for one of the infected: the others
        uint32_t uid = 0;
        sglow::Glow glow;
    };
    Fellow fellow_[8];
    int specials_ = 0, shown_ = 0;
};

}  // namespace demo
