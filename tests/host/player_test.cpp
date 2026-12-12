// Task 17: the survivor's health rules and the view effects of a hit (source/game/player.*),
// on a flat floor built through the converter. Values are the game's [Bin] defaults
// (source/game/tuning.h).
#include <cmath>
#include <cstring>
#include <sstream>
#include <string>
#include <vector>

#include "kv.h"
#include "mesh.h"
#include "player.h"
#include "flashlight_aim.h"
#include "test.h"
#include "vmap_reader.h"
#include "vmap_writer.h"
#include "vmf.h"

namespace {

std::string box(int id, double x0, double y0, double z0, double x1, double y1, double z1) {
    std::ostringstream o;
    auto side = [&](int sid, double ax, double ay, double az, double bx, double by, double bz, double cx, double cy, double cz) {
        o << "side { \"id\" \"" << sid << "\" \"plane\" \"(" << ax << " " << ay << " " << az << ") (" << bx << " " << by << " " << bz
          << ") (" << cx << " " << cy << " " << cz << ")\" \"material\" \"dev/dev_measuregeneric01\""
          << " \"uaxis\" \"[1 0 0 0] 0.25\" \"vaxis\" \"[0 -1 0 0] 0.25\" }\n";
    };
    o << "solid { \"id\" \"" << id << "\"\n";
    side(id * 10 + 1, x0, y1, z1, x1, y1, z1, x1, y0, z1);
    side(id * 10 + 2, x0, y0, z0, x1, y0, z0, x1, y1, z0);
    side(id * 10 + 3, x0, y1, z1, x0, y0, z1, x0, y0, z0);
    side(id * 10 + 4, x1, y1, z0, x1, y0, z0, x1, y0, z1);
    side(id * 10 + 5, x1, y1, z1, x0, y1, z1, x0, y1, z0);
    side(id * 10 + 6, x1, y0, z0, x0, y0, z0, x0, y0, z1);
    o << "}\n";
    return o.str();
}

struct Floor {
    std::vector<uint32_t> buf;
    vmapfmt::VmapView view;
    coll::World world;
    explicit Floor(const std::string& extra = "") {
        const std::string text =
            "world { \"id\" \"1\" \"classname\" \"worldspawn\"\n" + box(2, -4096, -4096, -64, 4096, 4096, 0) + extra + "}\n";
        kv::Document doc = kv::parse(text);
        vmf::Map map = vmf::load(doc);
        mesh::BuildStats bs;
        mesh::Mesh me = mesh::build(map, {}, bs);
        mesh::compute_uvs(me, {});
        vmapw::Input in;
        in.mesh = &me;
        in.map = &map;
        std::vector<uint8_t> bytes;
        vmapw::Stats st;
        vmapw::build_vmap(in, {}, bytes, &st, nullptr);
        buf.assign((bytes.size() + 3) / 4, 0);
        std::memcpy(buf.data(), bytes.data(), bytes.size());
        const char* err = nullptr;
        vmapfmt::parse_vmap(buf.data(), bytes.size(), &view, &err);
        world.init(view);
    }
};

const float kFeet[3] = {0, 0, 1};

player::Player fresh(const Floor& f) {
    player::Player p;
    player::spawn(p, kFeet, 0.f, f.world);  // facing +X
    return p;
}

dmg::Info claw(float amount, float fx, float fy) {
    dmg::Info d;
    d.amount = amount;
    d.type = dmg::kSlash | dmg::kClub;
    d.attacker = dmg::Attacker::Infected;
    d.has_from = true;
    d.from[0] = fx;
    d.from[1] = fy;
    return d;
}

void run(player::Player& p, const Floor& f, float seconds, float forward = 0) {
    player::Input in;
    in.forward = forward;
    for (int i = 0; i < static_cast<int>(seconds * 60.f + 0.5f); ++i) player::update(p, in, 1.f / 60.f, f.world);
}

float speed(const player::Player& p) { return std::sqrt(p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1]); }

}  // namespace

TEST(spawn_full_health_runs_at_survivor_speed) {
    Floor f;
    player::Player p = fresh(f);
    CHECK_EQ(p.life, player::Life::Alive);
    CHECK_NEAR(p.health, 100.f, 1e-6f);
    CHECK(p.mv.on_ground);
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 210.f, 1.f);  // survivor_speed
}

TEST(hit_from_behind_does_half) {
    Floor f;
    player::Player p = fresh(f);
    player::take_damage(p, claw(10, 50, 0));  // in front (+X)
    CHECK_NEAR(p.health, 90.f, 1e-4f);
    const player::Result r = player::take_damage(p, claw(10, -50, 0));  // behind
    CHECK_NEAR(r.taken, 5.f, 1e-4f);
    CHECK_NEAR(p.health, 85.f, 1e-4f);
    player::take_damage(p, claw(10, 0, 50));  // to the side: cosine 0 is not "below 0"
    CHECK_NEAR(p.health, 75.f, 1e-4f);
}

TEST(temporary_health_goes_first_and_decays) {
    Floor f;
    player::Player p = fresh(f);
    p.health = 20;
    p.temp_health = 30;
    player::take_damage(p, claw(10, 50, 0));
    CHECK_NEAR(p.temp_health, 20.f, 1e-4f);
    CHECK_NEAR(p.health, 20.f, 1e-4f);
    run(p, f, 10.f);
    CHECK_NEAR(p.temp_health, 20.f - 2.7f, 0.02f);  // pain_pills_decay_rate 0.27/s
}

TEST(limping_below_40_and_slowed_by_hits) {
    Floor f;
    player::Player p = fresh(f);
    p.health = 39;
    CHECK(player::limping(p));
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 85.f, 1.f);  // survivor_limp_walk_speed
    p.health = 100;
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 210.f, 1.f);
    player::take_damage(p, claw(1, 50, 0));
    CHECK_NEAR(player::current_max_speed(p), 210.f * 0.25f, 1e-3f);  // survivor_damage_speed_factor
    run(p, f, 0.6f, 1.f);
    CHECK_NEAR(player::current_max_speed(p), 210.f, 1e-3f);
}

TEST(incapacitated_at_zero_then_drains_and_dies) {
    Floor f;
    player::Player p = fresh(f);
    const player::Result r = player::take_damage(p, claw(150, 50, 0));
    CHECK(r.went_down);
    CHECK_EQ(p.life, player::Life::Incapacitated);
    CHECK_NEAR(p.incap_health, 300.f, 1e-4f);
    CHECK_NEAR(player::eye_height(p), 24.f, 1e-6f);
    CHECK_NEAR(player::view_roll(p), 20.f, 1e-6f);
    run(p, f, 1.f, 1.f);  // cannot move
    CHECK(speed(p) < 1e-3f);
    run(p, f, 9.f);
    CHECK_NEAR(p.incap_health, 270.f, 0.1f);  // 3 per second
    // Hits while down: Normal 1.0, Easy 0.1.
    player::take_damage(p, claw(10, 50, 0));
    CHECK_NEAR(p.incap_health, 260.f, 0.1f);
    p.difficulty = tune::Difficulty::Easy;
    player::take_damage(p, claw(10, 50, 0));
    CHECK_NEAR(p.incap_health, 259.f, 0.1f);
    run(p, f, 90.f);
    CHECK_EQ(p.life, player::Life::Dead);
}

TEST(third_time_down_kills) {
    Floor f;
    player::Player p = fresh(f);
    auto revive = [](player::Player& q) {  // stands in for a teammate's revive (later task)
        q.life = player::Life::Alive;
        q.temp_health = q.tune.revive_health;
    };
    CHECK(player::take_damage(p, claw(200, 50, 0)).went_down);
    revive(p);
    CHECK(!player::last_life(p));
    CHECK(player::take_damage(p, claw(200, 50, 0)).went_down);
    revive(p);
    CHECK(player::last_life(p));  // black and white
    const player::Result r = player::take_damage(p, claw(200, 50, 0));
    CHECK(r.died);
    CHECK_EQ(p.life, player::Life::Dead);
}

TEST(hard_fall_kills_outright) {
    Floor f;
    player::Player p = fresh(f);
    dmg::Info fall;
    fall.type = dmg::kFall;
    fall.amount = 150;
    CHECK(player::take_damage(p, fall).went_down);
    player::Player q = fresh(f);
    fall.amount = 250;  // more than survivor_incap_max_fall_damage
    CHECK(player::take_damage(q, fall).died);
}

// v0.50 [Bin] landing faster than 580 units/s costs (speed - 580) * 100 / 520 * 1.25.
TEST(falls_hurt_by_the_landing_speed) {
    Floor f;
    auto drop = [&](float height) {
        player::Player p = fresh(f);
        p.mv.pos[2] += height;
        p.mv.on_ground = false;
        player::Input in;
        float taken = 0;
        for (int i = 0; i < 600 && taken == 0; ++i) {
            player::update(p, in, 1.f / 60.f, f.world);
            taken = p.fell;
        }
        return std::make_pair(taken, p);
    };
    const auto low = drop(150);   // lands at about 490 units/s: no harm
    CHECK(low.first == 0);
    const auto mid = drop(400);   // about 800 units/s
    std::printf("  400 unit fall: %.1f damage, health %.0f\n", mid.first, mid.second.health);
    CHECK(mid.first > 40 && mid.first < 65);
    const auto high = drop(1500);  // about 1550 units/s, 233 damage: over survivor_incap_max_fall_damage, dead
    CHECK(high.second.life == player::Life::Dead);
}

TEST(hit_flashes_and_kicks_the_view_then_settles) {
    Floor f;
    player::Player p = fresh(f);
    player::take_damage(p, claw(5, 50, 0));
    CHECK_NEAR(player::flash_alpha(p), 30.f / 255.f, 1e-4f);
    float peak = 0;
    player::Input in;
    for (int i = 0; i < 120; ++i) {
        player::update(p, in, 1.f / 60.f, f.world);
        peak = std::max(peak, std::max(std::fabs(p.punch[0]), std::fabs(p.punch[1])));
    }
    std::printf("  view kick peak %.2f degrees\n", peak);
    CHECK(peak > 0.f);
    CHECK(peak < 8.f);
    CHECK(std::fabs(p.punch[0]) < 0.05f && std::fabs(p.punch[1]) < 0.05f);
    CHECK_NEAR(player::flash_alpha(p), 0.f, 1e-6f);
}

// v0.51.1 [Bin] a Tank's punch: thrown away from it at z_tank_throw_force 800 with 0.2 up
// (normalised), lifted 18 units; no control until landing, then the get-up time.
TEST(a_tank_punch_throws_the_survivor) {
    Floor f;
    player::Player p = fresh(f);
    const float tank[3] = {-40, 0, 1};
    const float z0 = p.mv.pos[2];
    player::fling(p, tank, 800.f, 1.f, f.world);
    const float h = std::sqrt(p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1]);
    std::printf("  thrown at %.0f across, %.0f up\n", h, p.mv.vel[2]);
    CHECK_NEAR(h, 800.f / std::sqrt(1.04f), 0.5f);
    CHECK_NEAR(p.mv.vel[2], 800.f * 0.2f / std::sqrt(1.04f), 0.5f);
    CHECK(p.mv.vel[0] > 0);  // away from the Tank
    CHECK_NEAR(p.mv.pos[2], z0 + 18.f, 0.5f);
    CHECK(!player::controlled(p));
    player::Input in;
    in.forward = -1.f;  // trying to walk back: no control in the air
    int frames = 0;
    while (p.flung && frames < 600) {
        player::update(p, in, 1.f / 60.f, f.world);
        ++frames;
    }
    std::printf("  landed after %.2f s at x %.0f\n", frames / 60.f, p.mv.pos[0]);
    CHECK(!p.flung);
    CHECK(p.mv.pos[0] > 150.f);
    CHECK(!player::controlled(p));  // getting up
    run(p, f, 1.1f, 1.f);
    CHECK(player::controlled(p));
}

constexpr int kKitSlot = 3;  // [Data] a kit's "bucket"

// v0.51.2 [Bin] the flashlight's placement (game/flashlight_aim.h).
flashlight::Input eye_at(float x, float z) {
    flashlight::Input in;
    in.eye = {{x, 0, z}, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}};  // looking along +X (right is -Y)
    return in;
}

TEST(the_flashlight_sits_beside_the_eye_in_the_open) {
    Floor f;
    flashlight::Aim aim;
    flashlight::Input in = eye_at(0, 64);
    in.weapon_slot = kKitSlot;  // not a gun: the eye, 5 right and 5 down
    const flashlight::Light l = aim.update(in, f.world);
    std::printf("  at (%.1f, %.1f, %.1f), near %.1f\n", l.pos[0], l.pos[1], l.pos[2], l.near_z);
    CHECK_NEAR(l.pos[0], 0.f, 0.01f);
    CHECK_NEAR(l.pos[1], -5.f, 0.01f);
    CHECK_NEAR(l.pos[2], 59.f, 0.01f);
    CHECK_NEAR(l.near_z, 4.f, 0.01f);
    CHECK_NEAR(l.fov, 53.f, 0.01f);
    CHECK_NEAR(l.far_z, 750.f, 0.01f);
    // A gun with its attachment: the attachment as it is.
    in.weapon_slot = 1;
    in.attachment = true;
    in.att = {{10, -3, 60}, {1, 0, 0}, {0, -1, 0}, {0, 0, 1}};
    const flashlight::Light g = aim.update(in, f.world);
    CHECK_NEAR(g.pos[0], 10.f, 0.01f);
    CHECK_NEAR(g.pos[1], -3.f, 0.01f);
    CHECK_NEAR(g.pos[2], 60.f, 0.01f);
}

TEST(the_flashlight_pulls_back_from_a_near_wall) {
    Floor f(box(3, 20, -256, 0, 64, 256, 256));  // a wall 20 units ahead
    flashlight::Aim aim;
    flashlight::Input in = eye_at(0, 64);
    in.weapon_slot = kKitSlot;
    flashlight::Light l{};
    for (int i = 0; i < 60; ++i) l = aim.update(in, f.world);
    // The beam (a 1.5 hull) stops 1.5 short of the wall, 18.5 away, inside the 32 cut-off: the
    // light settles 13.5 back, and the near plane moves out by 0.3 of that.
    std::printf("  pulled back %.2f, at x %.2f, near %.2f\n", aim.pull_back(), l.pos[0], l.near_z);
    CHECK_NEAR(aim.pull_back(), 32.f - 18.5f, 0.05f);
    CHECK_NEAR(l.pos[0], -(32.f - 18.5f), 0.05f);
    CHECK_NEAR(l.near_z, 4.f + 0.3f * (32.f - 18.5f), 0.02f);
    // Eased: one update moves 0.2 of the way.
    flashlight::Aim first;
    first.update(in, f.world);
    CHECK_NEAR(first.pull_back(), 0.2f * (32.f - 18.5f), 0.02f);
}

TEST_MAIN()
