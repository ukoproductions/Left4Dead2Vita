// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Places studio-model props from a VMF into a mesh::Mesh as world-space triangles
// (FaceKind::Prop), so they flow through the same chunking, materials and textures as brushes.
// Each prop is baked at its placed position and orientation: dynamic, physics and door props
// are shown where the map puts them, without animation or physics.
#pragma once

#include <array>
#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "breakmodels.h"
#include "gamefs.h"
#include "mdl.h"
#include "mesh.h"
#include "phy.h"
#include "physconv.h"
#include "settle.h"
#include "proplight.h"
#include "vmf.h"

namespace props {

struct Instances;

struct Options {
    // Keep a prop if its world-space bounds overlap this box (all props if unset).
    std::optional<vmf::Bounds> bbox;
    // Entity classes to place.
    std::set<std::string> classes = {"prop_static", "prop_dynamic", "prop_dynamic_override", "prop_physics",
                                     "prop_physics_override", "prop_physics_multiplayer", "prop_door_rotating",
                                     "prop_door_rotating_checkpoint", "trigger_finale", "prop_car_alarm", "prop_car_glass",
                                     "prop_mounted_machine_gun", "prop_minigun", "prop_minigun_l4d1",
                                     "prop_wall_breakable",  // v0.65.0 the huts' walls (108 in five maps)
                                     // v0.66.0 the medicine cabinets (32), the docks' and the barge's fuel
                                     // barrels (39), and what speaks: a dead man's radio, a console (18 seen)
                                     "prop_health_cabinet", "prop_fuel_barrel", "func_orator"};
    // Collect collision hulls from each placed prop's .phy (see add_props).
    bool collision = true;
    // Physics props are placed where the mapper left them, often hovering or on edge; in the game
    // physics settles the awake ones. v0.62.9: given `solids` (the world's brushes and terrain),
    // they fall, tip over and come to rest (settle.h), from the lowest up, on those, on the
    // solid props, and on each other. [SDK] asleep (spawnflag 1), motion disabled (8, or a
    // damage/force needed to enable motion), parented and constrained props stay.
    settle::World* solids = nullptr;
    // Physics props lower than this (cans, bottles, bags, luggage) get no collision: in the game
    // the player pushes them or steps over them, and as fixed solids they trapped the player
    // (task 11c hardware report: stuck on rooftop debris). Taller ones (crates, carts) stay solid.
    double min_physics_collision_height = 24.0;
    // v0.65.0: numbers each hull's surface (footsteps on props); null: left 0.
    breakmodels::SurfaceTable* surfaces = nullptr;
    // Baked lighting (task 12c): if set, props get per-vertex colours (FaceKind::Prop faces
    // with lightmap = kVertexLit), scaled by `exposure` and tone-mapped like the lightmaps.
    proplight::Lighting* lighting = nullptr;
    double exposure = 1.0;
    // Visibility (task 16b-2): the BSP clusters a placed prop is in, from its entity and world
    // bounds (sorted, unique; empty = always drawn). Unset: no cluster information.
    std::function<std::vector<uint16_t>(const vmf::Entity& e, const vmf::Bounds& world_bounds)> clusters;
    // Phase B: when set, props go here as instances instead of into the mesh as faces (their
    // materials are still added to the mesh's material list). Models with more than 65536
    // vertices are still baked as faces.
    Instances* instances = nullptr;
    // v1.1.0 when set, every physics prop that is an instance is a body and has its hulls to itself, and so does each piece
    // something breaks into (maps/<name>.vphys).
    physconv::Bodies* bodies = nullptr;
};

// Instanced props (task 16b-2 phase B): each model (with its skin) stored once in model space,
// placed by instances that carry their own transform, colours and clusters.
struct InstModel {
    std::string key;  // "<model>#<skin>"
    std::vector<vmf::Vec3> pos;
    std::vector<std::array<float, 2>> uv;
    std::vector<vmf::Vec3> normal;  // v0.51.2 (vmap v12): the model's vertex normals
    struct Part {
        uint32_t material = 0;  // index into the mesh's materials
        std::vector<uint32_t> idx;  // triangles, model vertex indices
    };
    std::vector<Part> parts;
    vmf::Bounds bounds;  // model space
};
struct Instance {
    uint32_t model = 0;
    double rot[3][3] = {};  // columns = forward, left, up
    vmf::Vec3 origin;
    vmf::Bounds bounds;  // world space
    std::vector<std::array<uint8_t, 4>> colors;  // per model vertex, RGBA8 at half brightness
    std::map<int, std::vector<std::array<uint8_t, 3>>> style_colors;  // v0.66.4 per light style: what its lamps add
    std::vector<uint16_t> clusters;  // sorted; empty = always drawn
    float fade_min = -1, fade_max = 0, fade_scale = 1;
    int render_alpha = 255;  // 0.55.13: a static prop's alpha modulation (the lump's diffuse alpha); v0.66.4 an entity's by its render mode
    std::array<uint8_t, 3> paint{{255, 255, 255}};  // v0.66.4 "rendercolor"
    int entity = -1;               // task 24: entity index in the lump (-1 = static prop)
    bool start_disabled = false;   // task 24: StartDisabled 1 (kept so Enable can show it)
    int health = 0;                // task 19: prop_data health (entity props), 0 = unbreakable
    bool damage_glass = false;     // prop_data "damage_table" "glass"
    int stage = 0;                 // v0.62.8 a door's damaged model (vmapfmt::PROP_STAGE_SHIFT); health = its damage scales
    bool break_piece = false;      // a piece of a breakable prop, hidden until it breaks (v11)
};
// A breakable instance's piece (both indices into Instances::list); see vmapfmt::PropBreak.
struct Break {
    uint32_t parent = 0, piece = 0;
    float fade_time = 20.f, burst = 100.f, elasticity = 0.25f, friction = 0.8f;
    bool motion_disabled = false;
    int fuel = 0;  // v0.66.0 a fuel barrel's: 1 its base, 2 one that flies up (BREAK_FUEL_*)
    std::string break_sound;
};
struct Instances {
    std::vector<InstModel> models;
    std::map<std::string, uint32_t> index;
    std::vector<Instance> list;
    std::vector<Break> breaks;
    // v0.62.8 keys added to an entity of the lump ([Data] a door's sounds, from its model's
    // door_options): `"key" "value"` lines by entity index.
    std::map<int, std::string> entity_keys;
    size_t color_conflicts = 0;  // corners of one vertex with different baked colours
};

// One convex collision piece of a placed prop, in world space: outward planes (faces plus
// axial bevels) and bounds.
struct CollisionHull {
    uint8_t surface = 0;  // v0.65.0 breakmodels::SurfaceTable: the .phy's surfaceprop (its planes' surface)
    std::vector<phy::Plane> planes;
    vmf::Bounds bounds;
    // Task 24b: the prop's entity index in the lump (-1 = static prop) and its origin. Entity
    // props' hulls move, rotate and vanish with their entity (vmapfmt::BM_PROP models).
    int entity = -1;
    int stage = 0;  // v0.62.8 of a door's damaged model
    vmf::Vec3 origin;
};

struct Stats {
    size_t breakable = 0;  // entity props with health (task 19: prop_data / "health")
    size_t unseen = 0, lit_elsewhere = 0;  // v0.66.4 never drawn (render mode); lit from their "lightingorigin"
    size_t break_pieces = 0;      // pieces placed for breakable props (v11)
    size_t door_stages = 0;       // v0.62.8 damaged door models placed
    size_t break_pieces_failed = 0;  // pieces whose model could not be loaded, or ragdolls
    size_t placed = 0;            // props placed (baked into the mesh or instanced)
    size_t instanced = 0;         // of which as instances
    size_t outside = 0;           // outside the region
    size_t disabled = 0;          // StartDisabled 1 (hidden until map logic shows them)
    size_t failed = 0;            // model could not be loaded
    size_t triangles = 0;
    size_t unresolved_materials = 0;  // meshes whose material was not found (drawn untextured)
    size_t coll_props = 0;        // props that contributed collision hulls
    size_t coll_hulls = 0;
    size_t coll_no_phy = 0;       // solid props whose model has no .phy (no collision)
    size_t coll_not_solid = 0;    // doors (cannot be opened here), solid 0, ragdoll models
    size_t coll_bad_hulls = 0;    // convex pieces rejected as degenerate
    size_t coll_debris = 0;       // small physics props left without collision
    size_t settled = 0;           // physics props that came to rest (v0.62.9 settle.h)
    size_t settled_moved = 0;     // of them, more than a unit or 5 degrees from the map's place
    size_t settle_left = 0;       // awake props left alone: nothing below, or inside something
    size_t settle_restless = 0;   // still moving at the time limit
    size_t coll_debris_flag = 0;  // SF_PHYSPROP_DEBRIS: no collision with players
    std::map<std::string, size_t> by_class;
    std::map<std::string, size_t> tris_by_model;  // triangles contributed per model
    std::vector<std::string> failures;  // "model: reason", capped
};

// Rotation matrix for Source "angles" (pitch yaw roll, degrees): columns are the entity's
// forward (+X), left (+Y) and up (+Z) axes in world space (mathlib AngleMatrix).
void angle_matrix(double pitch, double yaw, double roll, double m[3][3]);

// Top z of a convex solid (outward planes) along the vertical line through (x, y), if the line
// crosses it; otherwise -inf. Used to find the surface under a prop.
double vertical_top(const std::vector<phy::Plane>& planes, double x, double y);

// Collision (when `hulls` is non-null and opt.collision): every placed prop except doors (the
// viewer cannot open them), "solid" "0" props and multi-solid (ragdoll) models contributes the
// convex pieces of its .phy, transformed to world space.
void add_props(const vmf::Map& map, const gamefs::GameFS& fs, const Options& opt, mesh::Mesh& out, Stats& st,
               std::vector<CollisionHull>* hulls = nullptr);

}  // namespace props
