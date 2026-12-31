// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 What hits throw on the picture of who deals them: blood, or mud. [Bin] server.dll 0x102fbcb0, 0x103465b0 and
// client.dll 0x102bf810 (facts only, our own code): what a frame's hits come to is added up by kind and told once; it shows
// z_splatter_delay 0.25 s later, a blade's and a club's z_splatter_delay_melee 0.1 s; at most 16 wait. A bullet's only when
// it hits closer than z_splatterdistance 100. The chainsaw's twice, every 0.5 to 1.5 s as it cuts.
#pragma once

#include <stdint.h>
#include <string.h>

namespace splatter {

enum class Kind : uint8_t { Blood, Slash, Club, Mud, kCount };
constexpr float kNear = 100.f, kDelay = 0.25f, kDelayMelee = 0.1f;
constexpr int kWaiting = 16;

inline const char* effect(Kind k) {
    static const char* const kNames[] = {"screen_blood_splatter", "screen_blood_splatter_melee", "screen_blood_splatter_melee_blunt", "screen_mud_splatter"};
    return kNames[static_cast<int>(k)];
}

class Queue {
public:
    void add(Kind k, int n) { now_[static_cast<int>(k)] += n; }
    void near_hit(float distance) {
        if (distance < kNear) add(Kind::Blood, 1);
    }
    // The chainsaw meets something; `roll` 0..1.
    void sawed(float roll) {
        if (saw_in_ > 0) return;
        saw_in_ = 0.5f + roll;
        add(Kind::Slash, 2);
    }
    // A frame: how many of `kind` to start now, 0: none.
    int step(float dt, Kind* kind) {
        if (saw_in_ > 0) saw_in_ -= dt;
        for (int k = 0; k < static_cast<int>(Kind::kCount); ++k) {
            if (now_[k] && n_ < kWaiting) {
                const Kind of = static_cast<Kind>(k);
                wait_[n_++] = {of == Kind::Slash || of == Kind::Club ? kDelayMelee : kDelay, now_[k], of};
            }
            now_[k] = 0;
        }
        for (int i = 0; i < n_; ++i) wait_[i].in -= dt;
        if (!n_ || wait_[0].in > 0) return 0;  // [Bin] in the order they came
        *kind = wait_[0].kind;
        const int n = wait_[0].n;
        --n_;
        memmove(&wait_[0], &wait_[1], sizeof(Wait) * static_cast<size_t>(n_));
        return n;
    }
    void clear() { *this = Queue(); }

private:
    struct Wait {
        float in;
        int n;
        Kind kind;
    };
    Wait wait_[kWaiting] = {};
    int n_ = 0;
    int now_[static_cast<int>(Kind::kCount)] = {};
    float saw_in_ = 0;
};

}  // namespace splatter
