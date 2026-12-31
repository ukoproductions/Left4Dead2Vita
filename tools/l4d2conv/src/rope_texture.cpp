// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See rope_texture.h.
#include "rope_texture.h"

#include <algorithm>
#include <cmath>

#include "vmap_writer.h"
#include "vmt.h"
#include "vtf.h"

namespace ropetex {

std::vector<uint8_t> shade(const std::vector<uint8_t>& base, int bw, int bh, const std::vector<uint8_t>& normal, int nw, int nh, int* w, int* h) {
    *w = std::max(bw, nw), *h = std::max(bh, nh);
    std::vector<uint8_t> out(static_cast<size_t>(*w) * static_cast<size_t>(*h) * 4);
    for (int y = 0; y < *h; ++y)
        for (int x = 0; x < *w; ++x) {
            const uint8_t* b = &base[static_cast<size_t>(y * bh / *h * bw + x * bw / *w) * 4];
            const uint8_t* n = &normal[static_cast<size_t>(y * nh / *h * nw + x * nw / *w) * 4];
            // The square of z is on light; the texture is stored for a screen (2.2).
            const float z = std::pow(static_cast<float>(n[2]) / 255.f, 2.f / 2.2f);
            uint8_t* o = &out[static_cast<size_t>(y * *w + x) * 4];
            for (int c = 0; c < 3; ++c) o[c] = static_cast<uint8_t>(std::lround(static_cast<float>(b[c]) * z));
            o[3] = 255;  // (the shader writes no alpha and tests none)
        }
    return out;
}

namespace {
// The picture as a .vtf of RGBA8 in memory with all its mips, for build_vtex.
vtf::Texture with_mips(std::vector<uint8_t> top, int w, int h) {
    std::vector<std::vector<uint8_t>> mips{std::move(top)};
    int mw = w, mh = h;
    while (mw > 1 || mh > 1) {
        const std::vector<uint8_t>& a = mips.back();
        const int nw = std::max(1, mw / 2), nh = std::max(1, mh / 2);
        std::vector<uint8_t> m(static_cast<size_t>(nw) * static_cast<size_t>(nh) * 4);
        for (int y = 0; y < nh; ++y)
            for (int x = 0; x < nw; ++x)
                for (int c = 0; c < 4; ++c) {
                    int s = 0;
                    for (int k = 0; k < 4; ++k) s += a[static_cast<size_t>(std::min(mh - 1, y * mh / nh + (k >> 1)) * mw + std::min(mw - 1, x * mw / nw + (k & 1))) * 4 + static_cast<size_t>(c)];
                    m[static_cast<size_t>(y * nw + x) * 4 + static_cast<size_t>(c)] = static_cast<uint8_t>((s + 2) / 4);
                }
        mips.push_back(std::move(m));
        mw = nw, mh = nh;
    }
    vtf::Texture t;
    t.width = w, t.height = h, t.format = vtf::RGBA8888, t.mip_count = static_cast<int>(mips.size());
    for (size_t i = mips.size(); i-- > 0;) t.bytes.insert(t.bytes.end(), mips[i].begin(), mips[i].end());
    return t;
}
bool picture(const gamefs::GameFS& fs, const std::string& name, std::vector<uint8_t>* rgba, int* w, int* h, std::string* err) {
    std::vector<uint8_t> raw;
    vtf::Texture t;
    if (!fs.read("materials/" + name + ".vtf", raw)) {
        if (err) *err = "no " + name + ".vtf";
        return false;
    }
    if (!vtf::parse(std::move(raw), t, err) || !vtf::decode_mip(t, 0, *rgba, err)) return false;
    *w = t.width, *h = t.height;
    return true;
}
}  // namespace

bool build(const gamefs::GameFS& fs, const std::string& material, int max_dim, std::vector<uint8_t>& out, std::string* err) {
    vmt::Loader loader{&fs};
    const vmt::Material m = loader.load(material);
    if (!m.found || m.basetexture().empty()) {
        if (err) *err = "no such material, or one without a $basetexture";
        return false;
    }
    const auto it = m.params.find("$bumpmap");
    const std::string bump = it == m.params.end() ? "cable/cablenormalmap" : vmt::normalize_texture(it->second);
    std::vector<uint8_t> base, normal;
    int bw = 0, bh = 0, nw = 0, nh = 0, w = 0, h = 0;
    if (!picture(fs, m.basetexture(), &base, &bw, &bh, err) || !picture(fs, bump, &normal, &nw, &nh, err)) return false;
    const std::vector<uint8_t> top = shade(base, bw, bh, normal, nw, nh, &w, &h);
    return vmapw::build_vtex(with_mips(top, w, h), max_dim, out, err);
}

}  // namespace ropetex
