// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.49: infected skins coloured by the GPU (source/shared/infected_tint.h). The shader's
// palette lookup must land on the texel the converter's bake (infmat::bake) used, the variant
// table must be the one the baked variants used, and the DXT5 encoder must round-trip.
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "chr_writer.h"
#include "infected_material.h"
#include "infected_tint.h"
#include "test.h"
#include "vmap_reader.h"
#include "vtf.h"

namespace {

infmat::Palette test_palette(int w, int h) {
    infmat::Palette p;
    p.img.w = w;
    p.img.h = h;
    p.img.rgba.resize(static_cast<size_t>(w) * h * 4);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* t = &p.img.rgba[(static_cast<size_t>(y) * w + x) * 4];
            t[0] = static_cast<uint8_t>((x * 7 + y * 31) & 255);
            t[1] = static_cast<uint8_t>((x * 3 + y * 17) & 255);
            t[2] = static_cast<uint8_t>((255 - x + y * 5) & 255);
            t[3] = 255;
        }
    return p;
}

// What the GPU computes for one texel: nearest palette fetches at the shader's coordinates.
void shader_colour(const infmat::Palette& p, const float tint[4], uint8_t lum, uint8_t mask, int out[3]) {
    const float u = (lum / 255.f) * tint[2] + tint[3];
    auto fetch = [&](float v, int c) {
        int x = static_cast<int>(std::floor(u * p.img.w)), y = static_cast<int>(std::floor(v * p.img.h));
        x = x < 0 ? 0 : x >= p.img.w ? p.img.w - 1 : x;
        y = y < 0 ? 0 : y >= p.img.h ? p.img.h - 1 : y;
        return p.img.rgba[(static_cast<size_t>(y) * p.img.w + x) * 4 + c] / 255.f;
    };
    for (int c = 0; c < 3; ++c) {
        const float s = fetch(tint[0], c), k = fetch(tint[1], c), m = mask / 255.f;
        out[c] = static_cast<int>(std::lround((k + (s - k) * m) * 255.f));
    }
}

}  // namespace

TEST(tint_shader_matches_the_bake) {
    const infmat::Palette pal = test_palette(256, 16);
    infmat::Image base;
    base.w = 256;
    base.h = 4;
    base.rgba.resize(static_cast<size_t>(base.w) * base.h * 4);
    for (int y = 0; y < base.h; ++y)
        for (int x = 0; x < base.w; ++x) {
            uint8_t* t = &base.rgba[(static_cast<size_t>(y) * base.w + x) * 4];
            t[3] = static_cast<uint8_t>(x);               // every luminance
            t[2] = static_cast<uint8_t>(y * 85);          // mask 0, 85, 170, 255
            t[0] = t[1] = 0;
        }
    for (const infmat::Variant& v : infmat::variants(pal, 4)) {
        const infmat::Image baked = infmat::bake(base, pal, v.skin, v.cloth);
        float tint[4];
        tintfmt::shader_tint(v.skin, v.cloth, pal.img.w, pal.img.h, tint);
        int worst = 0;
        for (size_t i = 0; i < base.rgba.size(); i += 4) {
            int g[3];
            shader_colour(pal, tint, base.rgba[i + 3], base.rgba[i + 2], g);
            for (int c = 0; c < 3; ++c) worst = std::max(worst, std::abs(g[c] - baked.rgba[i + c]));
        }
        CHECK(worst <= 1);  // rounding only
    }
}

TEST(tint_variants_are_the_baked_table) {
    const infmat::Palette pal = test_palette(256, 16);
    const auto v = infmat::variants(pal, 6);
    for (int k = 0; k < 6; ++k) {
        int s = 0, c = 0;
        tintfmt::variant_rows(k, 8, 8, &s, &c);
        CHECK(v[static_cast<size_t>(k)].skin == s && v[static_cast<size_t>(k)].cloth == c);
    }
    // the previous fixed formula
    CHECK(v[1].skin == 3 && v[1].cloth == 6);
}

TEST(tint_base_packs_mask_and_luminance) {
    infmat::Image base;
    base.w = base.h = 4;
    base.rgba.assign(64, 0);
    base.rgba[2] = 200;  // mask
    base.rgba[3] = 90;   // luminance
    const infmat::Image t = infmat::tint_base(base);
    CHECK(t.rgba[0] == 200 && t.rgba[1] == 200 && t.rgba[2] == 200 && t.rgba[3] == 90);
}

TEST(dxt5_block_round_trips) {
    uint8_t rgba[64], enc[16], dec[64];
    for (int i = 0; i < 16; ++i) {
        rgba[i * 4] = rgba[i * 4 + 1] = rgba[i * 4 + 2] = static_cast<uint8_t>(i < 8 ? 0 : 255);
        rgba[i * 4 + 3] = static_cast<uint8_t>(40 + i * 10);
    }
    chrw::encode_dxt5_block(rgba, enc);
    vtf::decode_dxt5_block(enc, dec);
    int worst_a = 0, worst_c = 0;
    for (int i = 0; i < 16; ++i) {
        worst_a = std::max(worst_a, std::abs(dec[i * 4 + 3] - rgba[i * 4 + 3]));
        worst_c = std::max(worst_c, std::abs(dec[i * 4 + 1] - rgba[i * 4 + 1]));
    }
    CHECK(worst_a <= 11);  // eight levels over 150: half a step at most
    CHECK(worst_c <= 4);   // two colours: the endpoints themselves
}

TEST(dxt5_vtex_has_the_dxt5_format) {
    infmat::Image im;
    im.w = im.h = 8;
    im.rgba.assign(8 * 8 * 4, 128);
    std::vector<uint8_t> out;
    std::string err;
    CHECK(chrw::build_vtex_dxt5(infmat::mip_chain(im), out, &err));
    vmapfmt::VtexView v;
    const char* perr = nullptr;
    CHECK(vmapfmt::parse_vtex(out.data(), out.size(), &v, &perr));
    CHECK(v.header->format == vmapfmt::TEX_DXT5);
    CHECK(v.header->data_size == 4 * 16 + 1 * 16);  // 8x8 then 4x4 (stops below one block)
}

TEST_MAIN()
