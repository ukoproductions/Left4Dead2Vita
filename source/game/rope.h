// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The maps' ropes and cables (move_rope, keyframe_rope).
//
// [SDK] CRopeKeyframe (rope.cpp): a rope goes from its entity to the one its NextKey names; what its keys mean, how many
// nodes it has, which end hangs free. CBaseRopePhysics (rope_physics.cpp, simple_physics.cpp): the nodes fall in steps of a
// fiftieth of a second, keep 0.98 of their speed, and three times a step whatever is longer than a link is drawn together.
// [Bin] client.dll 0x100913f0 (how it begins: straight, then five seconds at once), 0x10090870 (gravity, wind, a shock),
// 0x10091250 (when it is at rest), 0x10091b40 (its gusts), 0x10092400 (its curve, its width and its texture).
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "collision.h"
#include "wind.h"

namespace rope {

constexpr int kMaxNodes = 10;
constexpr float kStep = 1.f / 50.f;
constexpr float kGravity = 1500.f;
constexpr float kWindReach = 1000.f;  // rope_wind_dist

struct Def {
    int slack = 0;
    float width = 2.f, texture_scale = 4.f;
    int nodes = 5, subdiv = 2;
    bool dangling = false, breakable = false, collide = false, resize = false, wind = true;
    std::string material;  // "cable/cable"
};
// What its keys say; `key` gives a key's text, "" for none.
Def def_of(const std::function<std::string(const char*)>& key, uint32_t spawnflags);

struct Rope {
    Def def;
    int ends[2] = {-1, -1};       // the entities it goes between; the second -1: none
    bool held[2] = {true, true};  // Break lets go of one
    bool lives = true;            // [SDK] without a second end it hangs only when it may dangle: else there is none
    int length = 0;               // RopeLength
    float at[2][3] = {};          // where the ends are
    float pos[kMaxNodes][3] = {}, was[kMaxNodes][3] = {}, seen[kMaxNodes][3] = {};
    float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};  // around `seen`
    int still = 0;       // so many more frames it moves at least; 0: at rest
    uint32_t touching = 0;  // the nodes that lie on something
    float shock[3] = {0, 0, 0};
    float gust[3] = {0, 0, 0}, gust_t = 0, gust_for = 0, gust_next = 0;
    float time = 0;      // since the last step
    uint32_t version = 1;  // another one whenever `seen` is
    float link() const;  // the length of one link: whole units, below nothing for a taut one
    float hangs() const { return static_cast<float>(length + def.slack - 100); }
};

class Ropes {
public:
    void clear();
    // A rope from `a` to `b` (null: it has no second end). Returns its number.
    int add(const Def& d, int from, int to, const float a[3], const float* b);
    int count() const { return static_cast<int>(ropes_.size()); }
    const Rope& operator[](int i) const { return ropes_[static_cast<size_t>(i)]; }
    Rope& edit(int i) { return ropes_[static_cast<size_t>(i)]; }
    // [Bin] five seconds at once: how it hangs when the map begins. (Different ropes may do so on different threads.)
    void hang(int i, const coll::World* w);
    // Where an end is now.
    void end_at(int i, int end, const float p[3]);
    void let_go(int i, int end);
    void shake(const float at[3], float radius, float strength);  // [SDK] ShakeRope
    // Everything that moves, for a frame. `eyes`: whoever looks; within reach of one the wind has a rope.
    // `which`: those with Collide need the world and are left to the thread that owns it.
    enum class Which { All, Free, Colliding };
    void update(float dt, const float (*eyes)[3], int eye_count, const wind::Wind* winds, int wind_count, const coll::World* w, Which which = Which::All);
    int moving() const { return moving_; }

private:
    void step(Rope& r, const float force[3], const coll::World* w) const;
    void simulate(Rope& r, float dt, const float* blows, const coll::World* w);
    void look(Rope& r) const;
    std::vector<Rope> ropes_;
    wind::Rng rng_;
    int moving_ = 0;
};

// The rope as it is drawn: a curve through the nodes, subdiv + 1 pieces a link. At most kMaxPoints.
constexpr int kMaxPoints = 9 * 10 + 1;
struct Point {
    float p[3], along[3];  // where, and which way it goes on (not a unit)
    float v;               // along the texture, in texels / its height
    float node;            // for the light: between which nodes
};
int curve(const Rope& r, float texture_height, Point out[kMaxPoints]);

}  // namespace rope
