// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50.2: wounds and dismemberment of the common infected.
//
// [Data] scripts/damagecutout*.txt: "DamageCutout<n>" blocks ([Bin] n 1 to 50, gaps skipped),
// each with the wound's "Model" (models/infected/<name>.mdl, drawn in the hole), "Type"
// (words: gunshot explosion dismember slash blunt chainsaw decapitate headshot), "HitBoxes" (up
// to 5), "Fatal", "ExclusionList" (up to 10 wound model names it cannot be paired with), "Gibs"
// (up to 8 limb models thrown off), "ParticleAttach" and "ParticleEffect" (name and weight
// pairs), and "Primary" and optionally "Secondary" ellipsoids ("Center", "Scale", "LookAt",
// "Up", in the body mesh's own bind-pose coordinates): the body inside them is cut away.
//
// [Bin] server.dll (facts only, our own code):
// - Each infected holds at most two wounds. A request for a wound it has fails; so does one when
//   both slots are taken. A wound with no "HitBoxes" entries replaces the first and clears the
//   second. Otherwise it takes the first slot if free; else the second, unless either wound cuts
//   two ellipsoids or the first's exclusion list names it.
// - A bullet wounds only with ammo whose damage type carries the wound flag (the magnum, assault
//   rifles, shotguns, hunting and sniper rifles, M60 and minigun; not the pistol or the SMGs),
//   or (z_head_damage_causes_wounds 0) never otherwise. A hunting or sniper rifle hit on hitbox
//   15 or 16 counts as hitbox 14. Among the gunshot wounds listing the hit hitbox (fatal ones
//   only when the hit kills), one is picked at random (up to 8 candidates).
// - Explosions and the chainsaw pick among the wounds of their type, any hitbox.
// - v1.1.0 A melee weapon whose script says "decapitates" asks for a decapitation at the hit hitbox first; else, and
//   for the others, see melee().
// - The lists by model: female, L4D1 male, L4D1 female, CEDA, riot ("laughriot") each have their
//   own file; Jimmy Gibbs and the hospital patient none; the rest scripts/damagecutout.txt.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "melee_swing.h"

namespace cutout {

enum Type : uint32_t {
    kGunshot = 1u << 0,
    kExplosion = 1u << 1,
    kDismember = 1u << 2,
    kSlash = 1u << 3,
    kBlunt = 1u << 4,
    kChainsaw = 1u << 5,
    kDecapitate = 1u << 6,
    kHeadshot = 1u << 7,
};

struct Ellipsoid {
    float center[3] = {0, 0, 0};
    float scale[3] = {1, 1, 1};
    float look[3] = {0, 0, 1};
    float up[3] = {0, 1, 0};
};

struct Cutout {
    std::string model;                  // models/infected/<model>.mdl
    uint32_t type = 0;                  // Type bits
    int hitboxes[5] = {0, 0, 0, 0, 0};
    int hitbox_count = 0;
    bool fatal = false;
    std::vector<std::string> exclusion_names;
    std::vector<int> exclusions;        // cutout indices with those models (resolved at load)
    std::vector<std::string> gibs;      // limb models
    std::vector<std::string> particles; // ParticleEffect names
    std::vector<float> particle_weights;
    std::string particle_attach;
    Ellipsoid ell[2];
    int ell_count = 0;
    // v1.1.0 a slash wound's "SwingStart" and "SwingEnd" (from which side to which the blade went) and "Back".
    swing::Side from = swing::Side::None, to = swing::Side::None;
    bool back = false;
};

enum List { kDefault, kL4D1, kFemale, kFemaleL4D1, kCeda, kRiot, kListCount, kNone = -1 };

// The file each list reads ("scripts/damagecutout.txt" ...).
const char* list_file(int list);
// The list a common infected model uses. [Ours] by its name: ceda, riot, jimmy and patient
// models are those genders; a model built on the L4D1 expression animations
// (anim_common_male_exp / anim_common_female_exp) is L4D1; "female" in the name is female.
int list_for_model(const char* name, bool l4d1_anims);

// Parses one file's "DamageCutoutData"; false when it holds none.
bool parse(const char* text, size_t size, std::vector<Cutout>* out);

struct Wounds {
    int w[2] = {-1, -1};
};

// [Bin] the request rule above; true when the wounds changed.
bool request(const std::vector<Cutout>& set, Wounds* w, int cut);
// [Bin] a bullet hit (hitbox as the hitbox set numbers it); `fatal` when the hit kills.
// Returns the wound added or -1.
int gunshot(const std::vector<Cutout>& set, Wounds* w, int hitbox, bool fatal, uint32_t* rng);
// [Bin] a wound of type `mask` on `hitbox` (-1: any); returns the wound added or -1.
int by_type(const std::vector<Cutout>& set, Wounds* w, uint32_t mask, int hitbox, uint32_t* rng);

// v1.1.0 [Bin] server.dll 0x10404ff0 what a melee weapon that killed leaves: among the wounds that list the hit hitbox
// one at random (up to 8). A blade's have to be slash or dismember ones, a club's blunt ones (no list has any); what is
// both needs both. A slash has to go the way the swing went, on the side that was hit (`back`: it was struck from
// behind), and goes on nobody that has one.
struct Blade {
    bool slash = false, club = false, back = false;
    swing::Side from = swing::Side::None, to = swing::Side::None;
};
int melee(const std::vector<Cutout>& set, Wounds* w, int hitbox, const Blade& b, uint32_t* rng);

// The ellipsoid as three rows (x y z w) taking a bind-pose point to the unit sphere's space:
// inside when the result's length is under 1. Axes: LookAt (scaled by Scale z), Up (Scale y)
// and their cross product (Scale x).
void rows(const Ellipsoid& e, float out[12]);
bool inside(const Ellipsoid& e, const float p[3]);

}  // namespace cutout
