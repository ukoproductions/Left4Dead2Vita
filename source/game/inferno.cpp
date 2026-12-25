// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "inferno.h"

#include <math.h>
#include <string.h>

namespace fire {

namespace {
constexpr float kPi = 3.14159265f;
const float kNoPush[3] = {0, 0, 0};
constexpr float kSlack = 1e-3f;  // s: what sums of steps are off by
}  // namespace

float Inferno::rand01() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = x;
    return static_cast<float>(x >> 8) / 16777216.f;
}

bool Inferno::start(const Kind& kind, const float pos[3], const float normal[3], const float push[3], uint32_t seed, const Ground& g, int most) {
    *this = Inferno();
    kind_ = kind;
    most_ = most > 0 && most < kind.most ? most : kind.most;
    rng_ = seed ? seed : 0x2545F491u;
    // [Bin] 0x10384950: off a wall by the offset, and what was thrown along the surface only.
    const float at[3] = {pos[0] + normal[0] * kSurfaceOffset, pos[1] + normal[1] * kSurfaceOffset, pos[2]};
    if (!push) push = kNoPush;
    const float into = push[0] * normal[0] + push[1] * normal[1] + push[2] * normal[2];
    for (int k = 0; k < 3; ++k) push_[k] = push[k] - normal[k] * into;
    think_in_ = kThink;
    next_spread_ = kind.every;
    memcpy(origin_, at, sizeof origin_);
    if (!add(at, normal, -1, 0, g)) return false;
    memcpy(origin_, flames_[0].pos, sizeof origin_);
    return true;
}

// [Bin] 0x10384300.
bool Inferno::add(const float pos[3], const float normal[3], int parent, int depth, const Ground& g) {
    if (n_ >= most_ || n_ >= kMaxFlames) return false;
    for (int i = 0; i < n_; ++i) {
        const float* p = flames_[i].pos;
        const float d[3] = {pos[0] - p[0], pos[1] - p[1], pos[2] - (p[2] + kFlameMiddle)};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < kReach * kReach) return false;
    }
    float z = pos[2];
    if (g.water) {
        float top = z;
        const int w = g.water(g.ctx, pos, kind_.wade, &top);
        if (w == 2) return false;
        if (w == 1) z = top;
    }
    if (kind_.acid && depth > 0 && g.saferoom && g.saferoom(g.ctx, pos)) depth = kMaxDepth;
    Flame& f = flames_[n_++];
    f = Flame();
    f.pos[0] = pos[0];
    f.pos[1] = pos[1];
    f.pos[2] = z;
    memcpy(f.normal, normal, sizeof f.normal);
    f.parent = parent;
    f.depth = depth;
    f.born = age_;
    f.spawns_until = age_ + kSpawnDuration;
    f.next = age_ + kInitialInterval;  // (inferno_child_spawn_interval_multiplier 1: no longer for a child)
    return true;
}

void Inferno::put_out() { out_ = true; }

void Inferno::update(float dt, const Ground& g) {
    bite_ = false;
    if (!active()) return;
    if (out_) {
        n_ = 0;
        return;
    }
    age_ += dt;
    if (shown_) {
        if (age_ + kSlack >= kind_.life) n_ = 0;
        return;
    }
    think_in_ -= dt;
    if (think_in_ > kSlack) return;
    think_in_ += kThink;
    if (think_in_ < 0) think_in_ = 0;
    think(g);
}

void Inferno::think(const Ground& g) {
    if (age_ + kSlack >= kind_.life) {  // [Bin] each piece's life ends when the whole one's does
        n_ = 0;
        return;
    }
    if (n_ < most_) spread(g);
    if (age_ + kSlack >= next_bite_) {
        next_bite_ = age_ + kTick;
        bite_ = true;
    }
}

// [Bin] 0x10384c60.
void Inferno::spread(const Ground& g) {
    if (age_ + kSlack < next_spread_ || !g.line) return;
    next_spread_ = age_ + kind_.every;
    for (int i = 0; i < n_; ++i) {
        Flame& f = flames_[i];
        if (age_ >= f.spawns_until || age_ < f.next) continue;
        f.next = age_ + kInitialInterval;
        ++f.due;
    }
    int budget = kTraces, last = turn_;
    for (int i = 0; i < n_ && budget > 0 && n_ < most_; ++i) {
        const int k = (turn_ + i) % n_;
        last = k;
        Flame& f = flames_[k];
        if (!f.due || f.depth + 1 >= kMaxDepth) continue;
        --f.due;
        for (int t = 0; t < 4; ++t) {
            float d[3];
            if (f.parent < 0) {
                const float a = between(-kPi, kPi);
                d[0] = cosf(a);
                d[1] = sinf(a);
                d[2] = 0;
            } else {
                const float* q = flames_[f.parent].pos;
                const float w[3] = {f.pos[0] - q[0], f.pos[1] - q[1], f.pos[2] - q[2]};
                const float len = sqrtf(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]), flat = sqrtf(w[0] * w[0] + w[1] * w[1]);
                const float a = atan2f(w[1], w[0]) + between(-kind_.angle, kind_.angle) * kPi / 180.f, l = len > 0 ? len : 1.f;
                d[0] = cosf(a) * flat / l;
                d[1] = sinf(a) * flat / l;
                d[2] = w[2] / l;
            }
            const float life = kind_.life - f.born, left = life > 0 ? (kind_.life - age_) / life : 0.f;
            const float push = kVelocityFactor * powf(kVelocityDecay, static_cast<float>(f.depth)) * (left < 0 ? 0.f : left > 1.f ? 1.f : left);
            for (int c = 0; c < 3; ++c) d[c] += push_[c] * push;
            const float up = d[0] * f.normal[0] + d[1] * f.normal[1] + d[2] * f.normal[2];
            const float r = between(kNearest, kFarthest);
            float p[3];
            for (int c = 0; c < 3; ++c) p[c] = f.pos[c] + (d[c] - f.normal[c] * up) * r;
            const float o[3] = {p[0] - origin_[0], p[1] - origin_[1], p[2] - origin_[2]};
            const float far = sqrtf(o[0] * o[0] + o[1] * o[1] + o[2] * o[2]);
            if (far > kMaxRange)
                for (int c = 0; c < 3; ++c) p[c] = origin_[c] + o[c] / far * kMaxRange;
            // Floor under it, from 50 above it to 200 below its parent; then the way there, 30 above both.
            const float a[3] = {p[0], p[1], p[2] + 50.f}, b[3] = {p[0], p[1], f.pos[2] - 200.f};
            float n[3] = {0, 0, 1};
            --budget;
            const float down = g.line(g.ctx, a, b, n);
            bool ok = down < 1.f;
            if (ok) {
                p[2] = a[2] + (b[2] - a[2]) * down;
                const float from[3] = {f.pos[0], f.pos[1], f.pos[2] + 30.f}, to[3] = {p[0], p[1], p[2] + 30.f};
                float none[3];
                --budget;
                ok = g.line(g.ctx, from, to, none) >= 1.f;
            }
            if (!ok) {
                for (float& v : push_) v *= kForwardLoss;
                continue;
            }
            if (add(p, n, k, f.depth + 1, g)) break;
        }
    }
    turn_ = last + 1;
}

bool Inferno::box(float mins[3], float maxs[3]) const {
    for (int i = 0; i < n_; ++i)
        for (int k = 0; k < 3; ++k) {
            const float lo = flames_[i].pos[k] - (k == 2 ? 0.f : kFlameWidth), hi = flames_[i].pos[k] + (k == 2 ? kFlameHeight : kFlameWidth);
            if (!i || lo < mins[k]) mins[k] = lo;
            if (!i || hi > maxs[k]) maxs[k] = hi;
        }
    return n_ > 0;
}

int Inferno::centres(float (*out)[3]) const {
    for (int i = 0; i < n_; ++i) {
        memcpy(out[i], flames_[i].pos, sizeof out[i]);
        out[i][2] += kFlameMiddle;
    }
    return n_;
}

// [Bin] 0x10383df0.
bool Inferno::touches(const float mins[3], const float maxs[3], LineFn clear, void* ctx) const {
    float lo[3], hi[3];
    if (!box(lo, hi)) return false;
    for (int k = 0; k < 3; ++k)
        if (mins[k] > hi[k] || maxs[k] < lo[k]) return false;
    for (int i = 0; i < n_; ++i) {
        const float* p = flames_[i].pos;
        if (kind_.acid && mins[2] - p[2] > kReach / 3.f) continue;
        const float c[3] = {p[0], p[1], p[2] + kFlameMiddle};
        float near[3], d2 = 0;
        for (int k = 0; k < 3; ++k) {
            near[k] = c[k] < mins[k] ? mins[k] : c[k] > maxs[k] ? maxs[k] : c[k];
            d2 += (near[k] - c[k]) * (near[k] - c[k]);
        }
        if (d2 < kReach * kReach && (!clear || clear(ctx, c, near))) return true;
    }
    return false;
}

void Inferno::show(const Kind& kind, const float (*at)[3], int n, float age) {
    kind_ = kind;
    shown_ = true;
    out_ = bite_ = false;
    age_ = age;
    n_ = n < kMaxFlames ? n : kMaxFlames;
    for (int i = 0; i < n_; ++i) {
        flames_[i] = Flame();
        memcpy(flames_[i].pos, at[i], sizeof flames_[i].pos);
    }
    if (n_) memcpy(origin_, at[0], sizeof origin_);
}

}  // namespace fire
