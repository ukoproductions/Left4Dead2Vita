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
// upper half), and their HDR scale (0: LDR).
struct SkySide {
    const vtf::Texture* vtf = nullptr;
    float hdr_scale = 0;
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
