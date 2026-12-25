// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.51.2 where the survivor's flashlight sits and points, clean-room from client.dll.
//
// [Bin] C_TerrorPlayer's per-frame flashlight update, with r_flashlight_attach_to_viewmodel 1
// (its default) and a survivor (team 2 or 4):
//   - holding a weapon whose script slot ("bucket") is 0 or 1, not on a ladder: the light is
//     the viewmodel's "flashlight" attachment (position and axes), with no extra offset; when
//     the viewmodel has no such attachment, the eye along the view, no offset;
//   - any other slot, or on a ladder: the eye along the view, offset 5 right and 5 down
//     (vec3_origin + right 5, up -5).
// [Bin] CFlashlightEffect's position and orientation step (flashlighteffect.cpp):
//   - the offset is added (eye-relative basis given above);
//   - not on a ladder: a 2-unit hull swept MASK_SOLID from the eye to that point; a hit puts the
//     light at the hit; no hit keeps the offset point when the light starts at the eye, or the
//     unoffset point otherwise (the attachment). On a ladder: the unoffset point.
//   - the beam: the far point (r_flashlightfar 750 along the given forward); its direction and
//     the right/up basis made orthonormal to it.
//   - a 1.5-unit hull swept from the light to the far point (MASK_OPAQUE_AND_NPCS with windows
//     and water); started inside something: the hit is the light itself. Started inside or
//     ended in water: the same sweep without water, and the cut-off distance
//     (r_flashlighttracedistcutoff 32) grows by the water's depth along the beam, at most
//     r_flashlighttracedistwatercutoff 80.
//   - nearer than the cut-off: pull back by the cut-off minus the distance (on a ladder by
//     r_flashlightladderdist 40); off ladders, a 1.5-unit hull swept backwards from
//     r_flashlightbacktraceoffset 0.4 x the cut-off behind the light to 0.1 short of the
//     pull-back limits it to what is clear (less 0.1).
//   - the pull-back eases 0.2 of the way to that each update, never past the cut-off; the light
//     sits that far back along the beam.
// [Bin] its default state: fov 53 both ways, near r_flashlightnear 4 + r_flashlightnearoffsetscale
// 0.3 x the pull-back, far 750, attenuation (constant 0, linear 100, quadratic 0), white,
// no ambient.
#pragma once

#include "collision.h"

namespace flashlight {

constexpr float kFov = 53.f, kNear = 4.f, kNearOffsetScale = 0.3f, kFar = 750.f;
constexpr float kConstant = 0.f, kLinear = 100.f, kQuadratic = 0.f;
constexpr float kOffsetRight = 5.f, kOffsetUp = -5.f;  // r_flashlightoffsetright / up
constexpr float kTraceDistCutoff = 32.f, kTraceDistWaterCutoff = 80.f, kLadderDist = 40.f, kBackTraceOffset = 0.4f;
constexpr float kEpsilon = 0.1f, kDistDrag = 0.2f;
// [Bin] the sweeps' masks: CONTENTS_SOLID|WINDOW|GRATE|WATER|OPAQUE|MOVEABLE|MONSTER and 0x2000
// (the beam), without water (the second and backward sweeps), MASK_SOLID (eye to light).
constexpr uint32_t kBeamMask = 0x20060abu, kBeamDryMask = 0x200608bu, kSolidMask = 0x200400bu;

struct Basis {
    float pos[3];
    float fwd[3], right[3], up[3];
};

struct Input {
    Basis eye;             // the eye and the view's axes
    bool attachment = false;  // the viewmodel's "flashlight" attachment, this frame
    Basis att;
    int weapon_slot = -1;  // the held item's script slot (-1: nothing held)
    bool on_ladder = false;
};

struct Light {
    float pos[3];
    float fwd[3], right[3], up[3];
    float near_z, far_z, fov;
};

class Aim {
public:
    void reset() { dist_mod_ = 0; }
    // One update (the game's is once per frame).
    Light update(const Input& in, const coll::World& w);
    float pull_back() const { return dist_mod_; }

private:
    float dist_mod_ = 0;  // [Bin] m_flDistMod
};

}  // namespace flashlight
