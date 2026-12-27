// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "hit_marks.h"

#include <math.h>
#include <string.h>

namespace hitmark {
namespace {

constexpr float kPi = 3.14159265f;

void normalise(float v[3]) {
    const float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l <= 0.f) return;
    for (int k = 0; k < 3; ++k) v[k] /= l;
}

// [SDK] a proportional number of the HUD's layout: of a screen 480 high, a whole number of pixels.
float scaled(float v, const View& view) { return static_cast<float>(static_cast<int>(v * static_cast<float>(view.height) / 480.f)); }

// [Bin] half a mark's width or height, in whole pixels.
float half_of(const float range[2], float share, const View& v) {
    const float lo = scaled(range[0], v), hi = scaled(range[1], v);
    return static_cast<float>(static_cast<int>((lo + (hi - lo) * share) * 0.5f));
}

// From the eye to 20 above the attacker's eyes, one long.
void toward(const float at[3], const View& v, float dir[3]) {
    dir[0] = at[0] - v.eye[0];
    dir[1] = at[1] - v.eye[1];
    dir[2] = at[2] + 20.f - v.eye[2];
    normalise(dir);
}

void add_noise(float dir[3], const float noise[3]) {
    for (int k = 0; k < 3; ++k) dir[k] += noise[k];
    normalise(dir);
}

}  // namespace

void place(const float dir[3], float radius, const View& v, float* x, float* y, float* angle) {
    const float yaw = v.yaw * kPi / 180.f, pitch = v.pitch * kPi / 180.f;
    const float cy = cosf(yaw), sy = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch);
    const float fwd[3] = {cp * cy, cp * sy, -sp}, right[3] = {sy, -cy, 0.f}, up[3] = {sp * cy, sp * sy, cp};
    // The way it looks, level with the ground.
    float flat[3] = {fwd[0], fwd[1], 0.f};
    normalise(flat);
    const float front = dir[0] * flat[0] + dir[1] * flat[1] + dir[2] * flat[2];
    // A point before the eye, moved toward the attacker; for one behind also lowered.
    float to[3];
    for (int k = 0; k < 3; ++k) to[k] = 20.f * fwd[k] + 10.f * dir[k];
    if (front <= 0.f) to[2] += 72.f * front;
    const float ahead = to[0] * fwd[0] + to[1] * fwd[1] + to[2] * fwd[2];
    float ox, oy;
    if (ahead > 0.001f) {
        // Where that is on the screen, from its middle, in whole pixels.
        const float half = static_cast<float>(v.width) * 0.5f / (v.half_tan * ahead);
        ox = static_cast<float>(static_cast<int>((to[0] * right[0] + to[1] * right[1] + to[2] * right[2]) * half));
        oy = static_cast<float>(static_cast<int>(-(to[0] * up[0] + to[1] * up[1] + to[2] * up[2]) * half));
    } else {
        // Behind the eye: by the ground's directions alone.
        ox = dir[0] * flat[1] - dir[1] * flat[0];
        oy = -front;
    }
    const float turn = -(atan2f(ox, oy) + kPi);
    *x = static_cast<float>(static_cast<int>(static_cast<float>(v.width / 2) + radius * sinf(turn)));
    *y = static_cast<float>(static_cast<int>(static_cast<float>(v.height / 2) - radius * cosf(turn)));
    *angle = turn;
}

void Marks::hit(float amount, const dmg::By& by, const Finder& find, const View& v, double now, const float noise[3]) {
    const int damage = static_cast<int>(fmaxf(0.f, fminf(kMaxDamage, amount)));
    float at[3] = {v.eye[0], v.eye[1], v.eye[2]};
    const bool known = find(by, at);
    Mark m;
    m.damage = damage;
    m.start = now;
    m.end = now + kLife;
    m.by = known ? by : dmg::By();
    toward(at, v, m.dir);
    for (int k = 0; k < 3; ++k) m.noise[k] = noise[k] * kNoise;
    add_noise(m.dir, m.noise);
    if (known)
        for (int i = 0; i < count_; ++i) {
            Mark& o = mark_[i];
            if (!(o.by == by)) continue;  // it has one already: as if new, but as large as its hardest hit
            if (damage > o.damage) o.damage = damage;
            o.start = m.start;
            o.end = m.end;
            memcpy(o.dir, m.dir, sizeof o.dir);
            return;
        }
    if (count_ == kMost) memmove(mark_, mark_ + 1, sizeof(Mark) * static_cast<size_t>(--count_));
    mark_[count_++] = m;
}

int Marks::draw(const Finder& find, const View& v, double now, Quad* out, int max) {
    int n = 0;
    for (int i = count_ - 1; i >= 0; --i) {
        Mark& m = mark_[i];
        float at[3];
        if (m.by.kind != dmg::By::Kind::Unknown && find(m.by, at)) {
            toward(at, v, m.dir);
            add_noise(m.dir, m.noise);
        }
        if (now >= m.end) {
            memmove(mark_ + i, mark_ + i + 1, sizeof(Mark) * static_cast<size_t>(count_ - i - 1));
            --count_;
            continue;
        }
        if (n == max) continue;
        const float age = static_cast<float>(now - m.start);
        const float in = fminf(age, kTravel) / kTravel, wide = scaled(kFrom, v), narrow = scaled(kTo, v);
        const float share = static_cast<float>(m.damage) / kMaxDamage;
        const float hw = half_of(kWide, share, v), hh = half_of(kTall, share, v);
        Quad q;
        float x, y;
        place(m.dir, wide + (narrow - wide) * in, v, &x, &y, &q.angle);
        const float gone = age / static_cast<float>(m.end - m.start);
        q.alpha = gone <= kSolid ? 1.f : 1.f - (gone - kSolid) / (1.f - kSolid);
        q.x = x - hw;
        q.y = y - hh;
        q.w = hw * 2.f;
        q.h = hh * 2.f;
        out[n++] = q;
    }
    return n;
}

}  // namespace hitmark
