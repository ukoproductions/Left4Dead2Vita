// Host tests for source/render/mat4.h and camera.h: projection conventions, front-face
// winding, frustum culling and free-fly controls.
#include "camera.h"
#include "fog_math.h"
#include "mat4.h"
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
    const Mat4 proj = perspective(vfov_from_hfov(90.f * 3.14159265f / 180.f, aspect), aspect, 4.f, 8192.f);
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
    // 90 degree horizontal FOV: a point 45 degrees to the right lands on the right edge.
    n = project(clip, {110, -80, 30});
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

// Task 13a: Source's linear fog, as the shaders get it.
TEST(fog_amount_is_linear_and_capped) {
    float p[3];
    rmath::fog_params(true, 300, 3000, 1, p);
    CHECK_NEAR(rmath::fog_amount(p, 0), 0.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 300), 0.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 1650), 0.5, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 3000), 1.0, 1e-6);
    CHECK_NEAR(rmath::fog_amount(p, 9000), 1.0, 1e-6);
    rmath::fog_params(true, 128, 3000, 0.8f, p);  // fog_lobby: max density 0.8
    CHECK_NEAR(rmath::fog_amount(p, 5000), 0.8, 1e-6);
    rmath::fog_params(false, 300, 3000, 1, p);  // off: zero everywhere
    CHECK_NEAR(rmath::fog_amount(p, 9000), 0.0, 1e-6);
    rmath::fog_params(true, 500, 500, 1, p);  // degenerate range: off
    CHECK_NEAR(rmath::fog_amount(p, 9000), 0.0, 1e-6);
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

TEST_MAIN()
