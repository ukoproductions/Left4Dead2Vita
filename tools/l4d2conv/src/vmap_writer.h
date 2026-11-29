// Builds .vmap / .vtex runtime files (source/shared/vmap_format.h) from the converter's
// intermediate data: mesh::Mesh (render faces), assets::Library (materials/textures) and the
// vmf::Map (collision brushes, spawn point).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "assets.h"
#include "mesh.h"
#include "vmf.h"
#include "vmf_stats.h"
#include "vtf.h"

namespace vmapw {

struct Spawn {
    vmf::Vec3 origin;  // eye position
    double yaw_deg = 0;
};

struct Input {
    const mesh::Mesh* mesh = nullptr;      // render faces with UVs (compute_uvs done)
    const assets::Library* lib = nullptr;  // optional; parallel to mesh->materials
    const vmf::Map* map = nullptr;         // for collision + spawn; optional
    std::optional<vmf::Bounds> bbox;       // same brush filter used for the mesh
    std::string source_name;
    std::optional<Spawn> spawn;            // overrides the automatic choice
};

struct Options {
    double chunk_size = 512;  // grid cell edge (Source units) for render chunks
    bool collision = true;
    bool include_entities = true;  // static brush entities in collision (matches mesh build)
};

struct Stats {
    size_t vertices = 0, indices = 0, draws = 0, chunks = 0, materials = 0, textures = 0;
    size_t coll_brushes = 0, coll_planes = 0, coll_skipped = 0, file_size = 0;
    Spawn spawn;
    std::string spawn_source;  // "info_survivor_position", "bounds centre", "override", ...
};

bool build_vmap(const Input& in, const Options& opt, std::vector<uint8_t>& out, Stats* stats, std::string* err);

// Converts a parsed VTF to .vtex, keeping mips <= max_dim (0 = all). DXT1/3/5 blocks are
// copied unchanged; other formats are decoded to RGBA8.
bool build_vtex(const vtf::Texture& t, int max_dim, std::vector<uint8_t>& out, std::string* err);

// Collision contents for a brush from its side materials: 0 = non-solid (skip).
uint32_t brush_contents(const vmf::Solid& s);

}  // namespace vmapw
