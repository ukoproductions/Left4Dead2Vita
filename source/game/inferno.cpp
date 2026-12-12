#include "inferno.h"

#include <math.h>
#include <string.h>

namespace fire {

float Inferno::rand01() {
    uint32_t x = rng_;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_ = x;
    return static_cast<float>(x >> 8) / 16777216.f;
}

void Inferno::start(const float pos[3], uint32_t seed) {
    *this = Inferno();
    rng_ = seed ? seed : 0x2545F491u;
    memcpy(origin_, pos, sizeof origin_);
    add(pos, rand01() * 360.f, 0);
}

bool Inferno::add(const float pos[3], float heading, int depth) {
    if (made_ >= kMaxFlames) return false;  // [Bin] inferno_max_flames over the fire's life
    for (int i = 0; i < kMaxFlames; ++i) {
        const Flame& f = flames_[i];
        if (!f.alive) continue;
        const float d[3] = {f.pos[0] - pos[0], f.pos[1] - pos[1], f.pos[2] - pos[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] < kSpacing * kSpacing * 0.95f) return false;
    }
    for (int i = 0; i < kMaxFlames; ++i) {
        Flame& f = flames_[i];
        if (f.alive) continue;
        f = Flame();
        memcpy(f.pos, pos, sizeof f.pos);
        f.heading = heading;
        f.depth = depth;
        f.life = kLifetime * (0.75f + 0.5f * rand01());
        f.spawn_for = kSpawnDuration;
        float iv = kInitialInterval * (1.f + kIntervalStep * static_cast<float>(depth));
        if (iv > kMaxInterval) iv = kMaxInterval;
        f.next_spawn = iv;
        f.alive = true;
        ++live_;
        ++made_;
        if (nstarted_ < kMaxFlames) started_[nstarted_++] = i;
        return true;
    }
    return false;
}

void Inferno::update(float dt, GroundFn ground, void* ctx) {
    for (int i = 0; i < kMaxFlames; ++i) {
        Flame& f = flames_[i];
        if (!f.alive) continue;
        f.life -= dt;
        if (f.life <= 0) {
            f.alive = false;
            --live_;
            if (nended_ < kMaxFlames) ended_[nended_++] = i;
            continue;
        }
        if (f.spawn_for <= 0 || f.depth >= kMaxDepth) continue;
        f.spawn_for -= dt;
        f.next_spawn -= dt;
        if (f.next_spawn > 0) continue;
        float iv = kInitialInterval * (1.f + kIntervalStep * static_cast<float>(f.depth + 1));
        f.next_spawn = iv > kMaxInterval ? kMaxInterval : iv;
        const float h = f.depth == 0 ? rand01() * 360.f : f.heading + (rand01() * 2.f - 1.f) * kSpawnAngle;
        const float r = h * 3.14159265f / 180.f;
        const float to[3] = {f.pos[0] + cosf(r) * kSpacing, f.pos[1] + sinf(r) * kSpacing, f.pos[2]};
        const float ox = to[0] - origin_[0], oy = to[1] - origin_[1];
        if (ox * ox + oy * oy > kMaxRange * kMaxRange) continue;
        float at[3];
        if (ground && !ground(ctx, f.pos, to, at)) continue;
        if (!ground) memcpy(at, to, sizeof at);
        const Flame parent = f;  // add() may not move f, but keep the values plain
        add(at, h, parent.depth + 1);
    }
}

bool Inferno::burns(const float p[3], float radius) const {
    const float r = radius + kSpacing * 0.5f;
    for (int i = 0; i < kMaxFlames; ++i) {
        const Flame& f = flames_[i];
        if (!f.alive) continue;
        const float dx = p[0] - f.pos[0], dy = p[1] - f.pos[1], dz = p[2] - f.pos[2];
        if (dx * dx + dy * dy <= r * r && dz > -kSurfaceOffset * 2.f && dz < 64.f) return true;
    }
    return false;
}

int Inferno::take_started(int* out, int max) {
    int n = nstarted_ < max ? nstarted_ : max;
    memcpy(out, started_, sizeof(int) * static_cast<size_t>(n));
    nstarted_ = 0;
    return n;
}

int Inferno::take_ended(int* out, int max) {
    int n = nended_ < max ? nended_ : max;
    memcpy(out, ended_, sizeof(int) * static_cast<size_t>(n));
    nended_ = 0;
    return n;
}

}  // namespace fire
