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

    bool lit() const { return on && cookie != 0; }
};

// The flashlight this frame (null or off: none); read by the world and character renderers.
extern const Flashlight* g_flashlight;

}  // namespace render
