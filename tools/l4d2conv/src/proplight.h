// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Lighting for props and for whatever else is lit as a model.
//
// Static props compiled with per-vertex lighting have it in the map's pakfile as sp_hdr_N.vhv
// (N = index in the BSP static prop lump): per mesh (LOD 0) one colour per mesh vertex, B G R A.
// v0.66.4 the bytes are read as the game reads them ([Bin] vertexlit_and_unlit_generic_vs20:
// pow(2 x byte / 255, 2.2)), in the lightmaps' units; they need no scale to match the ground.
//
// Every other prop (static props without a .vhv, physics, dynamic and door props) is lit as the
// engine lights models. v0.66.4 [Bin] engine.dll's light cache (0x101a5da0, 0x101a6b60): the
// leaf's ambient cube at the model's illumination point, plus the compiled lamps
// (LUMP_WORLDLIGHTS) that point sees: the three strongest at each vertex, the rest in the cube.
//
// Lamps with a style (switched or blinking) are kept apart from the light that never changes:
// the runtime adds them (source/shared/vlamp_format.h).
#pragma once

#include <array>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

#include "bsp.h"
#include "gamefs.h"
#include "mdl.h"
#include "vmf_stats.h"

namespace proplight {

using Points = std::vector<std::array<float, 3>>;      // linear RGB, one a point
using Corners = std::vector<Points>;                   // [mesh][triangle corner]
using Styled = std::map<int, Corners>;                 // per light style: what its lamps add at full strength ('m')

class Lighting {
public:
    Lighting(const bsp::Map& bm, const gamefs::GameFS& fs, const std::optional<vmf::Bounds>& region);

    // Linear RGB per triangle corner: out[m][k] for md.meshes[m].tris[k], for a prop of
    // `classname` at `origin` with rotation `rot` (columns = forward, left, up). `centre` is the
    // middle of the prop's box in the world. `styled` (optional): the lamps with a style, apart.
    // `lit_at` (optional): lit from there instead of from its own illumination point.
    bool vertex_light(const std::string& classname, const std::string& model, const vmf::Vec3& origin, const double rot[3][3],
                      const vmf::Vec3& centre, const mdl::Model& md, Corners& out, Styled* styled = nullptr, const vmf::Vec3* lit_at = nullptr);

    // v0.50: the light cube a model at p gets (the leaf's ambient cube with the lamps it sees
    // folded in, each adding to a face by the cosine to the face's axis), linear. `boosted`
    // (optional): for models with STUDIOHDR_FLAGS_AMBIENT_BOOST. False when p's leaf has no samples.
    bool light_cube(const vmf::Vec3& p, float cube[6][3], float boosted[6][3] = nullptr);

    size_t baked = 0, ambient = 0, unlit = 0;  // props lit each way
    // Two checks for the log; nothing is scaled by them. Lit ground beside baked props over the
    // props' own light, and baked light over the engine's rule for the same props (trees and
    // bushes shade themselves in the first only).
    double ground_check_ratio = 0, engine_check_ratio = 0;
    size_t ground_check_props = 0, engine_check_props = 0;
    size_t lights_used = 0;  // lamps summed, over all props lit by the engine's rule

private:
    struct Seen {  // a lamp a point sees
        const bsp::Map::WorldLight* lamp = nullptr;
        double dir[3] = {0, 0, 1};  // toward it
        double ratio = 0;           // its falloff and cone there
        double strength = 0;        // the luminance that arrives
    };
    bool vhv(int index, const mdl::Model& md, Corners& out) const;
    void check_baked(const std::optional<vmf::Bounds>& region);
    void check_engine_light(const std::optional<vmf::Bounds>& region);
    int static_index(const std::string& model, const vmf::Vec3& origin) const;
    void seen_lamps(const vmf::Vec3& p, bool styled, std::vector<Seen>& out);
    void lamp_light(const bsp::Map::WorldLight& lamp, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, Points& out) const;
    void engine_light(const vmf::Vec3& p, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, Points& out, Points* boosted);
    void styled_light(const vmf::Vec3& p, const std::vector<vmf::Vec3>& pos, const std::vector<vmf::Vec3>& nrm, std::map<int, Points>& out);

    std::map<int, std::vector<uint8_t>> pvs_;
    std::vector<Seen> seen_;
    bool has_styles_ = false;  // the map has lamps with a style
    const bsp::Map& bm_;
    const gamefs::GameFS& fs_;
    std::map<std::tuple<std::string, long, long, long>, int> statics_;  // (model, origin rounded) -> index
};

// [Bin] vertexlit_and_unlit_generic_vs20 adds pow(2 x byte / 255, 2.2) for a prop's baked colour
// ([SDK] mathlib LinearToVertexLight, which wrote it: steps of 1/1024 linear, gamma 2.2, halved).
float vertex_light_linear(uint8_t byte);
// A baked colour in the dark, its hue taken from `like` within the file's rounding (see the source).
void unround(const std::array<float, 3>& like, std::array<float, 3>& c);
// Average of a light cube's six colours (luminance-like mean of RGB).
double cube_mean(const float cube[6][3]);
// Light cube evaluated for a unit normal (Source's ambient cube weighting: squared components).
std::array<float, 3> cube_light(const float cube[6][3], const vmf::Vec3& n);

}  // namespace proplight
