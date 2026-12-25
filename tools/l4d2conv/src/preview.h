// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Software rasterizer for debug previews of a mesh::Mesh (no GPU, no dependencies).
// Draws flat-shaded polygons with a depth buffer and dark polygon outlines, so brush
// structure is visible. Output: 8-bit RGB PNG (stored/uncompressed deflate).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mesh.h"
#include "vmap_format.h"

namespace preview {

struct Camera {
    enum class Mode { Top, Iso, Perspective };
    Mode mode = Mode::Iso;
    vmf::Vec3 eye;          // perspective only (Source coordinates)
    double yaw_deg = 45;    // Source convention: 0 = +X, 90 = +Y
    double pitch_deg = 35;  // positive looks down
    double fov_deg = 75;    // horizontal, perspective only
    std::optional<double> cut_above_z;  // drop geometry above this Z (Source units)
    bool outline = true;                // dark 1-px polygon outlines
    // Distance fog and far clip as the Vita viewer applies them (perspective only): radial
    // distance from the eye, blended toward the fog colour; pixels past far_z show the
    // background.
    std::optional<vmapfmt::Fog> fog;
};

// Texture for one material. `full_w/full_h` = mip-0 size used by the UV projection;
// `w/h/rgba` = the decoded (possibly smaller) mip that is sampled.
struct TexView {
    int full_w = 0, full_h = 0;
    int w = 0, h = 0;
    const uint8_t* rgba = nullptr;
    bool alphatest = false;
    bool translucent = false;
    // Optional second layer (WorldVertexTransition), blended by the face's per-corner blend.
    int w2 = 0, h2 = 0;
    const uint8_t* rgba2 = nullptr;
};

struct Image {
    int w = 0, h = 0;
    int channels = 3;          // 3 = RGB, 4 = RGBA
    std::vector<uint8_t> rgb;  // row-major, top row first, `channels` bytes per pixel
};

struct RenderStats {
    size_t faces_drawn = 0;
    size_t faces_culled = 0;
    size_t pixels_written = 0;
};

// `textures` (optional) is parallel to m.materials; entries with rgba == nullptr use the
// flat material colour.
Image render(const mesh::Mesh& m, const Camera& cam, int w, int h, RenderStats* stats = nullptr,
             const std::vector<TexView>* textures = nullptr);

bool write_png(const Image& img, const std::string& path, std::string* error);

// Exposed for tests.
uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0);
uint32_t adler32(const uint8_t* data, size_t n);

}  // namespace preview
