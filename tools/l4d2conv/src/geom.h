// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Brush polygonization: turns a VMF solid (a set of planes) into convex face polygons.
//
// Plane convention (verified on hand-made and decompiled brushes, see tests):
//   for side points (p0, p1, p2) the OUTWARD normal is  normalize(cross(p2 - p0, p1 - p0)).
// Each brush is the intersection of the half-spaces behind its planes. A face polygon is
// produced by starting from a huge square on the side's plane and clipping it by every
// other plane of the brush. Output polygons are wound counter-clockwise when seen from
// outside the brush (the right-hand rule gives the outward normal).
#pragma once

#include <string>
#include <vector>

#include "vmf.h"

namespace vmf {
// In vmf:: so argument-dependent lookup finds them for vmf::Vec3 everywhere.
inline Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(const Vec3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
}  // namespace vmf

namespace geom {

using vmf::Vec3;

inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double length(const Vec3& v);
Vec3 normalize(const Vec3& v);  // returns zero vector for zero input

struct Plane {
    Vec3 n;        // unit outward normal
    double d = 0;  // dot(n, p) == d for points on the plane
    double distance(const Vec3& p) const { return dot(n, p) - d; }
};

// False if the three points are (nearly) collinear.
bool plane_from_points(const std::array<Vec3, 3>& pts, Plane& out);

using Winding = std::vector<Vec3>;

// Square of half-size `extent` centred on the plane, wound CCW around the normal.
Winding base_winding(const Plane& p, double extent);
// Keeps the part of the convex polygon behind (or on) the plane. `eps` = on-plane tolerance.
void clip_winding(Winding& w, const Plane& p, double eps);
// Removes consecutive vertices closer than `eps`; clears the winding if fewer than 3 remain.
void clean_winding(Winding& w, double eps);

double polygon_area(const Winding& w);
Vec3 polygon_normal(const Winding& w);  // Newell's method, unit length

struct Face {
    int side_index = -1;  // index into vmf::Solid::sides
    Plane plane;
    Winding verts;        // CCW seen from outside
};

struct BrushPolys {
    std::vector<Face> faces;
    int redundant_sides = 0;  // sides whose polygon was clipped away entirely
    int degenerate_planes = 0;
    bool ok = false;          // closed, positive volume, >= 4 faces
    std::string error;        // reason when !ok
};

struct BuildOptions {
    double extent = 65536.0;     // base winding half-size; maps live within +-16384
    double clip_epsilon = 0.001;  // on-plane tolerance while clipping (units); 0.01 broke 25
                                  // near-degenerate decompiled bevel brushes across the repo
    double weld_epsilon = 0.01;  // duplicate-vertex tolerance
    double closure_tolerance = 0.05;
};

BrushPolys build_brush(const vmf::Solid& s, const BuildOptions& opt = {});
// Same, from explicit outward planes (e.g. compiled BSP brushes). Face::side_index indexes
// `planes`.
BrushPolys build_convex(const std::vector<Plane>& planes, const BuildOptions& opt = {});

// Signed volume via the divergence theorem; positive for outward-facing windings.
double brush_volume(const BrushPolys& b);
// Number of polygon edges that have no matching reversed edge on another face.
size_t count_open_edges(const BrushPolys& b, double tol);

}  // namespace geom
