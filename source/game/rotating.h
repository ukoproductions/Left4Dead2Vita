// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 func_rotating: what turns on the spot (fans, c2m2's carousel, c10m4's falling power pole,
// c14m2's searchlight). Pure rules, no entity system: game/entities feeds it and turns the brushes.
// Rules [SDK] CFuncRotating; checked against server.dll [Bin]: spawn 0x10085b60, a new speed asked for
// 0x10084f20, taken 0x10084970, by steps 0x10084ce0 (up), 0x10084db0 (down), 0x10084eb0 (round),
// inputs 0x10085050 to 0x10085200.
//
// Left out, because no map uses them [Data]: StopAtStartPos and SnapToStartPos, the brush that hurts
// by its touch (spawnflag 32).
#pragma once

#include <math.h>
#include <stdint.h>

namespace spin {

// Spawnflags.
constexpr uint32_t kStartsOn = 1, kBackwards = 2, kAboutX = 4, kAboutY = 8, kRamps = 16, kNotSolid = 64, kSmallSound = 128, kMediumSound = 256;

constexpr float kDefaultSpeed = 100.f;       // "maxspeed" 0
constexpr float kStartDelay = 0.2f;          // one that starts on, after the map
constexpr float kStep = 0.1f;                // seconds from one change of speed to the next
constexpr float kUp = 0.2f, kDown = 0.1f;    // of the most, times the friction, each

class Rotator {
public:
    float most = kDefaultSpeed;  // "maxspeed", degrees a second
    float friction = 1;          // "fanfriction" / 100; 0: 1
    bool ramps = false;          // spawnflag 16
    float speed = 0;             // now; below 0: backwards

    // The inputs.
    void start() { aim(most); }
    void stop() { aim(0); }
    void start_forward() {
        backwards_ = false;
        aim(most);
    }
    void start_backward() {
        backwards_ = true;
        aim(most);
    }
    void toggle() { aim(speed > 0 ? 0.f : most); }  // also its use
    void reverse() {
        backwards_ = !backwards_;
        aim(speed);
    }
    void set_share(float s) {  // SetSpeed: of the most, below 0 backwards
        backwards_ = s < 0;
        aim(most * fminf(fabsf(s), 1.f));
    }

    bool turning() const { return speed != 0 || to_ != Steady; }

    // By how many degrees it turns in `dt` seconds.
    float turn(float dt) {
        float by = 0;
        while (dt > 0) {
            const float t = to_ != Steady && wait_ < dt ? wait_ : dt;
            by += speed * t;
            dt -= t;
            if (to_ == Steady) break;
            wait_ -= t;
            if (wait_ > 1e-6f) break;
            wait_ = kStep;
            step();
        }
        return by;
    }

private:
    enum To : uint8_t { Steady, Up, Down, Round };  // Round: to a stop, then up the other way
    To to_ = Steady;
    float target_ = 0, wait_ = 0;
    bool backwards_ = false;

    void aim(float s) {
        target_ = backwards_ ? -fabsf(s) : fabsf(s);
        to_ = Steady;
        if (!ramps) {
            speed = target_;
            return;
        }
        if ((speed > 0 && target_ < 0) || (speed < 0 && target_ > 0)) to_ = Round;
        else if (fabsf(speed) < fabsf(target_)) to_ = Up;
        else if (fabsf(speed) > fabsf(target_)) to_ = Down;
        wait_ = kStep;
    }
    void step() {
        if (to_ == Up) {
            const float s = fabsf(speed) + kUp * most * friction;
            if (s >= fabsf(target_)) {
                speed = target_;
                to_ = Steady;
            } else {
                speed = target_ < 0 ? -s : s;
            }
            return;
        }
        const float end = to_ == Down ? target_ : 0.f;
        const float s = fmaxf(fabsf(speed) - kDown * most * friction, 0.f);
        if (s > fabsf(end)) {
            speed = speed < 0 ? -s : s;
            return;
        }
        speed = end;
        if (to_ == Round) aim(target_);
        else to_ = Steady;
    }
};

}  // namespace spin
