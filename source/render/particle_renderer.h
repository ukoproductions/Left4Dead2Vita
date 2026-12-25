// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: draws particles::System. SpriteCard materials ([SDK] spritecard shader, the .vmt
// values from pcfconv): camera-facing sprites turned by the particle's roll, or trails along
// the velocity (render_sprite_trail); the sheet frame for the particle's age, blended with the
// next one when the material has $blendframes (one texture read when it has not); texture x
// colour x $overbrightfactor (colour and fog passed at half precision, 0.55.7); alpha blended,
// additive, or $addself; sprites limited to $maxsize of the screen and faded between
// $startfadesize and $endfadesize. Depth tested, not written. Fog as the world's.
//
// v0.66.2 [Bin] spritecard_vs20, client.dll 0x103c9910: sprites that stand upright and turn round
// their axis toward the camera (orientation_type 1), or lie flat as a control point does (2);
// $distancealpha materials cut where their alpha says half, with an outline round it (the Spitter's
// spit in the air); the goo of its acid, a Refract material: the picture behind it bent by a normal
// map and turned green. An effect with several renderers is drawn by each.
#pragma once

#include <stdint.h>

#include <vector>

#include "mat4.h"
#include "../game/particles.h"

namespace render {

class PixelVis;

struct ParticleView {
    rmath::Mat4 view_proj;
    float eye[3], fwd[3], right[3], up[3];
    float tan_half_vfov;          // of the projection drawn with
    float fog[3] = {0, 0, 0};     // as WorldRenderer (rmath::fog_params)
    float fog_color[3] = {0, 0, 0};
    // v0.66.2 the picture behind (PostEffect::scene), for what bends it. 0: not drawn.
    unsigned scene = 0;
    float scene_top = 1.f;
};

struct ParticleDrawStats {
    uint32_t particles = 0, draws = 0;
};

class ParticleRenderer {
public:
    bool init();  // compiles the program; false (logged) on error
    // Loads each material's texture (<data_dir>/textures/<texture>.vtex).
    void load(const char* data_dir, const vpcf::View& v);
    // Draws the systems with SYS_VIEW_MODEL set to `view_model`.
    void draw(const particles::System& s, const ParticleView& pv, bool view_model, ParticleDrawStats* stats);
    // 0.55.7: colour and fog amount reach the fragment programs at half precision (0.55.6's
    // trial, kept). The before/after capture (main.cpp) switches to the float programs per frame;
    // prepare_capture builds them (not built at start-up unless the half set fails).
    void set_half_inputs(bool on) { half_inputs_ = on; }
    bool half_inputs() const { return half_ok_ && (half_inputs_ || !float_ok_); }
    bool prepare_capture();  // both sets ready; false if either can't be built
    // 0.55.11: the pixel visibility the renderers' pixel input reads (nullptr: counts as fully
    // visible; main.cpp sets it).
    void set_pixel_vis(PixelVis* pv) { pixel_vis_ = pv; }
    // v0.66.2 whether an effect needs ParticleView::scene; `seen`: one in view with something to draw.
    bool bends_light(const particles::System& s, bool seen) const;

private:
    struct Prog {
        unsigned id = 0;
        int vp = -1, fog = -1, fog_color = -1, tex = -1, params = -1;
        int edge = -1, scene = -1, noise = -1;  // v0.66.2 the cut sprites', the goo's
    };
    bool build(Prog& p, unsigned vs, const char* fs, const char* what);
    bool build_set(int half);     // compiles and links one precision's six programs
    Prog progs_[2][2][3];         // [half inputs][$blendframes][vpcf::Blend: alpha, additive, addself]
    Prog cut_[2];                 // v0.66.2 [blended, additive]
    Prog mod_;                    // v0.66.2 vpcf::BLEND_MOD2X
    Prog goo_;
    std::vector<unsigned> noise_;  // per material: the goo's second texture
    bool ready_ = false;
    bool half_ok_ = false;        // the half set compiled and linked
    bool float_ok_ = false;       // the float set compiled and linked (built on demand)
    bool half_inputs_ = true;
    std::vector<unsigned> tex_;   // per material (0: missing)
    std::vector<float> verts_;          // four corners per particle
    std::vector<uint16_t> quad_idx_;    // 0 1 2 0 2 3 per quad (built once, grows)
    std::vector<uint32_t> order_;
    PixelVis* pixel_vis_ = nullptr;
};

// 0.55.3: the particle programs' source, so the fill test (fill_test.cpp) measures them as they
// are drawn.
const char* particle_vs_source();
const char* particle_fs_source(int blend, bool blendframes);  // vpcf::Blend: alpha, additive, addself

}  // namespace render
