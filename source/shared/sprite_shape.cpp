// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See sprite_shape.h. Runs in the converter only.
#include "sprite_shape.h"

#include <algorithm>
#include <array>
#include <vector>

namespace sprite {

namespace {

constexpr float kFar = 4.f;  // beyond everything

// What the eight sides leave of the square, and how far out each still is: two sets of sides laid over each
// other need not all touch it. Then in whole numbers, rounded outwards.
void settle(const float side[kSides], int16_t out[kSides]) {
    std::vector<std::array<float, 2>> p = {{-1.f, -1.f}, {1.f, -1.f}, {1.f, 1.f}, {-1.f, 1.f}}, q;
    auto along = [](const std::array<float, 2>& a, int k) { return a[0] * static_cast<float>(kSide[k][0]) + a[1] * static_cast<float>(kSide[k][1]); };
    for (int k = 0; k < kSides; ++k) {
        q.clear();
        for (size_t i = 0; i < p.size(); ++i) {
            const auto &a = p[i], &b = p[(i + 1) % p.size()];
            const float da = along(a, k) - side[k], db = along(b, k) - side[k];
            if (da <= 0.f) q.push_back(a);
            if ((da < 0.f && db > 0.f) || (da > 0.f && db < 0.f)) {
                const float t = da / (da - db);
                q.push_back({a[0] + (b[0] - a[0]) * t, a[1] + (b[1] - a[1]) * t});
            }
        }
        p.swap(q);
    }
    int s[kSides] = {};  // nothing to see: a point in the middle
    if (!p.empty())
        for (int k = 0; k < kSides; ++k) {
            float far = -kFar;
            for (const auto& a : p) far = std::max(far, along(a, k));
            s[k] = std::min<int>(kWhole[k], static_cast<int>(ceilf(far * kGrid + 0.01f)));
        }
    // Rounding moves the sides apart: where one now lies beyond its neighbours' corner, those go out a step.
    for (bool again = true; again;) {
        again = false;
        for (int k = 0; k < kSides; ++k) {
            int &a = s[(k + kSides - 1) % kSides], &b = s[(k + 1) % kSides];
            if (s[k] * (k & 1 ? 1 : 2) <= a + b) continue;
            ++(a - kWhole[(k + kSides - 1) % kSides] < b - kWhole[(k + 1) % kSides] ? a : b);
            again = true;
        }
    }
    for (int k = 0; k < kSides; ++k) out[k] = static_cast<int16_t>(s[k]);
}

}  // namespace

void measure(const Level* levels, int count, const float uv[4], bool adds, Shape* out) {
    float side[2][2][kSides];  // [to kCloseMip, to kFarMip][by alpha, by light]
    for (auto& a : side)
        for (auto& b : a)
            for (float& x : b) x = -kFar;
    for (int m = 0; m < count && m <= kFarMip; ++m) {
        const Level& t = levels[m];
        const float x0 = uv[0] * static_cast<float>(t.w), y0 = uv[1] * static_cast<float>(t.h);
        const float sx = 2.f / (uv[2] * static_cast<float>(t.w) - x0), sy = 2.f / (uv[3] * static_cast<float>(t.h) - y0);
        const int ax = std::max(0, static_cast<int>(floorf(x0)) - 1), bx = std::min(t.w, static_cast<int>(ceilf(uv[2] * static_cast<float>(t.w))) + 1);
        const int ay = std::max(0, static_cast<int>(floorf(y0)) - 1), by = std::min(t.h, static_cast<int>(ceilf(uv[3] * static_cast<float>(t.h))) + 1);
        // Of a row only the first and the last texel that show can lie farthest out.
        for (int y = ay; y < by; ++y)
            for (int by_light = 0; by_light < 2; ++by_light) {
                const uint8_t* row = by_light ? (adds ? t.light : nullptr) : t.alpha;
                int from = ax, to = bx - 1;
                if (row) {
                    row += static_cast<size_t>(y) * static_cast<size_t>(t.w);
                    while (from <= to && !row[from]) ++from;
                    while (to > from && !row[to]) --to;
                }
                if (from > to) continue;
                for (int c = 0; c < 4; ++c) {
                    const float px = (static_cast<float>(c & 1 ? to : from) + (c & 1 ? 1.5f : -0.5f) - x0) * sx - 1.f;
                    const float py = (static_cast<float>(y) + (c & 2 ? 1.5f : -0.5f) - y0) * sy - 1.f;
                    const float qx = std::clamp(px, -1.f, 1.f), qy = std::clamp(py, -1.f, 1.f);
                    for (int k = 0; k < kSides; ++k) {
                        const float d = qx * static_cast<float>(kSide[k][0]) + qy * static_cast<float>(kSide[k][1]);
                        side[1][by_light][k] = std::max(side[1][by_light][k], d);
                        if (m <= kCloseMip) side[0][by_light][k] = std::max(side[0][by_light][k], d);
                    }
                }
            }
    }
    for (int f = 0; f < 2; ++f) {
        float s[kSides];
        for (int k = 0; k < kSides; ++k) s[k] = std::min(side[f][0][k], side[f][1][k]);
        settle(s, f ? out->far : out->close);
    }
}

namespace {

struct Point {
    float a, b;  // a x ray k + b x ray k + 1
    float held = 0;
};

void ray(int k, float d[2]) {
    const float a = static_cast<float>(k) * (6.2831853f / kRays);
    d[0] = cosf(a);
    d[1] = sinf(a);
}

// In which of the eight sectors round `mid` a point is, and where there.
int sector(const float mid[2], float x, float y, Point* p) {
    const float dx = x - mid[0], dy = y - mid[1];
    float ang = atan2f(dy, dx);
    if (ang < 0.f) ang += 6.2831853f;
    int k = static_cast<int>(ang * (kRays / 6.2831853f));
    if (k >= kRays) k = kRays - 1;
    float u[2], v[2];
    ray(k, u);
    ray(k + 1, v);
    const float det = u[0] * v[1] - u[1] * v[0];
    p->a = std::max(0.f, (dx * v[1] - dy * v[0]) / det);
    p->b = std::max(0.f, (dy * u[0] - dx * u[1]) / det);
    return k;
}

// Where ray k enters and leaves the square round `c` (from `mid`), `h` to each side. False: it misses it.
bool cross(int k, const float mid[2], const float c[2], const float h[2], float* lo, float* hi) {
    float d[2];
    ray(k, d);
    *lo = 0.f, *hi = 4.f;
    for (int i = 0; i < 2; ++i) {
        const float o = c[i] - mid[i];
        if (fabsf(d[i]) < 1e-6f) {
            if (fabsf(o) >= h[i]) return false;
            continue;
        }
        const float p = (o - h[i]) / d[i], q = (o + h[i]) / d[i];
        *lo = std::max(*lo, std::min(p, q));
        *hi = std::min(*hi, std::max(p, q));
    }
    return *lo < *hi;
}

// The corners' distances as one over them, u: a point is on the line between two when a u[k] + b u[k + 1] = 1.
// The set nearest to `u` that has every point of `at` on its side (`outside`: beyond the line; else within it):
// Hildreth's method, a step for each point in turn that takes back what it gave too much.
void fit(std::vector<Point> (&at)[kRays], float u[kRays], bool outside) {
    const float sign = outside ? 1.f : -1.f;
    for (int k = 0; k < kRays; ++k) {  // only what comes near the line can matter
        const int n = (k + 1) % kRays;
        auto& v = at[k];
        v.erase(std::remove_if(v.begin(), v.end(), [&](const Point& p) {
                    const float x = p.a * u[k] + p.b * u[n];
                    return outside ? x > 1.6f : x < 0.6f;
                }), v.end());
    }
    for (int round = 0; round < 400; ++round)
        for (int k = 0; k < kRays; ++k) {
            const int n = (k + 1) % kRays;
            for (Point& p : at[k]) {
                const float give = sign * (1.f - (p.a * u[k] + p.b * u[n])) / (p.a * p.a + p.b * p.b);
                const float held = std::max(0.f, p.held + give);
                u[k] += sign * (held - p.held) * p.a;
                u[n] += sign * (held - p.held) * p.b;
                p.held = held;
            }
        }
    float worst = 1.f;
    for (int k = 0; k < kRays; ++k)
        for (const Point& p : at[k]) {
            const float x = p.a * u[k] + p.b * u[(k + 1) % kRays];
            worst = outside ? std::min(worst, x) : std::max(worst, x);
        }
    for (int k = 0; k < kRays; ++k) u[k] /= worst * (outside ? 0.9995f : 1.0005f);
}

// The corners round (`outer`) and within (`inner`) the blob for the levels to `last`.
bool blob(const Level* levels, int count, int last, const float mid[2], float outer[kRays], float inner[kRays]) {
    // The points that must stay inside (what shows) and outside (what does not cover), by sector; along each
    // ray, how far anything shows and how far all of it covers.
    std::vector<Point> in[kRays], off[kRays];
    float shows[kRays], covers[kRays];
    for (int k = 0; k < kRays; ++k) shows[k] = 0.f, covers[k] = 4.f;
    for (int m = 0; m < count && m <= last; ++m) {
        const Level& t = levels[m];
        const float h[2] = {2.f / static_cast<float>(t.w), 2.f / static_cast<float>(t.h)};  // a texel's reach
        for (int y = -1; y <= t.h; ++y)
            for (int x = -1; x <= t.w; ++x) {
                const bool beyond = x < 0 || y < 0 || x == t.w || y == t.h;
                const uint8_t a = beyond ? 0 : t.alpha[static_cast<size_t>(y) * static_cast<size_t>(t.w) + static_cast<size_t>(x)];
                if (a == 255) continue;
                const float c[2] = {(static_cast<float>(x) + 0.5f) * h[0] - 1.f, (static_cast<float>(y) + 0.5f) * h[1] - 1.f};
                float lo, hi;
                for (int k = 0; k < kRays; ++k)
                    if (cross(k, mid, c, h, &lo, &hi)) {
                        covers[k] = std::min(covers[k], lo);
                        if (a > 0) shows[k] = std::max(shows[k], hi);
                    }
                for (int i = 0; i < 4; ++i) {
                    const float px = c[0] + (i & 1 ? h[0] : -h[0]), py = c[1] + (i & 2 ? h[1] : -h[1]);
                    Point p;
                    const int k = sector(mid, px, py, &p);
                    off[k].push_back(p);
                    if (a > 0) {
                        const int j = sector(mid, std::clamp(px, -1.f, 1.f), std::clamp(py, -1.f, 1.f), &p);
                        in[j].push_back(p);
                    }
                }
            }
    }
    float u_in[kRays], u_out[kRays];
    for (int k = 0; k < kRays; ++k) {
        if (!(covers[k] > 0.05f) || !(shows[k] > covers[k])) return false;
        u_in[k] = 1.f / covers[k];
        u_out[k] = 1.f / shows[k];
    }
    fit(off, u_in, true);
    fit(in, u_out, false);
    for (int k = 0; k < kRays; ++k) {
        inner[k] = std::min(1.f / u_in[k], covers[k]);
        outer[k] = 1.f / u_out[k];
        if (!(inner[k] > 0.05f) || !(outer[k] > inner[k])) return false;
    }
    return true;
}

}  // namespace

bool measure_solid(const Level* levels, int count, Solid* out) {
    *out = Solid{};
    if (count <= kFarMip || levels[0].w < 16 || levels[0].h < 16) return false;
    const Level& top = levels[0];
    double mx = 0, my = 0, n = 0;
    for (int y = 0; y < top.h; ++y)
        for (int x = 0; x < top.w; ++x)
            if (top.alpha[static_cast<size_t>(y) * static_cast<size_t>(top.w) + static_cast<size_t>(x)] == 255) mx += x + 0.5, my += y + 0.5, ++n;
    if (n < 0.1 * top.w * top.h) return false;
    // The corners round it may lie outside the picture, where its border's texels go on: they must be clear.
    for (int m = 0; m <= kFarMip; ++m) {
        const Level& t = levels[m];
        for (int i = 0; i < t.w * t.h; ++i)
            if ((i % t.w == 0 || i % t.w == t.w - 1 || i / t.w == 0 || i / t.w == t.h - 1) && t.alpha[i]) return false;
    }
    const float mid[2] = {static_cast<float>(mx / n) * 2.f / static_cast<float>(top.w) - 1.f, static_cast<float>(my / n) * 2.f / static_cast<float>(top.h) - 1.f};
    float outer[2][kRays], inner[2][kRays];
    if (!blob(levels, count, kCloseMip, mid, outer[0], inner[0]) || !blob(levels, count, kFarMip, mid, outer[1], inner[1])) return false;
    for (int k = 0; k < kRays; ++k) {
        float d[2];
        ray(k, d);
        for (int i = 0; i < 2; ++i) {
            out->mid[i] = mid[i];
            for (int f = 0; f < 2; ++f) {
                out->outer[f][k][i] = mid[i] + d[i] * outer[f][k];
                out->inner[f][k][i] = mid[i] + d[i] * inner[f][k];
            }
        }
    }
    return true;
}

}  // namespace sprite
