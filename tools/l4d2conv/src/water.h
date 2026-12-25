// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: a map's water (maps/<name>.vwtr, source/shared/vwtr_format.h) from its Water materials
// and the finished .vmap.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "vmap_reader.h"
#include "vtf.h"

namespace water {

// The sky's sides as mapconv reads them: rt, lf, bk, ft, up, dn (the sides may show only the
// upper half). `hdr`: rgb x alpha is linear light; else rgb are display values. `light`: what it is times (v0.66.4:
// the sky's own scale and colour, and the map's exposure).
struct SkySide {
    const vtf::Texture* vtf = nullptr;
    bool hdr = false;
    float light[3] = {1, 1, 1};
};

// A lightmap page of the .vmap: its texture's name and its RGBA pixels (half brightness).
struct LightPage {
    std::string texture;
    int size = 0;
    const uint8_t* rgba = nullptr;
};

struct Stats {
    size_t bodies = 0, triangles = 0, depth_bytes = 0;
    std::vector<std::string> textures;  // textures the surfaces use, to be written as .vtex
    std::vector<std::string> warnings;
};

// False when the map has no water (out left empty) or on an error (err set).
bool build(const gamefs::GameFS& fs, const vmapfmt::VmapView& v, const std::vector<SkySide>& sky, const std::vector<LightPage>& light,
           std::vector<uint8_t>& out, Stats* st, std::string* err);

}  // namespace water
