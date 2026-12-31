// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Reader for Source studio models as shipped with L4D2: .mdl (v48/v49 header, textures,
// skins, body parts), .vvd (v4 vertices with LOD fixups) and .dx90.vtx (v7 index data).
// Only what a static viewer needs: the bind-pose LOD0 triangles of each body part's default
// sub-model (or a chosen sub-model per body part), their materials, the skin table, and for
// skinned characters (task 14) the skeleton and per-vertex bone weights. Animation lives in
// studio.h; no flexes.
//
// Layouts follow the public Source SDK headers (studio.h, optimize.h); every offset is
// bounds-checked, and malformed files produce an error instead of a crash.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "gamefs.h"
#include "vmf.h"

namespace mdl {

using vmf::Vec3;

struct Vertex {
    Vec3 pos;     // model space, inches
    Vec3 normal;
    float u = 0, v = 0;  // texture repeats, (0,0) top-left
    // Source of the vertex: mesh ordinal (body parts in order, sub-model 0, meshes in order,
    // counting every mesh) and its index within that mesh. Baked static prop lighting (.vhv)
    // is stored per mesh in this order.
    int mesh_ordinal = -1, mesh_vertex = -1;
    int lod0_index = -1;  // index in the LOD0 (fixed-up) vertex list
    int raw_index = -1;   // index in the .vvd vertex data (before fixups)
    // Skinning (.vvd mstudioboneweight_t): up to 3 bones, weights sum to 1 over `bones` entries.
    float weight[3] = {1, 0, 0};
    uint8_t bone[3] = {0, 0, 0};
    uint8_t bones = 1;
};

// mstudiobone_t: bind pose relative to the parent, and the inverse bind (model -> bone space).
struct Bone {
    std::string name;
    int parent = -1;
    Vec3 pos;                       // bind translation (parent space)
    float quat[4] = {0, 0, 0, 1};   // bind rotation x y z w (parent space)
    Vec3 rot;                       // bind rotation as RadianEuler (what animations add to)
    Vec3 pos_scale, rot_scale;      // animation value scales
    float pose_to_bone[3][4] = {};  // model space -> bone space at bind
    uint32_t flags = 0;
    int proc_type = 0;              // procedural bone type (0 = none)
    std::vector<uint32_t> jiggle;   // v1.1.0 of type 5: the thirty fields of its mstudiojigglebone_t as they are (else empty)
};

struct Mesh {
    int material = 0;             // skin reference (index into the skin table's columns)
    std::vector<uint32_t> tris;   // indices into Model::verts, 3 per triangle, CCW front faces
    // Per triangle corner (parallel to tris): the corner's hardware vertex index within the mesh,
    // i.e. strip-group base + position in the VTX strip-group vertex list. Baked static prop
    // lighting (.vhv) is a colour stream for this vertex buffer, not for the model's vertices.
    std::vector<uint32_t> tri_hw;
    int ordinal = -1;             // mesh ordinal (see Vertex::mesh_ordinal)
    int eyeball = -1;             // mstudiomesh materialtype 1: index into Model::eyeballs
    int body_part = -1, submodel = -1;  // v0.50.2: set when every sub-model was loaded (body -1)
};

// mstudioeyeball_t: where an eye sits, in its bone's space. The eye shaders do not use the
// mesh's texture coordinates; they project the iris texture along the eye's forward axis.
struct Eyeball {
    int bone = 0;
    Vec3 org, up, forward;
    float zoffset = 0;     // tan of the outward angle (the QC's eyeball angle)
    float radius = 0;
    float iris_scale = 1;  // 1 / the QC's iris size
};

struct Model {
    std::string name;  // as stored in the .mdl
    int version = 0;
    uint32_t flags = 0;
    Vec3 illum;                       // [SDK] studiohdr_t::illumposition: the point it is lit from (model space)
    Vec3 hull_min, hull_max;          // collision hull bounds
    Vec3 view_min, view_max;          // view bounds (may be zero)
    std::vector<std::string> textures;    // material names (without directory)
    std::vector<std::string> cdtextures;  // search directories, e.g. "models/props/cs_office/"
    std::vector<std::vector<int16_t>> skins;  // [family][reference] -> texture index
    int lod = 0;                // level of detail these triangles are from
    int lod_count = 1;          // levels in the .vtx (sub-model 0 of body part 0)
    std::vector<float> lod_switch;  // per level: VTX switch point (Valve's screen-size metric)
    std::vector<Vertex> verts;  // vertices of this LOD actually referenced
    std::vector<Mesh> meshes;
    std::vector<int> mesh_vertex_counts;  // per mesh ordinal: mstudiomesh numvertices
    std::vector<Bone> bones;
    std::vector<Eyeball> eyeballs;  // of the drawn sub-models, in order (Mesh::eyeball indexes it)
    // Body parts: name and sub-model count (the sub-model drawn is `body[part]`, default 0).
    struct BodyPart {
        std::string name;
        std::vector<std::string> submodels;
    };
    std::vector<BodyPart> body_parts;
    size_t triangle_count() const;
    // Texture index for skin family `skin` and mesh skin reference `ref` (out of range -> 0).
    int texture_for(int skin, int ref) const;
};

// Parses the three files. Throws nothing; returns false with *err on malformed data.
// `lod` selects the level of detail (clamped to the levels the file has).
// `body` (optional): sub-model index per body part (missing entries = 0; -1 = every sub-model).
bool parse(const std::vector<uint8_t>& mdl, const std::vector<uint8_t>& vvd, const std::vector<uint8_t>& vtx, Model* out,
           std::string* err, int lod = 0, const std::vector<int>* body = nullptr);

// Skeleton only (mstudiobone_t), from a .mdl's bytes; used for animation-only models.
bool parse_bones(const std::vector<uint8_t>& mdl, std::vector<Bone>* out, std::string* err);

// Gives every eyeball mesh's vertices the iris texture's coordinates, as the eye shaders
// project it: flat along the eye's forward axis (turned outward by zoffset), centred on the
// eye. [Ours, fitted] the texture spans twice the QC's iris size (2 / iris_scale), which puts
// the survivors' irises at about 45% of the eye's width. Returns the vertices changed.
int eyeball_uvs(Model* m);

// Loads "models/....mdl" and its .vvd / .dx90.vtx through the game filesystem.
bool load(const gamefs::GameFS& fs, const std::string& mdl_path, Model* out, std::string* err, int lod = 0,
          const std::vector<int>* body = nullptr);

// Material path for texture index `tex`: the first "<cdtexture><name>" whose .vmt exists in
// the game filesystem (lower-case, '/'-separated, no extension), or "" if none does.
std::string resolve_material(const gamefs::GameFS& fs, const Model& m, int tex);

}  // namespace mdl
