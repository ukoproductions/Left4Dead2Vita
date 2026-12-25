// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See footsteps.h.
#include "footsteps.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace steps {

const char* class_name(special::Class c, bool survivor) {
    if (survivor) return "Survivor";
    switch (c) {
        case special::Class::Hunter: return "";
        case special::Class::Boomer: return "Boomer";
        case special::Class::Jockey: return "Jockey";
        case special::Class::Charger: return "Charger";
        case special::Class::Tank: return "Tank";
        case special::Class::Witch: return "Witch";
        default: return "Infected";
    }
}

float speed(const Step& s) {
    const float z = s.forced ? s.vel[2] : 0.f;
    return sqrtf(s.vel[0] * s.vel[0] + s.vel[1] * s.vel[1] + z * z);
}

namespace {
const vsurffmt::Surface* by_name(const vsurffmt::View& v, const char* name) {
    if (v.version < 2) return nullptr;
    for (uint32_t i = 1; i < v.surface_count; ++i)
        if (strcmp(v.str(v.surfaces[i].name), name) == 0) return &v.surfaces[i];
    return nullptr;
}
}  // namespace

const vsurffmt::Surface* surface(const vsurffmt::View& v, const Step& s, int plane) {
    if (s.ladder) return by_name(v, "ladder");
    if (s.water >= 2) return by_name(v, "wade");
    if (s.water == 1) return by_name(v, "water");
    return v.surface(plane);
}

bool names(const vsurffmt::View& v, const Step& s, const char* cls, const vsurffmt::Surface* surf, char out[2][128]) {
    out[0][0] = out[1][0] = 0;
    if (!surf || !cls) return false;
    const float sp = speed(s);
    if (s.nextbot && !s.forced && sp < kMinNextBotSpeed) return false;
    const bool run = sp >= s.run_speed;
    const char* n = v.str(run ? (s.left ? surf->run_left : surf->run_right) : (s.left ? surf->walk_left : surf->walk_right));
    if (!n[0]) return false;
    if (strcmp(cls, "Charger") == 0) snprintf(out[0], sizeof out[0], "Charger.Default.%s", s.left ? "RunLeft" : "RunRight");
    else if (cls[0]) snprintf(out[0], sizeof out[0], "%s.%s", cls, n);
    snprintf(out[1], sizeof out[1], "%s", n);
    return true;
}

}  // namespace steps
