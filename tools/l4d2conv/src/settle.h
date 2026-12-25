// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.62.9: where a physics prop comes to rest. In the game an awake prop_physics falls, tips over
// and lies down in the first moments of a map. [Ours] a small rigid-body solver (not VPhysics
// itself) does that here, once, so the map holds each prop the way it ends up.
#pragma once
#include <vector>

#include "phy.h"
#include "vmf_stats.h"
#include "vmf.h"

namespace settle {

struct Convex {
    std::vector<phy::Plane> planes;  // outward
    vmf::Bounds bounds;
    bool debris = false;  // a SF_PHYSPROP_DEBRIS prop: other debris falls through it
    std::vector<vmf::Vec3> corners;
};
struct Tri {
    vmf::Vec3 p[3];
};
// What props rest on: solid brushes, solid props and displacement triangles.
struct World {
    std::vector<Convex> convex;
    std::vector<Tri> tris;
    // A convex solid; its corners are worked out from the planes if not given.
    void add(std::vector<phy::Plane> planes, bool debris = false, const std::vector<vmf::Vec3>* corners = nullptr);
};

struct Body {
    struct Piece {
        std::vector<vmf::Vec3> points;   // corners, and points along long edges (model space)
        std::vector<phy::Plane> planes;  // model space
    };
    std::vector<Piece> pieces;
    vmf::Vec3 center;                // of mass (the pieces, evenly filled)
    double inertia[3][3] = {};       // about it, for a mass of 1
    double radius = 0;
};
bool make_body(const phy::Collision& c, Body* out);

enum class Result {
    Rested,    // lies still at the new place
    Embedded,  // placed deep inside something: left alone
    Fell,      // nothing below: left alone
    Restless,  // still moving after the time limit: left where it got to
};
// Moves (rot, origin) to where the body comes to rest. `debris`: it is debris itself.
Result settle(const World& w, const Body& b, bool debris, double rot[3][3], vmf::Vec3* origin);

}  // namespace settle
