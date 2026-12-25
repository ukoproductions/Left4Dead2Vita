// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Synthetic Valve-format files for tests (VPK v1, VTF 7.2/7.4). Nothing here is derived
// from game data.
#pragma once

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "vtf.h"

namespace synth {

namespace fs = std::filesystem;

inline void put32(std::vector<uint8_t>& v, uint32_t x) { for (int i = 0; i < 4; ++i) v.push_back(static_cast<uint8_t>(x >> (8 * i))); }
inline void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(static_cast<uint8_t>(x)); v.push_back(static_cast<uint8_t>(x >> 8)); }
inline void putz(std::vector<uint8_t>& v, const std::string& s) { v.insert(v.end(), s.begin(), s.end()); v.push_back(0); }

inline void write_file(const fs::path& p, const std::vector<uint8_t>& d) {
    fs::create_directories(p.parent_path());
    std::ofstream f(p, std::ios::binary);
    f.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
}
inline void write_text(const fs::path& p, const std::string& s) { write_file(p, std::vector<uint8_t>(s.begin(), s.end())); }

struct VpkFile {
    std::string ext, dir, name;
    std::vector<uint8_t> data;
    uint16_t archive;   // 0x7FFF inline, else external archive index
    uint16_t preload;   // bytes of `data` stored as preload in the tree
};

// Writes "<base>_dir.vpk" (v1) and "<base>_000.vpk".
inline void build_vpk(const std::string& base, const std::vector<VpkFile>& files) {
    std::vector<uint8_t> tree, inline_data, ext0;
    // Group by ext then dir (tree requires it).
    std::vector<std::string> exts;
    for (const auto& f : files) if (std::find(exts.begin(), exts.end(), f.ext) == exts.end()) exts.push_back(f.ext);
    for (const auto& e : exts) {
        putz(tree, e);
        std::vector<std::string> dirs;
        for (const auto& f : files) if (f.ext == e && std::find(dirs.begin(), dirs.end(), f.dir) == dirs.end()) dirs.push_back(f.dir);
        for (const auto& d : dirs) {
            putz(tree, d);
            for (const auto& f : files) {
                if (f.ext != e || f.dir != d) continue;
                putz(tree, f.name);
                std::vector<uint8_t>& store = f.archive == 0x7FFF ? inline_data : ext0;
                put32(tree, 0);  // crc (unchecked)
                put16(tree, f.preload);
                put16(tree, f.archive);
                put32(tree, static_cast<uint32_t>(store.size()));
                put32(tree, static_cast<uint32_t>(f.data.size() - f.preload));
                put16(tree, 0xFFFF);
                tree.insert(tree.end(), f.data.begin(), f.data.begin() + f.preload);
                store.insert(store.end(), f.data.begin() + f.preload, f.data.end());
            }
            tree.push_back(0);
        }
        tree.push_back(0);
    }
    tree.push_back(0);
    std::vector<uint8_t> dir;
    put32(dir, 0x55AA1234u);
    put32(dir, 1);
    put32(dir, static_cast<uint32_t>(tree.size()));
    dir.insert(dir.end(), tree.begin(), tree.end());
    dir.insert(dir.end(), inline_data.begin(), inline_data.end());
    write_file(base + "_dir.vpk", dir);
    write_file(base + "_000.vpk", ext0);
}

// DXT1 block of a single solid 565 colour (indices all 0, c0 > c1 so 4-colour mode).
inline void dxt1_solid(std::vector<uint8_t>& v, uint16_t c565) {
    put16(v, c565);
    put16(v, 0);
    put32(v, 0);
}

// 8x4 DXT1 VTF with 4 mips; mip0 red, mip1 green, mip2 blue, mip3 white.
inline std::vector<uint8_t> make_vtf(int minor) {
    std::vector<uint8_t> v;
    const uint32_t header = minor >= 3 ? 96 : 80;  // 80 + one 8-byte resource entry (+ pad) for 7.3+
    v.insert(v.end(), {'V', 'T', 'F', 0});
    put32(v, 7);
    put32(v, static_cast<uint32_t>(minor));
    put32(v, header);
    put16(v, 8);   // width
    put16(v, 4);   // height
    put32(v, 0);   // flags
    put16(v, 1);   // frames
    put16(v, 0);   // first frame
    put32(v, 0);   // padding
    for (int i = 0; i < 3; ++i) put32(v, 0);  // reflectivity
    put32(v, 0);   // padding
    put32(v, 0);   // bumpmap scale (float 0)
    put32(v, vtf::DXT1);
    v.push_back(4);                            // mip count
    put32(v, static_cast<uint32_t>(vtf::FMT_NONE));  // low-res format (none)
    v.push_back(0);
    v.push_back(0);                            // low-res w/h
    put16(v, 1);                               // depth
    while (v.size() < 68) v.push_back(0);
    put32(v, minor >= 3 ? 1 : 0);              // resource count
    while (v.size() < 80) v.push_back(0);
    if (minor >= 3) {
        v.insert(v.end(), {0x30, 0, 0, 0});
        put32(v, header);                      // high-res data offset
    }
    while (v.size() < header) v.push_back(0);
    dxt1_solid(v, 0xFFFF);           // mip3 1x1 white
    dxt1_solid(v, 0x001F);           // mip2 2x1 blue
    dxt1_solid(v, 0x07E0);           // mip1 4x2 green
    dxt1_solid(v, 0xF800);           // mip0 8x4 red (2 blocks)
    dxt1_solid(v, 0xF800);
    return v;
}


}  // namespace synth
