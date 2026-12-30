// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the shapes effects are drawn with (source/shared/sprite_shape.h) leave out nothing that shows, and
// the way the Spitter's goo is drawn (render/particle_renderer.cpp) gives the picture its sprites give when
// they are drawn one over the other.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#include "sprite_shape.h"
#include "test.h"

namespace {

struct Random {
    uint32_t s = 1;
    float operator()(float lo, float hi) {
        s = s * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(s >> 8) / 16777216.f;
    }
};

struct Texture {
    std::vector<std::vector<uint8_t>> alpha, light;
    std::vector<sprite::Level> levels;
    void add_mips(int w, int h) {
        alpha.reserve(8);
        light.reserve(8);
        for (int m = 1; m < 6; ++m) {
            const int pw = std::max(1, w >> (m - 1)), ph = std::max(1, h >> (m - 1)), nw = std::max(1, w >> m), nh = std::max(1, h >> m);
            for (auto* planes : {&alpha, &light}) {
                std::vector<uint8_t> to(static_cast<size_t>(nw * nh));
                const auto& from = planes->back();
                for (int y = 0; y < nh; ++y)
                    for (int x = 0; x < nw; ++x) {
                        int sum = 0;
                        for (int k = 0; k < 4; ++k) sum += from[static_cast<size_t>(std::min(ph - 1, y * 2 + k / 2) * pw + std::min(pw - 1, x * 2 + k % 2))];
                        to[static_cast<size_t>(y * nw + x)] = static_cast<uint8_t>((sum + 2) / 4);
                    }
                planes->push_back(to);
            }
        }
        for (int m = 0; m < 6; ++m) levels.push_back({std::max(1, w >> m), std::max(1, h >> m), alpha[static_cast<size_t>(m)].data(), light[static_cast<size_t>(m)].data()});
    }
};

// As the graphics chip reads it: mixed from the four texels round the point, the edge's going on outside.
float sample(const sprite::Level& t, const uint8_t* plane, float u, float v) {
    const float x = u * static_cast<float>(t.w) - 0.5f, y = v * static_cast<float>(t.h) - 0.5f;
    const int ix = static_cast<int>(floorf(x)), iy = static_cast<int>(floorf(y));
    const float fx = x - static_cast<float>(ix), fy = y - static_cast<float>(iy);
    auto at = [&](int i, int j) { return static_cast<float>(plane[std::clamp(j, 0, t.h - 1) * t.w + std::clamp(i, 0, t.w - 1)]); };
    return (at(ix, iy) * (1 - fx) + at(ix + 1, iy) * fx) * (1 - fy) + (at(ix, iy + 1) * (1 - fx) + at(ix + 1, iy + 1) * fx) * fy;
}

bool inside(const float (*p)[2], int n, float x, float y) {  // corners in order round it, clockwise on the screen
    for (int k = 0; k < n; ++k) {
        const float *a = p[k], *b = p[(k + 1) % n];
        if ((b[0] - a[0]) * (y - a[1]) - (b[1] - a[1]) * (x - a[0]) < -1e-5f) return false;
    }
    return true;
}

// One of the triangles the corners round a blob make with its middle.
bool around(const float mid[2], const float (*p)[2], float x, float y) {
    for (int k = 0; k < sprite::kRays; ++k) {
        const int n = (k + 1) % sprite::kRays;
        const float piece[3][2] = {{mid[0], mid[1]}, {p[k][0], p[k][1]}, {p[n][0], p[n][1]}};
        if (inside(piece, 3, x, y)) return true;
    }
    return false;
}

// No side beyond its neighbours' corner: then no part of the shape is drawn twice.
bool in_order(const int16_t s[sprite::kSides]) {
    for (int k = 0; k < sprite::kSides; ++k)
        if (s[k] * (k & 1 ? 1 : 2) > s[(k + 7) % 8] + s[(k + 1) % 8] || s[k] > sprite::kWhole[k]) return false;
    return true;
}

// Blobs of any form somewhere in a sheet of four by four pictures.
Texture sheet(Random& r, int size, int per) {
    Texture t;
    t.alpha.emplace_back(static_cast<size_t>(size * size), uint8_t{0});
    t.light.emplace_back(static_cast<size_t>(size * size), uint8_t{0});
    const int cell = size / per;
    for (int c = 0; c < per * per; ++c)
        for (int plane = 0; plane < 2; ++plane)
            for (int k = static_cast<int>(r(0.f, 4.f)); k > 0; --k) {
                const float cx = r(2.f, static_cast<float>(cell) - 2.f), cy = r(2.f, static_cast<float>(cell) - 2.f), rx = r(0.5f, static_cast<float>(cell) * 0.3f), ry = r(0.5f, static_cast<float>(cell) * 0.3f);
                for (int y = 0; y < cell; ++y)
                    for (int x = 0; x < cell; ++x) {
                        const float dx = (static_cast<float>(x) + 0.5f - cx) / rx, dy = (static_cast<float>(y) + 0.5f - cy) / ry, d = dx * dx + dy * dy;
                        if (d < 1.f) (plane ? t.light : t.alpha)[0][static_cast<size_t>((c / per * cell + y) * size + c % per * cell + x)] = static_cast<uint8_t>(255.f * (1.f - d));
                    }
            }
    t.add_mips(size, size);
    return t;
}

// One blob that covers in the middle, wavy at its edge, soft over two texels.
Texture blob(Random& r, int size) {
    Texture t;
    t.alpha.emplace_back(static_cast<size_t>(size * size), uint8_t{0});
    t.light.emplace_back(static_cast<size_t>(size * size), uint8_t{255});
    const float cx = r(-0.05f, 0.05f), cy = r(-0.05f, 0.05f), p1 = r(0.f, 6.f), p2 = r(0.f, 6.f), wide = r(0.6f, 0.8f), waves = r(0.f, 0.05f);
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            const float dx = (static_cast<float>(x) + 0.5f) * 2.f / static_cast<float>(size) - 1.f - cx, dy = (static_cast<float>(y) + 0.5f) * 2.f / static_cast<float>(size) - 1.f - cy;
            const float a = atan2f(dy, dx), edge = wide + waves * sinf(a * 7.f + p1) + 0.05f * sinf(a * 3.f + p2);
            t.alpha[0][static_cast<size_t>(y * size + x)] = static_cast<uint8_t>(std::clamp((edge - sqrtf(dx * dx + dy * dy)) * static_cast<float>(size) * 0.25f, 0.f, 1.f) * 255.f + 0.5f);
        }
    t.add_mips(size, size);
    return t;
}

}  // namespace

TEST(what_a_shape_leaves_out_is_clear) {
    Random r;
    double kept = 0, squares = 0;
    int lost = 0, crossed = 0;
    sprite::Shape before;
    std::copy(sprite::kWhole, sprite::kWhole + 8, before.close);
    for (int round = 0; round < 4; ++round) {
        const Texture t = sheet(r, 256, 4);
        for (int c = 0; c < 16; ++c) {
            const float u0 = static_cast<float>(c % 4) * 0.25f, v0 = static_cast<float>(c / 4) * 0.25f, uv[4] = {u0, v0, u0 + 0.25f, v0 + 0.25f};
            for (int adds = 0; adds < 2; ++adds) {
                sprite::Shape s;
                sprite::measure(t.levels.data(), static_cast<int>(t.levels.size()), uv, adds != 0, &s);
                float p[sprite::kSides][2], q[sprite::kSides][2];
                kept += sprite::share(s.close), ++squares;
                sprite::corners(s.close, p);
                sprite::corners(s.far, q);
                // Two pictures one fading into the other: whatever either shows.
                int16_t both[sprite::kSides];
                for (int k = 0; k < sprite::kSides; ++k) both[k] = std::max(s.close[k], before.close[k]);
                before = s;
                crossed += !in_order(s.close) + !in_order(s.far) + !in_order(both);
                float area = 0;
                for (int k = 0; k < sprite::kSides; ++k) area += p[k][0] * p[(k + 1) % 8][1] - p[k][1] * p[(k + 1) % 8][0];
                CHECK_NEAR(area / 8.f, sprite::share(s.close), 1e-4f);
                for (int k = 0; k < 3000; ++k) {
                    const float x = r(-1.f, 1.f), y = r(-1.f, 1.f), u = u0 + (x + 1.f) * 0.125f, v = v0 + (y + 1.f) * 0.125f;
                    const int m = k & 3;
                    const sprite::Level& l = t.levels[static_cast<size_t>(m)];
                    const bool shows = sample(l, l.alpha, u, v) > 0.f && (!adds || sample(l, l.light, u, v) > 0.f);
                    if (shows && !inside(m <= sprite::kCloseMip ? p : q, sprite::kSides, x, y)) ++lost;
                }
            }
        }
    }
    CHECK_EQ(lost, 0);
    CHECK_EQ(crossed, 0);
    std::printf("  the shapes are %.0f %% of the squares\n", 100.0 * kept / squares);
    CHECK(kept / squares < 0.85);
}

TEST(a_whole_picture_stays_whole_and_an_empty_one_vanishes) {
    std::vector<uint8_t> full(64 * 64, 200), none(64 * 64, 0);
    const sprite::Level a{64, 64, full.data(), full.data()}, b{64, 64, none.data(), none.data()};
    const float uv[4] = {0, 0, 1, 1};
    sprite::Shape s;
    sprite::measure(&a, 1, uv, false, &s);
    CHECK_NEAR(sprite::share(s.close), 1.f, 1e-6f);
    sprite::measure(&b, 1, uv, false, &s);
    CHECK(sprite::share(s.close) < 0.001f);
    // Alpha everywhere, light nowhere: only what is added to the picture behind it does not show.
    const sprite::Level c{64, 64, full.data(), none.data()};
    sprite::measure(&c, 1, uv, true, &s);
    CHECK(sprite::share(s.close) < 0.001f);
    sprite::measure(&c, 1, uv, false, &s);
    CHECK_NEAR(sprite::share(s.close), 1.f, 1e-6f);
    sprite::Solid o;
    CHECK(!sprite::measure_solid(&b, 1, &o));
    CHECK(!o.ok());
}

TEST(a_solid_covers_within_and_shows_nothing_without) {
    Random r;
    r.s = 77;
    int thin = 0, lost = 0, made = 0;
    double in = 0, out = 0;
    for (int round = 0; round < 8; ++round) {
        const Texture t = blob(r, 128);
        sprite::Solid s;
        if (!sprite::measure_solid(t.levels.data(), static_cast<int>(t.levels.size()), &s)) continue;
        ++made;
        for (int k = 0; k < 20000; ++k) {
            const float x = r(-1.f, 1.f), y = r(-1.f, 1.f);
            const int m = k & 3;
            const sprite::Level& l = t.levels[static_cast<size_t>(m)];
            const float a = sample(l, l.alpha, (x + 1.f) * 0.5f, (y + 1.f) * 0.5f);
            const int f = m <= sprite::kCloseMip ? 0 : 1;
            const bool within = around(s.mid, s.inner[f], x, y), shown = around(s.mid, s.outer[f], x, y);
            if (within && a < 255.f) ++thin;
            if (!shown && a > 0.f) ++lost;
            if (!f) in += within, out += shown;
        }
    }
    std::printf("  %d blobs: %.0f %% of the square covers, %.0f %% is drawn\n", made, 100.0 * in / (made * 10000.0), 100.0 * out / (made * 10000.0));
    CHECK(made >= 7);
    CHECK_EQ(thin, 0);
    CHECK_EQ(lost, 0);
}

// The goo: many sprites over each other. Drawn one after the other each pixel is worked out for every one of
// them. render/particle_renderer.cpp: (1) mark where any covering part lands, and make it black there; (2) where
// none does, the sprites in their order; (3) where one does, from the topmost down until the first that covers.
TEST(drawing_only_what_shows_gives_the_same_picture) {
    Random r;
    r.s = 5;
    const Texture t = blob(r, 128);
    sprite::Solid s;
    CHECK(sprite::measure_solid(t.levels.data(), static_cast<int>(t.levels.size()), &s));
    struct Sprite {
        float x, y, cs, sn, size, alpha, colour, depth;
    };
    double worst = 0, old_work = 0, new_work = 0;
    for (int scene = 0; scene < 5; ++scene) {
        std::vector<Sprite> all;
        for (int k = 0; k < 180; ++k) {
            const float a = r(0.f, 6.28f);
            all.push_back({r(-1.f, 1.f), r(-1.f, 1.f), cosf(a), sinf(a), r(0.2f, 0.6f), k % 6 ? 1.f : r(0.f, 1.f), r(0.f, 1.f), r(0.f, 0.8f)});
        }
        for (int py = 0; py < 70; ++py)
            for (int px = 0; px < 70; ++px) {
                const float x = (static_cast<float>(px) + 0.5f) / 35.f - 1.f, y = (static_cast<float>(py) + 0.5f) / 35.f - 1.f, wall = 0.3f + 0.5f * static_cast<float>((px / 10 + py / 10) & 1), behind = 0.4f;
                // Each sprite here: which of its parts, and what it puts there.
                enum Part { None, Ring, Covers };
                std::vector<Part> part(all.size());
                std::vector<float> alpha(all.size());
                for (size_t k = 0; k < all.size(); ++k) {
                    const Sprite& p = all[k];
                    const float dx = (x - p.x) / p.size, dy = (y - p.y) / p.size, u = dx * p.cs + dy * p.sn, v = dy * p.cs - dx * p.sn;
                    if (fabsf(u) > 1.f || fabsf(v) > 1.f || p.depth > wall) continue;  // off it, or behind the wall
                    alpha[k] = p.alpha * sample(t.levels[0], t.levels[0].alpha, (u + 1.f) * 0.5f, (v + 1.f) * 0.5f) / 255.f;
                    ++old_work;
                    part[k] = p.alpha == 1.f && around(s.mid, s.inner[0], u, v) ? Covers : Ring;
                }
                double want = behind;
                for (size_t k = 0; k < all.size(); ++k)
                    if (part[k]) want = want * (1.0 - alpha[k]) + all[k].colour * alpha[k];
                bool mark = false;
                double have = behind, through = 0;
                for (size_t k = 0; k < all.size(); ++k)
                    if (part[k] == Covers) mark = true, have = 0, through = 1;
                for (size_t k = 0; k < all.size(); ++k)
                    if (!mark && part[k] == Ring) have = have * (1.0 - alpha[k]) + all[k].colour * alpha[k], ++new_work;
                for (size_t k = all.size(); k-- > 0;)
                    if (mark && part[k]) {
                        have += through * alpha[k] * all[k].colour;
                        through *= 1.0 - alpha[k];
                        ++new_work;
                        if (part[k] == Covers) mark = false;
                    }
                CHECK(!mark);  // left clean for the next
                worst = std::max(worst, std::fabs(want - have));
            }
    }
    std::printf("  worst difference %.1e; pixels worked out: %.1f a pixel before, %.1f now\n", worst, old_work / (5 * 4900), new_work / (5 * 4900));
    CHECK(worst < 1e-6);
    CHECK(new_work < old_work * 0.4);
}

TEST_MAIN()
