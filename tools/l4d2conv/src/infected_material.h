// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// L4D2 "Infected" shader colour bake (task 14). Common infected materials use the Infected
// shader, whose base texture is not a colour texture:
//   alpha = greyscale luminance, blue = skin mask (255 skin, 0 clothes), red/green = a packed
//   normal map's X/Y.
// The shader colours each texel from $gradienttexture (ci_gradient_palette, 256x16): rows 0-7
// are skin-tone ramps, rows 8-15 clothing ramps, each indexed by the luminance:
//   colour = lerp(palette[cloth_row][alpha], palette[skin_row][alpha], blue / 255)
// The game picks the two rows per spawned infected. We bake a fixed set of (skin, cloth) row
// pairs offline into ordinary RGBA textures (measured, see docs/AUDIT_002_infected_characters.md).
// Blood, burn, wound cut-outs, phong and the detail layer are not baked (combat state / lighting).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "vmt.h"

namespace infmat {

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgba;  // rows top first
};

struct Palette {
    Image img;
    std::string name;  // v0.49: the $gradienttexture, normalised (the converted palette's name)
    int skin_rows() const { return img.h / 2; }   // rows [0, h/2)
    int cloth_rows() const { return img.h / 2; }  // rows [h/2, h)
};

// True when the material uses the Infected shader with a gradient texture.
bool is_infected(const vmt::Material& m);

// Decodes the material's $gradienttexture.
bool load_palette(const gamefs::GameFS& fs, const vmt::Material& m, Palette* out, std::string* err);

// Decodes a VTF's largest mip with both sides <= max_dim (0 = full size) to RGBA.
bool load_texture(const gamefs::GameFS& fs, const std::string& texture, int max_dim, Image* out, std::string* err);

// Colours an Infected base texture with palette rows `skin` (0-based skin ramp) and `cloth`
// (0-based clothing ramp). Output alpha is 255.
Image bake(const Image& base, const Palette& pal, int skin, int cloth);

// v0.49: the runtime-tinted base: RGB = the skin mask, alpha = the luminance (see
// source/shared/infected_tint.h). Encode as DXT5.
Image tint_base(const Image& base);

// Variant table: (skin ramp, clothing ramp) pairs, spread over the palette. Deterministic.
struct Variant {
    int skin = 0, cloth = 0;
};
std::vector<Variant> variants(const Palette& pal, int count);

// Box-filtered mip chain of an RGBA image (each level half size, down to 1x1).
std::vector<Image> mip_chain(const Image& top);

}  // namespace infmat
