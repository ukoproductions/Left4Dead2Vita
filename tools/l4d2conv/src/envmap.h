// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once
// v0.49: environment reflections for a map (source/shared/venv_format.h): the cubemaps its
// materials name and their envmap parameters.

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "vmt.h"
#include "vtf.h"

namespace envmap {

struct Params {
    std::string texture;  // normalized, e.g. "maps/c1m3_mall/c-320_-4223_545"
    float tint[3] = {1, 1, 1};
    uint32_t mask = 0;  // venvfmt::MaskMode
    std::string mask_texture;  // MASK_TEXTURE: $envmapmask; MASK_TEXTURE_ALPHA: $bumpmap (normalized)
    float fresnel = 1.f, contrast = 0.f, saturation = 1.f;
};

// A colour parameter: "[r g b]" (0..1) or "{r g b}" (0..255). False if unreadable.
bool parse_color(const std::string& s, float out[3]);
// The position in a VBSP cubemap name "c<x>_<y>_<z>" (last path part). False otherwise.
bool cube_origin(const std::string& texture, float out[3]);
// The envmap of a LightmappedGeneric material, if it has one. "env_cubemap" (left unpatched)
// becomes the map's maps/<map_base>/cubemapdefault, which is what the engine falls back to.
bool material_params(const vmt::Material& m, const std::string& map_base, Params* out);

struct Stats {
    size_t materials = 0, cubes = 0, cubes_failed = 0, masks_unsupported = 0, mask_textures = 0;
    size_t bytes = 0;
};
// A mask texture the .venv names, to be written as textures/<name>.vtex.
struct MaskTexture {
    std::string name;
    vtf::Texture vtf;
};
// The .venv for `materials` (index = .vmap material index; unresolved entries are skipped).
// Empty `out` when no material reflects. `masks` receives the mask textures it names.
bool build(const gamefs::GameFS& fs, const std::vector<const vmt::Material*>& materials, const std::string& map_base,
           std::vector<uint8_t>& out, std::vector<MaskTexture>* masks, Stats* stats, std::string* error);

}  // namespace envmap
