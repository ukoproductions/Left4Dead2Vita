// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.3 The red marks round the crosshair that say where a hit came from: the game's
// HudDamageIndicator. [Data] scripts/hudlayout.res has its numbers and VGUI/damageindicator its
// picture (sprites/640_pain_up, additive); [Bin] client.dll 0x102985f0 (a hit is told),
// 0x10297120 (where a mark goes) and 0x10297a10 (how it is drawn). One mark for each attacker: it
// slides in from a wide circle to a narrower one, follows whoever did it, and fades at the end.
#pragma once

#include <functional>

#include "damage.h"

namespace hitmark {

constexpr float kLife = 2.f;          // [Data] MinimumTime 2, [Bin] MaximumTime 2: seconds
constexpr float kMaxDamage = 100.f;   // [Bin] what makes the largest mark
constexpr float kTravel = 0.1f;       // [Bin] TravelTime: from the wide circle to the narrow one
constexpr float kSolid = 0.7f;        // [Bin] FadeOutPercentage: this share of its life it stays as it is
constexpr float kNoise = 0.1f;        // [Bin] Noise, on each part of the direction
constexpr float kWide[2] = {40.f, 80.f}, kTall[2] = {30.f, 60.f};  // [Data] for no damage, for the most
constexpr float kFrom = 120.f, kTo = 80.f;                         // [Data] StartRadius, EndRadius
constexpr int kMost = 64;             // [Ours] at once

// Where the player looks from: the angles in degrees (Source's: pitch down is positive).
struct View {
    float eye[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;
    float half_tan = 1.f;         // the tangent of half the width's angle
    int width = 960, height = 544;
};

// Where an attacker is: its feet, and the height of its eyes. False: gone, or never known.
using Finder = std::function<bool(const dmg::By& by, float at[3])>;

struct Quad {
    float x, y, w, h;   // pixels, before it is turned about its centre
    float angle;        // radians, clockwise on the screen
    float alpha;        // 0..1
};

class Marks {
public:
    void clear() { count_ = 0; }
    int count() const { return count_; }
    // A hit of `amount`, told once a tick. `noise`: three numbers from -1 to 1.
    void hit(float amount, const dmg::By& by, const Finder& find, const View& v, double now, const float noise[3]);
    // The marks to draw now, the newest first; those that are over go.
    int draw(const Finder& find, const View& v, double now, Quad* out, int max);

private:
    struct Mark {
        int damage;
        double end, start;
        float dir[3];
        dmg::By by;
        float noise[3];
    };
    Mark mark_[kMost];
    int count_ = 0;
};

// [Bin] 0x10297120: where a mark for direction `dir` goes on a circle of `radius` pixels round the
// middle of the screen, and how far it is turned (radians, clockwise).
void place(const float dir[3], float radius, const View& v, float* x, float* y, float* angle);

}  // namespace hitmark
