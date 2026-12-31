// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The textures of a map's ropes (textures/rope/<material>.vtex), with the shading of the game's SplineRope shader
// in them: [Bin stdshader_dx9.dll, splinerope_ps20b] colour = base x light x z of the normal map, squared; a material
// that names no $bumpmap gets "cable/cablenormalmap", which is the same all along a rope.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"

namespace ropetex {

// `material`: as the entity names it, without "materials/" and ".vmt". False: `err` says why.
bool build(const gamefs::GameFS& fs, const std::string& material, int max_dim, std::vector<uint8_t>& out, std::string* err);

// The part of build() that has no files: a base picture and a normal map, both RGBA8.
std::vector<uint8_t> shade(const std::vector<uint8_t>& base, int bw, int bh, const std::vector<uint8_t>& normal, int nw, int nh, int* w, int* h);

}  // namespace ropetex
