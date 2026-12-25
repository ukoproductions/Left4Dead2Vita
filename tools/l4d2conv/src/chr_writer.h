// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Builds .vchr / .vanm character files (source/shared/vchr_format.h) and DXT1 .vtex textures
// for baked character materials (task 14).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "infected_material.h"
#include "mdl.h"
#include "studio.h"
#include "vchr_format.h"

#include <array>

namespace chrw {

struct CharacterInput {
    std::string name;            // source model path
    const mdl::Model* model = nullptr;
    struct Material {
        std::string name;        // source material
        std::string texture;     // output texture base name
        uint32_t flags = 0;      // vchrfmt::VchrMaterialFlags
        std::string palette;     // v0.49: VCHRM_TINTED: the palette texture's name
    };
    std::vector<Material> materials;
    std::vector<int> mesh_material;  // per model mesh: index into materials
    std::vector<studio::Attachment> attachments;
    std::vector<studio::Hitbox> hitboxes;
    std::vector<std::string> anim_libs;  // library names, e.g. "anim_common"
    uint32_t variant_count = 1;
    std::vector<vchrfmt::VchrRagdollBody> ragdoll;  // task 19b (empty: none)
};

// Task 19b: the ragdoll bodies of a .phy (its hulls per solid and its key-value text) bound to
// `model`'s bones by name. Parents come before children (the .phy's order is checked).
struct PhyInput {
    std::string text;
    std::vector<std::vector<std::array<double, 3>>> solid_points;  // per solid, bone space
};
bool build_ragdoll(const PhyInput& phy, const mdl::Model& model, std::vector<vchrfmt::VchrRagdollBody>& out, std::string* err);

struct VchrStats {
    size_t bones = 0, vertices = 0, triangles = 0, meshes = 0, file_size = 0;
};
bool build_vchr(const CharacterInput& in, std::vector<uint8_t>& out, std::string* err, VchrStats* stats = nullptr);

struct VanmStats {
    size_t anims = 0, frames = 0, sequences = 0, events = 0;
    size_t animated_rot = 0, animated_pos = 0, channels = 0;  // over all animations
    size_t blob_bytes = 0, file_size = 0;
};
bool build_vanm(const studio::Library& lib, std::vector<uint8_t>& out, std::string* err, VanmStats* stats = nullptr);

// DXT1 (BC1, opaque) encoding of a 4x4 RGBA block (row-major, 64 bytes) -> 8 bytes.
void encode_dxt1_block(const uint8_t rgba[64], uint8_t out[8], bool inset_box = true);
// v0.49: a DXT5 block (alpha: min/max endpoints, eight levels; colour as encode_dxt1_block).
void encode_dxt5_block(const uint8_t rgba[64], uint8_t out[16]);
// .vtex from an RGBA mip chain (as infmat::mip_chain), DXT1, mips down to 4x4.
bool build_vtex_dxt1(const std::vector<infmat::Image>& mips, std::vector<uint8_t>& out, std::string* err);
// v0.49: the same with DXT5 blocks (the runtime-tinted infected bases).
bool build_vtex_dxt5(const std::vector<infmat::Image>& mips, std::vector<uint8_t>& out, std::string* err);

}  // namespace chrw
