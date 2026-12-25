// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50: the special infected classes ([Data] models/infected/<name>.mdl; [Bin] the z_<name>_limit
// cvars and the director scripts' <Name>Limit keys). v0.51: the two bosses, Tank and Witch, follow
// them; they are not specials (the director places them by flow, not by slots).
#pragma once

#include <math.h>
#include <stdint.h>

namespace special {

enum class Class : uint8_t { None, Smoker, Boomer, Hunter, Spitter, Jockey, Charger, Tank, Witch, kCount };
constexpr int kClassCount = static_cast<int>(Class::kCount);
// The specials proper (1 .. kSpecialEnd - 1): the director's special slots and limits.
constexpr int kSpecialEnd = static_cast<int>(Class::Tank);
inline bool boss(Class c) { return c == Class::Tank || c == Class::Witch; }

// The model's name ("hunter"), or "" for None.
inline const char* model_name(Class c) {
    switch (c) {
        case Class::Smoker: return "smoker";
        case Class::Boomer: return "boomer";
        case Class::Hunter: return "hunter";
        case Class::Spitter: return "spitter";
        case Class::Jockey: return "jockey";
        case Class::Charger: return "charger";
        case Class::Tank: return "hulk";    // [Data] models/infected/hulk.mdl
        case Class::Witch: return "witch";  // [Data] models/infected/witch.mdl
        default: return "";
    }
}

// The game's display name token ([Data] left4dead2_english.txt "#L4D_KILLED_HUNTER" etc.; the file
// has none for the bosses: "").
inline const char* killed_token(Class c) {
    switch (c) {
        case Class::Smoker: return "#L4D_KILLED_SMOKER";
        case Class::Boomer: return "#L4D_KILLED_BOOMER";
        case Class::Hunter: return "#L4D_KILLED_HUNTER";
        case Class::Spitter: return "#L4D_KILLED_SPITTER";
        case Class::Jockey: return "#L4D_KILLED_JOCKEY";
        case Class::Charger: return "#L4D_KILLED_CHARGER";
        default: return "";
    }
}

// v0.66.4 [Data] where the game takes the light a body stands in: its model's illumination point (studiohdr,
// $illumposition), from its feet, forward and left as it faces. None: a common infected's, all of them 0 0 0.
// ([Bin] engine.dll's light cache; every special's model, and every survivor's, also has the flag for the
// raised ambient light, STUDIOHDR_FLAGS_AMBIENT_BOOST; no common's has.)
inline void light_point(Class c, float yaw_deg, const float feet[3], float out[3]) {
    static const float k[kClassCount][3] = {{0, 0, 0},           {-5.1f, -3.1f, 43.3f}, {-35.5f, 0, 3.7f},     {-1.1f, -0.1f, 36.2f}, {-42.2f, 0.7f, 3.1f},
                                            {8.8f, 0.3f, 22.4f}, {6.3f, -3.2f, 33.4f},  {3.3f, -0.3f, 42.1f}, {-0.3f, 0, 33.8f}};
    const float* p = k[static_cast<int>(c) < kClassCount ? static_cast<int>(c) : 0];
    const float a = yaw_deg * 0.01745329f, s = sinf(a), q = cosf(a);
    out[0] = feet[0] + p[0] * q - p[1] * s;
    out[1] = feet[1] + p[0] * s + p[1] * q;
    out[2] = feet[2] + p[2];
}

// The four that pin a survivor so that only a teammate can free them.
inline bool dominator(Class c) { return c == Class::Smoker || c == Class::Hunter || c == Class::Jockey || c == Class::Charger; }

}  // namespace special
