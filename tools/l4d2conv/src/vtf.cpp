// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "vtf.h"

#include <cstring>

namespace vtf {

namespace {

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24); }
uint16_t rd16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }

int bytes_per_pixel(int32_t f) {
    switch (f) {
        case RGBA8888: case ABGR8888: case ARGB8888: case BGRA8888: case BGRX8888:
        case UVWQ8888: case UVLX8888: return 4;
        case RGB888: case BGR888: case RGB888_BLUESCREEN: case BGR888_BLUESCREEN: return 3;
        case RGB565: case BGR565: case IA88: case BGRX5551: case BGRA4444: case BGRA5551: case UV88: return 2;
        case I8: case A8: case P8: return 1;
        case RGBA16161616F: case RGBA16161616: return 8;
        default: return 0;
    }
}

void expand565(uint16_t c, uint8_t rgb[3]) {
    const int r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
    rgb[0] = static_cast<uint8_t>((r << 3) | (r >> 2));
    rgb[1] = static_cast<uint8_t>((g << 2) | (g >> 4));
    rgb[2] = static_cast<uint8_t>((b << 3) | (b >> 2));
}

// Colour part shared by DXT1/3/5. `four_color` forces the 4-colour mode (DXT3/5).
void decode_color_block(const uint8_t* b, uint8_t out[64], bool four_color, bool one_bit_alpha) {
    const uint16_t c0 = rd16(b), c1 = rd16(b + 2);
    uint8_t pal[4][4];
    expand565(c0, pal[0]);
    expand565(c1, pal[1]);
    pal[0][3] = pal[1][3] = 255;
    if (four_color || c0 > c1) {
        for (int i = 0; i < 3; ++i) {
            pal[2][i] = static_cast<uint8_t>((2 * pal[0][i] + pal[1][i] + 1) / 3);
            pal[3][i] = static_cast<uint8_t>((pal[0][i] + 2 * pal[1][i] + 1) / 3);
        }
        pal[2][3] = pal[3][3] = 255;
    } else {
        for (int i = 0; i < 3; ++i) {
            pal[2][i] = static_cast<uint8_t>((pal[0][i] + pal[1][i]) / 2);
            pal[3][i] = 0;
        }
        pal[2][3] = 255;
        pal[3][3] = one_bit_alpha ? 0 : 255;
    }
    const uint32_t idx = rd32(b + 4);
    for (int p = 0; p < 16; ++p) std::memcpy(out + p * 4, pal[(idx >> (2 * p)) & 3], 4);
}

}  // namespace

const char* format_name(int32_t f) {
    static const char* names[] = {"RGBA8888", "ABGR8888", "RGB888", "BGR888", "RGB565", "I8", "IA88", "P8", "A8",
                                  "RGB888_BLUESCREEN", "BGR888_BLUESCREEN", "ARGB8888", "BGRA8888", "DXT1", "DXT3",
                                  "DXT5", "BGRX8888", "BGR565", "BGRX5551", "BGRA4444", "DXT1_ONEBITALPHA",
                                  "BGRA5551", "UV88", "UVWQ8888", "RGBA16161616F", "RGBA16161616", "UVLX8888"};
    if (f >= 0 && f < static_cast<int32_t>(sizeof names / sizeof names[0])) return names[f];
    return f == FMT_NONE ? "NONE" : "UNKNOWN";
}

bool is_block_compressed(int32_t f) { return f == DXT1 || f == DXT1_ONEBITALPHA || f == DXT3 || f == DXT5; }

size_t image_size(int32_t f, int w, int h) {
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (is_block_compressed(f)) {
        const size_t blocks = static_cast<size_t>((w + 3) / 4) * static_cast<size_t>((h + 3) / 4);
        return blocks * ((f == DXT1 || f == DXT1_ONEBITALPHA) ? 8 : 16);
    }
    return static_cast<size_t>(w) * h * bytes_per_pixel(f);
}

size_t Texture::mip_offset(int level) const {
    size_t off = hires_offset;
    for (int l = mip_count - 1; l > level; --l)
        off += image_size(format, mip_width(l), mip_height(l)) * static_cast<size_t>(frames) * faces *
               static_cast<size_t>(depth > (1 << l) ? depth >> l : 1);
    return off;
}

Texture Texture::frame(int f) const {
    Texture o = *this;
    if (f < 0 || f >= frames) return o;
    // The file holds the smallest mip first, and in a mip the frames one after the other.
    o.frames = 1;
    o.bytes.clear();
    o.hires_offset = 0;
    for (int l = mip_count - 1; l >= 0; --l) {
        const size_t each = mip_size(l), at = mip_offset(l) + static_cast<size_t>(f) * static_cast<size_t>(faces) * each;
        o.bytes.insert(o.bytes.end(), bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + each));
    }
    o.faces = 1;
    o.depth = 1;
    o.sheet_offset = o.sheet_size = 0;
    return o;
}

int Texture::pick_mip(int max_dim) const {
    if (max_dim <= 0) return 0;
    for (int l = 0; l < mip_count; ++l)
        if (mip_width(l) <= max_dim && mip_height(l) <= max_dim) return l;
    return mip_count - 1;
}

bool parse(std::vector<uint8_t> bytes, Texture& t, std::string* err) {
    auto fail = [&](const std::string& m) { if (err) *err = m; return false; };
    if (bytes.size() < 64) return fail("file too small for a VTF header");
    const uint8_t* b = bytes.data();
    if (std::memcmp(b, "VTF\0", 4) != 0) return fail("bad VTF signature");
    t.version_major = static_cast<int>(rd32(b + 4));
    t.version_minor = static_cast<int>(rd32(b + 8));
    if (t.version_major != 7 || t.version_minor > 5) return fail("unsupported VTF version " + std::to_string(t.version_major) + "." + std::to_string(t.version_minor));
    const uint32_t header_size = rd32(b + 12);
    t.width = rd16(b + 16);
    t.height = rd16(b + 18);
    t.flags = rd32(b + 20);
    t.frames = rd16(b + 24);
    const uint16_t first_frame = rd16(b + 26);
    t.format = static_cast<int32_t>(rd32(b + 52));
    t.mip_count = b[56];
    const int32_t low_format = static_cast<int32_t>(rd32(b + 57));
    const int low_w = b[61], low_h = b[62];
    t.depth = (t.version_minor >= 2 && bytes.size() >= 65) ? rd16(b + 63) : 1;
    if (t.depth < 1) t.depth = 1;
    if (t.frames < 1) t.frames = 1;
    if (t.mip_count < 1) t.mip_count = 1;
    if (t.width < 1 || t.height < 1) return fail("zero-sized texture");
    t.faces = 1;
    if (t.flags & FLAG_ENVMAP) t.faces = (t.version_minor < 5 && first_frame == 0xFFFF) ? 7 : 6;
    if (image_size(t.format, 4, 4) == 0) return fail(std::string("unsupported pixel format ") + format_name(t.format));

    if (t.version_minor >= 3) {
        if (bytes.size() < 80) return fail("truncated 7.3+ header");
        const uint32_t n = rd32(b + 68);
        bool found = false;
        for (uint32_t i = 0; i < n; ++i) {
            const size_t e = 80 + static_cast<size_t>(i) * 8;
            if (e + 8 > bytes.size()) return fail("truncated resource dictionary");
            if (b[e] == 0x30 && b[e + 1] == 0 && b[e + 2] == 0) {
                t.hires_offset = rd32(b + e + 4);
                found = true;
            }
            if (b[e] == 0x10 && b[e + 1] == 0 && b[e + 2] == 0) {
                const size_t o = rd32(b + e + 4);
                if (o + 4 <= bytes.size() && rd32(b + o) <= bytes.size() - o - 4) {
                    t.sheet_offset = o + 4;
                    t.sheet_size = rd32(b + o);
                }
            }
        }
        if (!found) return fail("no high-res image resource");
    } else {
        const size_t low = low_format == FMT_NONE ? 0 : image_size(low_format, low_w, low_h);
        t.hires_offset = header_size + low;
    }
    // Validate that the full mip chain fits.
    size_t total = 0;
    for (int l = 0; l < t.mip_count; ++l)
        total += image_size(t.format, t.mip_width(l), t.mip_height(l)) * static_cast<size_t>(t.frames) * t.faces;
    if (t.hires_offset + total > bytes.size())
        return fail("image data truncated (need " + std::to_string(t.hires_offset + total) + " bytes, have " + std::to_string(bytes.size()) + ")");
    t.bytes = std::move(bytes);
    return true;
}

void decode_dxt1_block(const uint8_t* block, uint8_t out[64], bool one_bit_alpha) {
    decode_color_block(block, out, false, one_bit_alpha);
}

void decode_dxt3_block(const uint8_t* block, uint8_t out[64]) {
    decode_color_block(block + 8, out, true, false);
    for (int p = 0; p < 16; ++p) {
        const int a = (block[p / 2] >> ((p & 1) * 4)) & 15;
        out[p * 4 + 3] = static_cast<uint8_t>(a * 17);
    }
}

void decode_dxt5_block(const uint8_t* block, uint8_t out[64]) {
    decode_color_block(block + 8, out, true, false);
    const int a0 = block[0], a1 = block[1];
    int pal[8];
    pal[0] = a0;
    pal[1] = a1;
    if (a0 > a1) {
        for (int i = 1; i <= 6; ++i) pal[1 + i] = ((7 - i) * a0 + i * a1 + 3) / 7;
    } else {
        for (int i = 1; i <= 4; ++i) pal[1 + i] = ((5 - i) * a0 + i * a1 + 2) / 5;
        pal[6] = 0;
        pal[7] = 255;
    }
    uint64_t bits = 0;
    for (int i = 0; i < 6; ++i) bits |= static_cast<uint64_t>(block[2 + i]) << (8 * i);
    for (int p = 0; p < 16; ++p) out[p * 4 + 3] = static_cast<uint8_t>(pal[(bits >> (3 * p)) & 7]);
}

bool decode_mip(const Texture& t, int level, std::vector<uint8_t>& rgba, std::string* err) { return decode_face(t, level, 0, rgba, err); }

bool decode_face(const Texture& t, int level, int face, std::vector<uint8_t>& rgba, std::string* err) {
    if (level < 0 || level >= t.mip_count) { if (err) *err = "bad mip level"; return false; }
    if (face < 0 || face >= t.faces) { if (err) *err = "bad face"; return false; }
    const int w = t.mip_width(level), h = t.mip_height(level);
    // [SDK] within a mip: frames, then faces, then slices (frame 0, slice 0 here).
    const size_t off = t.mip_offset(level) + static_cast<size_t>(face) * image_size(t.format, w, h);
    if (off + image_size(t.format, w, h) > t.bytes.size()) { if (err) *err = "face outside the file"; return false; }
    const uint8_t* src = t.bytes.data() + off;
    rgba.assign(static_cast<size_t>(w) * h * 4, 255);
    if (is_block_compressed(t.format)) {
        uint8_t blk[64];
        const int bw = (w + 3) / 4, bh = (h + 3) / 4;
        const int bsize = (t.format == DXT1 || t.format == DXT1_ONEBITALPHA) ? 8 : 16;
        for (int by = 0; by < bh; ++by)
            for (int bx = 0; bx < bw; ++bx) {
                const uint8_t* bp = src + (static_cast<size_t>(by) * bw + bx) * bsize;
                if (t.format == DXT5) decode_dxt5_block(bp, blk);
                else if (t.format == DXT3) decode_dxt3_block(bp, blk);
                else decode_dxt1_block(bp, blk, t.format == DXT1_ONEBITALPHA);
                for (int py = 0; py < 4; ++py)
                    for (int px = 0; px < 4; ++px) {
                        const int x = bx * 4 + px, y = by * 4 + py;
                        if (x < w && y < h) std::memcpy(&rgba[(static_cast<size_t>(y) * w + x) * 4], blk + (py * 4 + px) * 4, 4);
                    }
            }
        return true;
    }
    const size_t n = static_cast<size_t>(w) * h;
    for (size_t i = 0; i < n; ++i) {
        uint8_t* d = &rgba[i * 4];
        switch (t.format) {
            case RGBA8888: std::memcpy(d, src + i * 4, 4); break;
            case ABGR8888: d[0] = src[i*4+3]; d[1] = src[i*4+2]; d[2] = src[i*4+1]; d[3] = src[i*4]; break;
            case ARGB8888: d[0] = src[i*4+1]; d[1] = src[i*4+2]; d[2] = src[i*4+3]; d[3] = src[i*4]; break;
            case BGRA8888: d[0] = src[i*4+2]; d[1] = src[i*4+1]; d[2] = src[i*4]; d[3] = src[i*4+3]; break;
            case BGRX8888: d[0] = src[i*4+2]; d[1] = src[i*4+1]; d[2] = src[i*4]; d[3] = 255; break;
            case RGB888: case RGB888_BLUESCREEN: d[0] = src[i*3]; d[1] = src[i*3+1]; d[2] = src[i*3+2]; break;
            case BGR888: case BGR888_BLUESCREEN: d[0] = src[i*3+2]; d[1] = src[i*3+1]; d[2] = src[i*3]; break;
            case RGB565: { uint8_t c[3]; expand565(rd16(src + i*2), c); d[0] = c[0]; d[1] = c[1]; d[2] = c[2]; break; }
            case BGR565: { uint8_t c[3]; expand565(rd16(src + i*2), c); d[0] = c[2]; d[1] = c[1]; d[2] = c[0]; break; }
            case I8: d[0] = d[1] = d[2] = src[i]; break;
            case IA88: d[0] = d[1] = d[2] = src[i*2]; d[3] = src[i*2+1]; break;
            case A8: d[0] = d[1] = d[2] = 255; d[3] = src[i]; break;
            case UV88: d[0] = src[i*2]; d[1] = src[i*2+1]; d[2] = 0; break;
            default:
                if (err) *err = std::string("decode not implemented for ") + format_name(t.format);
                return false;
        }
    }
    return true;
}

}  // namespace vtf
