// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Host tests for source/render/mat4.h and camera.h: projection conventions, front-face
// winding, frustum culling and free-fly controls.
#include "camera.h"
#include "fog_math.h"
#include "mat4.h"
#include "pixel_vis_math.h"
#include "prop_cull.h"

#include <vector>
#include "prop_fade.h"
#include "../shared/vmap_format.h"
#include "test.h"

using namespace rmath;

namespace {

struct Ndc {
    float x, y, z, w;
};

Ndc project(const Mat4& clip, Vec3 p) {
    const Vec4 c = transform(clip, p);
    return {c.x / c.w, c.y / c.w, c.z / c.w, c.w};
}

Mat4 clip_for(const rcam::Camera& cam) {
    const float aspect = 960.f / 544.f;
    const Mat4 proj = perspective(vfov_of(90.f * 3.14159265f / 180.f), aspect, 4.f, 8192.f);
    return mul(proj, rcam::view_matrix(cam));
}

}  // namespace

TEST(camera_basis_is_orthonormal_and_source_oriented) {
    rcam::Camera c;
    rcam::Basis b = rcam::basis(c);  // yaw 0: looking +X, right = -Y, up = +Z
    CHECK_NEAR(b.fwd.x, 1.f, 1e-6); CHECK_NEAR(b.right.y, -1.f, 1e-6); CHECK_NEAR(b.up.z, 1.f, 1e-6);
    for (float yaw : {0.f, 37.f, 90.f, 211.f})
        for (float pitch : {-80.f, -10.f, 0.f, 45.f, 89.f}) {
            c.yaw_deg = yaw;
            c.pitch_deg = pitch;
            b = rcam::basis(c);
            CHECK_NEAR(length(b.fwd), 1.f, 1e-5);
            CHECK_NEAR(length(b.right), 1.f, 1e-5);
            CHECK_NEAR(length(b.up), 1.f, 1e-5);
            CHECK_NEAR(dot(b.fwd, b.right), 0.f, 1e-5);
            CHECK_NEAR(dot(b.fwd, b.up), 0.f, 1e-5);
            CHECK(b.up.z > 0.f);  // never upside down within the pitch limit
        }
    c.yaw_deg = 90; c.pitch_deg = 0;
    b = rcam::basis(c);
    CHECK_NEAR(b.fwd.y, 1.f, 1e-6);    // yaw 90 looks +Y
    CHECK_NEAR(b.right.x, 1.f, 1e-6);  // ... with +X on the right
    c.yaw_deg = 0; c.pitch_deg = 30;
    CHECK(rcam::basis(c).fwd.z < 0.f);  // positive pitch looks down
}

TEST(projection_puts_points_where_expected) {
    rcam::Camera c;
    c.pos = {10, 20, 30};
    const Mat4 clip = clip_for(c);
    Ndc n = project(clip, {110, 20, 30});  // straight ahead
    CHECK_NEAR(n.x, 0.f, 1e-5); CHECK_NEAR(n.y, 0.f, 1e-5);
    CHECK(n.z > -1.f && n.z < 1.f && n.w > 0);
    n = project(clip, {110, -30, 30});     // camera right is -Y
    CHECK(n.x > 0.f);
    n = project(clip, {110, 20, 80});      // above
    CHECK(n.y > 0.f);
    // v1.1.0 90 degrees are counted across a 4:3 picture: 0.75 up and down, and as much more to the sides as it is wide.
    n = project(clip, {110, 20, 105});
    CHECK_NEAR(n.y, 1.f, 1e-4);
    n = project(clip, {110, 20 - 75 * 960.f / 544.f, 30});
    CHECK_NEAR(n.x, 1.f, 1e-4);
    n = project(clip, {-90, 20, 30});      // behind the camera
    CHECK(n.w < 0.f);
    // Depth ordering: nearer points have smaller NDC z.
    CHECK(project(clip, {50, 20, 30}).z < project(clip, {500, 20, 30}).z);
    // Near/far planes map to -1 / +1.
    CHECK_NEAR(project(clip, {14, 20, 30}).z, -1.f, 1e-4);
    CHECK_NEAR(project(clip, {10 + 8192, 20, 30}).z, 1.f, 1e-3);
}

TEST(front_faces_stay_counter_clockwise_on_screen) {
    // The converter emits triangles CCW seen from their front (normal side). After projection
    // they must be CCW in NDC (y up) so glFrontFace(GL_CCW) + back-face culling is correct.
    rcam::Camera c;
    const Mat4 clip = clip_for(c);
    auto signed_area = [&](Vec3 a, Vec3 b, Vec3 d) {
        const Ndc p = project(clip, a), q = project(clip, b), r = project(clip, d);
        return (q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y);
    };
    // Wall at x=100 facing the camera (normal -X): CCW around -X.
    const Vec3 p0{100, 0, 0}, p1{100, -10, 0}, p2{100, 0, 10};
    CHECK(cross(sub(p1, p0), sub(p2, p0)).x < 0);  // normal points at the camera
    CHECK(signed_area(p0, p1, p2) > 0);
    CHECK(signed_area(p0, p2, p1) < 0);            // reversed winding = back face
    // Floor below the camera, normal +Z, seen from above.
    rcam::Camera above;
    above.pos = {0, 0, 100};
    above.pitch_deg = 60;
    const Mat4 clip2 = clip_for(above);
    const Vec3 f0{100, 0, 0}, f1{100, 10, 0}, f2{90, 0, 0};
    CHECK(cross(sub(f1, f0), sub(f2, f0)).z < 0 || cross(sub(f1, f0), sub(f2, f0)).z > 0);  // non-degenerate
    const Vec3 up_tri[3] = {f0, f1, f2};
    const bool ccw_up = cross(sub(up_tri[1], up_tri[0]), sub(up_tri[2], up_tri[0])).z > 0;
    auto sa2 = [&](Vec3 a, Vec3 b, Vec3 d) {
        const Ndc p = project(clip2, a), q = project(clip2, b), r = project(clip2, d);
        return (q.x - p.x) * (r.y - p.y) - (r.x - p.x) * (q.y - p.y);
    };
    if (ccw_up) CHECK(sa2(f0, f1, f2) > 0);
    else CHECK(sa2(f0, f2, f1) > 0);
}

TEST(frustum_culls_boxes_correctly) {
    rcam::Camera c;
    const Frustum f = frustum_from(clip_for(c));
    auto out = [&](float x0, float y0, float z0, float x1, float y1, float z1) {
        const float mn[3] = {x0, y0, z0}, mx[3] = {x1, y1, z1};
        return aabb_outside(f, mn, mx);
    };
    CHECK(!out(90, -10, -10, 110, 10, 10));      // ahead
    CHECK(out(-200, -10, -10, -100, 10, 10));    // behind
    CHECK(out(9000, -10, -10, 9100, 10, 10));    // beyond far plane
    CHECK(out(100, 300, -10, 110, 310, 10));     // far to the left (+Y)
    CHECK(!out(-50, -50, -50, 50, 50, 50));      // camera inside the box
    CHECK(!out(100, 95, -5, 110, 120, 5));       // straddles the left edge: kept
}

// v0.63.3: the quick look four at a time drops only boxes the full test drops, and most of them.
TEST(prop_quick_cull_drops_only_what_the_full_test_drops) {
    uint32_t r = 7;
    auto u = [&]() {
        r ^= r << 13;
        r ^= r >> 17;
        r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f;
    };
    int full_out = 0, quick_out = 0, wrong = 0;
    for (int view = 0; view < 200; ++view) {
        rcam::Camera c;
        c.pos = {u() * 20000.f - 10000.f, u() * 20000.f - 10000.f, u() * 2000.f - 1000.f};
        c.yaw_deg = u() * 360.f;
        c.pitch_deg = u() * 140.f - 70.f;
        const Frustum f = frustum_from(clip_for(c));
        for (int k = 0; k < 400; ++k) {
            render::Box4 b;
            float mn[4][3], mx[4][3];
            for (int j = 0; j < 4; ++j) {
                for (int a = 0; a < 3; ++a) {
                    const float centre = (a == 0 ? c.pos.x : a == 1 ? c.pos.y : c.pos.z) + (u() - 0.5f) * 8000.f;
                    const float half = u() < 0.1f ? 0.5f + u() * 4.f : 4.f + u() * 300.f;
                    mn[j][a] = centre - half;
                    mx[j][a] = centre + half;
                }
                b.mnx[j] = mn[j][0], b.mny[j] = mn[j][1], b.mnz[j] = mn[j][2];
                b.mxx[j] = mx[j][0], b.mxy[j] = mx[j][1], b.mxz[j] = mx[j][2];
            }
            const uint32_t q = render::outside4(b, f);
            const render::Frustum4 f4 = render::prepare4(f);
            CHECK_EQ(render::outside32(&b, 1, f4), q);  // v0.64.1 the gathered form
            for (int j = 0; j < 4; ++j) {
                const bool full = aabb_outside(f, mn[j], mx[j]), quick = (q >> j) & 1u;
                CHECK_EQ(render::box_outside(f4, mn[j], mx[j]), full);  // v0.64.1 the same answer
                full_out += full;
                quick_out += quick;
                wrong += quick && !full;
            }
        }
    }
    std::printf("  320000 boxes: full test drops %d, quick look %d, wrongly %d\n", full_out, quick_out, wrong);
    CHECK_EQ(wrong, 0);
    CHECK(quick_out > full_out * 99 / 100);
}

// v0.64.1: eight blocks gathered at once give each block's bits at 4 x block, and a short last
// word only its own blocks.
TEST(prop_quick_cull_gathers_a_word_of_blocks) {
    rcam::Camera c;
    c.pos = {0.f, 0.f, 0.f};
    c.yaw_deg = 30.f;
    const Frustum f = frustum_from(clip_for(c));
    const render::Frustum4 f4 = render::prepare4(f);
    render::Box4 b[8];
    uint32_t r = 11;
    for (auto& bl : b)
        for (int j = 0; j < 4; ++j) {
            float lo[3], hi[3];
            for (int a = 0; a < 3; ++a) {
                r ^= r << 13, r ^= r >> 17, r ^= r << 5;
                const float centre = static_cast<float>(r % 4000) - 2000.f;
                lo[a] = centre - 50.f, hi[a] = centre + 50.f;
            }
            bl.mnx[j] = lo[0], bl.mny[j] = lo[1], bl.mnz[j] = lo[2], bl.mxx[j] = hi[0], bl.mxy[j] = hi[1], bl.mxz[j] = hi[2];
        }
    for (uint32_t blocks = 1; blocks <= 8; ++blocks) {
        uint32_t want = 0;
        for (uint32_t k = 0; k < blocks; ++k) want |= render::outside4(b[k], f) << (4 * k);
        CHECK_EQ(render::outside32(b, blocks, f4), want);
    }
    uint32_t some = render::outside32(b, 8, f4);
    CHECK(some != 0 && some != ~0u);  // the boxes fall both ways
}

// Task 13a: Source's linear fog, as the shaders get it.
// v0.65.0 [Bin] the game's fog: the square of the distance ramp, the ramp at most the max density.
// v0.67.0 the grouped look: the same answer as looking at every box, for any number of boxes and from anywhere.
TEST(prop_groups_say_what_every_box_says) {
    uint32_t rng = 77;
    auto rnd = [&](float lo, float hi) {
        rng = rng * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(rng >> 8) / 16777216.f;
    };
    for (const uint32_t count : {1u, 3u, 31u, 32u, 33u, 127u, 1024u, 1025u, 2683u}) {
        std::vector<float> box(count * 6);
        for (uint32_t i = 0; i < count; ++i)
            for (int a = 0; a < 3; ++a) {
                const float at = rnd(a == 2 ? -600.f : -9000.f, a == 2 ? 900.f : 9000.f), half = rnd(0.5f, i % 40 ? 90.f : 1500.f);
                box[i * 6 + a] = at - half;
                box[i * 6 + 3 + a] = at + half;
            }
        render::BoxGroups groups;
        groups.make(count, [&](uint32_t i, float mn[3], float mx[3]) {
            memcpy(mn, &box[i * 6], 12);
            memcpy(mx, &box[i * 6 + 3], 12);
        });
        CHECK(groups.ok());
        std::vector<uint32_t> keep((count + 31) / 32);
        uint32_t differs = 0, lost = 0, kept = 0;
        for (int view = 0; view < 60; ++view) {
            rcam::Camera cam;
            cam.pos = {rnd(-9000, 9000), rnd(-9000, 9000), rnd(-500, 800)};
            cam.yaw_deg = rnd(-180, 180);
            cam.pitch_deg = rnd(-80, 80);
            const Frustum fr = frustum_from(clip_for(cam));
            const render::Frustum4 f = render::prepare4(fr);
            std::fill(keep.begin(), keep.end(), ~0u);
            groups.look(f, keep.data());
            for (uint32_t i = 0; i < count; ++i) {
                const bool in = keep[i / 32] >> (i % 32) & 1u;
                const float* b = &box[i * 6];
                render::Box4 one{};
                one.mnx[0] = b[0], one.mny[0] = b[1], one.mnz[0] = b[2], one.mxx[0] = b[3], one.mxy[0] = b[4], one.mxz[0] = b[5];
                differs += in == ((render::outside4(one, f) & 1u) != 0);
                lost += !in && !rmath::aabb_outside(fr, b, b + 3);
                kept += in;
            }
            for (uint32_t i = count; i < keep.size() * 32; ++i) CHECK(!(keep[i / 32] >> (i % 32) & 1u));
        }
        CHECK_EQ(lost, 0u);
        CHECK_EQ(differs, 0u);
        if (count > 1000) CHECK(kept > 100);
    }
}

TEST(fog_amount_is_squared_and_capped) {
    float p[3];
    rmath::fog_params(true, 300, 3000, 1, p);
    CHECK_NEAR(rmath::fog_amount(p, 0), 0.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 300), 0.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 1650), 0.25, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 3000), 1.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 9000), 1.0, 1e-6);
    rmath::fog_params(true, 128, 3000, 0.8f, p);  // fog_lobby: max density 0.8
    CHECK_NEAR(rmath::fog_amount(p, 5000), 0.64, 1e-6);
    rmath::fog_params(false, 300, 3000, 1, p);  // off: zero everywhere
    CHECK_NEAR(rmath::fog_amount(p, 9000), 0.0, 1e-6);
    rmath::fog_params(true, 500, 500, 1, p);  // degenerate range: off
    CHECK_NEAR(rmath::fog_amount(p, 9000), 0.0, 1e-6);
}

// v0.65.0: the shaders' two rows give a point's horizontal offset from the eye out of its clip
// position, for any camera and any draw's matrix (a model matrix included).
TEST(fog_rows_give_the_horizontal_distance) {
    uint32_t r = 5;
    auto u = [&]() {
        r ^= r << 13, r ^= r >> 17, r ^= r << 5;
        return static_cast<float>(r >> 8) / 16777216.f;
    };
    float worst = 0;
    for (int k = 0; k < 400; ++k) {
        rcam::Camera c;
        c.pos = {u() * 16000.f - 8000.f, u() * 16000.f - 8000.f, u() * 1000.f};
        c.yaw_deg = u() * 360.f;
        c.pitch_deg = u() * 160.f - 80.f;
        const Mat4 vp = clip_for(c);
        const float p[3] = {100.f, 0.001f, 1.f};
        float f[12];
        rmath::fog_uniforms(vp, p, f);
        const rmath::Vec3 q{c.pos.x + u() * 6000.f - 3000.f, c.pos.y + u() * 6000.f - 3000.f, c.pos.z + u() * 1000.f - 500.f};
        const rmath::Vec4 h = rmath::transform(vp, q);
        const float dx = h.x * f[4] + h.y * f[5] + h.z * f[6] + h.w * f[7], dy = h.x * f[8] + h.y * f[9] + h.z * f[10] + h.w * f[11];
        worst = std::fmax(worst, std::fabs(dx - (q.x - c.pos.x)) + std::fabs(dy - (q.y - c.pos.y)));
    }
    std::printf("  worst error over 400 cameras: %.3f units\n", worst);
    CHECK(worst < 2.f);
}

TEST(fly_controls) {
    rcam::Camera c;
    rcam::FlySettings s;
    rcam::FlyInput in;
    in.move_y = -1;  // stick up
    rcam::fly_update(c, in, 0.5f, s);
    CHECK_NEAR(c.pos.x, 160.f, 1e-3);  // 320 u/s * 0.5 s forward along +X
    in = {};
    in.move_x = 1;   // strafe right = -Y at yaw 0
    rcam::fly_update(c, in, 0.25f, s);
    CHECK_NEAR(c.pos.y, -80.f, 1e-3);
    in = {};
    in.rise = 1;
    in.fast = true;
    rcam::fly_update(c, in, 0.1f, s);
    CHECK_NEAR(c.pos.z, 96.f, 1e-3);  // 320 * 3 * 0.1
    in = {};
    in.look_x = 1;   // turn right: yaw decreases, wraps into [0, 360)
    rcam::fly_update(c, in, 0.1f, s);
    CHECK_NEAR(c.yaw_deg, 345.f, 1e-3);
    in = {};
    in.look_y = 1;   // stick down: look down, clamped
    rcam::fly_update(c, in, 10.f, s);
    CHECK_NEAR(c.pitch_deg, 89.f, 1e-6);
    // Looking straight down, "forward" moves downward.
    in = {};
    in.move_y = -1;
    const float z0 = c.pos.z;
    rcam::fly_update(c, in, 0.1f, s);
    CHECK(c.pos.z < z0 - 30.f);
}

// 0.55.11: pixel visibility's proxy ([Bin] client.dll PixelVisibility_DrawProxy) and its read.
TEST(prop_fade_set_fade_distance_screen_alpha) {
    // [Bin] SetFade: ends in order, a negative start counts back from the end, 16-bit integers.
    propfade::Range r = propfade::set_fade(1.f, -1.f, 0.f);  // the keys' defaults: no range
    CHECK(r.start == 0 && r.end == 0);
    r = propfade::set_fade(1.f, 1000.f, 500.f);
    CHECK(r.start == 500 && r.end == 1000);
    r = propfade::set_fade(1.f, -200.f, 1000.f);
    CHECK(r.start == 800 && r.end == 1000);
    r = propfade::set_fade(1.f, -1200.f, 1000.f);
    CHECK(r.start == 0 && r.end == 1000);
    r = propfade::set_fade(2.f, 1.9f, 2.7f);
    CHECK(r.start == 1 && r.end == 2);
    CHECK_NEAR(r.scale, 2.f, 0.f);
    CHECK(propfade::set_fade(1.f, 0.f, 70000.f).end == 70000 % 65536);
    // zFar: the fog farz, else 16384 x 1.73205; the FOV factor.
    CHECK_NEAR(propfade::zfar(2000.f), 2000.f, 0.f);
    CHECK_NEAR(propfade::zfar(0.f), 28377.9f, 0.1f);
    CHECK_NEAR(propfade::fov_factor(90.f, 90.f), 1.f, 0.f);
    CHECK_NEAR(propfade::fov_factor(45.f, 90.f), 0.5f, 1e-6f);
    CHECK_NEAR(propfade::fov_factor(60.f, 0.0005f), 1.f, 0.f);
    // Distance, in squared units. zFar 2000: the far fade runs from 0.9025 x 4e6 to 4e6.
    const float G = 2000.f * 2000.f;
    const propfade::Range none;
    CHECK_NEAR(propfade::distance(1e6f, 1.f, none, G), 1.f, 0.f);
    CHECK_NEAR(propfade::distance(1950.f * 1950.f, 1.f, none, G), (G - 1950.f * 1950.f) / (G - 0.9025f * G), 1e-4f);
    CHECK_NEAR(propfade::distance(G, 1.f, none, G), 0.f, 0.f);
    // A prop's own 500..1000: halfway in distance is 0.583, not 0.5 (linear in d squared).
    const propfade::Range own = propfade::set_fade(1.f, 500.f, 1000.f);
    CHECK_NEAR(propfade::distance(400.f * 400.f, 1.f, own, G), 1.f, 0.f);
    CHECK_NEAR(propfade::distance(750.f * 750.f, 1.f, own, G), 437500.f / 750000.f, 1e-5f);
    CHECK_NEAR(propfade::distance(1000.f * 1000.f, 1.f, own, G), 0.f, 0.f);
    // Zoomed in (FOV factor 0.5): 1000 away counts as 500, not yet fading.
    CHECK_NEAR(propfade::distance(1e6f, 0.25f, own, G), 1.f, 0.f);
    // An end past zFar keeps zFar's end, but the start 0 is its own: (G - d) / G.
    const propfade::Range wide = propfade::set_fade(1.f, 0.f, 3000.f);
    CHECK_NEAR(propfade::distance(1e6f, 1.f, wide, G), 0.75f, 1e-6f);
    // Screen size (c10m3_ranchhouse's 10..30 pixels): size = 2 x diameter / scale.
    CHECK_NEAR(propfade::screen(1.f, 4.f, 1.f, 10.f, 30.f), 0.f, 0.f);
    CHECK_NEAR(propfade::screen(1.f, 10.f, 1.f, 10.f, 30.f), 0.5f, 1e-6f);
    CHECK_NEAR(propfade::screen(1.f, 20.f, 1.f, 10.f, 30.f), 1.f, 0.f);
    CHECK_NEAR(propfade::screen(0.3f, 10.f, 1.f, 10.f, 30.f), 0.3f, 0.f);  // the smaller one
    CHECK_NEAR(propfade::screen(1.f, 10.f, 2.f, 10.f, 30.f), 0.f, 0.f);    // scale 2 halves the size
    CHECK_NEAR(propfade::screen(1.f, 1.f, 0.f, 10.f, 30.f), 1.f, 0.f);     // scale 0: off
    CHECK_NEAR(propfade::screen(1.f, 1.f, 1.f, 0.f, 30.f), 1.f, 0.f);      // min 0: off
    // c8m4_interior's 16 and 8: the max becomes 16, a cut at 16 pixels of size.
    CHECK_NEAR(propfade::screen(1.f, 8.f, 1.f, 16.f, 8.f), 0.f, 0.f);
    CHECK_NEAR(propfade::screen(1.f, 8.5f, 1.f, 16.f, 8.f), 1.f, 0.f);
    // 0.55.13: a static prop's render alpha in its flags (older files: 0 there, opaque).
    CHECK(vmapfmt::prop_render_alpha(0u) == 255u);
    CHECK(vmapfmt::prop_render_alpha((255u - 128u) << vmapfmt::PROP_ALPHA_SHIFT | (7u << vmapfmt::PROP_HEALTH_SHIFT)) == 128u);
    CHECK(propfade::alpha(128.f, 1.f) == 128);  // drawn blended even unfaded
    // The render alpha times the fade, truncated.
    CHECK(propfade::alpha(255.f, 1.f) == 255);
    CHECK(propfade::alpha(255.f, 0.5f) == 127);
    CHECK(propfade::alpha(255.f, 0.003f) == 0);
    CHECK(propfade::alpha(255.f, 2.f) == 255);
    // The bounding sphere: the box's centre, its half diagonal.
    rcam::Camera c;
    const Mat4 vp = clip_for(c);
    const rcam::Basis b = rcam::basis(c);
    const float up[3] = {b.up.x, b.up.y, b.up.z}, mn[3] = {190, -10, -10}, mx[3] = {210, 10, 10}, o[3] = {200, 0, 0};
    CHECK_NEAR(propfade::sphere_pixels(vp, up, 544.f, mn, mx), pixelvis::pixel_diameter(vp, o, up, sqrtf(300.f), 544.f), 1e-4f);
}

TEST(pixel_vis_proxy_shape_and_share) {
    rcam::Camera c;  // at the origin looking +X; right is -Y, up +Z
    const Mat4 vp = clip_for(c);
    const rcam::Basis b = rcam::basis(c);
    const float eye[3] = {0, 0, 0}, right[3] = {b.right.x, b.right.y, b.right.z}, up[3] = {b.up.x, b.up.y, b.up.z};
    // A sphere of radius 1 at 200 units: 544 / (200 tan(vfov / 2)) pixels across.
    const float o[3] = {200, 0, 0};
    const float tan_half = tanf(vfov_of(90.f * 3.14159265f / 180.f) * 0.5f);
    CHECK_NEAR(pixelvis::pixel_diameter(vp, o, up, 1.f, 544.f), 544.f / (200.f * tan_half), 1e-3f);
    // Size 10 is well over 5 pixels: pulled 10 toward the camera, corners 10 from the centre.
    pixelvis::Proxy px;
    CHECK_NEAR(pixelvis::proxy(vp, 544.f, eye, right, up, o, 10.f, 1.f, &px), 1.f, 1e-5f);
    CHECK_NEAR(px.pt[0][0], 190.f, 1e-3f);
    CHECK_NEAR(px.pt[1][1], 10.f * 0.707106781f, 1e-3f);   // up-left: left is +Y
    CHECK_NEAR(px.pt[1][2], 10.f * 0.707106781f, 1e-3f);
    CHECK_NEAR(px.pt[3][1], -10.f * 0.707106781f, 1e-3f);  // down-right
    CHECK_NEAR(px.pt[3][2], -10.f * 0.707106781f, 1e-3f);
    // Far and small: enlarged to 5 pixels across, but pulled in by the size asked for.
    const float far[3] = {2000, 0, 0};
    const float ppu = pixelvis::pixel_diameter(vp, far, up, 1.f, 544.f);
    CHECK(0.5f * ppu < 5.f);
    pixelvis::proxy(vp, 544.f, eye, right, up, far, 0.5f, 1.f, &px);
    CHECK_NEAR(px.pt[0][0], 1999.5f, 1e-2f);
    CHECK_NEAR(px.pt[2][2] - px.pt[0][2], 5.f / ppu * 0.707106781f, 1e-3f);
    // Centred on the screen's right edge: half of it on screen.
    const float edge[3] = {200, -150 * 960.f / 544.f, 0};
    CHECK_NEAR(pixelvis::proxy(vp, 544.f, eye, right, up, edge, 10.f, 1.f, &px), 0.5f, 1e-3f);
    // Behind the camera: not drawn.
    const float back[3] = {-100, 0, 0};
    CHECK_NEAR(pixelvis::proxy(vp, 544.f, eye, right, up, back, 10.f, 1.f, &px), -1.f, 1e-6f);
}

TEST(pixel_vis_read_fades_and_waits) {
    CHECK_NEAR(pixelvis::fade_rate(pixelvis::kFadeTime), 16.f, 1e-5f);
    CHECK_NEAR(pixelvis::fade_rate(0.f), 8.f, 1e-6f);
    const float dt = 1.f / 30.f, rate = 16.f;
    pixelvis::QueryState q;
    CHECK_NEAR(pixelvis::read(q, -1, -1, dt, rate), 0.f, 1e-6f);  // never issued: 0, no failure
    CHECK(!(q.flags & pixelvis::kFailed));
    pixelvis::issued(q, 1, false, 1.f);
    CHECK_EQ(q.frame_issued, 1);
    CHECK_NEAR(pixelvis::read(q, -1, -1, dt, rate), 0.f, 1e-6f);  // not back yet: the next issue waits
    CHECK(q.flags & pixelvis::kFailed);
    CHECK_NEAR(pixelvis::read(q, 100, 100, dt, rate), 0.f, 1e-6f);  // read once a frame
    pixelvis::issued(q, 2, true, 0.f);  // skipped, counted as issued; the share kept
    CHECK_EQ(q.frame_issued, 2);
    CHECK_NEAR(q.clip, 1.f, 1e-6f);
    CHECK_NEAR(pixelvis::read(q, 96, 100, dt, rate), 16.f / 30.f, 1e-5f);  // 0.96 counts as all; fades in
    pixelvis::issued(q, 3, false, 0.5f);
    CHECK_NEAR(pixelvis::read(q, 50, 100, dt, rate), 0.25f, 1e-5f);  // to 0.5 (within a step), x the half on screen
    pixelvis::issued(q, 4, false, -1.f);  // behind the camera: no share, the issue frame kept
    CHECK_EQ(q.frame_issued, 3);
    CHECK_NEAR(pixelvis::read(q, 50, 100, dt, rate), 0.f, 1e-6f);
    pixelvis::issued(q, 5, false, 1.f);
    CHECK_NEAR(pixelvis::read(q, 0, 0, dt, rate), 0.f, 1e-6f);  // nothing possible: 0 at once
}

// v0.66.4 a total of nothing for a square that is on the screen: the counts were not written yet.
TEST(pixel_vis_counts_that_came_too_early) {
    const float dt = 1.f / 30.f, rate = pixelvis::fade_rate(pixelvis::kFadeTime);
    pixelvis::QueryState q;
    q.brightness = 1.f;
    pixelvis::issued(q, 1, false, 1.f);
    CHECK(pixelvis::unwritten(q, 0));
    CHECK_NEAR(pixelvis::read(q, -1, -1, dt, rate), 1.f, 1e-6f);  // it keeps shining; the same test is read again
    CHECK(q.flags & pixelvis::kFailed);
    pixelvis::issued(q, 2, true, 0.f);
    CHECK(!pixelvis::unwritten(q, 40));
    CHECK_EQ(static_cast<int>(q.blank), 0);
    CHECK_NEAR(pixelvis::read(q, 40, 40, dt, rate), 1.f, 1e-6f);
    // Almost or wholly off the screen it may well be nothing.
    pixelvis::issued(q, 3, false, 0.1f);
    CHECK(!pixelvis::unwritten(q, 0));
    pixelvis::issued(q, 4, false, 0.f);
    CHECK(!pixelvis::unwritten(q, 0));
    // Not for ever: after eight in a row it is believed, and it starts anew.
    pixelvis::issued(q, 5, false, 1.f);
    int waited = 0;
    while (pixelvis::unwritten(q, 0)) ++waited;
    CHECK_EQ(waited, pixelvis::kMaxBlank);
    CHECK(pixelvis::unwritten(q, 0));
}

TEST_MAIN()
