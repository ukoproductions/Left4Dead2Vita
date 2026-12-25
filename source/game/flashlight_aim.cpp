// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.51.2 the survivor's flashlight placement (see flashlight_aim.h for the facts).
#include "flashlight_aim.h"

#include <math.h>
#include <string.h>

namespace flashlight {
namespace {

float dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float dist(const float a[3], const float b[3]) {
    const float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return sqrtf(dot(d, d));
}
void normalize(float v[3]) {
    const float l = sqrtf(dot(v, v));
    if (l > 0) for (int k = 0; k < 3; ++k) v[k] /= l;
}
// v -= dot(a, v) a, then normalised.
void remove_along(float v[3], const float a[3]) {
    const float d = dot(a, v);
    for (int k = 0; k < 3; ++k) v[k] -= d * a[k];
    normalize(v);
}
bool hit(const coll::Trace& t) { return t.fraction < 1.f || t.all_solid || t.start_solid; }
void hull(const coll::World& w, const float a[3], const float b[3], float half, uint32_t mask, coll::Trace* t) {
    const float mn[3] = {-half, -half, -half}, mx[3] = {half, half, half};
    w.trace(a, b, mn, mx, mask, t);
}

}  // namespace

Light Aim::update(const Input& in, const coll::World& w) {
    // The player's choice of origin, axes and offset (attach_to_viewmodel).
    const bool slot_ok = in.weapon_slot == 0 || in.weapon_slot == 1;
    const bool use_att = in.weapon_slot >= 0 && slot_ok && !in.on_ladder && in.attachment;
    float off_r = 0, off_u = 0;
    if (in.weapon_slot >= 0 && (!slot_ok || in.on_ladder)) {
        off_r = kOffsetRight;
        off_u = kOffsetUp;
    }
    const Basis& b = use_att ? in.att : in.eye;

    // Origin: the offset point, kept clear of walls by a sweep from the eye.
    float pos[3];
    for (int k = 0; k < 3; ++k) pos[k] = b.pos[k] + b.right[k] * off_r + b.up[k] * off_u;
    if (in.on_ladder) {
        memcpy(pos, b.pos, sizeof pos);
    } else {
        coll::Trace t;
        hull(w, in.eye.pos, pos, 2.f, kSolidMask, &t);
        if (hit(t)) memcpy(pos, t.end, sizeof pos);
        else if (use_att) memcpy(pos, b.pos, sizeof pos);  // the light does not start at the eye
    }

    // The beam and its orthonormal basis.
    float target[3], dir[3], right[3], up[3];
    for (int k = 0; k < 3; ++k) {
        target[k] = pos[k] + b.fwd[k] * kFar;
        dir[k] = target[k] - pos[k];
        right[k] = b.right[k];
        up[k] = b.up[k];
    }
    normalize(dir);
    normalize(right);
    normalize(up);
    remove_along(up, dir);
    remove_along(right, dir);
    remove_along(right, up);

    // How near the beam meets something, water adding to the cut-off.
    float cutoff = kTraceDistCutoff;
    coll::Trace beam;
    hull(w, pos, target, 1.5f, kBeamMask, &beam);
    float beam_end[3];
    memcpy(beam_end, beam.start_solid ? pos : beam.end, sizeof beam_end);
    if (beam.start_solid || (beam.contents & vmapfmt::CONTENTS_WATER)) {
        coll::Trace dry;
        hull(w, pos, target, 1.5f, kBeamDryMask, &dry);
        cutoff += dist(dry.end, beam_end);
        if (cutoff > kTraceDistWaterCutoff) cutoff = kTraceDistWaterCutoff;
    }
    float want = 0;
    const float d = dist(beam_end, pos);
    if (cutoff > d) {
        const float pull = in.on_ladder ? kLadderDist : cutoff - d;
        want = pull;
        if (!in.on_ladder) {
            float from[3], to[3];
            for (int k = 0; k < 3; ++k) {
                from[k] = pos[k] - dir[k] * (kBackTraceOffset * cutoff);
                to[k] = pos[k] - dir[k] * (pull - kEpsilon);
            }
            coll::Trace back;
            hull(w, from, to, 1.5f, kBeamDryMask, &back);
            if (hit(back)) {
                const float clear = dist(back.end, pos) - kEpsilon;
                if (pull > clear) want = clear;
            }
        }
    }
    dist_mod_ += (want - dist_mod_) * kDistDrag;
    if (dist_mod_ > cutoff) dist_mod_ = cutoff;

    Light l;
    for (int k = 0; k < 3; ++k) {
        l.pos[k] = pos[k] - dir[k] * dist_mod_;
        l.fwd[k] = dir[k];
        l.right[k] = right[k];
        l.up[k] = up[k];
    }
    l.fov = kFov;
    l.near_z = kNear + kNearOffsetScale * dist_mod_;
    l.far_z = kFar;
    return l;
}

}  // namespace flashlight
