// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 The rifles with a scope, and the view they narrow.
//
// [Bin] server.dll (the button 0x103e9320, what forbids it 0x103e7830, the change 0x103e7990, the angle: slot 0x70c),
// client.dll (the glass 0x1022d400 and 0x1022d6b0, the hands 0x102287a0 and 0x101bab5f, the crosshair 0x102f92d0, walking
// 0x1026b019), [SDK] CBasePlayer::SetFOV and GetFOV, CHud::Think:
//   - The hunting rifle and the military sniper narrow the usual 90 degrees to 30, the Scout and the AWP to 40, the SG552 to 55:
//     within 0.3 s, and back within 0.1 s. A press on the way does nothing but click.
//   - Not in the air, held by an infected, down or while reloading. Any of these ends it as well, and so do a shove, a stagger,
//     the start of a reload and another weapon.
//   - While the view is narrowed the glass covers it, and there are no hands and no crosshair; the SG552 has no glass, and its
//     hands grow with the picture. Nobody walks faster than 85, and the view turns as much slower as it is narrower.
//   - What it does to the spread of the shots: weapon::Stance::view.
#pragma once

#include <math.h>
#include <string.h>

namespace zoom {

constexpr float kUsual = 90.f;            // [Bin] a survivor's default_fov
constexpr float kIn = 0.3f, kOut = 0.1f;  // seconds
constexpr float kWalk = 85.f;             // [Bin] units a second at most

struct Scope {
    float angle = 0;     // 0: none
    bool glass = false;  // the scope's picture covers the view
};

inline Scope scope_of(const char* weapon) {
    static const struct {
        const char* weapon;
        Scope scope;
    } kScopes[] = {{"weapon_hunting_rifle", {30.f, true}},
                   {"weapon_sniper_military", {30.f, true}},
                   {"weapon_sniper_scout", {40.f, true}},
                   {"weapon_sniper_awp", {40.f, true}},
                   {"weapon_rifle_sg552", {55.f, false}}};
    for (const auto& k : kScopes)
        if (weapon && !strcmp(k.weapon, weapon)) return k.scope;
    return Scope();
}

class Sight {
public:
    // The view's angle now (degrees, as the engine counts them: across a 4:3 picture).
    float angle() const {
        if (t_ >= for_) return to_;
        const float x = t_ / for_;
        return from_ + (to_ - from_) * x * x * (3.f - 2.f * x);  // [SDK] SimpleSpline
    }
    bool narrowed() const { return angle() < kUsual; }
    float share() const { return angle() / kUsual; }

    // Once a frame: `pressed` the button, `blocked` one of the things above that forbid it. True: it clicks.
    bool update(float dt, const Scope& s, bool pressed, bool blocked) {
        t_ += dt;
        bool clicks = false;
        if (pressed && s.angle > 0) {
            const float now = angle();
            if (now != kUsual) {
                if (now == s.angle) go(kUsual, kOut);
                clicks = true;
            } else if (!blocked) {
                go(s.angle, kIn);
                clicks = true;
            }
        }
        if (blocked && to_ < kUsual && angle() == to_) {
            go(kUsual, kOut);
            clicks = true;
        }
        return clicks;
    }
    void end() {  // the start of a reload, another weapon
        if (to_ < kUsual) go(kUsual, kOut);
    }
    void reset() { *this = Sight(); }

private:
    void go(float to, float seconds) {
        from_ = angle();
        to_ = to;
        t_ = 0;
        for_ = seconds;
    }
    float from_ = kUsual, to_ = kUsual, t_ = 0, for_ = 0;
};

// [Bin] 0x101bab5f: the hands' own angle (usually 51) falls by as many degrees as the view's.
inline float hands_angle(float usual, float view) { return fmaxf(5.f, usual - (kUsual - view)); }

// The glass over a picture of w x h: four quarters around the middle, mirrored, then black to both sides. [Bin] 0x1022d6b0.
struct Glass {
    int x0, y0, x1, y1;  // the whole of it, larger than the picture's height
    int cx, cy;
};
inline Glass glass(int w, int h) {
    int size = h / 3 * 4;
    if (static_cast<float>(size) > static_cast<float>(w) * 0.75f) size = static_cast<int>(static_cast<float>(w) * 0.75f);
    const int half = size / 2;
    return {w / 2 - half, h / 2 - half, w / 2 + half, h / 2 + half, w / 2, h / 2};
}

}  // namespace zoom
