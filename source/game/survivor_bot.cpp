// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survivor_bot.h"

#include <math.h>

namespace sbot {

namespace {
float wrap(float a) {
    while (a > 180.f) a -= 360.f;
    while (a < -180.f) a += 360.f;
    return a;
}
}  // namespace

float saccade(float cur, float want, float speed, float dt) {
    const float d = wrap(want - cur);
    const float step = speed * dt;
    if (d > step) return wrap(cur + step);
    if (d < -step) return wrap(cur - step);
    return wrap(want);
}

bool want_follow(float dist, bool moving, const Tuning& t) {
    return moving ? dist > t.separation_range : dist > t.neighbor_range;
}

bool common_dangerous_if_seen(float dist, bool calm, int crowd, const Tuning& t) {
    if (!calm) return true;
    if (dist < t.threat_medium) return true;
    if (dist >= t.threat_far) return false;
    return crowd >= kThreatCrowd;
}

namespace {
float approach_part(float from, float to, float k) {  // by the fraction k of the way, all of it at most
    const float d = to - from, s = d * k;
    return fabsf(s) > fabsf(d) ? to : from + s;
}
}  // namespace

void Body::update(const In& in) {
    const float speed = hypotf(in.vel[0], in.vel[1]);
    const bool moving = speed > 0.5f;
    if (in.down) feet = goal;
    if (!set) {
        feet = goal = in.eye_yaw;
        eye_was = in.eye_yaw;
        turned_at = 0;
        set = true;
    }
    if (in.eye_yaw != eye_was) {
        eye_was = in.eye_yaw;
        turned_at = in.now;
    }
    const float way = moving ? atan2f(in.vel[1], in.vel[0]) * 57.2957795f : 0.f;
    if (moving && speed > in.top_speed * 0.9f) goal = fabsf(wrap(way - in.eye_yaw)) > 100.f ? wrap(way + 180.f) : way;
    if (in.square || (in.now - turned_at > 2.f && !in.down)) goal = in.eye_yaw;
    const float most = in.down ? 360.f : 90.f;
    const float off = wrap(goal - in.eye_yaw);
    if (fabsf(off) > most) goal = in.eye_yaw + (off > 0 ? most : -most);
    if (feet != goal) {
        const float d = wrap(goal - feet), a = fabsf(d);
        // More than a quarter turn: round by the side the view is on.
        const float side = a > 90.f ? wrap(in.eye_yaw - feet) : d;
        float slow = 1.f;
        if (a < 45.f) slow = fminf(fmaxf(a / 45.f, 0.01f), 1.f);
        const float k = in.square ? 5.f : moving ? 2.f : 1.f;
        const float step = fminf(slow * 180.f * k, 100.f * k) * in.dt;  // mp_feetyawrate 180, mp_feetmaxyawrate 100
        feet = step > a ? wrap(goal) : wrap(feet + (side > 0 ? step : -step));
    }
    // The legs: the way it moves seen from the feet; [Data] move_y -1 is the clip to the left.
    move_x = move_y = 0;
    if (moving && in.top_speed > 0) {
        const float part = fminf(fmaxf(speed / in.top_speed, 0.01f), 1.f), r = wrap(feet - way) * 0.0174532925f;
        move_x = cosf(r) * part;
        move_y = sinf(r) * part;
    }
    // The body turns a part of the way and the head the rest.
    body_pitch = approach_part(body_pitch, in.eye_pitch, 12.f * in.dt);
    head_pitch = approach_part(head_pitch, in.eye_pitch - body_pitch, 12.f * in.dt);
    float turn = wrap(in.eye_yaw - feet);
    if (turn > 90.f) turn = 180.f - turn;
    else if (turn < -90.f) turn = -180.f - turn;
    body_yaw = approach_part(body_yaw, turn, 2.f * (moving ? 5.f : 3.f) * in.dt);
    head_yaw = approach_part(head_yaw, turn - body_yaw, 20.f * in.dt);
}

}  // namespace sbot
