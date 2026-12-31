// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Bones that swing by themselves: the Witch's hair, a Boomer's belly, Zoey's pony tail, the straps of a first aid kit,
// the rag in a molotov.
//
// [SDK] CJiggleBones (public/jigglebones.cpp): a point `length` along the bone's own forward axis is drawn to where the
// animation has it by springs across, up and along, falls by its "mass" (units a second squared), and the bone looks at it;
// or its base hangs on a spring inside a box. [Bin] client.dll 0x10137e70, where L4D2's own differs from the public one: a step
// is 1/1000 to 1/30 s long, a point that is on the far side of its base (cosine below -0.9) begins anew, and what stands
// at the end of its yaw or pitch keeps moving there, with friction and with a bounce.
#pragma once

#include "../shared/vchr_format.h"

namespace jiggle {

struct State {
    double last = -1e9;  // when it was moved last
    float base[3], base_last[3], base_vel[3], base_acc[3], tip[3], tip_vel[3], tip_acc[3];
};

// The bone at time `now` (seconds, any beginning): `goal` where the animation has it (3x4 by rows, in the world), `out` where it is.
void step(const vchrfmt::VchrJiggle& j, State& s, double now, const float goal[12], float out[12]);

// All of one body. Whoever poses it for the screen hands it to anim::skin_matrices.
struct Body {
    static constexpr int kMax = 20;  // [Data] the bride's nineteen are the most
    State s[kMax];
    double now = 0;
    void reset() {
        for (State& k : s) k.last = -1e9;
    }
};

}  // namespace jiggle
