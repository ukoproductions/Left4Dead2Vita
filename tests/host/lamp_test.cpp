// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4 The light of lamps that change: the arithmetic the pages and props are lit with
// (render/lamp_math.h), the file (shared/vlamp_format.h, tools' lampfile), what a lamp gives a point as the
// converter reckons it, the bytes of baked prop light, and how bright the glows over lamps are
// (game/glow_look.h).
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "glow_look.h"
#include "lamp_math.h"
#include "lampfile.h"
#include "light_style.h"
#include "proplight.h"
#include "test.h"

namespace {
double light(int byte) { return std::pow(byte / 255.0, 2.2); }
int byte_of(double l) { return static_cast<int>(std::lround(255.0 * std::pow(std::min(l, 1.0), 1.0 / 2.2))); }
}  // namespace

TEST(bytes_turn_into_light_and_back) {
    static const lampmath::Tables t;
    for (int b = 0; b < 256; ++b) CHECK_EQ(int(t.encode(t.linear[b])), b);
    int last = 0, off = 0;
    for (uint32_t x = 0; x <= lampmath::kOne; x += 1 + x / 3000) {
        const int e = t.encode(x);
        CHECK(e >= last);
        last = e;
        const int d = std::abs(e - byte_of(double(x) / lampmath::kOne));
        CHECK(d <= 1);
        off += d;
    }
    std::printf("  %d of the steps rounded to the neighbour\n", off);
    CHECK_EQ(int(t.encode(lampmath::kOne * 9u)), 255);
}

TEST(styles_add_up_in_linear_light) {
    static const lampmath::Tables t;
    static uint32_t half[256], full[256], bright[256];
    lampmath::scaled(t, 0.5f, half);
    lampmath::scaled(t, 1.f, full);
    lampmath::scaled(t, 25.f / 12.f, bright);
    std::vector<uint8_t> base, a, b, c;
    uint32_t r = 1;
    for (int i = 0; i < 3000; ++i) {
        const auto next = [&]() { r = r * 1664525u + 1013904223u; return static_cast<uint8_t>(r >> 24); };
        base.push_back(next()), a.push_back(next()), b.push_back(next()), c.push_back(next());
    }
    for (int i = 0; i < 300; ++i) a[size_t(i)] = b[size_t(i)] = c[size_t(i)] = 0;  // no lamp there: untouched
    const uint32_t* const tables[3] = {half, full, bright};
    const double k[3] = {0.5, 1, 25.0 / 12};
    const uint8_t* const lights[3] = {a.data(), b.data(), c.data()};
    std::vector<uint8_t> out(base.size());
    for (int n = 0; n <= 3; ++n) {
        lampmath::relight(t, base.data(), lights, tables, n, static_cast<uint32_t>(base.size()), out.data());
        for (size_t i = 0; i < base.size(); ++i) {
            double x = light(base[i]);
            for (int s = 0; s < n; ++s) x += k[s] * light(lights[s][i]);
            CHECK(std::abs(int(out[i]) - byte_of(x)) <= 1);
            if (i < 300) CHECK_EQ(int(out[i]), int(base[i]));
        }
    }
}

// [Bin] engine.dll 0x100d55d0, 0x100d57b0.
TEST(what_a_lamp_gives_a_point) {
    vlampfmt::Lamp l{};
    float dist;
    l.type = 1;  // a point light: its three factors, nothing beyond its radius
    l.quadratic = 1.f;
    l.radius = 200.f;
    float d[3] = {0, 0, 100};
    CHECK_NEAR(lampmath::arrives(l, d, &dist), 1e-4f, 1e-9f);
    CHECK_NEAR(d[2], 1.f, 1e-6f);
    CHECK_NEAR(dist, 100.f, 1e-4f);
    float far_off[3] = {0, 0, 201};
    CHECK_NEAR(lampmath::arrives(l, far_off, &dist), 0.f, 1e-9f);
    l.type = 2;  // a spot straight down: whole inside the inner angle, a power of the share between the two
    l.normal[2] = -1.f;
    l.stopdot = 0.9f;
    l.stopdot2 = 0.5f;
    l.exponent = 2.f;
    float under[3] = {0, 0, 100};
    CHECK_NEAR(lampmath::arrives(l, under, &dist), 1e-4f, 1e-9f);
    const float s = std::sqrt(1.f - 0.7f * 0.7f);
    float aside[3] = {100 * s, 0, 70};
    CHECK_NEAR(lampmath::arrives(l, aside, &dist), 1e-4f * 0.25f, 1e-8f);
    float out[3] = {100, 0, 10};
    CHECK_NEAR(lampmath::arrives(l, out, &dist), 0.f, 1e-9f);
    l = vlampfmt::Lamp{};  // a shining surface: its cosine over the square
    l.normal[2] = -1.f;
    float below[3] = {60, 0, 80};
    CHECK_NEAR(lampmath::arrives(l, below, &dist), 0.8f / 10000.f, 1e-9f);
    float close[3] = {0, 0, 0.5f};
    CHECK_NEAR(lampmath::arrives(l, close, &dist), 1.f, 1e-6f);
    float behind[3] = {0, 0, -50};
    CHECK_NEAR(lampmath::arrives(l, behind, &dist), 0.f, 1e-9f);
}

namespace {
vlampfmt::Sprite named(const char* n) {
    vlampfmt::Sprite s{};
    std::snprintf(s.name, sizeof s.name, "%s", n);
    std::snprintf(s.texture, sizeof s.texture, "%s", n);
    return s;
}
// A patch of 3 x 2 lit by two styles, and a prop of 10 vertices with two runs.
struct Small {
    vmapw::Stats::LampLight l;
    lampfile::Sprites sp;
    bsp::Map bm;
    Small() {
        vlampfmt::Patch p{};
        p.page = 2;
        p.x = 5, p.y = 9, p.w = 3, p.h = 2;
        p.chunk_count = 1;
        p.style_count = 2;
        p.styles[0] = 32, p.styles[1] = 33;
        l.patches.push_back(p);
        l.chunk_refs.push_back(7);
        vlampfmt::PropPatch q{};
        q.instance = 4;
        q.vertex_count = 10;
        q.run_count = 2;
        q.lit = 5;
        q.first_light = 12;
        q.style_count = 1;
        q.styles[0] = 32;
        l.props.push_back(q);
        l.runs = {{1, 2}, {6, 3}};
        l.light.assign(17, {1, 2, 3});
        sp.list.push_back(named("sprites/glow"));
        bsp::Map::WorldLight w{};
        w.style = 32;
        w.type = 1;
        w.origin = {1, 2, 3};
        w.intensity = {4, 5, 6};
        bm.worldlights.push_back(w);
        w.style = 0;  // one that never changes is in the lightmaps
        bm.worldlights.push_back(w);
        sky[4].light[1] = .25f;
        sky[4].more = 2.f;
        vlampfmt::Look k{};
        k.material = 3;
        k.flags = vlampfmt::kSelfLit | vlampfmt::kPulse;
        k.color[1] = .5f;
        k.pulse_period = .8f;
        l.looks.push_back(k);
        k.material = 9;
        k.flags = vlampfmt::kFrames;
        k.frame_count = 4;
        k.frame_rate = 15;
        l.looks.push_back(k);
        l.paints = {{2, {138, 37, 9}, 0}, {5, {1, 2, 3}, 0}};
    }
    vlampfmt::SkySide sky[6] = {};
    bool has_sky = true;
    std::vector<uint8_t> file() const { return lampfile::build(l, sp, has_sky ? sky : nullptr, bm, 7.5, 1234, 512); }
};
bool opens(const std::vector<uint8_t>& f, const char* want = nullptr) {
    vlampfmt::View v;
    const char* err = "";
    const bool ok = vlampfmt::parse(f.data(), f.size(), &v, &err);
    if (want && (ok || std::strcmp(err, want) != 0)) {
        std::printf("  \"%s\", not \"%s\"\n", ok ? "fine" : err, want);
        return true;
    }
    return ok;
}
}  // namespace

TEST(the_lamp_file_round_trips_and_refuses_what_is_wrong) {
    const Small s;
    const std::vector<uint8_t> f = s.file();
    vlampfmt::View v;
    const char* err = "";
    CHECK(vlampfmt::parse(f.data(), f.size(), &v, &err));
    if (!v.header) return;
    CHECK_EQ(v.header->vmap_size, 1234u);
    CHECK_NEAR(v.header->exposure, 7.5f, 1e-6f);
    CHECK_EQ(v.header->lamps.count, 1u);
    CHECK_NEAR(v.lamps[0].rgb[2], 6.f, 1e-6f);
    CHECK_EQ(int(v.lamps[0].style), 32);
    CHECK_EQ(v.patches[0].page, 2u);
    CHECK_EQ(v.chunk_refs[0], 7u);
    CHECK_EQ(v.runs[1].first, 6u);
    CHECK_EQ(int(v.light[16][2]), 3);
    CHECK(v.sprite("sprites/glow") == &v.sprites[0] && !v.sprite("sprites/other"));
    CHECK_NEAR(v.header->sky[4].light[1], .25f, 1e-6f);
    CHECK_EQ(v.header->looks.count, 2u);
    CHECK_NEAR(v.looks[0].color[1], .5f, 1e-6f);
    CHECK_EQ(v.looks[1].frame_count, 4u);
    CHECK_EQ(int(v.paints[0].rgb[1]), 37);
    // Cut short anywhere, or with a byte of its header changed: refused, or still inside its bounds.
    for (size_t n = 0; n < f.size(); n += 7) CHECK(!opens({f.begin(), f.begin() + static_cast<long>(n)}));
    const auto with = [&](auto change) {
        Small t;
        change(t);
        return t.file();
    };
    CHECK(!opens(with([](Small& t) { t.sky[1].light[0] = -1; }), "bad sky light"));
    CHECK(!opens(with([](Small& t) { t.sky[1].more = std::nanf(""); }), "bad sky light"));
    CHECK(!opens(with([](Small& t) { t.l.looks[1].material = 3; }), "looks out of order"));
    CHECK(!opens(with([](Small& t) { t.l.looks[0].flags |= 1u << 20; }), "unknown look"));
    CHECK(!opens(with([](Small& t) { t.l.looks[0].glow_low[2] = std::nanf(""); }), "bad number in a look"));
    CHECK(!opens(with([](Small& t) { t.l.looks[0].pulse_period = 0; }), "pulse without a period"));
    CHECK(!opens(with([](Small& t) { t.l.looks[1].frame_count = 1; }), "bad frames"));
    CHECK(!opens(with([](Small& t) { t.l.paints[1].instance = 2; }), "paints out of order"));
    CHECK(!opens(with([](Small& t) { t.l.patches[0].x = 510; }), "patch outside its page"));
    CHECK(!opens(with([](Small& t) { t.l.patches[0].y = 0; }), "patch outside its page"));
    CHECK(!opens(with([](Small& t) { t.l.patches[0].style_count = 0; }), "patch without styles"));
    CHECK(!opens(with([](Small& t) { t.l.patches[0].first_light = 6; }), "patch light out of range"));
    CHECK(!opens(with([](Small& t) { t.l.patches[0].chunk_count = 2; }), "patch chunks out of range"));
    CHECK(!opens(with([](Small& t) { t.l.runs[1].first = 2; }), "bad prop run"));
    CHECK(!opens(with([](Small& t) { t.l.runs[1].count = 5; }), "bad prop run"));
    CHECK(!opens(with([](Small& t) { t.l.props[0].lit = 4; }), "prop runs don't add up"));
    CHECK(!opens(with([](Small& t) { t.l.props[0].first_light = 13; }), "prop light out of range"));
    std::vector<uint8_t> old = f;
    old[4] = 9;
    CHECK(!opens(old, "unsupported version"));
    Small none;
    none.l = vmapw::Stats::LampLight();
    none.sp.list.clear();
    none.bm.worldlights.clear();
    CHECK(opens(none.file()));  // a sky alone is enough for a file
    none.has_sky = false;
    CHECK(none.file().empty());
}

// [Bin] engine.dll 0x100e4990, client.dll 0x1019e1d0.
TEST(a_sprites_name_becomes_its_material) {
    const char* const k[][2] = {{"sprites/glow.vmt", "sprites/glow"},         {"materials/sprites/Glow01.vmt", "sprites/glow01"},
                                {"glow.spr", "sprites/glow"},                {"Sprites\\light_glow02_noz.vmt", "sprites/light_glow02_noz"},
                                {"effects/a.b/redglow", "effects/a.b/redglow"}};
    for (const auto& p : k) {
        char n[48];
        CHECK(vlampfmt::sprite_name(p[0], n, sizeof n));
        CHECK_EQ(std::string(n), std::string(p[1]));
    }
    char n[8];
    CHECK(!vlampfmt::sprite_name("", n, sizeof n));
    CHECK(!vlampfmt::sprite_name("sprites/glow.vmt", n, sizeof n));
}

// [Bin] vertexlit_and_unlit_generic_vs20: (2 x byte / 255) ^ 2.2.
TEST(baked_prop_bytes_are_gamma_at_half_brightness) {
    CHECK_NEAR(proplight::vertex_light_linear(0), 0.f, 1e-9f);
    CHECK_NEAR(proplight::vertex_light_linear(255), std::pow(2.f, 2.2f), 1e-4f);
    CHECK_NEAR(proplight::vertex_light_linear(128), std::pow(256.f / 255.f, 2.2f), 1e-4f);
    CHECK_NEAR(proplight::vertex_light_linear(5) * 1024.f, 0.83f, 0.03f);  // one step of the file: 1/1024, cut down to a byte
}

// In the dark a step of the file is a whole channel: the engine's rule for the place gives the hue.
TEST(dark_props_keep_the_hue_of_their_lamps) {
    const std::array<float, 3> warm = {3.f / 1024, 2.4f / 1024, 1.5f / 1024};
    std::array<float, 3> c = {1.f / 1024, 0, 0};
    proplight::unround(warm, c);
    CHECK(c[1] > 0 && c[2] > 0 && c[0] > c[1] && c[1] > c[2]);
    for (int k = 0; k < 3; ++k) CHECK(std::fabs(c[size_t(k)] * 1024.f - (k == 0 ? 1.f : 0.f)) <= 0.5f + 1e-4f);
    std::array<float, 3> bright = {40.f / 1024, 0, 0};  // that is no rounding: left alone
    proplight::unround(warm, bright);
    CHECK_NEAR(bright[0] * 1024.f, 40.f, 1e-3f);
    CHECK_NEAR(bright[1], 0.f, 1e-9f);
}

// [Bin] client.dll 0x1019d330 ([SDK] StandardGlowBlend).
TEST(how_bright_a_glow_is) {
    glowlook::Sprite s;
    const uint8_t red[3] = {255, 100, 0};
    // renderfx 14: the same from any distance; the alpha counts in the colour and again as alpha.
    CHECK(glowlook::sprite(9, 14, red, 150, 150, 0.5f, 5000.f, 1.f, &s));
    const float a = std::floor(150.f * 150.f / 255.f + 0.5f);
    CHECK_NEAR(s.alpha, a / 255.f, 1e-6f);
    CHECK_NEAR(s.rgb[0], a / 255.f, 1e-6f);
    CHECK_NEAR(s.rgb[1], std::floor(100.f * a / 255.f) / 255.f, 1e-6f);
    CHECK_NEAR(s.scale, 0.5f, 1e-6f);
    // Without it: full to 1200 units, then by the square; its size in the world stays.
    CHECK(glowlook::sprite(9, 0, red, 255, 255, 2.f, 1200.f, 1.f, &s));
    CHECK_NEAR(s.rgb[0], 1.f, 1e-6f);
    CHECK(glowlook::sprite(9, 0, red, 255, 255, 2.f, 2400.f, 1.f, &s));
    CHECK_NEAR(s.rgb[0], std::floor(255.f / 4.f) / 255.f, 1e-6f);
    CHECK_NEAR(s.scale, 2.f, 1e-6f);
    // Mode 3: the same size on the screen.
    CHECK(glowlook::sprite(3, 0, red, 255, 255, 0.f, 400.f, 1.f, &s));
    CHECK_NEAR(s.scale, 2.f, 1e-6f);
    // Behind something, half behind something, dark.
    CHECK(!glowlook::sprite(9, 14, red, 255, 255, 1.f, 100.f, 0.f, &s));
    CHECK(glowlook::sprite(9, 14, red, 255, 255, 1.f, 100.f, 0.5f, &s));
    CHECK_NEAR(s.rgb[0], 127.f / 255.f, 1e-6f);
    CHECK(!glowlook::sprite(9, 14, red, 0, 255, 1.f, 100.f, 1.f, &s));
    // Mode 5 is no glow: its colour is its own.
    CHECK(glowlook::sprite(5, 0, red, 255, 128, 0.f, 9000.f, 0.f, &s));
    CHECK_NEAR(s.rgb[0], 1.f, 1e-6f);
    CHECK_NEAR(s.scale, 1.f, 1e-6f);
    CHECK_EQ(glowlook::render_alpha(10, 200), 0);
    CHECK_EQ(glowlook::render_alpha(0, 20), 255);
}

// [Bin] client.dll 0x101bd7b0 ([SDK] DrawBeamWithHalo).
TEST(a_spotlight_looked_into) {
    CHECK_NEAR(glowlook::beam_dim(128.f, 32.f), 1.f, 1e-6f);
    CHECK_NEAR(glowlook::beam_dim(80.f, 32.f), 0.5f, 1e-6f);
    CHECK_NEAR(glowlook::beam_dim(32.f, 32.f), 0.f, 1e-6f);
    CHECK_NEAR(glowlook::halo_growth(500.f, 32.f), 1.f, 1e-6f);
    CHECK_NEAR(glowlook::halo_growth(16.f, 32.f), 2.f, 1e-6f);
    CHECK_NEAR(glowlook::halo_light(-1.f), 0.f, 1e-6f);
    CHECK_NEAR(glowlook::halo_light(0.25f), 0.25f, 1e-6f);
    CHECK_NEAR(glowlook::halo_light(0.6f), 1.f, 1e-6f);
}

TEST_MAIN()
