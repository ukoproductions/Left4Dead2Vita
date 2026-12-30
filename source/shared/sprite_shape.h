// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 what of a sprite's square there is to see. A sprite is a square with a picture in it, and much
// of it is clear: smoke fills two fifths of its square, a flame about the same. A clear pixel costs the
// graphics chip as much as any other, and effects lie ten and more deep over each other. So the
// converter measures each picture and the game draws only the shape round what is not clear: the same
// image, less work. [Ours]
//
//   Shape: eight straight sides round everything that shows, for a picture drawn large (`close`: the
//          texture and its first half-size copy) and for one drawn smaller (`far`: to the third). A
//          pixel is mixed from the texels round it, so each counts one texel wider.
//   Solid: for a picture that is one blob, wholly covering in the middle (the goo of the Spitter's
//          acid): eight corners round what shows, and eight inside what covers. What lies under the
//          covering part of a sprite needs no drawing at all (render/particle_renderer.cpp).
//
// Coordinates: the picture's, -1..1 to the right and down. Platform-independent, host-tested.
#pragma once

#include <math.h>
#include <stdint.h>

namespace sprite {

constexpr int kSides = 8;
constexpr int kGrid = 1024;  // the half of the square
constexpr int kCloseMip = 1, kFarMip = 3;

// Side k looks along k x 45 degrees: for a point inside, x * kSide[k][0] + y * kSide[k][1] is at most side[k].
// In whole numbers, and none farther out than its two neighbours let it matter (settle()): so the corners
// always go round in order, and those of the greater of two shapes' sides do as well.
constexpr int kSide[kSides][2] = {{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
struct Shape {
    int16_t close[kSides], far[kSides];
};
constexpr int16_t kWhole[kSides] = {kGrid, 2 * kGrid, kGrid, 2 * kGrid, kGrid, 2 * kGrid, kGrid, 2 * kGrid};

// The eight corners, in order round it: corner k between sides k and k + 1.
inline void corners(const int16_t s[kSides], float out[kSides][2]) {
    constexpr float k = 1.f / kGrid;
    out[0][0] = k * static_cast<float>(s[0]),        out[0][1] = k * static_cast<float>(s[1] - s[0]);
    out[1][0] = k * static_cast<float>(s[1] - s[2]), out[1][1] = k * static_cast<float>(s[2]);
    out[2][0] = k * static_cast<float>(s[2] - s[3]), out[2][1] = k * static_cast<float>(s[2]);
    out[3][0] = k * static_cast<float>(-s[4]),       out[3][1] = k * static_cast<float>(s[3] - s[4]);
    out[4][0] = k * static_cast<float>(-s[4]),       out[4][1] = k * static_cast<float>(s[4] - s[5]);
    out[5][0] = k * static_cast<float>(s[6] - s[5]), out[5][1] = k * static_cast<float>(-s[6]);
    out[6][0] = k * static_cast<float>(s[7] - s[6]), out[6][1] = k * static_cast<float>(-s[6]);
    out[7][0] = k * static_cast<float>(s[0]),        out[7][1] = k * static_cast<float>(s[0] - s[7]);
}

// Its share of the square: that without the four corners it cuts off.
inline float share(const int16_t s[kSides]) {
    const float w = static_cast<float>(s[0] + s[4]), h = static_cast<float>(s[2] + s[6]);
    float cut = 0;
    for (int k = 1; k < kSides; k += 2) {
        const float c = static_cast<float>(s[k - 1] + s[(k + 1) % kSides] - s[k]);
        cut += 0.5f * c * c;
    }
    return (w * h - cut) * (1.f / (4.f * kGrid * kGrid));
}

constexpr int kRays = 8;
struct Solid {
    float mid[2];              // corners k and k + 1 and this make a triangle, of either ring
    float outer[2][kRays][2];  // round what shows: to kCloseMip, to kFarMip
    float inner[2][kRays][2];  // within what covers: the same
    bool ok() const { return inner[0][0][0] != mid[0]; }  // (corner 0 lies to the right of it)
};

// One level of a texture (0: the texture itself): each texel's alpha, and its brightest colour.
struct Level {
    int w = 0, h = 0;
    const uint8_t* alpha = nullptr;
    const uint8_t* light = nullptr;
};

// The two parts of the converter's work: the picture `uv` (u0 v0 u1 v1) of a texture. `adds`: its light is
// added to what is behind it, so where it is black it does not show either.
void measure(const Level* levels, int count, const float uv[4], bool adds, Shape* out);
// The whole texture as one blob. False (and nothing in it) if it is not one.
bool measure_solid(const Level* levels, int count, Solid* out);

}  // namespace sprite
