// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The wind of a map (env_wind).
//
// [SDK] CEnvWindShared (env_wind_shared.cpp): a steady wind of a speed between minwind and maxwind, and after
// mingustdelay and up to maxgustdelay more a gust between mingust and maxgust for gustduration, from up to gustdirchange
// degrees to either side. It gains 150 units a second and loses 15; every tenth of a second it veers by up to 10
// degrees and blows up to a fifth more or less.
// [Bin] client.dll 0x100eb820: at a place blows the first wind whose windradius reaches it, else the first with -1.
#pragma once

#include <math.h>
#include <stdint.h>

namespace wind {

struct Rng {
    uint32_t s = 0x2545F491u;
    float unit() {  // 0..1
        s ^= s << 13, s ^= s >> 17, s ^= s << 5;
        return static_cast<float>(s >> 8) / 16777215.f;
    }
    float in(float a, float b) { return a + (b - a) * unit(); }
    int whole(int a, int b) { return b <= a ? a : a + static_cast<int>(unit() * 0.99999f * static_cast<float>(b - a + 1)); }
};

struct Keys {
    int min_wind = 0, max_wind = 0, min_gust = 0, max_gust = 0;
    float min_gust_delay = 0, max_gust_delay = 0, gust_for = 0;
    int turn = 0;       // gustdirchange
    float yaw = 0;      // of its angles
    float radius = -1;  // -1: everywhere
    float pos[3] = {0, 0, 0};
};

struct Wind {
    int entity = -1;
    Keys k;
    float v[3] = {0, 0, 0};  // now

    void init(const Keys& keys, uint32_t seed) {
        k = keys;
        rng_.s = seed * 2654435761u | 1u;
        dir_ = k.yaw;
        speed_ = aim_ = veer_ = 0, more_ = 1;
        left_ = vary_ = 0;
        gust_ = true;  // so that it begins with the steady wind
    }
    void step(float dt) {
        for (vary_ -= dt; vary_ <= 0; vary_ += 0.1f) veer_ = rng_.in(-10.f, 10.f), more_ = 1.f + rng_.in(-0.2f, 0.2f);
        for (;;) {
            const float t = dt > left_ ? left_ : dt;
            speed_ = aim_ > speed_ ? fminf(aim_, speed_ + 150.f * t) : fmaxf(aim_, speed_ - 15.f * t);
            if (dt <= left_) {
                left_ -= dt;
                break;
            }
            dt -= left_;
            if (gust_) {
                aim_ = static_cast<float>(rng_.whole(k.min_wind, k.max_wind));
                left_ = fmaxf(0.1f, k.min_gust_delay + rng_.in(0.f, k.max_gust_delay));
            } else {
                aim_ = static_cast<float>(rng_.whole(k.min_gust, k.max_gust));
                dir_ = fmodf(dir_ + static_cast<float>(rng_.whole(-k.turn, k.turn)), 360.f);
                left_ = fmaxf(0.1f, k.gust_for);
            }
            gust_ = !gust_;
        }
        const float a = (dir_ + veer_) * 3.14159265f / 180.f, s = speed_ * more_;
        v[0] = cosf(a) * s, v[1] = sinf(a) * s, v[2] = 0;
    }

private:
    Rng rng_;
    float dir_ = 0, speed_ = 0, aim_ = 0, left_ = 0, vary_ = 0, veer_ = 0, more_ = 1;
    bool gust_ = true;
};

// The one that blows at p, or null.
inline const Wind* at(const Wind* w, int n, const float p[3]) {
    for (int i = 0; i < n; ++i) {
        const float d[3] = {w[i].k.pos[0] - p[0], w[i].k.pos[1] - p[1], w[i].k.pos[2] - p[2]};
        if (w[i].entity >= 0 && w[i].k.radius > sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2])) return &w[i];
    }
    for (int i = 0; i < n; ++i)
        if (w[i].entity >= 0 && w[i].k.radius == -1.f) return &w[i];
    return nullptr;
}

}  // namespace wind
