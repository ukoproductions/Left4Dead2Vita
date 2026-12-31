// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 what the game does with its solid bodies (source/game/prop_physics.h), and the entities that go with them.
#include "test.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

#include "box_map.h"
#include "phys_shapes.h"
#include "prop_physics.h"

namespace {

constexpr float kDt = 1.f / 30.f;

// A map of boxes with props: each an entity with its own hull, an instance and a body.
struct Yard {
    BoxMap map;
    PhysShapes sh;
    std::vector<vmapfmt::PropInstance> inst;
    std::vector<vmapfmt::PropModel> models;
    std::vector<vmapfmt::PropBreak> breaks;
    coll::World w;
    ent::System s;
    phys::Props p;
    ent::PlayerView pv;
    ent::Effects fx;
    std::vector<phys::Person> people;

    Yard() { map.box(-2048, -2048, -16, 2048, 2048, 0); }
    // A box of that size and mass, its middle at x y z.
    int prop(const char* keys, float x, float y, float z, float sx, float sy, float sz, float mass, uint32_t health = 0, bool hull = true) {
        char kv[512];
        std::snprintf(kv, sizeof kv, "\"classname\" \"prop_physics\"\n\"origin\" \"%f %f %f\"\n%s", x, y, z, keys);
        const float lo[3] = {x - sx / 2, y - sy / 2, z - sz / 2}, hi[3] = {x + sx / 2, y + sy / 2, z + sz / 2};
        const int e = map.entity(kv, hull ? lo : nullptr, hull ? hi : nullptr);
        const uint32_t i = instance(x, y, z, sx, sy, sz, uint32_t(e), vmapfmt::PropFlags(0));
        if (health) inst[i].flags |= health << 16;
        sh.body(e, i, sh.box(sx, sy, sz, mass));
        return e;
    }
    uint32_t instance(float x, float y, float z, float sx, float sy, float sz, uint32_t e, uint32_t flags) {
        vmapfmt::PropModel m{};
        m.bounds_min[0] = -sx / 2, m.bounds_min[1] = -sy / 2, m.bounds_min[2] = -sz / 2;
        m.bounds_max[0] = sx / 2, m.bounds_max[1] = sy / 2, m.bounds_max[2] = sz / 2;
        models.push_back(m);
        vmapfmt::PropInstance q{};
        const float xf[12] = {1, 0, 0, x, 0, 1, 0, y, 0, 0, 1, z};
        std::memcpy(q.xform, xf, sizeof xf);
        q.model = uint32_t(models.size() - 1);
        q.entity = e;
        q.flags = flags;
        inst.push_back(q);
        return uint32_t(inst.size() - 1);
    }
    void piece(uint32_t parent, float x, float y, float z, float size, int entity) {
        const uint32_t i = instance(x, y, z, size, size, size, vmapfmt::kNone, vmapfmt::PROP_BREAK_PIECE);
        vmapfmt::PropBreak b{};
        b.parent = parent, b.piece = i, b.fade_time = 2, b.burst = 100, b.elasticity = 0.2f, b.friction = 0.8f;
        breaks.push_back(b);
        sh.body(entity, i, sh.box(size, size, size, 2), vphysfmt::kPiece);
    }
    void open() {
        map.view();
        map.h.prop_instances.count = uint32_t(inst.size()), map.v.prop_instances = inst.data();
        map.h.prop_models.count = uint32_t(models.size()), map.v.prop_models = models.data();
        map.h.prop_breaks.count = uint32_t(breaks.size()), map.v.prop_breaks = breaks.data();
        w.init(map.v);
        CHECK(s.init(map.v, &w));
        CHECK(p.init(sh.view(), nullptr, map.v, &s, &w));
    }
    void tick(float dt = kDt) {
        p.collect();
        s.update(dt, pv, &fx);
        p.launch(dt, people);
    }
    void run(float seconds) { for (float t = 0; t < seconds; t += kDt) tick(); }
    float height(int e) { return s.offset(e)[2]; }
    bool free(float x, float y, float z) {
        const float at[3] = {x, y, z}, o[3] = {0, 0, 0};
        return w.clear(at, at, vmapfmt::MASK_SOLID, true);
        (void)o;
    }
};

}  // namespace

TEST(a_push_moves_a_prop_and_what_belongs_to_it) {
    Yard y;
    const int crate = y.prop("\"targetname\" \"crate\"\n", 0, 0, 16.05f, 32, 32, 32, 50);
    const int lamp = y.map.entity("\"classname\" \"env_sprite\"\n\"parentname\" \"crate\"\n\"origin\" \"0 0 40\"\n");
    y.open();
    y.run(0.2f);
    CHECK_EQ(y.p.awake(), 0);
    CHECK_EQ(y.p.steps(), 0u);  // nothing moves: nothing is worked out
    CHECK(!y.free(0, 0, 16));
    const float j[3] = {50 * 300, 0, 0};
    y.p.push(crate, j, nullptr, ent::kPlayerEntity);
    y.run(2);
    const float x = y.s.offset(crate)[0];
    std::printf("  it slid %.1f units; %u steps; its lamp %.1f\n", x, y.p.steps(), y.s.offset(lamp)[0]);
    CHECK(x > 40 && x < 200);
    CHECK_NEAR(y.s.offset(lamp)[0], x, 1.0);
    CHECK(y.free(0, 0, 16));
    CHECK(!y.free(x, 0, 16));
    CHECK_EQ(y.p.awake(), 0);
    const uint32_t steps = y.p.steps();
    y.run(1);
    CHECK_EQ(y.p.steps(), steps);
    // Its sound was heard? (it only slid): and the multiplayer is told once.
    std::vector<phys::Props::Moved> moved;
    y.p.take_moved(&moved);
    CHECK_EQ(moved.size(), size_t(1));
    CHECK(moved[0].asleep);
    CHECK_NEAR(moved[0].xf[3], x, 0.01);
    moved.clear();
    y.p.take_moved(&moved);
    CHECK(moved.empty());
}

TEST(motion_is_enabled_by_input_and_by_damage) {
    Yard y;
    const int a = y.prop("\"targetname\" \"a\"\n\"spawnflags\" \"8\"\n", 0, 0, 100, 32, 32, 32, 50);
    const int b = y.prop("\"spawnflags\" \"8\"\n\"damagetoenablemotion\" \"30\"\n", 200, 0, 100, 32, 32, 32, 50);
    const int c = y.prop("\"spawnflags\" \"1\"\n", 400, 0, 100, 32, 32, 32, 50);
    y.open();
    const float j[3] = {5000, 0, 0};
    y.p.push(a, j, nullptr);
    y.run(0.5f);
    CHECK_NEAR(y.height(a), 0, 0.01);
    y.s.post("a", "EnableMotion", "", 0);
    y.s.damage(b, 20, ent::System::kDmgBullet);
    y.run(1.5f);
    CHECK_NEAR(y.height(a), -84, 0.5);
    CHECK_NEAR(y.height(b), 0, 0.01);
    CHECK(!y.p.moves(b));
    y.s.damage(b, 20, ent::System::kDmgBullet);
    y.run(1.5f);  // ([SDK] CPhysicsProp::EnableMotion wakes it as well)
    CHECK_NEAR(y.height(b), -84, 0.5);
    CHECK_NEAR(y.height(c), 0, 0.01);
}

TEST(what_breaks_leaves_pieces_that_fall_and_go) {
    Yard y;
    const int crate = y.prop("", 0, 0, 200, 32, 32, 32, 50, 20);
    y.piece(0, 8, 0, 208, 10, crate);
    y.piece(0, -8, 0, 192, 10, crate);
    y.open();
    y.tick();
    // It is falling when it breaks: they go on with its speed.
    const float j[3] = {50 * 200, 0, 0};
    y.p.push(crate, j, nullptr);
    y.run(0.2f);
    CHECK(y.s.damage(crate, 100, ent::System::kDmgBullet));
    CHECK(!y.s.alive(crate));
    CHECK_EQ(y.s.pieces_shown(), 2u);
    y.run(1.2f);
    const ent::PropState* st = y.s.prop_states();
    for (int k = 1; k <= 2; ++k) {
        float at[3];
        const float from[3] = {y.inst[size_t(k)].xform[3], y.inst[size_t(k)].xform[7], y.inst[size_t(k)].xform[11]};
        st[k].xf.apply(from, at);
        std::printf("  piece %d at %.0f %.0f %.1f\n", k, at[0], at[1], at[2]);
        CHECK(at[2] > 4 && at[2] < 9);
        CHECK(at[0] > 40);
        CHECK(st[k].visible);
    }
    y.run(3);
    CHECK_EQ(y.s.pieces_shown(), 0u);
}

TEST(who_walks_into_it_pushes_it) {
    Yard y;
    const int can = y.prop("", 40, 0, 16.05f, 24, 24, 32, 20), car = y.prop("", -90, 0, 32.05f, 120, 80, 64, 1500);
    y.open();
    phys::Person me;
    me.id = ent::kPlayerEntity;
    y.people = {me};
    for (float t = 0; t < 1.5f; t += kDt) {
        y.people[0].feet[0] = std::min(y.people[0].feet[0] + 100 * kDt, y.s.offset(can)[0] + 40 - 12 - 17);
        y.tick();
    }
    std::printf("  the can went %.0f units, the car %.1f\n", y.s.offset(can)[0], y.s.offset(car)[0]);
    CHECK(y.s.offset(can)[0] > 40);
    CHECK(std::fabs(y.s.offset(car)[0]) < 5);
}

TEST(a_car_that_is_thrown_hurts) {
    // [Bin] 0x102dd370: 100 at 100 units/s and 1000 kg, half of that slowly; light things are put aside.
    CHECK_NEAR(phys::crush_damage(1000, 100), 100, 0.01);
    CHECK_NEAR(phys::crush_damage(1500, 400), 100, 0.01);
    CHECK_NEAR(phys::crush_damage(1000, 50), 75, 0.01);
    CHECK_NEAR(phys::crush_damage(100, 50), 100 * (1 - 900.f / 980) * 0.5, 0.01);
    CHECK_NEAR(phys::tank_force(24, 1500), 24 * 300 * 4, 1);
    CHECK_NEAR(phys::tank_force(24, 50), 24 * 300, 1);
    // [SDK] the tables go by steps.
    CHECK_NEAR(phys::impact_damage(phys::kThings, 100, 0, 100, 340 * 340, 340 * 340, 0, 1), 10, 0.01);
    CHECK_NEAR(phys::impact_damage(phys::kThings, 100, 0, 100, 360 * 360, 360 * 360, 0, 1), 50, 0.01);
    CHECK_NEAR(phys::impact_damage(phys::kThings, 100, 0, 1, 900 * 900, 900 * 900, 0, 1), 0, 0.01);
    CHECK_NEAR(phys::impact_damage(phys::kThings, 100, 0, 3, 3000 * 3000, 3000 * 3000, 0, 1), 5, 0.01);
    Yard y;
    const int car = y.prop("", 0, 0, 32.05f, 120, 80, 64, 1500);
    y.open();
    phys::Person me, common;
    me.id = ent::kPlayerEntity, me.feet[0] = 160;
    common.id = 77, common.player = common.survivor = false, common.feet[0] = 120, common.feet[1] = 30;
    y.people = {me, common};
    // The Tank's fist: 24 * 300 * 4 kg in/s, about 19 units/s for a car of 1500: [Data] it needs several, or a bigger blow.
    const float j[3] = {1500 * 350, 0, 1500 * 60};
    y.p.push(car, j, nullptr, 99);
    float hurt = 0, common_hurt = 0;
    int by = 0;
    for (int k = 0; k < 60; ++k) {
        y.tick();
        for (const phys::Crushed& c : y.p.crushed()) {
            (c.id == 77 ? common_hurt : hurt) += c.damage;
            by = c.by;
            CHECK(c.force[0] > 0);
        }
        y.p.crushed().clear();
    }
    std::printf("  the player took %.0f, the common %.0f; the car went %.0f units\n", hurt, common_hurt, y.s.offset(car)[0]);
    CHECK(hurt >= 100);
    CHECK(common_hurt >= 50);
    CHECK_EQ(by, 99);
}

TEST(a_blast_throws_what_it_reaches) {
    Yard y;
    y.map.box(-20, 180, 0, 20, 184, 200);
    const int near = y.prop("", 100, 0, 16.05f, 32, 32, 32, 50), far = y.prop("", 900, 0, 16.05f, 32, 32, 32, 50), behind = y.prop("", 0, 220, 16.05f, 32, 32, 32, 50);
    const int small = y.prop("", -80, 0, 5.05f, 10, 10, 10, 3, 0, false);
    y.open();
    const float at[3] = {0, 0, 10};
    float t = 1;
    const float a[3] = {-80, -50, 5}, b[3] = {-80, 50, 5};
    CHECK_EQ(y.p.small_on(a, b, &t), small);
    CHECK_NEAR(t, 0.45, 0.01);
    y.p.blast(at, 400, 60);
    y.run(3);
    std::printf("  near %.0f, far %.0f, behind a wall %.0f, small %.0f\n", y.s.offset(near)[0], y.s.offset(far)[0], y.s.offset(behind)[1], y.s.offset(small)[0]);
    CHECK(y.s.offset(near)[0] > 20);
    CHECK_NEAR(y.s.offset(far)[0], 0, 0.01);
    CHECK_NEAR(y.s.offset(behind)[1], 0, 0.01);
    CHECK(y.s.offset(small)[0] < -100);
}

TEST(a_joined_player_sees_it_where_the_host_has_it) {
    Yard host, there;
    int e = 0;
    for (Yard* y : {&host, &there}) {
        e = y->prop("", 0, 0, 16.05f, 32, 32, 32, 50);
        y->open();
    }
    there.p.set_follower(true);
    const float j[3] = {50 * 300, 50 * 100, 50 * 250};
    host.p.push(e, j, nullptr);
    there.p.push(e, j, nullptr);
    int told = 0;
    for (int k = 0; k < 120; ++k) {
        host.tick();
        std::vector<phys::Props::Moved> m;
        host.p.take_moved(&m);
        for (const auto& q : m) there.p.place(q.entity, q.xf), ++told;
        there.tick();
    }
    std::printf("  told %d times; %.1f there, %.1f here\n", told, host.s.offset(e)[0], there.s.offset(e)[0]);
    CHECK(host.s.offset(e)[0] > 40);
    CHECK_NEAR(host.s.offset(e)[0], there.s.offset(e)[0], 0.01);
    CHECK(told > 10 && told < 119);
    const float at = host.s.offset(e)[0];
    CHECK(!there.free(at, there.s.offset(e)[1], 16));
}

// [Bin] the Tank's fist, a charge, a shove, a blade; what is held by "forcetoenablemotion"; env_physexplosion and env_physimpact.
TEST(blows_send_it_flying) {
    Yard y;
    const int car = y.prop("\"targetname\" \"car\"\n", 0, 0, 32.05f, 160, 80, 64, 1500);
    const int bin = y.prop("\"targetname\" \"bin\"\n", 0, 300, 24.05f, 32, 32, 48, 120), held = y.prop("\"spawnflags\" \"8\"\n\"forcetoenablemotion\" \"20000\"\n\"targetname\" \"held\"\n", 0, 600, 20.05f, 40, 40, 40, 100);
    const int can = y.prop("", 400, 300, 10.05f, 16, 16, 20, 8);
    y.map.entity("\"classname\" \"env_physexplosion\"\n\"targetname\" \"pe\"\n\"targetentityname\" \"bin\"\n\"magnitude\" \"5000\"\n\"radius\" \"0\"\n\"spawnflags\" \"1\"\n\"origin\" \"0 0 -40\"\n");
    y.map.entity("\"classname\" \"env_physimpact\"\n\"targetname\" \"pi\"\n\"magnitude\" \"550\"\n\"spawnflags\" \"15\"\n\"angles\" \"0 90 0\"\n\"origin\" \"400 200 10\"\n");
    y.open();
    const char* sound = "";
    obst::Obstacle o;
    CHECK(!y.s.obstacle(y.s.model_of(car), obst::By::Infected, &o));  // the commons go round it
    CHECK(y.s.obstacle(y.s.model_of(car), obst::By::Tank, &o) && o.kind == obst::Kind::Loose);
    const float tank[3] = {-120, 0, 0};
    y.s.set_pusher(ent::infected_entity(5));
    y.s.blow(y.s.model_of(car), obst::Striker::Tank, tank, &sound);
    CHECK(*sound);
    y.tick(), y.tick();
    float v[3];
    y.p.velocity(car, v);
    std::printf("  the car flies off at %.0f %.0f %.0f\n", v[0], v[1], v[2]);
    CHECK(v[0] > 500 && v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 850 * 850);  // 999.9 x 300 x 4 / 1500 kg = 800 units/s; it tumbles as well
    CHECK(v[2] > 20);
    y.run(4);
    CHECK(y.s.offset(car)[0] > 300);
    // The charge moves the heavy bin a little, the shove and a blade as well.
    const float charger[3] = {-60, 300, 0};
    y.s.blow(y.s.model_of(bin), obst::Striker::Charge, charger, &sound);
    y.run(2);
    CHECK(y.s.offset(bin)[0] > 0.1f && y.s.offset(bin)[0] < 10);  // 3000 / 120 kg = 25 units/s: the floor soon stops it
    const float eye[3] = {y.s.offset(bin)[0] - 50, 300, 40}, ahead[3] = {1, 0, 0};
    const float was = y.s.offset(bin)[0];
    y.s.damage_breakables_near(eye, ahead, 75, 0.5f, 100, ent::System::kDmgMelee);  // 100 x 300 / 120 kg
    y.tick(), y.tick();
    y.p.velocity(bin, v);
    std::printf("  the bin at %.0f after a blade\n", v[0]);
    CHECK(v[0] > 100);
    y.run(2);
    CHECK(y.s.offset(bin)[0] > was + 10);
    const float away[3] = {-1, 0, 0}, w0 = y.s.offset(bin)[0];
    y.s.damage_breakables_near(eye, away, 75, 0.5f, 100, ent::System::kDmgMelee);  // behind the back
    y.run(0.3f);
    CHECK_NEAR(y.s.offset(bin)[0], w0, 0.1);
    // What is held is freed by something heavy enough.
    y.p.push(held, ahead, nullptr);
    y.run(0.3f);
    CHECK(!y.p.moves(held));
    y.s.post("pe", "Explode", "", 0);
    y.run(0.1f);
    y.p.velocity(bin, v);
    CHECK(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] > 100 * 100);
    y.p.velocity(car, v);
    CHECK(v[0] * v[0] + v[1] * v[1] + v[2] * v[2] < 1);
    y.run(3);
    const float c0 = y.s.offset(can)[1];
    y.s.post("pi", "Impact", "", 0);  // [Data] c1m4's: 550 units/s, whatever it weighs
    y.run(0.1f);
    y.p.velocity(can, v);
    std::printf("  the can at %.0f after env_physimpact\n", v[1]);
    CHECK(v[1] > 400 && v[1] < 600);
    y.run(1);
    CHECK(y.s.offset(can)[1] > c0 + 60);
}

TEST(something_heavy_frees_what_was_held) {
    Yard y;
    const int held = y.prop("\"spawnflags\" \"8\"\n\"forcetoenablemotion\" \"20000\"\n", 200, 0, 60, 40, 40, 40, 100), ball = y.prop("", 0, 0, 60, 32, 32, 32, 100);
    y.open();
    const float slow[3] = {100 * 120, 0, 100 * 150}, fast[3] = {100 * 900, 0, 100 * 60};
    y.p.push(ball, slow, nullptr);
    y.run(2);
    CHECK(!y.p.moves(held));
    CHECK_NEAR(y.height(held), 0, 0.01);
    Yard z;
    const int h2 = z.prop("\"spawnflags\" \"8\"\n\"forcetoenablemotion\" \"20000\"\n", 200, 0, 60, 40, 40, 40, 100), b2 = z.prop("", 0, 0, 60, 32, 32, 32, 100);
    z.open();
    z.p.push(b2, fast, nullptr);
    z.run(2);
    CHECK(z.p.moves(h2));
    CHECK(z.height(h2) < -20);
}

// A sign that hangs by a phys_hinge, a lamp on a phys_ballsocket.
TEST(the_maps_joints_hold) {
    Yard y;
    const int sign = y.prop("\"targetname\" \"sign\"\n\"spawnflags\" \"1\"\n", 0, 0, 180, 4, 60, 40, 20), lamp = y.prop("\"targetname\" \"lamp\"\n", 300, 0, 150, 12, 12, 40, 10);
    y.map.entity("\"classname\" \"phys_hinge\"\n\"attach1\" \"sign\"\n\"origin\" \"0 0 200\"\n\"hingeaxis\" \"0 32 200\"\n");
    y.map.entity("\"classname\" \"phys_ballsocket\"\n\"attach2\" \"lamp\"\n\"origin\" \"300 0 200\"\n");
    y.open();
    CHECK_EQ(y.p.sim().joints(), 2);
    const float j[3] = {20 * 150, 0, 0}, k[3] = {0, 10 * 100, 0};
    y.p.push(sign, j, nullptr);
    y.p.push(lamp, k, nullptr);
    float most = 0, far = 0;
    for (int n = 0; n < 90; ++n) {
        y.tick();
        most = std::max(most, std::fabs(y.p.sim().body(0).x[0]));
        const float* x = y.p.sim().body(1).x;
        far = std::max(far, std::fabs(std::sqrt((x[0] - 300) * (x[0] - 300) + x[1] * x[1] + (x[2] - 200) * (x[2] - 200)) - 50));
        CHECK(std::fabs(y.p.sim().body(0).x[1]) < 2);
    }
    std::printf("  the sign swings %.0f units; the lamp at most %.1f off its rope\n", most, far);
    CHECK(most > 8 && most < 24);
    CHECK(far < 3);
}

// Somebody where a prop comes to stand: the light one goes aside, onto the heavy one they are lifted.
namespace {
std::vector<uint8_t> read(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
}  // namespace

// [Data] a car's glass is a prop_dynamic of its own with the car for a parent, in the middle of it.
TEST(a_car_does_not_run_into_its_own_glass) {
    Yard y;
    const int car = y.prop("\"targetname\" \"car\"\n\"spawnflags\" \"256\"", 0, 0, 32.05f, 120, 80, 64, 1500);
    const float lo[3] = {-30, -30, 40}, hi[3] = {30, 30, 70};
    y.map.entity("\"classname\" \"prop_dynamic\"\n\"parentname\" \"car\"\n\"solid\" \"6\"\n\"origin\" \"0 0 32\"\n", lo, hi);
    const int crate = y.prop("\"targetname\" \"crate\"", 300, 0, 16.05f, 32, 32, 32, 50);
    const int give = y.map.entity("\"classname\" \"logic_relay\"\n\"OnTrigger\" \"crate,SetParent,car,0,-1\"\n", nullptr, nullptr);
    const int let = y.map.entity("\"classname\" \"logic_relay\"\n\"OnTrigger\" \"crate,ClearParent,,0,-1\"\n", nullptr, nullptr);
    y.open();
    y.p.input(car, ent::Physics::What::Wake);
    float fastest = 0;
    for (int k = 0; k < 60; ++k) {
        y.tick();
        float v[3];
        y.p.velocity(car, v);
        fastest = std::max(fastest, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]));
    }
    std::printf("  the fastest it was: %.1f units a second\n", fastest);
    CHECK(fastest < 30);
    CHECK(std::fabs(y.s.offset(car)[0]) + std::fabs(y.s.offset(car)[1]) < 1);
    // A crate that is given to the car is a part of it; let go of, it falls.
    y.s.fire_output(give, "OnTrigger");
    y.run(0.2f);
    CHECK(!y.p.moves(crate));
    const float j[3] = {1500 * 200, 0, 1500 * 250};
    y.p.push(car, j, nullptr);
    y.run(0.4f);
    CHECK(y.s.offset(crate)[2] > 20);
    y.s.fire_output(let, "OnTrigger");
    y.run(0.1f);
    CHECK(y.p.moves(crate));
    y.run(3.f);
    std::printf("  the crate went %.0f along with it and lies %.1f above the floor\n", y.s.offset(crate)[0], y.s.offset(crate)[2]);
    CHECK(y.s.offset(crate)[0] > 20);
    CHECK(std::fabs(y.s.offset(crate)[2]) < 3);
}

// Somebody walks into it, so it wakes: it stays where the map has it.
TEST(what_stands_in_the_maps_does_not_jump_when_it_is_touched) {
    for (const char* name : {"c6m1_riverbank", "c2m1_highway", "c1m2_streets", "c5m3_cemetery"}) {
        const std::string dir = std::string(PHYS_MAPS) + "/" + name + "/maps/" + name;
        const std::vector<uint8_t> map = read(dir + ".vmap"), file = read(dir + ".vphys"), surf = read(dir + ".vsurf");
        vmapfmt::VmapView mv;
        vphysfmt::View pv;
        vsurffmt::View sv;
        const char* err = nullptr;
        if (map.empty() || !vmapfmt::parse_vmap(map.data(), map.size(), &mv, &err) || !vphysfmt::parse(file.data(), file.size(), &pv)) continue;
        vsurffmt::parse(surf.data(), surf.size(), &sv);
        coll::World w;
        w.init(mv);
        auto s = std::make_unique<ent::System>();
        CHECK(s->init(mv, &w, name));
        phys::Props p;
        CHECK(p.init(&pv, &sv, mv, s.get(), &w));
        ent::PlayerView view;
        ent::Effects fx;
        int heavy = 0, jumped = 0;
        for (int e = 0; e < s->entity_count(); ++e) {
            if (!p.moves(e) || p.mass(e) < 500) continue;
            ++heavy;
            p.input(e, ent::Physics::What::Wake);
            float aside = 0;
            for (int k = 0; k < 20; ++k) {
                p.collect();
                s->update(kDt, view, &fx);
                p.launch(kDt, {});
                float v[3];
                p.velocity(e, v);
                aside = std::max(aside, std::sqrt(v[0] * v[0] + v[1] * v[1]) + std::max(v[2], 0.f));
            }
            if (aside >= 50) std::printf("    %s: entity %d gets %.0f units a second\n", name, e, aside);
            jumped += aside >= 50;  // [Bin] 0x102dd370: from there on it hurts
        }
        std::printf("  %-16s %d cars and the like, %d jump\n", name, heavy, jumped);
        CHECK_EQ(jumped, 0);
        p.clear();
    }
}

TEST(nobody_is_stuck_in_a_prop) {
    Yard y;
    const int box = y.prop("", 0, 0, 200, 24, 24, 24, 15), crate = y.prop("", 600, 0, 200, 48, 48, 30, 300);
    y.open();
    phys::Person a, b;
    a.id = ent::kPlayerEntity;
    b.id = ent::mate_entity(1), b.feet[0] = 600;
    y.people = {a, b};
    const float d[3] = {0, 0, -100};
    y.p.push(box, d, nullptr), y.p.push(crate, d, nullptr);
    bool up = false;
    for (int n = 0; n < 90; ++n) {
        y.tick();
        for (const auto& l : y.p.lifts()) {
            CHECK_EQ(l.id, ent::mate_entity(1));
            std::memcpy(y.people[1].feet, l.feet, 12);
            up = true;
        }
        y.p.lifts().clear();
    }
    const float lo[3] = {-15, -15, 2}, hi[3] = {15, 15, 70}, lo2[3] = {600 - 15, -15, y.people[1].feet[2] + 2}, hi2[3] = {600 + 15, 15, y.people[1].feet[2] + 70};
    CHECK(!y.p.sim().in_box(0, lo, hi));
    CHECK(!y.p.sim().in_box(1, lo2, hi2));
    std::printf("  the box %.0f %.0f %.0f, %s\n", y.s.offset(box)[0], y.s.offset(box)[1], y.s.offset(box)[2], up ? "the other stands on the crate" : "the crate fell beside the other");
}

// Real maps (build/phys), as the game runs them: the step on a thread of its own while this one traces, everything thrown
// about by blasts for a while; nothing leaves the map.
TEST(real_maps_blown_about) {
    for (const char* name : {"c6m1_riverbank", "c11m2_offices", "c8m4_interior", "c1m2_streets"}) {
        const std::string dir = std::string(PHYS_MAPS) + "/" + name + "/maps/" + name;
        const std::vector<uint8_t> map = read(dir + ".vmap"), file = read(dir + ".vphys"), surf = read(dir + ".vsurf");
        vmapfmt::VmapView mv;
        vphysfmt::View pv;
        vsurffmt::View sv;
        const char* err = nullptr;
        if (map.empty() || !vmapfmt::parse_vmap(map.data(), map.size(), &mv, &err) || !vphysfmt::parse(file.data(), file.size(), &pv)) {
            std::printf("  %s is not there\n", name);
            continue;
        }
        vsurffmt::parse(surf.data(), surf.size(), &sv);
        coll::World w;
        w.init(mv);
        auto s = std::make_unique<ent::System>();
        CHECK(s->init(mv, &w, name));
        phys::Props p;
        CHECK(p.init(&pv, &sv, mv, s.get(), &w));
        std::thread job;
        p.post = [&](void (*fn)(void*), void* ctx) { job = std::thread([fn, ctx] { fn(ctx); }); };
        p.wait = [&] { if (job.joinable()) job.join(); };
        ent::PlayerView view;
        ent::Effects fx;
        std::vector<int> all;
        for (int e = 0; e < s->entity_count(); ++e)
            if (p.moves(e)) all.push_back(e);
        std::srand(3);
        size_t clanks = 0;
        int most = 0;
        double step_us = 0, main_us = 0;
        for (int k = 0; k < 900; ++k) {
            const auto t0 = std::chrono::steady_clock::now();
            p.hold();
            const auto t1 = std::chrono::steady_clock::now();
            p.collect();
            most = std::max(most, p.awake());
            clanks += p.clanks().size();
            p.clanks().clear();
            s->update(kDt, view, &fx);
            if (k % 15 == 0 && k < 600 && !all.empty()) {  // a pipe bomb beside one of them
                const int e = all[size_t(std::rand()) % all.size()];
                float at[12];
                const float here[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
                s->body_place(e, here, at);
                float o[3];
                s->position(e, o);
                o[0] += 20, o[2] += 4;
                p.blast(o, 400, 300);
            }
            p.launch(kDt, {});
            main_us += std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t1).count();
            step_us += std::chrono::duration<double, std::micro>(t1 - t0).count();
        }
        int out = 0, moved = 0;
        std::vector<phys::Props::Moved> m;
        p.all_moved(&m);
        for (const auto& q : m) {
            const float d[3] = {s->offset(q.entity)[0], s->offset(q.entity)[1], s->offset(q.entity)[2]};
            moved += std::fabs(d[0]) + std::fabs(d[1]) + std::fabs(d[2]) > 8;
            out += d[2] < -2000;
            if (d[2] < -2000 && std::getenv("PHYS_DEBUG")) std::printf("    entity %d fell %.0f from here, moved %.0f %.0f\n", q.entity, d[2], d[0], d[1]);
        }
        std::printf("  %-16s %3zu movable; 40 bombs: %3d moved, at most %d awake, %d out of the map, %zu sounds; a tick: %.0f us waited for the step, %.0f us else\n", name, all.size(), moved, most, out,
                    clanks, step_us / 900, main_us / 900);
        CHECK(out <= int(all.size() / 100));
        CHECK(moved > 5);
        p.clear();
    }
}

TEST_MAIN()
