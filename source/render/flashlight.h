// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The survivor's flashlight as the renderers see it (v0.51.2: placed by game/flashlight_aim).
//
// [Bin] its state for a survivor (client.dll): fov 53, near 4 + 0.3 x the pull-back, far 750,
// attenuation constant 0 / linear 100 / quadratic 0, white; the cookie effects/flashlight001
// ([Bin] the name, [Data] the texture).
// [SDK] the flashlight shader (common_flashlight_fxc.h DoFlashlight): the cookie projected
// through the light's frustum, times saturate(constant + linear / d + quadratic / d^2), times
// saturate(N.L), times a fade from 0.6 x far to far, added as its own pass onto the surface's
// albedo, fogged to black. The cookie's coordinates: [SDK] the light's clip space scaled by
// (0.5, -0.5) and moved by 0.5 (texture v runs down).
// [Bin] stdshader_dx9.dll's flashlight colour scale: r_flashlightbrightness 0.25 with HDR, 2.0
// without; our world is lit by the LDR lightmaps (x2 overbright), so 2.0 ([Bin] the further
// x2.5 is only for sRGB-blending PC hardware).
#pragma once

#include "mat4.h"

namespace render {

struct Flashlight {
    static constexpr float kConstant = 0.f, kLinear = 100.f, kQuadratic = 0.f;
    static constexpr float kScale = 2.f;

    bool on = false;
    float pos[3] = {0, 0, 0};
    float far_z = 750.f;
    rmath::Mat4 vp{};     // world -> the light's clip space
    unsigned cookie = 0;  // GL texture (0: none loaded, no flashlight passes)
    // v0.64.1 light the characters as an added pass after each one's own draw, as before 0.64.1
    // (the breakdown's and the capture's comparison; false in play: in their own pass).
    bool two_pass = false;

    // v0.66.0 this is the light on a held or hanging survivor (game/cinematic_light.h), which takes
    // the flashlight's place while it is on ([SDK] Alien Swarm's CFlashlightEffectManager: the
    // override and the flashlight are one light). `rgb`: its colour over the albedo, in linear
    // light; the renderers add it in linear light as the game does, cookie and all.
    bool cinematic = false;
    float rgb[3] = {1, 1, 1};

    bool lit() const { return on && cookie != 0; }
};

// The flashlight this frame (null or off: none); read by the world and character renderers.
extern const Flashlight* g_flashlight;

// v0.66.0 how bright the scene is drawn this frame: 1, or less while that light dims it (the
// game's tonemap scale; here as a factor on display values). Read by every renderer whose game
// shader takes the tonemap scale ([SDK] FinalOutput with TONEMAP_SCALE_LINEAR); the fog colour
// the application hands them is scaled by the application.
extern float g_scene;

}  // namespace render
