// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 What walking and looking about do to the eye and to the weapon in the hands.
#pragma once

#include <math.h>

namespace viewmotion {

// [Bin] client.dll 0x10253a50: while they walk, the eye goes up and down with their steps (cl_viewbob 1). In the air it
// stays where it was; standing still there is none. In the eyes of another survivor it is that one's.
struct Bob {
    static constexpr float kScale = 0.01f, kScaleDucked = 0.02f;                 // cl_viewbob_scale, _scale_duck
    static constexpr float kRun = 0.4f, kWalk = 0.8f, kDucked = 0.6f;            // cl_viewbob_cyclerate_*: seconds a cycle
    static constexpr float kUp = 0.5f;                                           // cl_viewbob_up: the part of it above the eye
    static constexpr float kLeast = -7.f, kMost = 4.f;
    float time = 0, height = 0;

    // `speed`: over the ground; `walk`: the walk button is held. Returns what the eye's height gains.
    float step(float dt, float speed, bool on_ground, bool ducked, bool walk) {
        if (dt <= 0) return height;
        time += dt;
        if (!on_ground) return height;
        const float round = ducked ? kDucked : walk ? kWalk : kRun, pi = 3.14159265358979f;
        const float c = time / round - truncf(time / round);
        const float a = c < kUp ? c * pi / kUp : pi + (c - kUp) * pi / (1.f - kUp);
        const float size = speed * (ducked ? kScaleDucked : kScale);
        height = size * 0.3f + size * 0.7f * sinf(a);
        return height = fminf(kMost, fmaxf(kLeast, height));
    }
};

// [Bin] client.dll 0x10288190: every viewmodel's pose follows "move_x" (at rest 0, half way out at a walk, all the way at
// a run, the other way walking backwards) and "ver_aims" (where they look).
struct Carry {
    float move = 0.5f, aim = 0.5f;  // where they are in their ranges, 0 to 1: kept from one weapon to the next

    // move_x, between `lo` and `hi`. `vel`: over the ground; `yaw`: the eyes'; `run`, `walk`: their top speeds.
    float step_move(float dt, const float vel[2], float yaw_deg, float run, float walk, float lo, float hi) {
        const float speed = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]), y = yaw_deg * 3.14159265f / 180.f;
        const bool back = speed > 0 && (vel[0] * cosf(y) + vel[1] * sinf(y)) / speed < -0.1f;
        const float mid = lo + (hi - lo) * 0.5f, half = hi - mid, far = mid + half * 0.5f;
        float to;
        if (speed < 0.75f * walk) to = mid;
        else if (run == walk || speed < walk) to = mid + speed / walk * half * 0.5f;
        else to = far + (speed - walk) / (run - walk) * (hi - far);
        if (back) to = -to;
        const float now = lo + (hi - lo) * move;
        return put(&move, toward(now, to, (fabsf(now) > fabsf(to) ? 2.f : 1.f) * dt), lo, hi);
    }

    // ver_aims. `pitch`: the eyes', down positive; `standing`: 1 upright, 0 ducked ([Bin] with a molotov always 1): who ducks
    // holds the weapon as if they looked up, whichever way they look.
    float step_aim(float dt, float pitch_deg, float standing, float lo, float hi) {
        const float p = remainderf(pitch_deg, 360.f), look = (1.f - standing) * -fabsf(p) + standing * p;
        return put(&aim, toward(lo + (hi - lo) * aim, lo + (look + 90.f) / 180.f * (hi - lo), 10.f * dt), lo, hi);
    }

private:
    static float toward(float now, float to, float by) { return to > now ? fminf(to, now + by) : fmaxf(to, now - by); }
    static float put(float* share, float v, float lo, float hi) {  // the engine keeps the share of the range, within it
        *share = hi != lo ? fminf(1.f, fmaxf(0.f, (v - lo) / (hi - lo))) : 0.f;
        return lo + (hi - lo) * *share;
    }
};

}  // namespace viewmotion
