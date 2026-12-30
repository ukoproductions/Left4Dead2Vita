// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 the body with fewer triangles for outlines (source/shared/vchr_shell.h), on a ball made here.
#include <cmath>
#include <cstdio>
#include <set>
#include <vector>

#include "test.h"
#include "vchr_shell.h"

namespace {

struct Ball {
    std::vector<vchrfmt::VchrVertex> v;
    std::vector<uint16_t> i;
    std::vector<vchrfmt::VchrMesh> meshes;
    std::vector<vchrfmt::VchrMaterial> mats;
    vchrfmt::VchrHeader h{};
    vchrfmt::VchrView view;

    // Radius 20 of n x 2n squares; its upper half moved by bone 1, the lower by bone 0.
    explicit Ball(int n) {
        for (int a = 0; a <= n; ++a)
            for (int b = 0; b <= 2 * n; ++b) {
                const float t = 3.14159265f * float(a) / float(n), p = 3.14159265f * float(b) / float(n);
                vchrfmt::VchrVertex q{};
                q.normal[0] = std::sin(t) * std::cos(p), q.normal[1] = std::sin(t) * std::sin(p), q.normal[2] = std::cos(t);
                for (int k = 0; k < 3; ++k) q.pos[k] = 20.f * q.normal[k];
                q.bone[0] = q.normal[2] > 0 ? 1 : 0;
                q.bone[1] = 1 - q.bone[0];
                q.weight[0] = 200, q.weight[1] = 55;
                v.push_back(q);
            }
        const auto at = [&](int a, int b) { return static_cast<uint16_t>(a * (2 * n + 1) + b); };
        for (int a = 0; a < n; ++a)
            for (int b = 0; b < 2 * n; ++b)
                for (const uint16_t x : {at(a, b), at(a + 1, b), at(a + 1, b + 1), at(a, b), at(a + 1, b + 1), at(a, b + 1)}) i.push_back(x);
        vchrfmt::VchrMesh m{};
        m.index_count = static_cast<uint32_t>(i.size());
        meshes.push_back(m);
        mats.resize(2);
        mats[1].flags = vchrfmt::VCHRM_NODRAW;
        look();
    }
    void look() {
        h.vertices.count = static_cast<uint32_t>(v.size());
        h.indices.count = static_cast<uint32_t>(i.size());
        h.meshes.count = static_cast<uint32_t>(meshes.size());
        h.materials.count = static_cast<uint32_t>(mats.size());
        view.header = &h;
        view.vertices = v.data();
        view.indices = i.data();
        view.meshes = meshes.data();
        view.materials = mats.data();
    }
};

}  // namespace

TEST(fewer_triangles_the_same_ball) {
    Ball b(48);
    const std::vector<uint16_t> s = vchrfmt::vchr_shell(b.view, 3.f);
    std::printf("  %u triangles, %u left\n", static_cast<unsigned>(b.i.size() / 3), static_cast<unsigned>(s.size() / 3));
    CHECK(!s.empty() && s.size() % 3 == 0);
    CHECK(s.size() * 4 < b.i.size());
    std::set<std::vector<uint16_t>> seen;
    float lo = 0, hi = 0;
    for (size_t k = 0; k < s.size(); k += 3) {
        CHECK(s[k] != s[k + 1] && s[k + 1] != s[k + 2] && s[k] != s[k + 2]);
        CHECK(seen.insert({s[k], s[k + 1], s[k + 2]}).second);  // none twice
        for (int c = 0; c < 3; ++c) lo = std::fmin(lo, b.v[s[k + c]].pos[2]), hi = std::fmax(hi, b.v[s[k + c]].pos[2]);
    }
    CHECK(lo < -17.f && hi > 17.f);  // as tall as before, but for one cube
    // Its surface: about that of the ball.
    double area = 0;
    for (size_t k = 0; k < s.size(); k += 3) {
        const float *p = b.v[s[k]].pos, *q = b.v[s[k + 1]].pos, *r = b.v[s[k + 2]].pos;
        const float x[3] = {q[0] - p[0], q[1] - p[1], q[2] - p[2]}, y[3] = {r[0] - p[0], r[1] - p[1], r[2] - p[2]};
        const float n[3] = {x[1] * y[2] - x[2] * y[1], x[2] * y[0] - x[0] * y[2], x[0] * y[1] - x[1] * y[0]};
        area += 0.5 * std::sqrt(double(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]));
    }
    const double ball = 4 * 3.14159265 * 400;
    CHECK(area > ball * 0.85 && area < ball * 1.15);
}

TEST(only_what_is_drawn) {
    Ball b(12);
    const size_t whole = vchrfmt::vchr_shell(b.view, 0.01f).size();
    CHECK(whole > 0 && whole <= b.i.size());
    vchrfmt::VchrMesh hidden = b.meshes[0];
    hidden.material = 1;  // not drawn: adds nothing
    b.meshes.push_back(hidden);
    b.look();
    CHECK_EQ(vchrfmt::vchr_shell(b.view, 0.01f).size(), whole);
    b.meshes.erase(b.meshes.begin());
    b.look();
    CHECK(vchrfmt::vchr_shell(b.view, 0.01f).empty());
    CHECK(vchrfmt::vchr_shell(vchrfmt::VchrView(), 1.f).empty());
}

TEST_MAIN()
