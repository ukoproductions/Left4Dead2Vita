// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.0 the few file formats the app's package needs: deflate, 8-bit PNG pictures and ZIP (a VPK is one). [Ours]
// Written after RFC 1951, RFC 1950, the PNG specification and the ZIP file format's own description.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace packing {

uint32_t crc32(const uint8_t* data, size_t n, uint32_t crc = 0);

// A raw deflate stream (no header).
std::vector<uint8_t> deflate(const std::vector<uint8_t>& in);

struct Picture {
    int w = 0, h = 0;
    std::vector<uint8_t> px;  // RGBA, rows top to bottom
    Picture() = default;
    Picture(int w_, int h_, uint32_t rgba = 0);
    const uint8_t* at(int x, int y) const { return &px[(static_cast<size_t>(y) * w + x) * 4]; }
    uint8_t* at(int x, int y) { return &px[(static_cast<size_t>(y) * w + x) * 4]; }
};
// The part x0..x1, y0..y1 (pixels, fractions allowed) as w x h: averaged when it shrinks, smooth when it grows.
Picture scaled(const Picture& p, float x0, float y0, float x1, float y1, int w, int h);
inline Picture scaled(const Picture& p, int w, int h) { return scaled(p, 0, 0, static_cast<float>(p.w), static_cast<float>(p.h), w, h); }
void lay_over(Picture* on, const Picture& p, int x, int y);

// PNG with at most 256 colours of its own (the Vita's sce_sys pictures must be), see-through ones included. `dither`
// spreads what the colours miss over the neighbours (for photographs).
std::vector<uint8_t> png8(const Picture& p, bool dither);

// A ZIP file that is put together: entries taken over from another one as they are, and new ones.
class Zip {
public:
    // Every entry of `file` whose name `keep` lets through. False: not a ZIP file we can read.
    bool take(const std::vector<uint8_t>& file, bool (*keep)(const std::string& name), std::string* error);
    void add(const std::string& name, const std::vector<uint8_t>& data);
    std::vector<uint8_t> finish() const;
    size_t count() const { return entries_.size(); }

private:
    struct Entry {
        std::string name;
        uint16_t method = 0;
        uint32_t crc = 0, size = 0;
        std::vector<uint8_t> packed;
    };
    std::vector<Entry> entries_;
};

}  // namespace packing
