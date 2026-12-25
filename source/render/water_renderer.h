// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: water surfaces, from maps/<name>.vwtr (source/shared/vwtr_format.h).
//
// [Bin] the maths of the game's own compiled water shader (shaders/fxc/water_ps20b and _vs20, the
// variants with a flow map, reflection and refraction, seen from above), read from its bytecode:
// - normal: two samples of the normal map, moved along the flow map's direction in two phases half
//   a period apart (2 x $flow_timeintervalinseconds), each jumping 0.311 of a tile per period; the
//   noise map shifts the phase; blended by how far the second phase is from its middle; xy times
//   (|flow|^2 + 0.1) x $flow_bumpstrength. Without a flow map, the normal map moved by its
//   TextureScroll ([SDK] and $scroll1/$scroll2's two more samples).
// - what is seen through it: the scene behind, tinted by $refracttint, fading to $fogcolor (times
//   the lightmap with $lightmapwaterfog) by the water's fog amount a.
// - added: Fresnel (1 - N.V)^4 times the reflection times $reflecttint, both only where a > 0.05.
// - the game's fog over all of it.
// Here:
// - the reflection is the sky ([Data] $reflectskyboxonly is on for nearly all of them), as a cube
//   sampled along the mirrored view, shifted by the normal as the game shifts its screen lookup.
//   [Ours] the characters are not in it.
// - a comes from a baked depth map (straight down to the ground) instead of the distance through
//   the water to what is behind: [Ours] things standing in the water look as deep as the ground.
// - what is behind is what was drawn: [Ours] it is not shifted by the waves, and the blend is in
//   gamma space like the rest of the renderer.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "../platform/file.h"
#include "../shared/vwtr_format.h"
#include "mat4.h"
#include "texture_cache.h"

namespace render {

class WaterRenderer {
public:
    bool init();  // the programs; false (logged): the water keeps its flat colour
    // The map's water, after its .vmap is loaded. A map without the file or without water: none.
    bool load(const char* data_dir, const char* map, uint32_t materials);  // the .vmap's material count
    void unload();
    bool active() const { return !ranges_.empty(); }
    // Per .vmap material: 1 when this draws it (the world leaves those out), 2: water seen from
    // below, drawn by nobody ([Ours] the camera is never under water).
    const std::vector<uint8_t>& materials() const { return hidden_; }
    void draw(const rmath::Mat4& vp, const float eye[3], const float fog[3], const float fog_color[3], const TextureCache& tex, double now);
    uint32_t draws() const { return draws_; }  // last frame's

private:
    struct Prog {
        unsigned id = 0;
        int mvp = -1, eye = -1, fog = -1, fog_color = -1, depth = -1, scroll = -1, water = -1, time = -1, flow_a = -1, flow_b = -1;
        int w2v0 = -1, w2v1 = -1, ref_x = -1, ref_y = -1, reflect = -1, refract = -1, wfog = -1, lit = -1;
        int tex[5] = {-1, -1, -1, -1, -1};
    };
    struct Range {  // a run of one body's triangles
        uint32_t body, first, count;
        float mn[3], mx[3];
    };
    bool link(Prog& p, const char* fs, const char* what);
    Prog mul_, flow_, still_;
    std::vector<vwtrfmt::Body> bodies_;
    std::vector<Range> ranges_;
    std::vector<uint8_t> hidden_;
    std::vector<unsigned> normal_, flow_tex_, noise_, depth_;  // per body (depth_: its light and depth map)
    unsigned vbo_ = 0, cube_ = 0;
    uint32_t draws_ = 0;
    bool ok_ = false;
};

}  // namespace render
