// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Distance fog maths shared by the Vita shaders' uniforms and the host tests (task 13a).
//
// v0.65.0 [Bin] the game's fog, read from its compiled shaders (lightmappedgeneric, water): the
// distance is horizontal, from the eye to the point (their x and y only); the amount is
// clamp((d - start) / (end - start), 0, 1), at most the max density, and the colour goes to the
// fog's by the SQUARE of that amount. It was the view depth and not squared: half way through
// the fog 50% where the game has 25%.
#pragma once

#include "mat4.h"

namespace rmath {

// (start, 1 / (end - start), max density); max density 0 turns fog off.
inline void fog_params(bool enabled, float start, float end, float max_density, float out[3]) {
    const bool on = enabled && end > start && max_density > 0.f;
    out[0] = start;
    out[1] = on ? 1.f / (end - start) : 0.f;
    out[2] = on ? max_density : 0.f;
}

// The share of the way into the fog at horizontal distance d; the vertex programs pass it on.
inline float fog_share(const float p[3], float d) {
    float f = (d - p[0]) * p[1];
    f = f < 0.f ? 0.f : (f > 1.f ? 1.f : f);
    return f > p[2] ? p[2] : f;
}
// How much of the fog's colour there: the fragment programs square it.
inline float fog_amount(const float p[3], float d) {
    const float f = fog_share(p, d);
    return f * f;
}

// The shaders' uniform uFog[3]: the parameters above, then two rows that give the world x and y
// from the eye of any point out of its clip position under `vp` (the eye is where clip x, y and
// w are 0; x, y and w are linear in the position from the eye). So no draw needs its own world
// matrix, moved brush models and props included.
inline void fog_uniforms(const Mat4& vp, const float p[3], float out[12]) {
    out[0] = p[0], out[1] = p[1], out[2] = p[2], out[3] = 0.f;
    // A: rows 0, 1 and 3 of vp (x y z columns); clip (x, y, w) = A (pos - eye).
    const float a[3][3] = {{vp.at(0, 0), vp.at(0, 1), vp.at(0, 2)}, {vp.at(1, 0), vp.at(1, 1), vp.at(1, 2)}, {vp.at(3, 0), vp.at(3, 1), vp.at(3, 2)}};
    const float c00 = a[1][1] * a[2][2] - a[1][2] * a[2][1], c01 = a[1][2] * a[2][0] - a[1][0] * a[2][2], c02 = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    const float det = a[0][0] * c00 + a[0][1] * c01 + a[0][2] * c02;
    const float k = det != 0.f ? 1.f / det : 0.f;
    // Rows x and y of A's inverse, on clip (x, y, z, w) with nothing from z.
    out[4] = c00 * k, out[5] = (a[0][2] * a[2][1] - a[0][1] * a[2][2]) * k, out[6] = 0.f, out[7] = (a[0][1] * a[1][2] - a[0][2] * a[1][1]) * k;
    out[8] = c01 * k, out[9] = (a[0][0] * a[2][2] - a[0][2] * a[2][0]) * k, out[10] = 0.f, out[11] = (a[0][2] * a[1][0] - a[0][0] * a[1][2]) * k;
}

}  // namespace rmath
