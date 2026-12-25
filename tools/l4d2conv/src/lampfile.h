// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: writes maps/<name>.vlamp (source/shared/vlamp_format.h): the light of lamps with a style, the
// materials of the map's sprites and spotlights, the sky's light, the materials' looks and the props' paint.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "bsp.h"
#include "gamefs.h"
#include "vmap_writer.h"
#include "vmf.h"

namespace lampfile {

struct Sprites {
    std::vector<vlampfmt::Sprite> list;
    std::vector<std::string> textures;  // to convert: materials/<this>.vtf -> textures/<this>.vtex
    std::vector<std::string> warnings;
};
// The materials of every env_sprite, beam_spotlight and point_spotlight of the map.
Sprites sprites(const vmf::Map& map, const gamefs::GameFS& fs);

// Empty when the map has none of it. `sky`: its six sides (or null). `vmap_size`: the .vmap's file size.
std::vector<uint8_t> build(const vmapw::Stats::LampLight& light, const Sprites& sprites, const vlampfmt::SkySide* sky, const bsp::Map& bm, double exposure,
                           uint32_t vmap_size, int page_size);

}  // namespace lampfile
