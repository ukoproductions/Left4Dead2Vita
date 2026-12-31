// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Breakable props' pieces and surface properties (glass shatter).
//
// [Data] A model's .phy ends with a key-value text: "solid { ... "surfaceprop" "glass" }" and,
// for a breakable model, one "break { "model" ... }" block per piece. Keys, defaults and
// meaning are those of [SDK] props_shared.cpp CBreakParser (Alien Swarm era, = L4D2's engine
// branch): health 1, fadetime 20, burst = the caller's default (100 for a breaking prop),
// "motiondisabled" keeps the piece in place.
//
// [Data] scripts/surfaceproperties_manifest.txt lists the surface property files; an entry's
// missing keys come from its "base" and then from "default".
#pragma once

#include <map>
#include <string>
#include <vector>

#include "gamefs.h"
#include "phy.h"
#include "vmf.h"

namespace breakmodels {

struct Piece {
    std::string model;        // "models/....mdl", forward slashes, lower case
    float health = 1.f;
    float fade_time = 20.f;
    float burst = -1.f;       // < 0: the caller's default
    bool motion_disabled = false;
    bool ragdoll = false;     // "ragdoll" pieces (not placed here)
    vmf::Vec3 offset;         // "offset", model space
    std::string placement;    // "placementbone" / "placementattachment" (not supported here)
};

// The break pieces in a .phy's text, in file order.
std::vector<Piece> pieces(const phy::Collision& c);
// The first solid's "surfaceprop" ("" if none).
std::string surfaceprop(const phy::Collision& c);
// v1.1.0 any key of the first solid ("mass"), "" if none.
std::string solid_key(const phy::Collision& c, const char* key);

struct Surface {
    float elasticity = 0.25f;  // [Data] the "default" entry's values, used if even it is missing
    float friction = 0.8f;
    std::string break_sound;   // "break"
    char game_material = 'C';  // v0.50.1: "gamematerial" (the "default" entry's 'C' if none)
    // v0.65.0 the footsteps: "walkleft", "walkright", "runleft", "runright" ("concrete.RunLeft").
    std::string walk_left, walk_right, run_left, run_right;
    // v1.1.0 for what falls and slides: the sounds ("solidmetal.ImpactHard") and what decides between them ([SDK]
    // surfacedata_t; the defaults are the "default" entry's).
    std::string impact_soft, impact_hard, scrape;
    float density = 2000.f, hardness = 1.f, hard_threshold = 0.5f, hard_speed = 0.f;
};

class Surfaces {
public:
    // Loads the manifest's files (later files override earlier entries).
    bool load(const gamefs::GameFS& fs);
    // The surface's properties with "base" and "default" filled in. Unknown names give "default".
    Surface get(const std::string& name) const;
    size_t size() const { return entries_.size(); }
    bool has(const std::string& name) const;  // v0.65.0 the name (any case) is an entry

private:
    std::map<std::string, std::map<std::string, std::string>> entries_;  // lower-case names and keys
};

// v0.65.0 the surfaces a map uses, numbered for maps/<name>.vsurf (vsurf_format.h version 2):
// 0 = unknown.
class SurfaceTable {
public:
    explicit SurfaceTable(const Surfaces& s) : surfaces_(s) { names_.emplace_back(); }
    // The number of a surfaceprop ("" gives "default", as a material without one); 0 when the
    // table is full.
    uint8_t id(const std::string& name);
    // The version 2 file for these plane numbers.
    std::vector<uint8_t> write(const std::vector<uint8_t>& planes) const;
    size_t size() const { return names_.size() - 1; }
    const std::string& name(uint8_t id) const { return names_[id < names_.size() ? id : 0]; }  // v1.1.0

private:
    const Surfaces& surfaces_;
    std::vector<std::string> names_;
};

}  // namespace breakmodels
