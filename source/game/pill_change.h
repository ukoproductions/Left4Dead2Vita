// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 The medicine that lies ahead becomes what the team needs.
//
// [Bin] server.dll 0x10281559, every 5 seconds in the modes based on co-op (director_convert_pills 1), but not on Expert
// and not when a mutation's script says cm_AllowPillConversion 0 (0x10275a00).
//
// What is needed (0x1027d360, 0x1027cbf0), over the living survivors: a first aid kit for each one below 50 health
// (director_convert_pills_critical_health; when down, what is left of that counts) who has none, one less for each one
// above it who has one; and a defibrillator once somebody is on the last life and nobody has one.
//
// All first aid kits, pills, adrenaline shots and defibrillators of the map (0x1027fbb0, once a round) are gone through in
// the order in which they lie on the way (0x10280860). One 500 units behind the survivor farthest along is done with for
// good; one more than 2000 ahead of it ends the round through them. A defibrillator that lies there is the one that was
// wanted, a kit one of those needed. Pills or a shot that a survivor sees from less than 1000 units away stay what they
// are for good; others become a kit, as long as one is needed, else a defibrillator.
#pragma once

#include <functional>
#include <vector>

namespace pills {

constexpr float kEvery = 5.f, kBehind = 500.f, kAhead = 2000.f, kSeen = 1000.f;
constexpr float kCritical = 50.f;

struct One {
    bool alive = false;  // down too
    float health = 0;    // its own, without the temporary; when down what is left of that
    bool kit = false, defibrillator = false, last_life = false;
};
struct Needs {
    int kits = 0;
    bool defibrillator = false;
};
Needs needs(const One* team, int n);

enum class Is : unsigned char { Gone, Pills, Kit, Defibrillator };  // Pills: or a shot
struct Thing {
    int item = -1;
    float flow = 0;
    bool done = false;
};
struct World {
    std::function<Is(int item)> is;
    std::function<bool(int item)> seen;           // by a survivor who looks at it, from less than kSeen away
    std::function<void(int item, Is to)> become;  // Kit or Defibrillator
};

class Change {
public:
    void start(std::vector<Thing> medicine);  // a new round
    // `leader`: how far along the survivor farthest along is.
    void step(float dt, float leader, const One* team, int n, const World& w);
    size_t left() const;  // how many are not done with

private:
    std::vector<Thing> things_;
    float wait_ = 0;
};

}  // namespace pills
