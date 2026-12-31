// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: draws particles::System. SpriteCard materials ([SDK] spritecard shader, the .vmt
// values from pcfconv): camera-facing sprites turned by the particle's roll, or trails along
// the velocity (render_sprite_trail); the sheet frame for the particle's age, blended with the
// next one when the material has $blendframes (one texture read when it has not); texture x
// colour x $overbrightfactor (v1.0.6: in the corners' colour); alpha blended,
// additive, or $addself; sprites limited to $maxsize of the screen and faded between
// $startfadesize and $endfadesize. Depth tested ($ignorez: not), not written.
// v1.0.6 [Bin] stdshader_dx9.dll 0x10033a53, spritecard_ps20b: a sprite has no fog; with
// $vertexfogamount its alpha goes down by that much of it. $dualsequence: the colour of a second
// sequence of the sheet under the first's alpha (all the game's smoke and mist).
//
// v0.66.2 [Bin] spritecard_vs20, client.dll 0x103c9910: sprites that stand upright and turn round
// their axis toward the camera (orientation_type 1), or lie flat as a control point does (2);
// $distancealpha materials cut where their alpha says half, with an outline round it (the Spitter's
// spit in the air); the goo of its acid, a Refract material: the picture behind it bent by a normal
// map and turned green. An effect with several renderers is drawn by each.
//
// v1.0.6 The same pictures for less work of the graphics chip: a sprite large on the screen is drawn as the
// shape round what shows of it (source/shared/sprite_shape.h), and of the goo only what is seen (draw_goo).
#pragma once

#include <stdint.h>

#include <vector>

#include "mat4.h"
#include "../game/particles.h"

namespace plat {
class Jobs;
}

namespace render {

class PixelVis;

struct ParticleView {
    rmath::Mat4 view_proj;
    float eye[3], fwd[3], right[3], up[3];
    float tan_half_vfov;          // of the projection drawn with
    float pixels = 0.f;           // v1.0.6 the picture's height in pixels (0: every sprite drawn as its whole square)
    float fog[3] = {0, 0, 0};     // as WorldRenderer (rmath::fog_params)
    float fog_color[3] = {0, 0, 0};  // for the Smoker's tongue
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
    // v1.0.6 every sprite as its whole square, the goo's all over each other (main.cpp BeforeAfterCapture).
    void set_whole(bool on) { whole_ = on; }
    void set_jobs(plat::Jobs* j) { jobs_ = j; }  // v1.1.0
    // 0.55.11: the pixel visibility the renderers' pixel input reads (nullptr: counts as fully
    // visible; main.cpp sets it).
    void set_pixel_vis(PixelVis* pv) { pixel_vis_ = pv; }
    // v0.66.2 whether an effect needs ParticleView::scene; `seen`: one in view with something to draw.
    bool bends_light(const particles::System& s, bool seen) const;

private:
    struct Prog {
        unsigned id = 0;
        int vp = -1, fog = -1, fog_color = -1, tex = -1, params = -1;
        int edge = -1, scene = -1, noise = -1, top = -1;  // v0.66.2 the cut sprites', the goo's
        uint32_t view = 0;                                 // the last view_ it was given
    };
    // v1.0.6 a sprite of the goo: its picture's middle, from it to its right edge and to its lower edge.
    struct Blob {
        float mid[3], x[3], y[3], color[3], alpha;
        float area;      // pixels, about
        int level;       // which of its shapes (sprite::Solid): 0 near, 1 farther, 2 the whole square
        uint16_t first;  // its first corner
    };
    // v1.1.0 one renderer of one system: what it needs, where its corners go, and how many there came to be.
    struct Strip {
        const particles::Instance* in = nullptr;
        const vpcf::Op* r = nullptr;
        uint32_t material = 0;
        bool vis_on = false, goo = false, cut = false, tongue = false, mod = false, dual = false, trims = false;
        int frames = 0;
        particles::VisScales vis;
        float light[3] = {1, 0, 0};
        size_t width = 0, at = 0, index_at = 0, corners = 0, indices = 0;
        uint32_t particles = 0;
    };
    void build(const vpcf::View& v, const ParticleView& pv, Strip& t, int worker);
    void issue(const vpcf::View& v, const ParticleView& pv, const Strip& t, ParticleDrawStats* stats);
    void flush(const vpcf::View& v, const ParticleView& pv, ParticleDrawStats* stats);
    bool build(Prog& p, unsigned vs, const char* fs, const char* what);
    void use(Prog& p, const ParticleView& pv);
    void draw_goo(const vpcf::View& v, uint32_t material, const ParticleView& pv, ParticleDrawStats* stats);
    Prog progs_[3][3];            // [one frame, $blendframes, v1.0.6 $dualsequence][vpcf::Blend: alpha, additive, addself]
    Prog cut_;                    // v0.66.2
    Prog cable_;                  // v1.0.6 the Smoker's tongue: the only one with the world's fog
    Prog mod_[2];                 // v0.66.2 vpcf::BLEND_MOD2X; of a texture without colour
    Prog goo_[2], goo_plain_;     // without blue, with; the mark of what covers
    std::vector<Blob> blobs_;     // the goo of one pool, the last on top
    unsigned goo_vbo_ = 0;
    bool whole_ = false;
    uint32_t view_ = 0;
    float focal_ = 0.f;           // pixels for a unit one unit away, 0: not to be used
    std::vector<uint8_t> moves_;   // v1.0.6 per material: some of its pictures fade into a next one
    std::vector<unsigned> noise_;  // per material: the goo's second texture
    bool ready_ = false;
    std::vector<unsigned> tex_;   // per material (0: missing)
    std::vector<float> verts_;          // four or eight corners per particle
    std::vector<uint16_t> quad_idx_;    // 0 1 2 0 2 3 per quad (built once, grows)
    std::vector<uint16_t> idx_;         // v1.0.6 the triangles when some have eight corners, and the goo's
    std::vector<uint32_t> order_[particles::System::kWorkers];
    plat::Jobs* jobs_ = nullptr;
    std::vector<Strip> strips_;         // to be built and drawn
    size_t floats_ = 0, indices_ = 0, waiting_ = 0;  // their room in verts_ and idx_; their particles
    PixelVis* pixel_vis_ = nullptr;
};

}  // namespace render
