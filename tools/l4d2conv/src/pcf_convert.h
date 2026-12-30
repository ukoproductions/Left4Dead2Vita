// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 25: the game's particle systems (.pcf, listed in particles/particles_manifest.txt) to
// one .vpcf (source/shared/vpcf_format.h). Takes the named systems and all their children;
// each operator's parameters are the file's values, else the operator's defaults ([SDK] the
// particle operators' declared defaults), packed into the slots particles.cpp reads.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"

namespace pcfc {

struct Result {
    std::vector<uint8_t> vpcf;
    std::vector<std::string> textures;   // materials' base textures (normalized), to convert
    std::vector<std::string> warnings;   // operators and attributes not supported, etc.
    int systems = 0, ops = 0, materials = 0, sequences = 0;
};

bool convert(const gamefs::GameFS& fs, const std::vector<std::string>& names, Result* out, std::string* err);

// v1.0.6 what of its pictures there is to see (source/shared/sprite_shape.h), measured in the texture as the
// Vita gets it (`vtex`) and written into `vpcf`, for every material that shows it. convert() leaves all of them whole.
void measure_pictures(std::vector<uint8_t>* vpcf, const std::string& texture, const std::vector<uint8_t>& vtex);

}  // namespace pcfc
