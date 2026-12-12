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

struct Surface {
    float elasticity = 0.25f;  // [Data] the "default" entry's values, used if even it is missing
    float friction = 0.8f;
    std::string break_sound;   // "break"
    char game_material = 'C';  // v0.50.1: "gamematerial" (the "default" entry's 'C' if none)
};

class Surfaces {
public:
    // Loads the manifest's files (later files override earlier entries).
    bool load(const gamefs::GameFS& fs);
    // The surface's properties with "base" and "default" filled in. Unknown names give "default".
    Surface get(const std::string& name) const;
    size_t size() const { return entries_.size(); }

private:
    std::map<std::string, std::map<std::string, std::string>> entries_;  // lower-case names and keys
};

}  // namespace breakmodels
