// Drawn brush surfaces from a compiled map (task 12, lightmaps stage 1).
//
// vbsp splits every Hammer side into several faces and gives each its own lightmap, so a
// lit surface has to be drawn as those faces rather than as the decompiled VMF polygons.
// This adds the world model's faces (and those of static brush entities) to a mesh::Mesh as
// FaceKind::Brush polygons with:
//  - the material of their texinfo (cubemap-patched names resolve through the BSP pakfile),
//  - the texinfo texture vectors as the planar UV projection (the same Hammer convention
//    compute_uvs already applies),
//  - the lightmap vectors and a tone-mapped copy of the face's HDR lightmap.
// Displacement base faces are not drawn: the mesh's VMF displacement triangles get their
// lightmaps instead (stage 2, see add_faces).
#pragma once

#include <cstddef>
#include <optional>
#include <string>

#include "bsp.h"
#include "mesh.h"
#include "vmf_stats.h"

namespace bspmesh {

struct Options {
    std::optional<vmf::Bounds> bbox;  // region; faces are clipped to it
    // Scale applied to linear lighting before tone mapping. <= 0: automatic per region, in the
    // spirit of the game's auto exposure: the region's 90th-percentile luxel maps to
    // auto_target (linear), clamped to [1, 32]. Retail L4D2 HDR lightmaps are dark (c1m4
    // saferoom median 0.005), so a fixed scale shows indoor and night areas almost black.
    double exposure = 0;
    double auto_target = 0.6;
    // Attach compiled displacement lightmaps to the mesh's (VMF) displacement triangles.
    bool displacements = true;
};

struct Stats {
    size_t faces = 0;           // faces added (after clipping)
    size_t lit = 0, fullbright = 0;
    size_t skipped_flags = 0;   // nodraw, sky, hint, skip, trigger
    size_t skipped_tool = 0;    // tools/* materials
    size_t skipped_disp = 0;
    size_t outside = 0;         // entirely outside the region
    size_t luxels = 0;          // lightmap samples kept
    size_t brush_models = 0;    // static brush entity models included
    size_t disp_lit = 0;        // VMF displacement sides given their compiled lightmap
    size_t disp_unmatched = 0;  // displacement sides with no matching compiled face (stay fake-lit)
    double exposure = 1;        // scale actually used
    double p90 = 0;             // region's 90th-percentile linear luxel value
};

// Linear HDR value of one ColorRGBExp32 sample channel.
double luxel_linear(uint8_t c, int8_t exponent);
// 8-bit lightmap value for a linear intensity: gamma 2.2, stored at half (shader doubles).
uint8_t tonemap(double linear);

void add_faces(const bsp::Map& bm, const Options& opt, mesh::Mesh& out, Stats& st);

}  // namespace bspmesh
