// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Drawn surfaces of a compiled map (tasks 12, 16b).
//
// vbsp splits every Hammer side into several faces and gives each its own lightmap, so a
// lit surface is drawn as those faces. This adds to a mesh::Mesh:
//  - the world model's faces and those of static brush entities, as FaceKind::Brush polygons
//    with their texinfo's material (cubemap-patched names resolve through the BSP pakfile), the
//    texinfo texture vectors as the planar UV projection (the Hammer convention compute_uvs
//    applies), and the lightmap vectors with a tone-mapped copy of the face's HDR lightmap;
//  - every displacement, tessellated from its dispinfo (disp::build_bsp), as FaceKind::
//    Displacement triangles with blend factors and its base face's lightmap.
#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>

#include "bsp.h"
#include "geom.h"
#include "mesh.h"
#include "vmf_stats.h"

namespace bspmesh {

// Task 24: brush entities of the compiled map (entities whose "model" is "*N", N > 0).
struct BrushEntity {
    int entity = 0;  // index of its { } block in the entity lump (0 = worldspawn)
    int model = 0;   // N of "*N"
    std::string classname, targetname;
    vmf::Vec3 origin;
    bool separate = false;  // kept apart (named, parented, or a class that moves or acts)
    bool merged = false;    // merged into the static world (as before task 24)
    bool trigger = false;   // trigger_* volume: brushes only, never drawn or solid
    bool mover = false;     // a class that moves
    // v0.43: what the entity's brushes are to a survivor at spawn ([SDK] each class's
    // collision rules; see static_solid in bspmesh.cpp). Merged entities get static collision
    // from this; separate ones are switched at run time.
    bool solid = false;
    // v0.66.0 the entity's "angles" turn its model about its origin (vbsp keeps the brushes of a turned
    // instance as they were drawn: the mall's 240 balcony panes, c5m3's canopies, c3m2's cabin door).
    // [Bin] every class's Spawn leaves them alone but CFuncWall's and CFuncWallToggle's (server.dll
    // 0x10083140, 0x10084160), which set them to 0.
    bool turned = false;
    double axes[3][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};  // columns: the model's x, y and z in the world

    vmf::Vec3 turn(const vmf::Vec3& v) const {  // a direction
        return turned ? vmf::Vec3{axes[0][0] * v.x + axes[0][1] * v.y + axes[0][2] * v.z, axes[1][0] * v.x + axes[1][1] * v.y + axes[1][2] * v.z,
                                  axes[2][0] * v.x + axes[2][1] * v.y + axes[2][2] * v.z}
                      : v;
    }
    vmf::Vec3 place(const vmf::Vec3& p) const { return turn(p) + origin; }  // a point
    // A plane or texture projection made for the model's own space.
    void place(vmf::TexAxis* t) const {
        t->axis = turn(t->axis);
        t->offset -= geom::dot(t->axis, origin);
    }
};
// v0.66.0 where an entity's "angles" and "origin" put its brush model.
void set_placement(BrushEntity* b, const vmf::Entity& e);

// v0.66.0 one of a brush entity's brushes where the entity stands: its planes, each one's texinfo (-1:
// added here) and the box around it. A turned one gets the six planes of that box, as every
// compiled brush has. False: no closed brush.
struct PlacedBrush {
    vmf::Bounds box;
    std::vector<geom::Plane> planes;
    std::vector<int> texinfo;
};
bool place_brush(const bsp::Map& bm, int brush, const BrushEntity& be, PlacedBrush* out);

// docs/DESIGN_entity_io.md section 3.
std::vector<BrushEntity> brush_entities(const bsp::Map& bm);

struct Options {
    std::optional<vmf::Bounds> bbox;  // region; faces are clipped to it
    // Scale applied to linear lighting before it is stored in 8 bits (tonemap). The Vita shows it at the game's
    // own exposure, which changes all the time (source/game/auto_exposure.h), so this one only decides what is
    // lost: too low and dark places get coarse steps, too high and bright ones are cut off at tonemap's 4.59.
    // <= 0: [Ours] v0.66.4 the most the map's exposure goes to, or less where the brightest thousandth of the
    // light would be cut off (c13m3's sun: 2.4 of 5).
    double exposure = 0;
    double most = 8;  // most_exposure() of the map
    bool displacements = true;
    // false: no baked lighting (every surface kFakeLit).
    bool lightmaps = true;
    // 0.55.13: whether a material is never seen by the player (a survivor): $no_draw, or
    // proxies that make its $alpha 0 (vmt::Material::hidden_from). Faces the engine would draw
    // are kept otherwise, tools/ materials included (toolsblack, toolswhite). Unset (no game
    // files): [Ours] tools/* materials are left out by name.
    std::function<bool(const std::string& material)> hidden;
};

struct Stats {
    size_t faces = 0;           // faces added (after clipping)
    size_t lit = 0, fullbright = 0;
    size_t skipped_flags = 0;   // nodraw, sky, hint, skip, trigger
    size_t skipped_tool = 0;    // materials a survivor never sees (Options::hidden)
    size_t outside = 0;         // entirely outside the region
    size_t luxels = 0;          // lightmap samples kept
    size_t brush_models = 0;    // static brush entity models included
    size_t disp_surfaces = 0;   // displacements added
    size_t disp_lit = 0;        // of which with a lightmap
    size_t disp_unmatched = 0;  // displacements that failed to build
    // Task 16b-2: added faces with no cluster (always drawn): world (model 0) faces, brush
    // entity faces, displacement triangles.
    size_t no_cluster_world = 0, no_cluster_entity = 0, no_cluster_disp = 0;
    size_t separate_models = 0;  // task 24: brush entities kept apart
    double exposure = 1;        // scale actually used
    double p90 = 0, p999 = 0;   // linear light: the luxels' 90th percentile, their brightest channel's 99.9th
};

// Linear HDR value of one ColorRGBExp32 sample channel.
double luxel_linear(uint8_t c, int8_t exponent);
// 8-bit lightmap value for a linear intensity: gamma 2.2, stored at half (shader doubles).
uint8_t tonemap(double linear);

// v0.66.4 The most a survivor's exposure goes to in this map: the largest SetAutoExposureMax the map sends its
// env_tonemap_controller, the 50 of c4m3's and c6m1's lightning apart. [Bin] server.dll 0x100c1500: 8 without any.
double most_exposure(const vmf::Map& map);

void add_faces(const bsp::Map& bm, const Options& opt, mesh::Mesh& out, Stats& st);

}  // namespace bspmesh
