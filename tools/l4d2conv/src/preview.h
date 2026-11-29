// Software rasterizer for debug previews of a mesh::Mesh (no GPU, no dependencies).
// Draws flat-shaded polygons with a depth buffer and dark polygon outlines, so brush
// structure is visible. Output: 8-bit RGB PNG (stored/uncompressed deflate).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "mesh.h"

namespace preview {

struct Camera {
    enum class Mode { Top, Iso, Perspective };
    Mode mode = Mode::Iso;
    vmf::Vec3 eye;          // perspective only (Source coordinates)
    double yaw_deg = 45;    // Source convention: 0 = +X, 90 = +Y
    double pitch_deg = 35;  // positive looks down
    double fov_deg = 75;    // horizontal, perspective only
    std::optional<double> cut_above_z;  // drop geometry above this Z (Source units)
};

struct Image {
    int w = 0, h = 0;
    std::vector<uint8_t> rgb;  // row-major, top row first
};

struct RenderStats {
    size_t faces_drawn = 0;
    size_t faces_culled = 0;
    size_t pixels_written = 0;
};

Image render(const mesh::Mesh& m, const Camera& cam, int w, int h, RenderStats* stats = nullptr);

bool write_png(const Image& img, const std::string& path, std::string* error);

// Exposed for tests.
uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0);
uint32_t adler32(const uint8_t* data, size_t n);

}  // namespace preview
