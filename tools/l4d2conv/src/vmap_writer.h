// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Builds .vmap / .vtex runtime files (source/shared/vmap_format.h) from the converter's
// intermediate data: mesh::Mesh (render faces), assets::Library (materials/textures) and the
// vmf::Map (collision brushes, spawn point).
#pragma once

#include <optional>
#include <string>
#include <vector>

#include "assets.h"
#include "bsp.h"
#include "mesh.h"
#include "props.h"
#include "vlamp_format.h"
#include "vmap_format.h"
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
    const bsp::Map* bsp = nullptr;         // compiled map: exact collision brushes (preferred)
    std::optional<vmf::Bounds> bbox;       // same brush filter used for the mesh
    std::string source_name;
    std::optional<Spawn> spawn;            // overrides the automatic choice
    // 2D skybox: six texture names in the order rt lf bk ft up dn (with their full sizes), or
    // empty. They are appended to the texture table; the .vtex files are written separately.
    struct SkyFace {
        std::string texture;
        int full_w = 0, full_h = 0;
    };
    std::vector<SkyFace> sky;
    // Distance fog and far clip (task 13a), or none.
    std::optional<vmapfmt::Fog> fog;
    // Extra convex collision hulls (props), world space; added as CONTENTS_SOLID brushes.
    const std::vector<props::CollisionHull>* prop_hulls = nullptr;
    // Instanced props (v9, phase B), or none. Their materials are in mesh->materials.
    const props::Instances* instances = nullptr;
    // v0.50.1: per BSP texinfo, its material's game material ([Data] the VMT's $surfaceprop's
    // "gamematerial" in surfaceproperties, a letter such as 'C' concrete; 0 unknown). Fills
    // Stats::plane_materials, one per collision plane.
    const std::vector<uint8_t>* texinfo_gamematerial = nullptr;  // v0.65.0: a breakmodels::SurfaceTable number
    double exposure = 1.0;  // v0.66.4 of the lightmaps: a face without one is lit by 1 at it
};

struct Options {
    double chunk_size = 512;  // grid cell edge (Source units) for render chunks
    uint32_t max_chunk_vertices = 65536;  // start a new chunk past this many vertices (<= 65536)
    bool collision = true;
    bool include_entities = true;  // static brush entities in collision (matches mesh build)
    bool disp_collision = true;    // displacement triangles as thin collision prisms
    bool clip_overlapping = true;  // must match mesh::BuildOptions::clip_overlapping
};

struct Stats {
    size_t vertices = 0, indices = 0, draws = 0, chunks = 0, materials = 0, textures = 0;
    size_t coll_brushes = 0, coll_planes = 0, coll_skipped = 0, file_size = 0;
    size_t coll_bevel_planes = 0;
    size_t coll_disp_tris = 0, coll_disp_skipped = 0;
    size_t coll_prop_hulls = 0;
    size_t coll_entity_brushes = 0;  // v0.43: merged solid brush entities' brushes
    // Visibility (v8): BSP nodes and leaves stored, clusters, chunk cluster entries, and
    // chunks drawn always (no cluster information).
    size_t vis_nodes = 0, vis_leaves = 0, clusters = 0, chunk_clusters = 0, chunks_always = 0;
    // Instanced props (v9).
    size_t prop_models = 0, prop_instances = 0, prop_vertices = 0, prop_triangles = 0, prop_colors = 0;
    size_t prop_instances_always = 0;  // instances with no clusters (always drawn)
    size_t prop_breaks = 0;            // v11: pieces of breakable props
    // Map scripting (v10): separate brush entities, their chunks and collision brushes, trigger
    // volumes among them, prop instances that are entities, entity lump bytes.
    size_t brush_models = 0, model_chunks = 0, model_brushes = 0, triggers = 0, prop_entities = 0, entity_bytes = 0;
    size_t prop_models_coll = 0;  // of brush_models: entity props' hull sets (BM_PROP)
    // Lightmap atlas pages (RGBA8, page_size x page_size), already in the texture table as
    // "lightmaps/<source_name>_<i>"; the caller writes them as .vtex files.
    struct LightmapPage {
        std::string texture;
        int size = 0;
        std::vector<uint8_t> rgba;
    };
    std::vector<LightmapPage> lightmap_pages;
    // v0.66.4 what lamps with a style add (the lists of maps/<name>.vlamp, see lamp_file).
    struct LampLight {
        std::vector<vlampfmt::Patch> patches;
        std::vector<uint32_t> chunk_refs;
        std::vector<vlampfmt::PropPatch> props;
        std::vector<vlampfmt::Run> runs;
        std::vector<std::array<uint8_t, 3>> light;
        std::vector<vlampfmt::Look> looks;
        std::vector<vlampfmt::Paint> paints;
    };
    LampLight lamp_light;
    size_t lightmaps_packed = 0;
    std::vector<uint8_t> plane_materials;  // v0.50.1: per collision plane, game material or 0
    std::string coll_source;  // "bsp" or "vmf"
    Spawn spawn;
    std::string spawn_source;  // "info_survivor_position", "bounds centre", "override", ...
};

bool build_vmap(const Input& in, const Options& opt, std::vector<uint8_t>& out, Stats* stats, std::string* err);

// v0.66.4 a side of a sky ($hdrcompressedtexture: rgb times a brightness in alpha). [Bin] stdshader's Sky_HDR_DX9
// shows rgb x alpha x 8, linear light.
constexpr float kSkyLight = 8.f;
struct SkyLight {
    float white = 0;  // the light a stored texel of 1 stands for
    float more = 0;   // vlampfmt::SkySide::more
};
// `rgba`: the decoded side. A few texels far brighter than all the rest (a moon) don't take the steps from the
// others: they go into the alpha.
SkyLight sky_light(const std::vector<uint8_t>& rgba);
// The side's texels as the .vtex holds them (vlampfmt::SkySide).
void sky_store(std::vector<uint8_t>& rgba, const SkyLight& l);

// Converts a parsed VTF to .vtex, keeping mips <= max_dim (0 = all). DXT1/3/5 blocks are
// copied unchanged; other formats are decoded to RGBA8. `sky`: a sky's side, stored by sky_store.
bool build_vtex(const vtf::Texture& t, int max_dim, std::vector<uint8_t>& out, std::string* err, const SkyLight* sky = nullptr);
// RGBA8 image (rows top first) as a single-mip RGBA8 .vtex (lightmap pages).
bool build_vtex_rgba(int w, int h, const std::vector<uint8_t>& rgba, std::vector<uint8_t>& out);

// Collision contents (Source CONTENTS_* bits) guessed from a VMF brush's side materials;
// 0 = non-solid (skip). Only used when no compiled BSP is available.
uint32_t brush_contents(const vmf::Solid& s);
// Contents worth keeping for collision (players, ladders, water, NPC clips).
constexpr uint32_t kCollisionContents = 0x1 | 0x2 | 0x8 | 0x20 | 0x4000 | 0x10000 | 0x20000 | 0x20000000;

}  // namespace vmapw
