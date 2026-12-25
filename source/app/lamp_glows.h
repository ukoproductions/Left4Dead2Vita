// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: what the game draws over its lamps: glow sprites (env_sprite) and spotlights' beams with a halo
// where they start (beam_spotlight, point_spotlight). What they are and whether they are on: ent::System::glows;
// their materials: the .vlamp's; how bright: game/glow_look.h.
//
// The game adds their light to the picture in linear light. [Ours] here the picture is in display values: the
// light is turned into those and laid on with ONE, ONE_MINUS_SRC_COLOR, which is at most .07 from the sum in
// linear light (plain adding: .3).
#pragma once

#include <vector>

#include "collision.h"
#include "entities.h"
#include "vlamp_format.h"
#include "../render/mat4.h"
#include "../render/prop_fade.h"

namespace render {
class PixelVis;
}

class LampGlows {
public:
    bool init();  // its program; false (logged) on error
    // A new map's, once its entities are set up.
    void load(const char* data_dir, const vlampfmt::View& file, const ent::System& ents);
    void unload();

    struct View {
        rmath::Mat4 vp;
        float eye[3], fwd[3], right[3], up[3];
        float fog[3];     // rmath::fog_params
        float exposure;   // of the picture
        float scene;      // render::g_scene
        float pixels;     // of a unit's height one unit away
        bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]);
        float (*opacity)(void* ctx, const float mn[3], const float mx[3], const propfade::Range& r);  // what distance leaves of it
        void* ctx;
    };
    // After the solid things and with the particles, between PixelVis::begin_frame and end_view.
    void draw(const View& v, const ent::System& ents, const coll::World& world, render::PixelVis& vis, float dt);

    struct Stats {
        uint32_t sprites = 0, beams = 0, draws = 0;
        float ms = 0, ms_max = 0;
        uint32_t frames = 0;
    };
    Stats take_stats() {
        const Stats s = stats_;
        stats_ = Stats();
        return s;
    }

private:
    struct Ray {
        float from[3] = {0, 0, 0}, length = -1;
    };
    struct Mine {  // one of ent::System::glows
        const vlampfmt::Sprite *look = nullptr, *halo = nullptr;
        unsigned tex = 0, halo_tex = 0;
        propfade::Range fade;
        float roll = 0;
        float half = 0;  // its larger side's half, at scale 1
        // A spotlight's, as the client keeps it.
        float turn = 0, length = 0;
        uint32_t lit = 0;
        uint8_t rgb[3] = {255, 255, 255};  // its colour when it was switched on
        std::vector<Ray> rays;             // by direction of its turn: 64, or 1
    };
    struct Vertex {
        float pos[3], uv[2], light[3];
    };
    struct Quad {
        unsigned tex;
        bool depth;  // tested
        Vertex v[4];
    };
    void sprite(const View& v, const ent::System& ents, const ent::Glow& g, Mine& m, uint32_t key, render::PixelVis& vis);
    void spotlight(const View& v, const ent::System& ents, const ent::Glow& g, Mine& m, uint32_t key, const coll::World& world, render::PixelVis& vis, float dt);
    unsigned program_ = 0;
    int u_vp_ = -1;
    rmath::Frustum frustum_;  // this frame's
    std::vector<Mine> mine_;
    std::vector<unsigned> textures_;
    std::vector<vlampfmt::Sprite> looks_;  // the file's
    std::vector<Quad> quads_;
    std::vector<Vertex> verts_;
    std::vector<uint16_t> index_;
    Stats stats_;
};
