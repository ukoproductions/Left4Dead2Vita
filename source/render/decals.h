// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.50.1: decals on the world: bullet holes by surface and blood behind shot infected.
//
// [Data] particles/decals.txt (pcfconv, from scripts/decals_subrect.txt): each group's decals,
// a rectangle of a sheet texture with its $decalscale and $decalScaleVariation, the sheets
// (LightmappedGeneric ones alpha blended, DecalModulate ones "mod2x": the surface times twice
// the texture), and the game-material letter to group table. maps/<name>.vsurf gives each
// collision plane's game material.
//
// [Ours] a decal is a square on the hit plane, clipped to the hit brush's face (v0.50.2) but not
// carried across onto the brush beside it; at most
// kMax are kept (the oldest goes first); an alpha decal is lit by the map's model lighting
// (ModelLight) facing out of the surface, not by the surface's own lightmap.
#pragma once

#include "../shared/vsurf_format.h"

#include <stdint.h>

#include <string>
#include <vector>

#include "../platform/file.h"
#include "mat4.h"

namespace render {

struct DecalView {
    rmath::Mat4 view_proj;
    float fog[3] = {0, 0, 0};  // as WorldRenderer (rmath::fog_params)
    float fog_color[3] = {0, 0, 0};
};

class Decals {
public:
    static constexpr int kMax = 512;

    bool init();                        // the programs; false (logged) on error
    bool load(const char* data_dir);    // particles/decals.txt and its sheets
    // The map's plane materials (maps/<map>.vsurf); `planes` is the map's collision plane count
    // (a file for another conversion of the map is ignored). Clears the decals.
    void load_map(const char* data_dir, const char* map, uint32_t planes);
    void clear() { count_ = next_ = 0; }
    bool ready() const { return ready_ && !groups_.empty(); }

    // The game material of collision plane `plane` (0: unknown).
    const vsurffmt::View& surfaces() const { return surf_; }  // v0.65.0 (footsteps)
    uint8_t material(int plane) const;
    // [Data] the TranslationData group for a game material ("Impact.Concrete" for 'C'), or -1.
    int group_for(uint8_t game_material) const;
    int group(const char* name) const;
    // A random decal of group `g` at `p` on a surface facing `n`, turned `roll` degrees. v0.50.2:
    // `clip` (n x,y,z,d planes, the hit brush's sides, solid behind them) trims the decal to the
    // brush's face so it never hangs into the air past an edge; the hit plane itself is skipped.
    void add(int g, const float p[3], const float n[3], float roll, uint32_t* rng, const float (*clip)[4] = nullptr,
             int clip_count = 0);

    void draw(const DecalView& v);

private:
    struct Sheet {
        unsigned tex = 0;
        int w = 1, h = 1;
        bool mod2x = false;
    };
    struct Entry {
        int sheet = 0;
        float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
        float size_w = 8, size_h = 8;  // world units: the rectangle's pixels times $decalscale
        float variation = 0;
        float weight = 1;
    };
    struct Group {
        std::string name;
        std::vector<Entry> entries;
        float total = 0;
    };
    static constexpr int kMaxCorners = 12;
    struct Decal {
        int sheet = 0;
        int corners = 0;
        float pos[kMaxCorners][3];
        float uv[kMaxCorners][2];
        float rgb[3];
        float mid[3], radius;  // v1.0.6 a ball round it
    };
    struct Prog {
        unsigned id = 0;
        int vp = -1, fog = -1, fog_color = -1, tex = -1;
    };

    bool ready_ = false;
    Prog progs_[2];  // alpha, mod2x
    std::vector<Sheet> sheets_;
    std::vector<Group> groups_;
    int by_letter_[256];
    plat::FileData surf_file_;
    vsurffmt::View surf_;  // v0.65.0 the footsteps' surfaces too
    Decal decals_[kMax];
    int count_ = 0, next_ = 0;
    std::vector<uint16_t> seen_;  // v1.0.6 those in the picture
    std::vector<float> verts_;
    std::vector<uint16_t> idx_;
};

}  // namespace render
