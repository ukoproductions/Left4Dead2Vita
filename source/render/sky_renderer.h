// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Draws a map's 2D skybox: a cube centred on the eye, drawn before the world with depth test
// and depth writes off, so the world covers it. Face order and orientation follow Source
// (Quake 2): rt +X, lf -X, bk +Y, ft -Y, up, dn. Side textures cover the upper half of each
// side ($basetexturetransform "scale 1 2"); clamping repeats their bottom row below that.
#pragma once

#include <stdint.h>

#include "mat4.h"
#include "texture_cache.h"
#include "vlamp_format.h"

namespace render {

class SkyRenderer {
public:
    bool init();  // compiles the sky program
    // Uses textures first .. first+5 of the cache (vmap header sky_texture), or none for kNone.
    // v0.66.4 `sides`: what the six pictures' values stand for, shown at `exposure` (maps/<name>.vlamp); null for a
    // map converted before it: they are shown as they are.
    void set(const TextureCache& tc, uint32_t first, const vlampfmt::SkySide* sides, float exposure);
    void clear() { has_ = false; }
    bool has_sky() const { return has_; }
    // view_proj must be built from a view matrix WITHOUT translation (camera at the origin).
    void draw(const rmath::Mat4& view_proj_rot) const;

private:
    unsigned prog_ = 0;
    int mvp_ = -1, tex_ = -1, sky_ = -1;
    float white_[6][4] = {};  // of each side: what a texel of 1 is shown as, and what its alpha adds to that
    unsigned vbo_ = 0;
    unsigned faces_[6] = {};
    bool has_ = false;
};

}  // namespace render
