// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the light the game throws on the survivor you watch while a Special Infected holds them
// or they hang from an edge, and how it darkens everything else meanwhile (its "cinematic
// light"). Clean-room from client.dll 0x102708b0 and its settings' defaults.
//
// [Bin] The first of these that holds:
//   - a Hunter on them: over the Hunter, red;
//   - a Jockey on them: over themselves, yellow (0.3, 0.3, 0);
//   - a Charger pounding them: over the Charger, red (while it only carries them: none);
//   - hanging from an edge: over themselves, red;
//   - hanging from a Smoker's tongue: from 45 units past them, along the way the tongue first
//     pulled turned level, 80 up, pointed at the middle of their collision box; red, coming up
//     over the light's first 3 seconds;
//   - dragged by the tongue for more than a second, or healing themselves: a weak white
//     (0.3 each), and nothing else darkens.
// Being plainly down is not among them (that gets a screen effect instead).
//
// [Bin] The light is the flashlight's own: linear attenuation 100, near 4, far 750, the texture
// effects/spotlight for a cookie, straight down unless said. While it is on it takes the place of
// the player's flashlight ([SDK] Alien Swarm's CFlashlightEffectManager override).
//
// [Bin] Its colour is (cl_cinematiclight_r 3, _g 0.3, _b 0.05), or the one above, times _scale 7,
// divided by the scene's tonemap scale S; the scene's scale is held at _tonemap 0.4 x S. Drawn
// ([Bin] stdshader_dx9.dll: r_flashlightbrightness 0.25, times 2.5 where the graphics card blends
// in linear light, as every one of the last fifteen years does), the light adds
//   colour x 7 / S x 0.25 x 2.5 x (0.4 x S)
// over the surface's albedo, in linear light: S cancels out, whatever our maps' exposure is.
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

namespace cinelight {

constexpr float kRed[3] = {3.f, 0.3f, 0.05f}, kYellow[3] = {0.3f, 0.3f, 0.f}, kWhite[3] = {0.3f, 0.3f, 0.3f};
constexpr float kTonemap = 0.4f, kScale = 7.f;
constexpr float kBrightness = 0.25f, kSrgbBlend = 2.5f;
constexpr float kNear = 4.f, kFar = 750.f;
constexpr float kFadeIn = 3.f;  // hanging from a tongue

enum class Why : uint8_t { None, Pounced, Ridden, Pounded, Ledge, Hung, Dragged, HealSelf };

struct Input {
    Why why = Why::None;
    float body[3] = {0, 0, 0};   // the survivor's origin
    float other[3] = {0, 0, 0};  // Pounced: the Hunter's; Pounded: the Charger's
    float height = 72.f;         // the collision box's
    float pull[2] = {1, 0};      // Hung: the tongue's first direction, from the Smoker to the survivor
    float yaw_deg = 0;           // HealSelf: where the eyes look
};

struct Light {
    bool on = false;
    float pos[3] = {0, 0, 0};
    float fwd[3] = {0, 0, -1}, right[3] = {1, 0, 0}, up[3] = {0, 1, 0};
    float fov = 70.f;            // both ways
    float rgb[3] = {0, 0, 0};    // added over the albedo, linear
    float scene = 1.f;           // the scene's own light, linear
};

// The same as a factor on display values (gamma 2.2, [SDK] LinearToGammaFullRange).
inline float to_display(float linear) { return linear >= 1.f ? 1.f : powf(linear, 1.f / 2.2f); }

class Cinematic {
  public:
    // Once a frame.
    const Light& update(const Input& in, float dt) {
        const bool was = l_.on;
        l_ = Light();
        if (in.why == Why::None) return l_;
        l_.on = true;
        on_for_ = was ? on_for_ + dt : 0.f;  // [Bin] the 3 s timer starts when the light comes on
        const float* c = in.why == Why::Ridden ? kYellow : in.why == Why::Dragged || in.why == Why::HealSelf ? kWhite : kRed;
        const bool dims = c != kWhite;
        float k = 1.f, raise = 120.f;
        const float* at = in.body;
        switch (in.why) {
            case Why::Pounced: at = in.other; raise = 90.f; l_.fov = 68.f; break;
            case Why::Ridden: l_.fov = 68.f; break;
            case Why::Pounded: at = in.other; break;
            case Why::Dragged: raise = 90.f; l_.fov = 60.f; break;
            case Why::Hung: {
                const float len = sqrtf(in.pull[0] * in.pull[0] + in.pull[1] * in.pull[1]);
                raise = 80.f;
                if (len > 0.f)
                    for (int i = 0; i < 2; ++i) l_.pos[i] = in.pull[i] / len * 45.f;
                k = on_for_ < kFadeIn ? on_for_ / kFadeIn : 1.f;
                break;
            }
            case Why::HealSelf: {
                const float r = in.yaw_deg * 3.14159265f / 180.f;
                raise = 140.f;
                l_.pos[0] = cosf(r) * 90.f;
                l_.pos[1] = sinf(r) * 90.f;
                l_.fov = 40.f;
                break;
            }
            default: break;
        }
        for (int i = 0; i < 3; ++i) l_.pos[i] += at[i];
        l_.pos[2] += raise;
        if (in.why == Why::Hung) aim(in.body, in.height * 0.5f);
        if (in.why == Why::HealSelf) aim(in.body, 0.f);
        l_.scene = dims ? 1.f + (kTonemap - 1.f) * k : 1.f;
        for (int i = 0; i < 3; ++i) l_.rgb[i] = c[i] * kScale * k * kBrightness * kSrgbBlend * l_.scene;
        return l_;
    }
    const Light& light() const { return l_; }

  private:
    // Points the light at `up` over a survivor's origin. (The cookie is round: how the light is
    // turned about its own direction does not show.)
    void aim(const float* body, float up) {
        float f[3] = {body[0] - l_.pos[0], body[1] - l_.pos[1], body[2] + up - l_.pos[2]};
        const float len = sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        if (len < 1e-3f) return;
        for (float& v : f) v /= len;
        // The level direction at right angles to it, then the third.
        float r[3] = {f[1], -f[0], 0.f};
        const float rl = sqrtf(r[0] * r[0] + r[1] * r[1]);
        if (rl < 1e-4f) r[0] = 1.f, r[1] = 0.f;
        else r[0] /= rl, r[1] /= rl;
        memcpy(l_.fwd, f, sizeof f);
        memcpy(l_.right, r, sizeof r);
        l_.up[0] = r[1] * f[2] - r[2] * f[1];
        l_.up[1] = r[2] * f[0] - r[0] * f[2];
        l_.up[2] = r[0] * f[1] - r[1] * f[0];
    }
    Light l_;
    float on_for_ = 0;
};

}  // namespace cinelight
