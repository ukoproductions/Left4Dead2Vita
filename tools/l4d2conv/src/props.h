// Places studio-model props from a VMF into a mesh::Mesh as world-space triangles
// (FaceKind::Prop), so they flow through the same chunking, materials and textures as brushes.
// Each prop is baked at its placed position and orientation: dynamic, physics and door props
// are shown where the map puts them, without animation or physics.
#pragma once

#include <cstddef>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "gamefs.h"
#include "mdl.h"
#include "mesh.h"
#include "vmf.h"

namespace props {

struct Options {
    // Keep a prop if its world-space bounds overlap this box (all props if unset).
    std::optional<vmf::Bounds> bbox;
    // Entity classes to place.
    std::set<std::string> classes = {"prop_static", "prop_dynamic", "prop_dynamic_override", "prop_physics",
                                     "prop_physics_override", "prop_physics_multiplayer", "prop_door_rotating",
                                     "prop_door_rotating_checkpoint"};
};

struct Stats {
    size_t placed = 0;            // props baked into the mesh
    size_t outside = 0;           // outside the region
    size_t disabled = 0;          // StartDisabled 1 (hidden until map logic shows them)
    size_t failed = 0;            // model could not be loaded
    size_t triangles = 0;
    size_t unresolved_materials = 0;  // meshes whose material was not found (drawn untextured)
    std::map<std::string, size_t> by_class;
    std::map<std::string, size_t> tris_by_model;  // triangles contributed per model
    std::vector<std::string> failures;  // "model: reason", capped
};

// Rotation matrix for Source "angles" (pitch yaw roll, degrees): columns are the entity's
// forward (+X), left (+Y) and up (+Z) axes in world space (mathlib AngleMatrix).
void angle_matrix(double pitch, double yaw, double roll, double m[3][3]);

void add_props(const vmf::Map& map, const gamefs::GameFS& fs, const Options& opt, mesh::Mesh& out, Stats& st);

}  // namespace props
