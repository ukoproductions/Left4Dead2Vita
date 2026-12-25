// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4 What a material's own keys do: the nested block and the keys with a condition the PC game takes
// (vmt.h), the rules that turn them into a map's looks (look.h), and what those are at a moment (tone.h).
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#include "look.h"
#include "test.h"
#include "tone.h"
#include "vmt.h"

namespace {
vmt::Material mat(const std::string& text) { return vmt::Loader().from_text("x", text); }
struct Got {
    bool any = false;
    vlampfmt::Look l{};
};
Got look_of(const vmt::Material& m, bool alpha = true, int frames = 1) {
    Got g;
    g.any = look::material_look(m, {alpha, frames}, &g.l);
    return g;
}
look::Alpha use(const std::string& text, bool alpha = true) { return look::alpha_use(mat(text), {alpha, 1}); }
}  // namespace

// [Bin] materialsystem.dll 0x10003670: one nested block, by the machine; its keys win.
TEST(one_nested_block_wins_over_the_materials_keys) {
    const vmt::Material moon = mat("UnlitGeneric { $basetexture a $color2 \"[1 1 1]\" UnlitGeneric_hdr_dx9 { $color2 \"[ .35 .35 .35 ]\" } ldr { $color2 \"[9 9 9]\" } }");
    float c[3] = {0, 0, 0};
    CHECK_EQ(moon.vector("$color2", c, 3), 3);
    CHECK_NEAR(c[1], .35f, 1e-6f);
    CHECK_EQ(moon.blocks.size(), size_t(2));
    // "hdr" only when there is no "hdr_dx9"; the directx level's before either.
    CHECK_NEAR(mat("X { $a 1 X_hdr { $a 2 } X_hdr_dx9 { $a 3 } }").number("$a", 0), 3.f, 1e-6f);
    CHECK_NEAR(mat("X { $a 1 X_hdr { $a 2 } }").number("$a", 0), 2.f, 1e-6f);
    CHECK_NEAR(mat("X { $a 1 hdr { $a 2 } \">=dx90_20b\" { $a 4 } }").number("$a", 0), 4.f, 1e-6f);
    CHECK_NEAR(mat("X { $a 1 \"<dx90\" { $a 5 } }").number("$a", 0), 1.f, 1e-6f);
    // Proxies are no such block.
    const vmt::Material p = mat("X { $a 1 Proxies { Sine { resultvar $a } } }");
    CHECK_EQ(p.blocks.size(), size_t(0));
    CHECK_EQ(p.proxies.size(), size_t(1));
}

// 0x10005780: "cond?$key".
TEST(keys_with_a_condition) {
    CHECK_NEAR(mat("X { \"gpu>=2?$phong\" 1 }").number("$phong", 0), 1.f, 1e-6f);
    CHECK_NEAR(mat("X { \"gpu<2?$phong\" 1 }").number("$phong", 0), 0.f, 1e-6f);
    CHECK_NEAR(mat("X { \"!hdr?$x\" 1 \"hdr?$y\" 2 \"!lowfill?$z\" 3 }").number("$x", 7), 7.f, 1e-6f);
    CHECK_NEAR(mat("X { \"!hdr?$x\" 1 \"hdr?$y\" 2 \"!lowfill?$z\" 3 }").number("$y", 7), 2.f, 1e-6f);
    CHECK_NEAR(mat("X { \"!hdr?$x\" 1 \"hdr?$y\" 2 \"!lowfill?$z\" 3 }").number("$z", 7), 3.f, 1e-6f);
}

TEST(numbers_and_vectors) {
    const vmt::Material m = mat("X { $a \"[1 .5 .2]\" $b \"{255 128 51}\" $c .25 $d \"{ 255 255 350 }\" }");
    float v[3] = {9, 9, 9};
    CHECK_EQ(m.vector("$a", v, 3), 3);
    CHECK_NEAR(v[1], .5f, 1e-6f);
    CHECK_EQ(m.vector("$b", v, 3), 3);
    CHECK_NEAR(v[2], .2f, 1e-6f);
    CHECK_EQ(m.vector("$c", v, 3), 3);
    CHECK_NEAR(v[2], .25f, 1e-6f);
    CHECK_EQ(m.vector("$d", v, 3), 3);
    CHECK_NEAR(v[2], 350.f / 255.f, 1e-5f);
    v[0] = 7;
    CHECK_EQ(m.vector("$none", v, 3), 0);
    CHECK_NEAR(v[0], 7.f, 1e-6f);
}

// [Bin] stdshader 0x1004a540, 0x1004a6a0.
TEST(what_the_pictures_alpha_does) {
    using look::Alpha;
    CHECK(use("VertexLitGeneric { $basetexture a }") == Alpha::Solid);
    CHECK(use("VertexLitGeneric { $basetexture a $translucent 1 }") == Alpha::Blend);
    CHECK(use("VertexLitGeneric { $basetexture a $translucent 1 }", false) == Alpha::Solid);
    CHECK(use("VertexLitGeneric { $basetexture a $alphatest 1 }") == Alpha::Test);
    CHECK(use("VertexLitGeneric { $basetexture a $alphatest 1 $translucent 1 }") == Alpha::Test);  // fences, railings
    CHECK(use("VertexLitGeneric { $basetexture a $translucent 1 $selfillum 1 }") == Alpha::Solid);  // its alpha is the glow's
    CHECK(use("VertexLitGeneric { $basetexture a $translucent 1 $basealphaenvmapmask 1 }") == Alpha::Solid);
    CHECK(use("VertexLitGeneric { $basetexture a $translucent 1 $selfillum 1 $selfillummask b $phong 1 $bumpmap c }") == Alpha::Solid);  // an alarm car's glass
    CHECK(use("UnlitGeneric { $basetexture a $additive 1 }", false) == Alpha::Blend);
    CHECK(use("Refract { $translucent 1 }", false) == Alpha::Blend);  // others say it themselves
}

TEST(plain_materials_need_no_record) {
    CHECK(!look_of(mat("LightmappedGeneric { $basetexture a $envmap env_cubemap $envmaptint \"[.1 .1 .1]\" }")).any);
    CHECK(!look_of(mat("Water { $color2 \"[.1 .1 .1]\" }")).any);
    CHECK(look_of(mat("LightmappedGeneric { $basetexture a $color \"[.8 .8 .8]\" }")).any);
}

TEST(own_colours_multiply) {
    const Got g = look_of(mat("LightmappedGeneric { $basetexture a $color \"[ .5 1 2 ]\" $color2 \"{ 255 128 51 }\" }"));
    CHECK(g.any);
    CHECK_EQ(g.l.flags, 0u);
    CHECK_NEAR(g.l.color[0], .5f, 1e-6f);
    CHECK_NEAR(g.l.color[1], 128.f / 255.f, 1e-6f);
    CHECK_NEAR(g.l.color[2], .4f, 1e-6f);
}

TEST(who_glows) {
    const Got plain = look_of(mat("VertexLitGeneric { $basetexture a $selfillum 1 $selfillumtint \"[ .04 .05 .06 ]\" }"));
    CHECK_EQ(plain.l.flags, uint32_t(vlampfmt::kSelfLit));
    CHECK_NEAR(plain.l.glow[2], .06f, 1e-6f);
    // [SDK] nothing without an alpha in the picture, unless a mask of its own is given.
    CHECK(!look_of(mat("VertexLitGeneric { $basetexture a $selfillum 1 }"), false).any);
    const vmt::Material masked = mat("VertexLitGeneric { $basetexture a $selfillum 1 $selfillummask \"Models\\b.vtf\" }");
    const Got g = look_of(masked, false);
    CHECK_EQ(g.l.flags, uint32_t(vlampfmt::kSelfLit | vlampfmt::kGlowMask));
    CHECK_NEAR(g.l.glow[0], 1.f, 1e-6f);
    CHECK_EQ(look::second_texture(masked, g.l), std::string("models/b"));
}

// [Data] models/props_vehicles/cara_95sedan_glass_alarm.
TEST(an_alarm_cars_glass_pulses) {
    const vmt::Material m = mat(
        "VertexLitGeneric { $baseTexture a $selfillum 1 $selfillummask b $translucent 1 $redOscillation 1 $greenOscillation 1 $blueOscillation 1\n"
        "Proxies { Sine { resultVar $redOscillation sineperiod .8 sinemin -2.7776 sinemax 0.6944 }\n"
        "Sine { resultVar $greenOscillation sineperiod .8 sinemin -0.8 sinemax 0.2 }\n"
        "Sine { resultVar $blueOscillation sineperiod .8 sinemin -0.48 sinemax 0.12 }\n"
        "Clamp { srcVar1 $redOscillation min 0 max 1 resultVar \"$selfillumtint[0]\" }\n"
        "Clamp { srcVar1 $greenOscillation min 0 max 1 resultVar \"$selfillumtint[1]\" }\n"
        "Clamp { srcVar1 $blueOscillation min 0 max 1 resultVar \"$selfillumtint[2]\" } } }");
    const Got g = look_of(m);
    CHECK_EQ(g.l.flags, uint32_t(vlampfmt::kSelfLit | vlampfmt::kGlowMask | vlampfmt::kPulse));
    CHECK_NEAR(g.l.pulse_period, .8f, 1e-6f);
    CHECK_NEAR(g.l.glow[0], .6944f, 1e-6f);
    CHECK_NEAR(g.l.glow_low[0], -2.7776f, 1e-6f);
    CHECK_NEAR(g.l.glow[1], .2f, 1e-6f);
    CHECK_NEAR(g.l.glow_low[2], -.48f, 1e-6f);
}

TEST(paint_by_the_alpha_or_not_at_all) {
    CHECK_EQ(look_of(mat("VertexLitGeneric { $basetexture a $blendtintbybasealpha 1 }")).l.flags, uint32_t(vlampfmt::kPaintByAlpha));
    CHECK(!look_of(mat("LightmappedGeneric { $basetexture a $blendtintbybasealpha 1 }")).any);  // a key of the models' shader
    CHECK_EQ(look_of(mat("VertexLitGeneric { $basetexture a $allowdiffusemodulation 0 }")).l.flags, uint32_t(vlampfmt::kNeverPainted));
    CHECK(!look_of(mat("VertexLitGeneric { $basetexture a $allowdiffusemodulation 1 }")).any);
}

TEST(sliding_pictures) {
    const Got s = look_of(mat("UnlitGeneric { $basetexture a $translucent 1 Proxies { TextureScroll { texturescrollvar $baseTextureTransform texturescrollrate -0.02 texturescrollangle 90 } } }"));
    CHECK_EQ(s.l.flags, uint32_t(vlampfmt::kMoves));
    CHECK_NEAR(s.l.uv_rate[0], 0.f, 1e-6f);
    CHECK_NEAR(s.l.uv_rate[1], -.02f, 1e-6f);
    CHECK_NEAR(s.l.uv_scale[0], 1.f, 1e-6f);
    // Another texture's transform (water) is not the picture's.
    CHECK(!look_of(mat("UnlitGeneric { $basetexture a Proxies { TextureScroll { texturescrollvar $bumptransform texturescrollrate 1 } } }")).any);
    // [Data] effects/rays_dust.
    const vmt::Material r = mat(
        "UnlitTwoTexture { $basetexture a $texture2 b $additive 1 $scale \"[.75 .25]\" $scroll \"[2 2]\"\n"
        "Proxies { LinearRamp { resultVar \"$scroll[0]\" rate -.025 } LinearRamp { resultVar \"$scroll[1]\" rate -.05 }\n"
        "TextureTransform { scaleVar $scale translateVar $scroll resultVar $basetexturetransform } } }");
    const Got t = look_of(r);
    CHECK_EQ(t.l.flags, uint32_t(vlampfmt::kAdds | vlampfmt::kTwoPictures | vlampfmt::kMoves));
    CHECK_NEAR(t.l.uv_scale[1], .25f, 1e-6f);
    CHECK_NEAR(t.l.uv_start[0], .125f, 1e-6f);  // scaled around the middle
    CHECK_NEAR(t.l.uv_start[1], .375f, 1e-6f);
    CHECK_NEAR(t.l.uv_rate[0], -.025f, 1e-6f);
    CHECK_NEAR(t.l.uv_rate[1], -.05f, 1e-6f);
    CHECK_EQ(look::second_texture(r, t.l), std::string("b"));
}

TEST(pictures_in_turn) {
    const vmt::Material m = mat("VertexLitGeneric { $basetexture a Proxies { AnimatedTexture { animatedTextureVar $basetexture animatedTextureFrameNumVar $frame animatedTextureFrameRate 10 } } }");
    const Got g = look_of(m, false, 8);
    CHECK_EQ(g.l.flags, uint32_t(vlampfmt::kFrames));
    CHECK_EQ(g.l.frame_count, 8u);
    CHECK_NEAR(g.l.frame_rate, 10.f, 1e-6f);
    CHECK(!look_of(m, false, 1).any);
}

TEST(the_cut_outs_edge) {
    CHECK_NEAR(look_of(mat("VertexLitGeneric { $basetexture a $alphatest 1 $alphatestreference .3 }")).l.alpha_ref, .3f, 1e-6f);
    CHECK(!look_of(mat("VertexLitGeneric { $basetexture a $alphatest 1 }")).any);  // the engine's own 0.7
    CHECK(!look_of(mat("VertexLitGeneric { $basetexture a $alphatest 1 $alphatestreference 0 }")).any);
}

// [Bin] shaderapidx9 0x100556e0.
TEST(a_colour_as_light_and_as_a_factor) {
    CHECK_NEAR(tone::light(.5f), std::pow(.5, 2.2), 1e-5);
    CHECK_NEAR(tone::light(.96f), 1.f, 1e-6f);
    CHECK_NEAR(tone::light(2.5f), 2.5f, 1e-6f);
    for (const float c : {0.f, .2f, .94f, .95f, 1.f, 1.4f, 2.5f})
        CHECK_NEAR(std::pow(tone::shown(c), 2.2), tone::light(c), 2e-5);  // the same thing twice
}

// 0x10011580.
TEST(fog_brightens_with_the_exposure_up_to_1) {
    const float dark[3] = {.1f, .12f, .2f};
    float f[3];
    tone::fog(dark, 1.f, f);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(f[k], dark[k], 1e-5f);
    tone::fog(dark, 9.f, f);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(f[k], dark[k] * std::pow(9.0, 1 / 2.2), 1e-4);
    const float bright[3] = {.8f, .8f, .8f};
    tone::fog(bright, 9.f, f);
    CHECK_NEAR(f[1], 1.f, 1e-4f);
    const float none[3] = {0, 0, 0};
    tone::fog(none, 9.f, f);
    CHECK_NEAR(f[0], 0.f, 1e-9f);
}

TEST(what_moves_at_a_moment) {
    vlampfmt::Look l{};
    l.flags = vlampfmt::kPulse;
    l.pulse_period = .8f;
    l.glow[0] = .6944f, l.glow_low[0] = -2.7776f;
    CHECK_NEAR(tone::glow(l, 0, .2), .6944f, 1e-3f);        // a quarter on: the top
    CHECK_NEAR(tone::glow(l, 0, .6), 0.f, 1e-6f);           // three quarters: far below 0, dark
    CHECK_NEAR(tone::glow(l, 0, 8000.2), .6944f, 2e-3f);    // hours on: the same
    int on = 0;
    for (int i = 0; i < 1000; ++i) on += tone::glow(l, 0, i * .0008) > 0.f;
    CHECK(on > 250 && on < 330);  // lit for about 0.3 of the time: above 0 where the sine is over .6
    l.flags = vlampfmt::kSelfLit;
    CHECK_NEAR(tone::glow(l, 0, .6), .6944f, 1e-6f);
    l.uv_start[0] = .125f, l.uv_rate[0] = -.025f;
    CHECK_NEAR(tone::slid(l, 0, 0), .125f, 1e-6f);
    CHECK_NEAR(tone::slid(l, 0, 10), .875f, 1e-5f);
    CHECK_NEAR(tone::slid(l, 0, 40000), .125f, 1e-3f);
    l.frame_rate = 10, l.frame_count = 8;
    CHECK_EQ(tone::frame(l, 0), 0u);
    CHECK_EQ(tone::frame(l, .75), 7u);
    CHECK_EQ(tone::frame(l, .85), 0u);
}

TEST_MAIN()
