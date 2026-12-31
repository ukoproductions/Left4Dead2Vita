// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 what an explosion does, and to whom ([Bin] server.dll, facts only; the numbers are the game's).
//
// - How much arrives (0x1023d490): measured from 1 unit above the blast to the middle of whoever it is, the
//   damage falls evenly to nothing at the radius. Times the share of them the blast can see (0x1023d1b0): a
//   survivor or special infected by five points, everything else by one line to its middle.
// - What a survivor's blast or bullet is worth on a survivor (0x10301660): `friendly`.
// - Who stumbles (0x10331ae0): `stumbles`. Only survivors and special infected (the commons die of a quarter
//   of it, the Witch does not care), and only from a survivor's own bombs: nothing of the map's does it.
//
// Platform-independent and host-tested (tests/host/blast_test.cpp).
#pragma once

#include <math.h>
#include <stdint.h>

#include "damage.h"
#include "tuning.h"

namespace blast {

// The damage of a blast at `from` (1 above its place) that arrives at `middle`, seen in full.
inline float arrives(float amount, float radius, const float from[3], const float middle[3]) {
    const float d[3] = {middle[0] - from[0], middle[1] - from[1], middle[2] - from[2]};
    const float dist = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    return radius > 0 ? fmaxf(0.f, amount * (1.f - dist / radius)) : 0.f;
}

// The share of a survivor or special infected that `from` sees: the middle counts 0.4, the head (71 above the
// feet, crouched or not) and the feet 0.2 each, and 16 to its right and left at the middle's height 0.1 each.
// `clear(a, b)`: nothing between the two.
template <class F>
float seen(const float from[3], const float feet[3], float middle, float yaw_deg, F clear) {
    const float y = yaw_deg * 0.017453292f, r[2] = {sinf(y) * 16.f, -cosf(y) * 16.f};
    const float at[5][4] = {{0, 0, middle, 0.4f}, {0, 0, 71.f, 0.2f}, {0, 0, 0, 0.2f}, {r[0], r[1], middle, 0.1f}, {-r[0], -r[1], middle, 0.1f}};
    float share = 0;
    for (const float* p : at) {
        const float to[3] = {feet[0] + p[0], feet[1] + p[1], feet[2] + p[2]};
        if (clear(from, to)) share += p[3];
    }
    return share;
}

// Who did it, seen from whom it hits.
struct Doer {
    bool survivor = false;  // a survivor's; false: an infected's, or nobody's
    bool self = false;      // the one it hits
    bool bot = false;
    bool launcher = false;  // a grenade launcher's grenade
    bool round = false;     // v1.1.0 an explosive round's: 0x800000 in its damage type
};

constexpr uint32_t kMelee = 1u << 21;

// Times what a survivor takes of a survivor's damage (survivor_friendly_fire_factor_<difficulty> 0, 0.1, 0.3,
// 0.5; grenadelauncher_ff_scale and _self 0.12; sb_friendlyfire 0). One's own bombs hurt in full. Below Expert
// everything but a blast counts for 0.35 more; v1.1.0 an explosive round's burst is a bullet's in this, for oneself too. Burning has its own factors (player::take_damage).
inline float friendly(tune::Difficulty d, uint32_t type, const Doer& by) {
    if (!by.survivor || (by.self && !by.launcher && !by.round)) return 1.f;
    if (by.bot && !by.self) return 0.f;
    static const float kFactor[4] = {0.f, 0.1f, 0.3f, 0.5f};
    float s = d == tune::Difficulty::Impossible || ((type & dmg::kBlast) && !by.round) ? 1.f : 0.35f;
    s *= (type & kMelee) ? kFactor[d == tune::Difficulty::Easy ? 0 : 1] : kFactor[static_cast<int>(d)];
    return by.launcher ? s * 0.12f : s;
}

// What is left of a hit is at least 1 (0x10307190).
inline float at_least(float amount) { return amount > 0 && amount < 1.f ? 1.f : amount; }

// z_friendly_fire_forgiveness: a bullet that hits a teammate the shooter did not aim at does nothing. Aimed at:
// the line of the view passes the middle of them within their box (`half` its half width, `height` its height).
inline bool aimed_at(const float eye[3], const float fwd[3], const float feet[3], float half, float height) {
    const float mid[3] = {feet[0], feet[1], feet[2] + height * 0.5f};
    const float t = (mid[0] - eye[0]) * fwd[0] + (mid[1] - eye[1]) * fwd[1] + (mid[2] - eye[2]) * fwd[2];
    const float p[3] = {eye[0] + fwd[0] * t, eye[1] + fwd[1] * t, eye[2] + fwd[2] * t};
    const float dx = p[0] - mid[0], dy = p[1] - mid[1];
    return p[2] <= feet[2] + height && p[2] >= feet[2] && dx * dx + dy * dy <= half * half;
}

// Whether the one it hits stumbles away from it: it took more than half of the blast's full amount, lives on
// and stands. A launcher's grenade moves neither a Tank nor a Charger, and of the survivors only who fired it.
// `special`: its class number by the game (6 a Charger, 8 a Tank), 0 a survivor.
inline bool stumbles(float took, float full, float health, bool down, const Doer& by, int special) {
    if (!by.survivor || down || took <= 0 || health <= took) return false;
    if (by.launcher && (special ? special == 6 || special == 8 : !by.self)) return false;
    if (by.round && special == 8) return false;  // v1.1.0 [Bin] 0x10331bce
    return took / (full + 0.001f) > 0.5f;
}

}  // namespace blast
