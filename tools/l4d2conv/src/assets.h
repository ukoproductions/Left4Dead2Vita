// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Resolves a mesh's materials against the game install: VMT -> $basetexture -> VTF,
// decoding one mip of each base texture to RGBA for previews / OBJ export.
#pragma once

#include <map>
#include <string>
#include <vector>

#include "gamefs.h"
#include "look.h"
#include "mesh.h"
#include "vmt.h"
#include "vtf.h"

namespace assets {

struct TextureImage {
    std::string name;     // normalized texture path, e.g. "concrete/concrete_floor_10"
    bool ok = false;
    std::string error;
    std::string source;   // where the VTF came from
    int full_w = 0, full_h = 0;  // mip 0 size (used for UV generation)
    int32_t format = vtf::FMT_NONE;
    int frame_count = 1;  // v0.66.4 of the file
    bool alpha = false;   // v0.66.4 the file says it has one
    int mip_count = 0;
    int mip = 0;          // decoded level
    int w = 0, h = 0;     // decoded size
    std::vector<uint8_t> rgba;
    vtf::Texture vtf;     // full parsed VTF, kept only with Options::keep_vtf
    // Infected-shader materials (props such as models/deadbodies): the base texture coloured
    // with the material's own palette rows, full size, RGBA. When set, it replaces `vtf`.
    std::vector<uint8_t> baked;
    int baked_w = 0, baked_h = 0;
    // v0.49: how `baked` is written: DXT1 with mips (a colour bake), DXT5 with mips (an
    // infected tint base, see source/shared/infected_tint.h), or RGBA8, one level (a palette).
    enum class Bake : int { Dxt1, Dxt5, Rgba8 };
    Bake bake_as = Bake::Dxt1;
};

struct MaterialEntry {
    vmt::Material vmt;
    int texture = -1;   // index into Library::textures, -1 if none
    int texture2 = -1;  // WorldVertexTransition $basetexture2, -1 if none
    // v0.49: an Infected-shader material: `texture` is its tint base and `palette` the
    // gradient palette (both in Library::textures); its rows: skin (0-based) and cloth
    // (0-based within the clothing half).
    int palette = -1;
    int tint_skin = 0, tint_cloth = 0;
    // v0.66.4 what its own keys do (look.h); texture2 then holds the glow's mask or the second picture, and
    // `frames` the pictures after the first.
    look::Picture picture;
    vlampfmt::Look look{};
    bool has_look = false;
    std::vector<int> frames;
};

struct Library {
    std::vector<MaterialEntry> materials;  // parallel to Mesh::materials
    std::vector<TextureImage> textures;

    // Base texture sizes per material for mesh::compute_uvs (0x0 when unknown).
    std::vector<mesh::TexSize> uv_sizes() const;
};

struct Options {
    int max_dim = 256;   // decode the largest mip with both sides <= max_dim (0 = full size)
    bool decode = true;  // false: read headers only (sizes), skip pixel decoding
    bool keep_vtf = false;  // keep the parsed VTF (raw mip data) for .vtex conversion
};

Library resolve(const gamefs::GameFS& fs, const std::vector<std::string>& material_names, const Options& opt);

}  // namespace assets
