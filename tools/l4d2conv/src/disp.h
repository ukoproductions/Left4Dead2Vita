// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Displacement surface tessellation (Hammer "dispinfo" on a 4-sided brush face).
//
// Grid construction, as in Valve's displacement code: the base face's corners are taken in
// winding order starting at the corner nearest `startposition` (c0..c3). Row i interpolates
// along c0->c1 (left edge) and c3->c2 (right edge); column j interpolates between them:
//     flat(i, j) = lerp(lerp(c0, c1, i/n), lerp(c3, c2, i/n), j/n)
//     pos(i, j)  = flat + N * D + face_normal * elevation,   N/D/alpha from VMF [row j][column i]
// i.e. VMF "rowR" runs along c0->c3 (R = j) and its columns along c0->c1 (i).
// Determined empirically with the seam-continuity test on real maps (2026-11-28): with this
// mapping 96-99.5% of displacement edges shared by neighbours coincide (c5m3: 1614/1676);
// with VMF row = i only 19% do.
#pragma once

#include <string>
#include <vector>

#include "bsp.h"
#include "geom.h"
#include "vmf.h"

namespace disp {

using vmf::Vec3;

struct DispMesh {
    int size = 0;                 // vertices per side, (2^power + 1)
    std::vector<Vec3> pos;        // row-major size*size, displaced
    std::vector<Vec3> flat;       // undisplaced grid point (texture coordinates come from here)
    std::vector<Vec3> normal;     // smooth vertex normals of the displaced surface
    std::vector<float> alpha;     // 0..255 blend factor (WorldVertexTransition)
    std::vector<uint32_t> tris;   // triangle list into pos[], CCW seen from the front
    Vec3 face_normal;             // outward normal of the base face
};

// `base` must be the polygonized face of `side` (4 corners). Returns false with *err set if
// the face is not a quad or the dispinfo is unusable.
bool build(const vmf::Side& side, const geom::Face& base, DispMesh& out, std::string* err);

// The same surface from a compiled map: dispinfo `disp_index`, its base face and its
// dDispVert entries (row j, column i at vert_start + j * n + i, as the VMF rows).
bool build_bsp(const bsp::Map& bm, int disp_index, DispMesh& out, std::string* err);

}  // namespace disp
