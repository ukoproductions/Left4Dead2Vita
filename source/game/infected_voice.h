// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 [Bin] what the common infected say, and when (server.dll: the behaviours InfectedWander
// 0x104198f0, InfectedAlert 0x1040ef30, InfectedAttack 0x10412470, ChaseVictim 0x10412910, PunchVictim
// 0x10413530, InfectedBurn 0x10414c70, InfectedShoved 0x1040ebd0, InfectedDying 0x104165c0, and the
// body's OnInjured 0x103f52d0). [Data] the lines are "Zombie...." in scripts/game_sounds_infected_common.txt.
//
// Each infected has one mouth. A line that is not urgent is only said when 1 to 2 s have passed since the
// last one (0x104004c0); each behaviour asks for its own line again and again, at its own pace. All of
// them play on one channel, so a new line cuts the last one off.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stdint.h>

#include "infected.h"

namespace ivoice {

struct Voice {
    float free_in = 0;   // until a line that is not urgent may be said
    float next_in = 0;   // until the behaviour's next one
    float shot_in = 0;   // until "Zombie.Shot" again
    infected::Mood was = infected::Mood::Calm;
    bool begun = false, enraged = false, burned = false, dead = false, shoved = false;
};

// What the infected is about this frame.
struct Now {
    infected::Mood mood = infected::Mood::Calm;
    bool sees = false;       // the survivor it is after
    bool shoved = false;     // it staggers from a shove
    bool burning = false;    // it runs on fire
    bool dead = false;       // (one that runs on fire is dead already)
    bool head_shot = false;  // killed by a hit to the head
    bool music = false;      // the music picked it: one of the three nearest attackers (music::Player::raging)
};

// The line to say this frame, or null. `rnd(lo, hi)`: a random number between them.
template <class Random>
const char* step(Voice& v, const Now& n, float dt, Random&& rnd) {
    using infected::Mood;
    v.free_in -= dt;
    v.next_in -= dt;
    v.shot_in -= dt;
    auto say = [&](const char* line, bool urgent) -> const char* {
        if (!urgent && v.free_in > 0) return nullptr;
        v.free_in = rnd(1.f, 2.f);
        return line;
    };
    if (n.burning) {
        const char* line = nullptr;
        if (!v.burned) v.burned = true, v.next_in = 0;
        if (v.next_in <= 0) {
            line = say("Zombie.IgniteScream", true);
            v.next_in = rnd(1.f, 3.f);
        }
        return line;
    }
    if (n.dead) {
        if (v.dead) return nullptr;
        v.dead = true;
        return v.burned ? nullptr : n.head_shot ? "Zombie.HeadlessCough" : "Zombie.Die";
    }
    if (n.shoved) {
        const bool again = v.shoved;
        v.shoved = true;
        return again ? nullptr : say("Zombie.Shoved", true);
    }
    v.shoved = false;
    const Mood m = n.mood;
    const bool calm = m == Mood::Calm || m == Mood::Resting, was_calm = v.was == Mood::Calm || v.was == Mood::Resting;
    const char* line = nullptr;
    if (!v.begun || m != v.was) {
        const bool first = !v.begun;
        v.begun = true;
        if (calm) {
            if (first || !was_calm) v.next_in = rnd(0.f, 6.f);
            v.enraged = false;
        } else if (m == Mood::Alert) {
            v.next_in = rnd(2.f, 4.f);
            v.enraged = false;
            if (!first) line = "Zombie.BecomeAlert";  // straight out, whatever it said before
        } else {
            v.next_in = 0;
            if (!v.enraged) line = say("Zombie.BecomeEnraged", true);
            v.enraged = true;
        }
        v.was = m;
        if (line) return line;
    }
    if (v.next_in <= 0) {
        if (calm) {
            line = say(m == Mood::Resting ? "Zombie.Sleeping" : "Zombie.Wander", false);
            v.next_in = rnd(4.f, 6.f);
        } else if (m == Mood::Alert) {
            line = say("Zombie.Alert", false);
            v.next_in = rnd(2.f, 4.f);
        } else {
            line = say(m == Mood::Punching || n.sees ? "Zombie.RageAtVictim" : "Zombie.Rage", false);
            v.next_in = rnd(1.f, 2.f);
        }
    }
    if (!line && n.music) line = say("Zombie.RageAtVictim", false);
    return line;
}

// It was hit, but not by fire: "Zombie.Shot", every z_vocalize_shot_interval (0.5 s) at most.
inline const char* shot(Voice& v) {
    if (v.dead || v.burned || v.shot_in > 0) return nullptr;
    v.shot_in = 0.5f;
    return "Zombie.Shot";
}

}  // namespace ivoice
