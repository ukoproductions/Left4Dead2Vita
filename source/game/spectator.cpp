// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "spectator.h"

#include <math.h>
#include <string.h>

namespace spectate {

namespace {

constexpr float kDeg = 3.14159265f / 180.f;

float turn_to(float from, float to) {  // the short way round, in degrees
    float d = fmodf(to - from, 360.f);
    if (d > 180.f) d -= 360.f;
    if (d < -180.f) d += 360.f;
    return d;
}

// [Bin] server.dll 0x10308e80: the living, and somebody who has just died, as long as their own camera stays with the body.
bool can_be_watched(const Target& t) { return !t.dead || t.dead_for < kDeathTime; }

// [Bin] client.dll 0x10253780: how high over the feet the point is that the camera looks at: near the eye for a camera close by
// (spec_closeup_range 10), at 0.7 of the hull for one further away than 75 (spec_longshot_range), and between the two in between.
float look_at_height(const Subject& s, float dist) {
    constexpr float kClose = 10.f, kFar = 75.f;
    const float far_h = 0.7f * s.hull, near_h = s.eye + (s.tall ? 5.f : 0.f);
    if (dist > kFar) return far_h;
    if (dist < kClose) return near_h;
    return near_h + (far_h - near_h) * (1.f - cosf(1.57f * (dist - kClose) / (kFar - kClose)));
}

}  // namespace

void Spectator::update(bool dead, const float look[2], const Input& in, const Target* t, int n, float dt, bool at_once) {
    if (!dead) {
        view_ = View::None;  // ideal_ stays: [Bin] the server writes it back into cl_ideal_spec_mode
        target_ = -1;
        dead_for_ = 0;
        return;
    }
    if (view_ == View::None) {
        yaw_ = look[0];
        pitch_ = look[1];
        dead_for_ = dist_ = still_ = 0;
        if (at_once) dead_for_ = kDeathTime;
        target_ = -1;
    } else {
        dead_for_ += dt;
    }
    yaw_ += in.left;
    pitch_ = fmaxf(-89.f, fminf(89.f, pitch_ + in.down));
    still_ = fabsf(in.left) > 0.001f || fabsf(in.down) > 0.001f ? 0.f : still_ + dt;
    view_ = View::Body;
    if (dead_for_ < kDeathTime) return;
    int at = -1, first = -1, last = -1, after = -1, before = -1;
    for (int k = 0; k < n; ++k) {
        if (!can_be_watched(t[k])) continue;
        if (first < 0) first = k;
        if (at >= 0 && after < 0) after = k;
        if (t[k].id == target_) at = k, before = last;
        last = k;
    }
    if (first < 0) return;  // [Ours] nobody left to watch: the body
    // [Bin] server.dll 0x10335740: the one after or before, round the list; from somebody no longer in it, to the first.
    if (at < 0) at = first;
    else if (in.next) at = after >= 0 ? after : first;
    else if (in.previous) at = before >= 0 ? before : last;
    target_ = t[at].id;
    if (in.mode) ideal_ = ideal_ == View::Chase ? View::Eyes : View::Chase;  // [Bin] 0x101751e3; spec_allowroaming 0
    view_ = t[at].dead ? View::Chase : ideal_;  // [Bin] client.dll 0x10255b60: a dead one is watched from behind
}

void Spectator::camera(const Subject& s, const coll::World& w, const float from[3], float dt, float pos[3], float ang[3]) {
    if (view_ == View::Eyes) {
        dist_ = 0;  // [SDK] CalcInEyeCamView
        memcpy(pos, s.feet, 3 * sizeof(float));
        pos[2] += s.eye;
        ang[0] = s.yaw, ang[1] = s.pitch, ang[2] = s.roll;
        return;
    }
    // [Bin] client.dll 0x10255d70 (spec_lockedchasecam 1): three seconds after the last touch the view swings behind the one who
    // is watched, 15 degrees to the side of where they look and 15 down, by 1.5 of what is missing a second.
    if (view_ == View::Chase && still_ > 3.f) {
        yaw_ += turn_to(yaw_, s.yaw + 15.f) * 1.5f * dt;
        pitch_ = fmaxf(-89.f, fminf(89.f, pitch_ + turn_to(pitch_, s.pitch + 15.f) * 1.5f * dt));
    }
    // [Bin] 0x10066370, 0x10066ed0: backwards from the point looked at, 48 units further each second up to 96
    // (spec_chasedistance), as far as a box of 12 gets.
    float mid[3] = {s.feet[0], s.feet[1], s.feet[2]};
    mid[2] += view_ == View::Body ? s.eye : look_at_height(s, dist_);
    dist_ = fmaxf(16.f, fminf(96.f, dist_ + 48.f * dt));
    const float y = yaw_ * kDeg, p = pitch_ * kDeg;
    const float fwd[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
    const float to[3] = {mid[0] - fwd[0] * dist_, mid[1] - fwd[1] * dist_, mid[2] - fwd[2] * dist_};
    const float lo[3] = {-6.f, -6.f, -6.f}, hi[3] = {6.f, 6.f, 6.f};
    coll::Trace t;
    w.trace(mid, to, lo, hi, 0x200400b, &t);  // [Bin] solid, window, grate, moveable, monster
    memcpy(pos, t.start_solid ? mid : t.end, 3 * sizeof(float));
    if (t.fraction < 1.f || t.start_solid) {
        const float d[3] = {mid[0] - from[0], mid[1] - from[1], mid[2] - from[2]};
        dist_ = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    }
    ang[0] = yaw_, ang[1] = pitch_, ang[2] = 0;
}

}  // namespace spectate
