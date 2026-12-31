// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Draws the maps' ropes and cables (game/rope.h).
//
// [Bin] stdshader_dx9.dll, SplineRope: a ribbon that turns its flat side to the eye, `Width` across and never thinner than one
// pixel of the picture, opaque, seen from both sides, with the map's fog. Its texture times the light at the rope's nodes
// (client.dll 0x10092400: the average of the six sides); the round shading is in the converted texture (rope_texture.h).
// [Ours] what hangs still is in the graphics memory, sixteen ropes to a buffer; what moves is written every frame.
#pragma once

#include <stdint.h>

#include <vector>

#include "../game/rope.h"
#include "decals.h"

namespace render {

class RopeRenderer {
public:
    bool init(int screen_w);
    void clear();
    // The ropes of a map, as they hang now; each is lit where its nodes are (`g_model_light`).
    void load(const char* data_dir, const rope::Ropes& ropes);
    // `sees(ctx, mn, mx)`: whether a box may be seen from here (the map's visibility).
    void draw(const DecalView& v, const float eye[3], const rope::Ropes& ropes, bool (*sees)(void*, const float*, const float*), void* ctx);
    int drawn() const { return drawn_; }

private:
    struct Vertex {
        float pos[3], along[4], uv[2];  // along[3]: half the width, to its side
        uint8_t color[4];
    };
    struct Item {
        int rope = -1, tex = -1;
        uint32_t baked = 0, last = 0;   // the versions: in the buffer, and at the last frame
        uint16_t points = 0, first = 0;  // its vertices in the chunk
        uint8_t light[rope::kMaxNodes][3];
    };
    struct Chunk {
        unsigned vbo = 0, ibo = 0;
        int first = 0, count = 0, tex = -1;  // its items
        float mn[3], mx[3];
    };
    void put(const Item& it, const rope::Rope& r, Vertex* out) const;
    void bake(Chunk& c, const rope::Ropes& ropes);
    std::vector<unsigned> tex_;
    std::vector<int> tex_h_;
    std::vector<Item> items_;
    std::vector<Chunk> chunks_;
    std::vector<Vertex> verts_;
    std::vector<uint16_t> idx_;
    int screen_w_ = 960, drawn_ = 0;
    unsigned prog_ = 0;
    int vp_ = -1, fog_ = -1, fog_color_ = -1, tex_u_ = -1, eye_ = -1, min_ = -1, scene_ = -1;
};

}  // namespace render
