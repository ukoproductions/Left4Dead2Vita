// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "infected_material.h"

#include <algorithm>
#include <cstdlib>

#include "vtf.h"
#include "infected_tint.h"

namespace infmat {

bool is_infected(const vmt::Material& m) {
    if (!(m.found && m.shader == "infected" && m.params.count("$gradienttexture") != 0)) return false;
    // v0.50.2 [Data] $disablevariation 1 (the L4D1 commons' common_infected_shared.vmt): the
    // base texture is already coloured (alpha 255 throughout) and is drawn as it is; tinting it
    // as a luminance base turned every L4D1 common white.
    auto dv = m.params.find("$disablevariation");
    return !(dv != m.params.end() && atoi(dv->second.c_str()) != 0);
}

bool load_texture(const gamefs::GameFS& fs, const std::string& texture, int max_dim, Image* out, std::string* err) {
    std::vector<uint8_t> bytes;
    const std::string path = "materials/" + vmt::normalize_texture(texture) + ".vtf";
    if (!fs.read(path, bytes)) {
        if (err) *err = "missing " + path;
        return false;
    }
    vtf::Texture t;
    if (!vtf::parse(std::move(bytes), t, err)) return false;
    const int mip = t.pick_mip(max_dim);
    out->w = t.mip_width(mip);
    out->h = t.mip_height(mip);
    return vtf::decode_mip(t, mip, out->rgba, err);
}

bool load_palette(const gamefs::GameFS& fs, const vmt::Material& m, Palette* out, std::string* err) {
    auto it = m.params.find("$gradienttexture");
    if (it == m.params.end()) {
        if (err) *err = "material has no $gradienttexture";
        return false;
    }
    if (!load_texture(fs, it->second, 0, &out->img, err)) return false;
    out->name = vmt::normalize_texture(it->second);
    if (out->img.h < 2 || out->img.w < 2) {
        if (err) *err = "gradient texture too small";
        return false;
    }
    return true;
}

Image bake(const Image& base, const Palette& pal, int skin, int cloth) {
    Image out;
    out.w = base.w;
    out.h = base.h;
    out.rgba.resize(base.rgba.size());
    const int pw = pal.img.w;
    const int srow = std::clamp(skin, 0, pal.skin_rows() - 1);
    const int crow = pal.skin_rows() + std::clamp(cloth, 0, pal.cloth_rows() - 1);
    const uint8_t* S = &pal.img.rgba[static_cast<size_t>(srow) * pw * 4];
    const uint8_t* C = &pal.img.rgba[static_cast<size_t>(crow) * pw * 4];
    for (size_t i = 0; i + 3 < base.rgba.size(); i += 4) {
        const int lum = base.rgba[i + 3];                 // luminance
        const int x = lum * (pw - 1) / 255;
        const int mask = base.rgba[i + 2];                // skin mask
        for (int c = 0; c < 3; ++c) {
            const int s = S[x * 4 + c], k = C[x * 4 + c];
            out.rgba[i + static_cast<size_t>(c)] = static_cast<uint8_t>((k * (255 - mask) + s * mask + 127) / 255);
        }
        out.rgba[i + 3] = 255;
    }
    return out;
}

std::vector<Variant> variants(const Palette& pal, int count) {
    // Walk skin and clothing ramps with co-prime strides so every pair differs in both.
    std::vector<Variant> v;
    const int ns = std::max(1, pal.skin_rows()), nc = std::max(1, pal.cloth_rows());
    for (int i = 0; i < count; ++i) {
        Variant x;
        tintfmt::variant_rows(i, ns, nc, &x.skin, &x.cloth);
        v.push_back(x);
    }
    return v;
}

Image tint_base(const Image& base) {
    Image out = base;
    for (size_t i = 0; i + 3 < out.rgba.size(); i += 4) {
        const uint8_t mask = base.rgba[i + 2], lum = base.rgba[i + 3];
        out.rgba[i] = out.rgba[i + 1] = out.rgba[i + 2] = mask;
        out.rgba[i + 3] = lum;
    }
    return out;
}

std::vector<Image> mip_chain(const Image& top) {
    std::vector<Image> chain{top};
    while (chain.back().w > 1 || chain.back().h > 1) {
        const Image& a = chain.back();
        Image b;
        b.w = std::max(1, a.w / 2);
        b.h = std::max(1, a.h / 2);
        b.rgba.resize(static_cast<size_t>(b.w) * b.h * 4);
        for (int y = 0; y < b.h; ++y)
            for (int x = 0; x < b.w; ++x)
                for (int c = 0; c < 4; ++c) {
                    int sum = 0, n = 0;
                    for (int dy = 0; dy < 2; ++dy)
                        for (int dx = 0; dx < 2; ++dx) {
                            const int sx = std::min(a.w - 1, x * 2 + dx), sy = std::min(a.h - 1, y * 2 + dy);
                            sum += a.rgba[(static_cast<size_t>(sy) * a.w + sx) * 4 + c];
                            ++n;
                        }
                    b.rgba[(static_cast<size_t>(y) * b.w + x) * 4 + c] = static_cast<uint8_t>((sum + n / 2) / n);
                }
        chain.push_back(std::move(b));
    }
    return chain;
}

}  // namespace infmat
