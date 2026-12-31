// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 What the infected alone see on the walls: where they can climb, and that a way leads nowhere.
//
// [Data] the faces textured tools/climb_versus, tools/climb_alpha and tools/wrongway (.vteam, from the converter). Their
// materials' proxies: PlayerTeam (team 3, the infected), TextureScroll (once a second, upwards), and for the wrong way
// PlayerProximity (0.004 a unit: clear at 250 units, solid close by). The first adds its light, the second is cut out
// at 0.4, the third lies over what is behind it.
#pragma once

#include <vector>

#include "../shared/vteam_format.h"
#include "decals.h"

namespace render {

class TeamMarks {
public:
    bool init();
    void load(const char* data_dir, const vteamfmt::View& v);  // the map's (none: an empty view)
    int count() const { return static_cast<int>(marks_.size()); }
    // `entity(ctx, e)`: where entity e has gone from where it began (12 floats, by rows), or null when it is not to be seen.
    void draw(const DecalView& v, const float eye[3], double now, const float* (*entity)(void*, int), void* ctx);

private:
    struct Mark {
        int entity = 0, kind = 0;
        float mid[3] = {0, 0, 0}, radius = 0;
        uint32_t first = 0, corners = 0;
    };
    std::vector<Mark> marks_;
    std::vector<vteamfmt::Corner> corners_;
    std::vector<float> verts_;
    std::vector<uint16_t> idx_;
    unsigned tex_[vteamfmt::kMarkKinds] = {};
    unsigned prog_ = 0;
    int vp_ = -1, fog_ = -1, fog_color_ = -1, tex_u_ = -1, cut_ = -1;
};

}  // namespace render
