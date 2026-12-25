// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// VTF (Valve texture) reader, versions 7.0-7.5. Gives access to the raw bytes of any mip
// level (frame 0, face 0, slice 0) and decodes the common formats to RGBA8.
//
// Data layout: [header][low-res thumbnail][high-res mips, smallest first; each mip holds
// frames x faces x slices images]. For 7.3+ the high-res offset comes from the resource
// dictionary (tag 0x30).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace vtf {

enum Format : int32_t {
    FMT_NONE = -1,
    RGBA8888 = 0, ABGR8888 = 1, RGB888 = 2, BGR888 = 3, RGB565 = 4, I8 = 5, IA88 = 6, P8 = 7,
    A8 = 8, RGB888_BLUESCREEN = 9, BGR888_BLUESCREEN = 10, ARGB8888 = 11, BGRA8888 = 12,
    DXT1 = 13, DXT3 = 14, DXT5 = 15, BGRX8888 = 16, BGR565 = 17, BGRX5551 = 18, BGRA4444 = 19,
    DXT1_ONEBITALPHA = 20, BGRA5551 = 21, UV88 = 22, UVWQ8888 = 23, RGBA16161616F = 24,
    RGBA16161616 = 25, UVLX8888 = 26,
};

const char* format_name(int32_t f);
// Bytes for one w x h image in this format; 0 if the format is unknown.
size_t image_size(int32_t format, int w, int h);
bool is_block_compressed(int32_t f);

constexpr uint32_t FLAG_ENVMAP = 0x4000;

struct Texture {
    int version_major = 0, version_minor = 0;
    int width = 0, height = 0, depth = 1;
    uint32_t flags = 0;
    int frames = 1, faces = 1, mip_count = 1;
    int32_t format = FMT_NONE;
    std::vector<uint8_t> bytes;     // whole file
    size_t hires_offset = 0;        // start of the high-res data in `bytes`
    size_t sheet_offset = 0, sheet_size = 0;  // 7.3+ "sheet" resource (tag 0x10): sprite sheet data

    int mip_width(int level) const { int w = width >> level; return w < 1 ? 1 : w; }
    int mip_height(int level) const { int h = height >> level; return h < 1 ? 1 : h; }
    // Offset/size of frame 0, face 0, slice 0 of `level` within `bytes`.
    size_t mip_offset(int level) const;
    // v0.66.4 frame `f` alone, with its mips (0..frames - 1).
    Texture frame(int f) const;
    size_t mip_size(int level) const { return image_size(format, mip_width(level), mip_height(level)); }
    // Largest mip whose width and height are both <= max_dim (0 = no limit).
    int pick_mip(int max_dim) const;
};

bool parse(std::vector<uint8_t> bytes, Texture& out, std::string* error);

// Decodes one mip (frame 0, face 0, slice 0) to RGBA8, rows top to bottom.
bool decode_mip(const Texture& t, int level, std::vector<uint8_t>& rgba, std::string* error);
// v0.49: one face of a cube map (0..5: right, left, back, front, up, down; [SDK] CubeMapFaceIndex_t).
bool decode_face(const Texture& t, int level, int face, std::vector<uint8_t>& rgba, std::string* error);

// Block decoders (exposed for tests). Each writes a 4x4 RGBA block (64 bytes, row-major).
void decode_dxt1_block(const uint8_t* block, uint8_t out[64], bool one_bit_alpha);
void decode_dxt3_block(const uint8_t* block, uint8_t out[64]);
void decode_dxt5_block(const uint8_t* block, uint8_t out[64]);

}  // namespace vtf
