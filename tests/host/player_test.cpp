// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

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
#include "game_modes.h"
#include "tuning.h"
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
    d.common = true;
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

// v0.66.6 [Bin] 0x10411ec1: a running common pushes a survivor aside: the new velocity points where the old one and
// the push together do; as fast as their sum, but no faster than 220, and never slower than it went.
TEST(a_push_aside_never_slows_and_stops_at_220) {
    player::Player p;
    auto speed = [&] { return std::sqrt(p.mv.vel[0] * p.mv.vel[0] + p.mv.vel[1] * p.mv.vel[1] + p.mv.vel[2] * p.mv.vel[2]); };
    const float a[3] = {0, 300, 100};
    player::run_aside(p, a);  // from a stand
    CHECK_NEAR(speed(), 220.f, 0.01f);
    CHECK_NEAR(p.mv.vel[1] / p.mv.vel[2], 3.f, 0.001f);
    p.mv.vel[0] = 210.f, p.mv.vel[1] = p.mv.vel[2] = 0;
    const float back[3] = {-150, 0, 0};
    player::run_aside(p, back);  // against its way: the sum is 60 units a second, it keeps its 210
    CHECK_NEAR(p.mv.vel[0], 210.f, 0.01f);
    p.mv.vel[0] = 400.f;
    const float on[3] = {50, 0, 0};
    player::run_aside(p, on);
    CHECK_NEAR(p.mv.vel[0], 400.f, 0.01f);
    p.mv.vel[0] = 0;
    const float little[3] = {50, 0, 0};
    player::run_aside(p, little);
    CHECK_NEAR(p.mv.vel[0], 50.f, 0.01f);
}

TEST(spawn_full_health_runs_at_survivor_speed) {
    Floor f;
    player::Player p = fresh(f);
    CHECK_EQ(p.life, player::Life::Alive);
    CHECK_NEAR(p.health, 100.f, 1e-6f);
    CHECK(p.mv.on_ground);
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 220.f, 1.f);  // [Bin] 0x102c9a30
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

// [Bin] 0x1032a010. Until v0.66.1 a Tank's punch, a Witch's slash or a Charger's slam in the back did half.
TEST(only_a_commons_hit_is_scaled) {
    Floor f;
    player::Player p = fresh(f);
    dmg::Info special = claw(10, -50, 0);  // from behind
    special.common = false;
    CHECK_NEAR(player::take_damage(p, special).taken, 10.f, 1e-4f);
    p.sawing = true;
    CHECK_NEAR(player::take_damage(p, special).taken, 10.f, 1e-4f);
    CHECK_NEAR(player::take_damage(p, claw(10, 50, 0)).taken, 5.f, 1e-4f);   // a chainsaw cutting
    CHECK_NEAR(player::take_damage(p, claw(10, -50, 0)).taken, 2.5f, 1e-4f);  // and from behind
    p.sawing = false;
    p.difficulty = tune::Difficulty::Easy;
    player::take_damage(p, claw(200, 50, 0));
    CHECK_EQ(p.life, player::Life::Incapacitated);
    CHECK_NEAR(player::take_damage(p, claw(10, -50, 0)).taken, 1.f, 1e-4f);  // down: the difficulty's share alone
    CHECK_NEAR(player::take_damage(p, special).taken, 10.f, 1e-4f);
}

// [Bin] 0x10331ae0. Until v0.66.1 a special's hit slowed too: whoever stood in acid could hardly leave it.
TEST(commons_and_teammates_slow_a_survivor_and_specials_do_not) {
    Floor f;
    player::Player p = fresh(f);
    p.health = 1000;
    dmg::Info special = claw(1, 50, 0), mate = claw(1, 50, 0), fall;
    special.common = mate.common = false;
    mate.attacker = dmg::Attacker::Survivor;
    fall.amount = 1;
    fall.type = dmg::kFall;
    player::take_damage(p, special);
    CHECK_NEAR(p.slowed, 1.f, 1e-6f);
    player::take_damage(p, claw(1, 50, 0));
    CHECK_NEAR(p.slowed, 0.25f, 1e-6f);
    player::take_damage(p, special);  // and gives the speed back
    CHECK_NEAR(p.slowed, 1.f, 1e-6f);
    player::take_damage(p, mate);
    CHECK_NEAR(p.slowed, 0.25f, 1e-6f);
    player::take_damage(p, fall);
    CHECK_NEAR(p.slowed, 1.f, 1e-6f);
    p.held_by = held::Pin::Ride;  // nor under a Jockey
    player::take_damage(p, claw(1, 50, 0));
    CHECK_NEAR(p.slowed, 1.f, 1e-6f);
    p.held_by = held::Pin::None;
    p.keeps_pace = true;  // nor a bot in a gauntlet
    player::take_damage(p, claw(1, 50, 0));
    CHECK_NEAR(p.slowed, 1.f, 1e-6f);
}

TEST(acid_goes_by_the_age_of_its_pool) {
    using D = tune::Difficulty;
    const float want[][2] = {{0, 0}, {1, 2.5f}, {2, 10}, {2.5f, 15}, {3, 20}, {4, 30}, {4.5f, 30}, {5, 30}, {6, 20}, {6.5f, 13.5f}};
    for (const auto& w : want) CHECK_NEAR(tune::acid_dps(w[0], D::Normal), w[1], 1e-3f);
    CHECK_NEAR(tune::acid_dps(3.f, D::Easy), 10.f, 1e-3f);    // half of the whole second's 20 ...
    CHECK_NEAR(tune::acid_dps(3.5f, D::Easy), 15.f, 1e-3f);   // ... and all of what is on the way to 30
    float all = 0;
    for (int k = 1; k <= 35; ++k) all += tune::acid_dps(static_cast<float>(k) * tune::kAcidTick, D::Normal) * tune::kAcidTick;
    std::printf("    a whole pool, stood in from beginning to end: %.0f health\n", all);
    CHECK(all > 110 && all < 125);
}

TEST(acid_spares_bots_the_downed_and_those_commons_maul) {
    Floor f;
    dmg::Info acid;
    acid.amount = 4;
    acid.type = dmg::kAcid;
    acid.attacker = dmg::Attacker::Infected;
    player::Player p = fresh(f);
    p.health = 1000;
    CHECK_NEAR(player::take_damage(p, acid).taken, 4.f, 1e-5f);
    p.bot = true;
    CHECK_NEAR(player::take_damage(p, acid).taken, 2.f, 1e-5f);
    p.bot = false;
    for (const held::Pin by : {held::Pin::Pounce, held::Pin::Pound, held::Pin::Ride}) {
        p.held_by = by;
        CHECK_NEAR(player::take_damage(p, acid).taken, by == held::Pin::Ride ? 4.f : 1.f, 1e-5f);
    }
    p.held_by = held::Pin::None;
    // Commons took 45 in the last 10 s, 4.5 a second: three quarters of Normal's 6.
    for (int k = 0; k < 3; ++k) player::take_damage(p, claw(15, 50, 0));
    run(p, f, 0.1f);
    CHECK_NEAR(p.common_dps, 4.5f, 1e-4f);
    CHECK_NEAR(player::take_damage(p, acid).taken, 4.f * (1.f - 0.25f * 1.3f), 1e-4f);
    for (int k = 0; k < 3; ++k) player::take_damage(p, claw(15, 50, 0));
    run(p, f, 0.1f);
    CHECK_NEAR(player::take_damage(p, acid).taken, 4.f * 0.35f, 1e-4f);  // never less than that share ...
    acid.amount = 2;
    CHECK_NEAR(player::take_damage(p, acid).taken, 1.f, 1e-5f);  // ... nor than 1
    run(p, f, 10.f);
    CHECK_NEAR(p.common_dps, 0.f, 1e-6f);
    CHECK_NEAR(player::take_damage(p, acid).taken, 2.f, 1e-5f);
    player::take_damage(p, claw(2000, 50, 0));
    CHECK_EQ(p.life, player::Life::Incapacitated);
    CHECK_NEAR(player::take_damage(p, acid).taken, 1.f, 1e-5f);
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

// v0.65.0 the game's own top speeds ([Bin] 0x102c9a30).
TEST(running_speeds_and_the_slow_down_of_a_hit) {
    Floor f;
    player::Player p = fresh(f);
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 220.f, 1.f);
    p.health = 39;
    CHECK(player::limping(p));
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 150.f, 1.f);
    p.health = 1;  // put on its feet, and the temporary health is gone
    CHECK_NEAR(player::current_max_speed(p), 150.f, 1e-3f);
    p.fading = true;
    CHECK_NEAR(player::current_max_speed(p), 85.f, 1e-3f);
    p.temp_health = 5;
    CHECK_NEAR(player::current_max_speed(p), 150.f, 1e-3f);
    player::use_pills(p, true);
    CHECK_NEAR(p.temp_health, 30.f, 1e-3f);
    CHECK_NEAR(player::current_max_speed(p), 260.f, 1e-3f);
    player::take_damage(p, claw(1, 50, 0));  // adrenaline: not slowed
    CHECK_NEAR(player::current_max_speed(p), 260.f, 1e-3f);
    run(p, f, 15.1f);
    CHECK(player::current_max_speed(p) < 200.f);
    p.mv.pos[0] = p.mv.pos[1] = 0;  // the floor ends
    player::use_kit(p);
    CHECK_NEAR(p.health, 80.f, 1e-3f);  // 1 and 0.8 of the 99 missing
    CHECK_NEAR(p.temp_health, 0.f, 1e-3f);
    CHECK(!p.fading);
    p.health = 100;
    run(p, f, 2.f, 1.f);
    CHECK_NEAR(speed(p), 220.f, 1.f);
    player::take_damage(p, claw(1, 50, 0));
    CHECK_NEAR(player::current_max_speed(p), 220.f * 0.25f, 1e-3f);  // survivor_damage_speed_factor
    run(p, f, 0.6f, 1.f);
    CHECK_NEAR(player::current_max_speed(p), 220.f * 0.45f, 2.f);  // and a third more each second
    run(p, f, 1.8f, 1.f);
    CHECK_NEAR(player::current_max_speed(p), 220.f, 1e-3f);
    player::take_damage(p, claw(1, 50, 0));
    dmg::Info fall;
    fall.amount = 1;
    fall.type = dmg::kFall;
    fall.attacker = dmg::Attacker::World;
    player::take_damage(p, fall);  // anything else that hurts gives the speed back
    CHECK_NEAR(player::current_max_speed(p), 220.f, 1e-3f);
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
    run(p, f, 9.5f);
    CHECK_NEAR(p.incap_health, 270.f, 0.1f);  // v0.65.0 [Bin] 3 once a second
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
    fall.amount = 200;  // [Bin] survivor_incap_max_fall_damage and more
    CHECK(player::take_damage(q, fall).died);
}

// v0.65.0 [Bin] landing at 560 units/s costs nothing, at 720 everything, by the square between.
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
    const auto mid = drop(280);   // about 670 units/s: ((670 - 560) / 160) squared
    std::printf("  280 unit fall: %.1f damage, health %.0f\n", mid.first, mid.second.health);
    CHECK(mid.first > 40 && mid.first < 55);
    const auto down = drop(360);  // about 760 units/s, 155: more than its health, less than 200
    CHECK(down.second.life == player::Life::Incapacitated);
    const auto high = drop(420);  // about 820 units/s, 264: over survivor_incap_max_fall_damage, dead
    CHECK(high.second.life == player::Life::Dead);
    CHECK_NEAR(ledge::fall_damage(560.f), 0.f, 1e-4f);
    CHECK_NEAR(ledge::fall_damage(640.f), 25.f, 1e-3f);
    CHECK_NEAR(ledge::fall_damage(720.f), 100.f, 1e-3f);
    CHECK_NEAR(ledge::fall_damage(800.f), 225.f, 1e-3f);
}

// ---- v0.65.0 hanging from ledges ([Bin] docs/SPEC_ledges.md) --------------------------------

// A roof 600 up, its east edge at x = 0, walked off (or jumped off) by a survivor.
struct Roof {
    Floor f;
    player::Player p;
    ledge::Env env;
    explicit Roof(float height = 600, const std::string& more = "")
        : f(box(3, -512, -512, height - 40, 0, 512, height) + more) {
        const float at[3] = {-40, 0, height + 1};
        player::spawn(p, at, 0.f, f.world);
    }
    player::Input in() {
        player::Input i;
        i.ledges = &env;
        i.standing = env.standing;
        return i;
    }
    // Walks east until it hangs, lies or stands on the floor below.
    void off(bool jump_held = false) {
        player::Input i = in();
        i.forward = 1;
        for (int k = 0; k < 600; ++k) {
            i.jump_held = jump_held && !p.mv.on_ground;
            player::update(p, i, 1.f / 60.f, f.world);
            if (p.hang.on || p.life != player::Life::Alive || (p.mv.on_ground && p.mv.pos[2] < 40.f)) return;
        }
    }
    void wait(float seconds, player::Input i) {
        for (float t = 0; t < seconds; t += 1.f / 60.f) player::update(p, i, 1.f / 60.f, f.world);
    }
};

TEST(ledge_grabbed_on_a_deadly_drop) {
    Roof r;
    r.off();
    CHECK(r.p.hang.on);
    CHECK_EQ(r.p.life, player::Life::Incapacitated);
    CHECK_NEAR(r.p.incap_health, 300.f, 1e-3f);
    CHECK_EQ(r.p.incap_count, 0);
    CHECK_NEAR(r.p.hang.health, 100.f, 1e-3f);
    const ledge::Hold& h = r.p.hang.hold;
    std::printf("  hangs at %.1f %.1f %.1f, stands at %.1f %.1f %.1f\n", h.hang[0], h.hang[1], h.hang[2], h.stand[0], h.stand[1], h.stand[2]);
    CHECK_NEAR(h.hang[0], 16.f, 0.2f);             // its hull against the wall
    CHECK_NEAR(h.hang[2], 600.f - 71.f, 0.2f);     // the top of its head at the edge
    CHECK_NEAR(h.stand[2], 600.f, 0.2f);
    CHECK(h.stand[0] < -12.f && h.stand[0] > -18.f);  // 32 over the edge
    CHECK_NEAR(h.normal[0], 1.f, 1e-3f);
    CHECK_NEAR(player::hang_yaw(r.p), 180.f, 1e-2f);  // facing the wall
    CHECK_NEAR(player::eye_height(r.p), 85.f, 1e-3f);
    CHECK_NEAR(player::view_roll(r.p), 0.f, 1e-3f);
    r.wait(1.1f, r.in());
    for (int k = 0; k < 3; ++k) CHECK_NEAR(r.p.mv.pos[k], h.hang[k], 1e-3f);
    // Hitting a hanging one takes its strength, not its own health.
    player::take_damage(r.p, claw(10, 50, 0));
    CHECK_NEAR(r.p.incap_health, 287.f, 0.1f);
    CHECK_NEAR(r.p.hang.health, 100.f, 1e-3f);
}

TEST(ledge_not_grabbed_when_the_game_would_not) {
    {
        Roof r(280);  // a drop that costs about half its health
        r.off();
        CHECK(!r.p.hang.on);
        CHECK_EQ(r.p.life, player::Life::Alive);
        CHECK(r.p.health < 70.f && r.p.health > 35.f);
    }
    {
        Roof r;  // the last one on their feet
        r.env.standing = 1;
        r.off();
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
    {
        Roof r;  // jump held
        r.off(true);
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
    {
        Roof r;  // held by a special, or with both hands busy
        r.env.able = false;
        r.off();
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
    {
        Roof r;  // the map said no (DisableLedgeHang)
        r.env.enabled = false;
        r.off();
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
    {
        Roof r;  // thrown clear of the edge
        r.p.mv.vel[0] = 600;
        r.p.mv.vel[2] = 250;
        r.p.mv.on_ground = false;
        r.p.flung = true;
        for (int k = 0; k < 600 && r.p.life == player::Life::Alive; ++k) player::update(r.p, r.in(), 1.f / 60.f, r.f.world);
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
    {
        Roof r;  // nobody tells it of edges: a bare fall
        player::Input i;
        i.forward = 1;
        for (int k = 0; k < 600 && r.p.life == player::Life::Alive; ++k) player::update(r.p, i, 1.f / 60.f, r.f.world);
        CHECK_EQ(r.p.life, player::Life::Dead);
    }
}

TEST(ledge_strength_drains_and_it_falls_to_its_death) {
    Roof r;
    r.off();
    r.wait(10.5f, r.in());
    CHECK_NEAR(r.p.incap_health, 270.f, 0.1f);  // 3 a second
    player::Input i = r.in();
    i.standing = 0;
    r.wait(5.2f, i);
    CHECK_NEAR(r.p.incap_health, 210.f, 12.1f);  // 12 with nobody left standing
    const float left = r.p.incap_health;
    i.standing = 2;
    i.helped = true;
    r.wait(4.f, i);
    CHECK_NEAR(r.p.incap_health, left, 1e-3f);  // none while it is being pulled up
    i.helped = false;
    bool slipped = false;
    for (int k = 0; k < 60 * 120 && r.p.life != player::Life::Dead; ++k) {
        player::update(r.p, i, 1.f / 60.f, r.f.world);
        if (r.p.hang.did == player::Hang::Did::Slipped) {
            slipped = true;
            CHECK_EQ(r.p.life, player::Life::Alive);
            CHECK_NEAR(r.p.health, 1.f, 1e-3f);
            CHECK(r.p.hang.falling);
        }
    }
    CHECK(slipped);
    CHECK_EQ(r.p.life, player::Life::Dead);
    CHECK(r.p.mv.pos[2] < 5.f);  // on the ground below
}

TEST(ledge_pulled_up_with_what_strength_it_had) {
    auto up = [](float strength, float health, float temp) {
        Roof r;
        r.p.health = health;
        r.p.temp_health = temp + 0.4f;
        r.off();
        CHECK(r.p.hang.on);
        r.p.incap_health = strength;
        player::Input i = r.in();
        i.helped = true;
        static const float kEnd[3] = {38, 6, 70};  // [Data] the end of GetUpFrom_Ledge
        i.climb = kEnd;
        player::update(r.p, i, 1.f / 60.f, r.f.world);
        player::revive(r.p, &r.f.world);
        CHECK(!r.p.hang.on);
        CHECK_EQ(r.p.life, player::Life::Alive);
        const player::Player at_once = r.p;
        r.wait(0.5f, r.in());
        CHECK(r.p.mv.on_ground);
        CHECK(r.p.mv.pos[2] >= 600.f && r.p.mv.pos[2] < 602.1f);  // [SDK] the ground is within 2 units
        CHECK(r.p.mv.pos[0] < 0.f);
        CHECK(!r.p.mv.ducked);
        return at_once;
    };
    const player::Player a = up(150, 80, 20);  // half of 100 left
    CHECK_NEAR(a.health, 50.f, 1e-3f);
    CHECK_NEAR(a.temp_health, 0.f, 1e-3f);
    const player::Player b = up(290, 80, 20);  // 96 left: the temporary health pays
    CHECK_NEAR(b.health, 80.f, 1e-3f);
    CHECK_NEAR(b.temp_health, 16.f, 1e-3f);
    const player::Player c = up(5, 50, 0);  // next to nothing: as from being down
    CHECK_NEAR(c.health, 1.f, 1e-3f);
    CHECK_NEAR(c.temp_health, 30.f, 1e-3f);
}

TEST(ledge_steps_down_when_a_floor_comes_within_reach) {
    Roof r;
    ledge::Hold h;
    h.hang[0] = 16.03f, h.hang[2] = 90;  // 90 above the floor
    h.normal[0] = 1;
    r.p.health = 63;
    r.p.temp_health = 12;
    player::start_hanging(r.p, h);
    r.wait(2.8f, r.in());
    CHECK(r.p.hang.on);
    r.wait(0.4f, r.in());
    CHECK(!r.p.hang.on);
    CHECK_EQ(r.p.life, player::Life::Alive);
    CHECK_NEAR(r.p.health, 63.f, 1e-3f);
    CHECK(r.p.temp_health > 11.f && r.p.temp_health <= 12.f);
}

TEST(ladder_caught_in_a_fall) {
    // [Data] a ladder is a brush model; here a world brush stands in for it (model 0 the world's).
    Roof r;
    CHECK_NEAR(ledge::falling_to(r.p.mv, r.p.mp, r.f.world), 0.f, 1e-3f);  // on the roof
    move::State s = r.p.mv;
    s.on_ground = false;
    s.pos[0] = 40;
    s.pos[2] = 500;
    const float far = ledge::falling_to(s, r.p.mp, r.f.world);
    s.pos[2] = 60;
    const float near = ledge::falling_to(s, r.p.mp, r.f.world);
    std::printf("  falling from 500: %.0f damage expected, from 60: %.0f\n", far, near);
    CHECK(far > 200.f);
    CHECK_NEAR(near, 0.f, 1e-3f);
}

// [Bin] nothing but a fall hurts one just lifted, for 2 s.
TEST(just_lifted_it_cannot_be_hurt) {
    Floor f;
    player::Player p = fresh(f);
    CHECK(player::take_damage(p, claw(200, 50, 0)).went_down);
    player::revive(p, &f.world);
    CHECK_EQ(p.life, player::Life::Alive);
    CHECK_NEAR(player::take_damage(p, claw(10, 50, 0)).taken, 0.f, 1e-6f);
    dmg::Info fall;
    fall.type = dmg::kFall;
    fall.amount = 5;
    CHECK_NEAR(player::take_damage(p, fall).taken, 5.f, 1e-6f);
    run(p, f, 2.1f);
    CHECK_NEAR(player::take_damage(p, claw(10, 50, 0)).taken, 10.f, 1e-6f);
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

// v0.66.1 what a Charger leaves of a survivor ([Bin] game/held.h).
TEST(a_charger_throws_a_survivor_aside) {
    Floor f;
    player::Player p = fresh(f);
    const float l = std::sqrt(1.81f), dir[3] = {1 / l, 0, 0.9f / l};
    player::hurl(p, dir, 800.f, held::Rise::ChargerThrown, 2.83f, f.world);
    CHECK(p.flung && !player::controlled(p));
    CHECK_NEAR(p.seen_from_outside, 3.f, 1e-4f);
    CHECK_NEAR(p.mv.vel[2], 800.f * 0.9f / l, 0.5f);
    CHECK_EQ(std::strcmp(held::clip(p.rise, p.flung, p.rise_t), "ACT_TERROR_HIT_BY_CHARGER"), 0);
    run(p, f, 0.5f, 0.f);
    CHECK(p.flung);
    CHECK_EQ(std::strcmp(held::clip(p.rise, p.flung, p.rise_t), "ACT_TERROR_IDLE_FALL_FROM_CHARGERHIT"), 0);
    for (int i = 0; i < 600 && p.flung; ++i) run(p, f, 1.f / 60.f, 0.f);
    CHECK(!p.flung && !player::controlled(p));
    CHECK_EQ(std::strcmp(held::clip(p.rise, p.flung, p.rise_t), "ACT_TERROR_CHARGERHIT_LAND_SLOW"), 0);
    run(p, f, 2.9f, 0.f);
    CHECK(player::controlled(p));
}

TEST(a_survivor_let_go_of_is_safe_for_two_seconds_but_not_after_a_carry) {
    Floor f;
    using P = held::Pin;
    P was = P::None;
    for (P pin : {P::Pounce, P::Ride, P::Choke, P::Pound, P::Carry}) {
        player::Player p = fresh(f);
        CHECK(!player::note_hold(p, pin, &was));
        CHECK(!player::note_hold(p, pin, &was));
        CHECK(player::note_hold(p, P::None, &was) && was == pin);
        CHECK(!player::note_hold(p, P::None, &was));  // told once
        dmg::Info d;
        d.amount = 10;
        d.type = dmg::kSlash;
        const float taken = player::take_damage(p, d).taken;
        CHECK_EQ(taken > 0, pin == P::Carry);
        d.type = dmg::kFall;
        CHECK(player::take_damage(p, d).taken > 0);
    }
    // A slam keeps it down from the carry until the pounding, which has clips of its own.
    player::Player p = fresh(f);
    player::note_hold(p, P::Carry, &was);
    player::lie(p, held::Rise::SlammedGround, 3.97f);
    CHECK(!player::note_hold(p, P::Slam, &was) && !player::controlled(p) && held::slammed(p.rise));
    CHECK(!player::note_hold(p, P::Pound, &was) && player::controlled(p) && p.rise == held::Rise::None);
}

TEST(a_long_drop_in_a_chargers_grip_puts_the_survivor_down) {
    Floor f;
    player::Player p = fresh(f);
    dmg::Info d;
    d.amount = 10;
    d.type = dmg::kClub | dmg::kDowns;
    CHECK(player::take_damage(p, d).went_down);
}

TEST(a_held_survivor_is_drawn_to_the_same_spot) {
    const float at[3] = {100, 50, 0};
    float a[3] = {60, 50, 4}, b[3] = {60, 50, 4};
    for (int i = 0; i < 6; ++i) held::draw_in(held::Pin::Carry, (i + 1) / 30.f, at, 1.f / 30.f, a);
    for (int k = 0; k < 3; ++k) CHECK_NEAR(a[k], at[k], 1e-3f);  // there within 0.2 s
    held::draw_in(held::Pin::Pound, 0, at, 1.f / 30.f, b);
    CHECK_NEAR(b[0], 100.f - 40.f * 0.8f, 1e-3f);
    float c[3] = {60, 50, 4};  // the same way whatever the frame rate
    held::draw_in(held::Pin::Pound, 0, at, 1.f / 60.f, c);
    held::draw_in(held::Pin::Pound, 0, at, 1.f / 60.f, c);
    CHECK_NEAR(c[0], b[0], 1e-3f);
}

TEST(a_stumble_goes_by_how_the_push_lies_to_the_way_it_faces) {
    auto is = [](float to, float yaw, const char* way) { return std::strcmp(held::stumble_clip(to, yaw), way) == 0; };
    CHECK(is(90, 90, "ACT_TERROR_SHOVED_FORWARD") && is(-90, 90, "ACT_TERROR_SHOVED_BACKWARD"));
    CHECK(is(180, 90, "ACT_TERROR_SHOVED_LEFTWARD") && is(0, 90, "ACT_TERROR_SHOVED_RIGHTWARD"));
    CHECK(is(350, 10, "ACT_TERROR_SHOVED_FORWARD") && is(-170, 170, "ACT_TERROR_SHOVED_FORWARD"));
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

// v0.56.0 [Bin] the Witch's hit that would put a survivor down kills on Expert; with
// z_witch_always_kills (realism) any of her hits kills, except on Easy.
TEST(witch_kills_on_expert_and_with_the_realism_convar) {
    Floor f;
    dmg::Info w = claw(30, 50, 0);
    w.from_witch = true;
    player::Player p = fresh(f);
    p.difficulty = tune::Difficulty::Normal;
    player::take_damage(p, w);
    CHECK(p.life == player::Life::Alive);  // Normal: her hit only hurts
    player::take_damage(p, claw(200, 50, 0));
    CHECK(p.life == player::Life::Incapacitated);
    p = fresh(f);
    p.difficulty = tune::Difficulty::Impossible;
    w.amount = 200;
    player::take_damage(p, w);
    CHECK(p.life == player::Life::Dead);  // Expert: no going down
    p = fresh(f);
    p.difficulty = tune::Difficulty::Normal;
    p.witch_always_kills = true;
    w.amount = 30;
    CHECK(player::take_damage(p, w).died && p.life == player::Life::Dead);  // realism: any hit
    p = fresh(f);
    p.difficulty = tune::Difficulty::Easy;
    p.witch_always_kills = true;
    player::take_damage(p, w);
    CHECK(p.life == player::Life::Alive);  // not on Easy
}

// v0.56.0 [Bin] z_throttle_hit_interval_<difficulty>: a survivor takes a common's hit at most
// once per interval; survivor_burn_factor_<difficulty> scales fire on survivors.
TEST(mob_hits_are_spaced_and_fire_follows_the_difficulty) {
    Floor f;
    player::Player p = fresh(f);
    p.difficulty = tune::Difficulty::Normal;
    CHECK(player::mob_hit_allowed(p));
    CHECK(!player::mob_hit_allowed(p));
    run(p, f, 0.2f);
    CHECK(!player::mob_hit_allowed(p));
    run(p, f, 0.15f);
    CHECK(player::mob_hit_allowed(p));  // 0.33 s on Normal
    CHECK_NEAR(tune::mob_hit_interval(tune::Difficulty::Impossible), 1.f, 1e-6f);
    dmg::Info fire;
    fire.amount = 10;
    fire.type = dmg::kBurn;
    fire.attacker = dmg::Attacker::World;
    p = fresh(f);
    p.difficulty = tune::Difficulty::Hard;
    CHECK_NEAR(player::take_damage(p, fire).taken, 4.f, 1e-4f);  // 0.4 on Advanced
    p = fresh(f);
    p.difficulty = tune::Difficulty::Impossible;
    CHECK_NEAR(player::take_damage(p, fire).taken, 10.f, 1e-4f);
}

// v0.56.0 realism's non-head factor: the next difficulty's, times 0.5.
TEST(realism_non_head_factor_uses_the_next_difficulty) {
    CHECK_NEAR(tune::non_head_damage_factor(tune::Difficulty::Normal), 1.f, 1e-6f);
    CHECK_NEAR(tune::non_head_damage_factor(tune::Difficulty::Normal, true, 0.5f), 0.375f, 1e-6f);
    CHECK_NEAR(tune::non_head_damage_factor(tune::Difficulty::Easy, true, 0.5f), 0.5f, 1e-6f);
    CHECK_NEAR(tune::non_head_damage_factor(tune::Difficulty::Impossible, true, 0.5f), 0.25f, 1e-6f);
}

// v0.56.0 the mode table, in the shape of the game's scripts/gamemodes.txt.
TEST(mode_table_answers_the_games_mode_questions) {
    const char text[] = R"KV("GameModes"
{
	"coop"
	{
		"base"		"coop"
		"maxplayers"	"4"
		"x360presence:"
		{
			"network:offline"	"11"
		}
		"hasdifficulty"		"1"
	}
	"realism"
	{
		"base"		"realism"
		"maxplayers"    "4"	// a comment
		"hasdifficulty"		"1"
		convar
		{
			sv_disable_glow_faritems 1
			z_non_head_damage_factor_multiplier 0.5
		}
	}
	"survival"
	{
		"base"		"survival"
		"singlechapter"		"1"
		convar { "director_convert_pills" 0 }
	}
	"mutationX"
	{
		"base"		"survival"
		"maxplayers"	"1"
		convar { 360_only 1  z_example 2 }
	}
	"versusX"
	{
		"base"		"versus"
		"playercontrolledzombies"	"1"
		"hidden"	"1"
	}
}
)KV";
    modes::Table t;
    CHECK(t.load(text, sizeof text - 1));
    CHECK(t.size() == 5);
    CHECK(t.is_coop("coop") && t.is_coop("REALISM") && t.is_realism("realism") && !t.is_realism("coop"));
    CHECK(!t.is_coop("nonsense") && !t.find("nonsense"));
    const auto rc = t.convars("realism");
    CHECK(rc.size() == 2 && rc[0].first == "sv_disable_glow_faritems" && rc[1].second == "0.5");
    CHECK(t.find("realism")->has_difficulty && t.find("realism")->maxplayers == 4);
    // The base mode's convars first, then the mode's own; "360_" keys left out.
    const auto mc = t.convars("mutationX");
    CHECK(mc.size() == 2 && mc[0].first == "director_convert_pills" && mc[1].first == "z_example");
    CHECK(t.single_player("mutationX") && !t.single_player("coop"));
    CHECK(t.single_chapter("survival") && t.single_chapter("mutationX") && !t.single_chapter("coop"));
    CHECK(t.is_survival("mutationX") && t.is_versus("versusX") && t.player_controlled_zombies("versusX"));
    CHECK(!t.single_chapter("versusX"));  // its base "versus" is not in this table
    CHECK(t.find("versusX")->hidden && !t.find("mutationX")->hidden);  // v0.57.1
    CHECK(t.all().size() == 5 && t.all()[3].name == "mutationX");
}

// v0.56.1 [Bin] the buckshot bonus: 5x at the muzzle, falling with the square, none past 100.
TEST(shotgun_bonus_falls_off_to_100_units) {
    CHECK_NEAR(tune::shotgun_bonus(0.f), 5.f, 1e-5f);
    CHECK_NEAR(tune::shotgun_bonus(50.f), 2.f, 1e-5f);
    CHECK_NEAR(tune::shotgun_bonus(100.f), 1.f, 1e-5f);
    CHECK_NEAR(tune::shotgun_bonus(250.f), 1.f, 1e-5f);
}

// v0.62.8 [Bin] survivors get past each other: a bot never pushes a player, a bot steps sideways.
TEST(teammates_step_aside_and_bots_never_push_a_player) {
    Floor f;
    player::Player p;
    const float at[3] = {0, 0, 1};
    player::spawn(p, at, 0, f.world);
    const float other[3] = {20, 2, p.mv.pos[2]}, far[3] = {40, 0, p.mv.pos[2]};
    const float h = move::hull_height(p.mv, p.mp);
    player::Mate bot{other, h, true}, human{other, h, false}, away{far, h, false};
    player::Input in;
    in.forward = 1;
    player::avoid_teammates(p, false, &bot, 1, f.world, &in);
    CHECK(in.forward == 1.f && in.right == 0.f);  // a player walks through a bot
    player::avoid_teammates(p, false, &away, 1, f.world, &in);
    CHECK(in.right == 0.f);  // not touching
    // Another player to the left of the way: shoved right, still going forward.
    p.mv.vel[0] = 200;
    player::avoid_teammates(p, false, &human, 1, f.world, &in);
    CHECK(in.right > 0.1f && in.forward > 0.5f);
    CHECK(in.forward * in.forward + in.right * in.right < 1.001f);
    // A standing bot makes way sideways to where it looks.
    p.mv.vel[0] = p.mv.vel[1] = 0;
    player::Input still;
    player::avoid_teammates(p, true, &human, 1, f.world, &still);
    CHECK(still.right > 0.5f && fabsf(still.forward) < 1e-3f);
}

// v0.66.0 [Bin] docs/SPEC_director.md section 1: what a survivor reports to the director.
TEST(what_wears_a_survivor_down) {
    coll::World w;
    player::Player p;
    auto fresh = [&] {
        p = player::Player();
        p.health = 100;
        p.felt = stress::Felt();
    };
    auto hit = [&](float amount, dmg::Attacker by, uint32_t type) {
        dmg::Info d;
        d.amount = amount;
        d.attacker = by;
        d.type = type;
        player::take_damage(p, d);
        return p.felt.take();
    };
    fresh();
    CHECK_NEAR(hit(10, dmg::Attacker::Infected, dmg::kSlash).raise, stress::share(2) * stress::kFactor, 1e-6f);
    CHECK_NEAR(hit(30, dmg::Attacker::Infected, dmg::kSlash).raise, stress::share(3) * stress::kFactor, 1e-6f);
    fresh();
    CHECK(!hit(30, dmg::Attacker::World, dmg::kFall).any());         // a fall: the ground's doing
    CHECK(hit(5, dmg::Attacker::World, dmg::kBurn).raise > 0);        // fire counts
    CHECK(hit(5, dmg::Attacker::World, dmg::kShock).raise > 0);       // so does electricity
    CHECK(!hit(5, dmg::Attacker::Survivor, dmg::kBullet).any());     // a teammate's shot does not
    fresh();
    CHECK(hit(200, dmg::Attacker::Infected, dmg::kSlash).full);       // the first time down: to the top
    CHECK(p.life == player::Life::Incapacitated);
    fresh();
    p.incap_count = 1;
    const stress::Felt second = hit(200, dmg::Attacker::Infected, dmg::kSlash);
    CHECK(!second.full);
    CHECK_NEAR(second.raise, (stress::share(4) + stress::share(4)) * stress::kFactor, 1e-6f);  // the hit, then going down
    // Put down by a teammate: only with an enemy about.
    fresh();
    CHECK(!hit(200, dmg::Attacker::Survivor, dmg::kBullet).any());
    fresh();
    p.enemy_seen_ago = 4.f;
    CHECK(hit(200, dmg::Attacker::Survivor, dmg::kBullet).full);
    // Bleeding holds it, a second at a time.
    fresh();
    hit(200, dmg::Attacker::Infected, dmg::kSlash);
    player::Input in;
    for (int k = 0; k < 40; ++k) player::update(p, in, 1.f / 30.f, w);
    const stress::Felt bleed = p.felt.take();
    CHECK(bleed.raise == 0 && !bleed.full);
    CHECK_NEAR(bleed.hold, stress::kBleedHold, 1e-6f);
}

// v1.0.0 [Bin] "+lookspin": half a turn in 0.35 s, the way the last turn went; the stick waits.
TEST(the_quick_turn_is_half_a_turn) {
    Floor f;
    for (int way : {1, -1}) {
        player::Player p = fresh(f);
        p.yaw = 90;
        player::Input in;
        in.look_x = way * 0.5f;
        player::update(p, in, 0.1f, f.world);  // the stick: to the right for +
        const float from = p.yaw;  // (below: every step is added up from here)
        CHECK_NEAR(from, 90.f - way * 7.5f, 1e-3f);
        in.turn_around = true;
        player::update(p, in, 1.f / 60, f.world);
        in.turn_around = false;
        CHECK(p.spin_left > 0);
        float turned = 0, was = from;
        for (int i = 0; i < 60 && p.spin_left > 0; ++i) {
            player::update(p, in, 1.f / 60, f.world);
            turned += std::remainder(p.yaw - was, 360.f);
            was = p.yaw;
        }
        CHECK_NEAR(turned, way > 0 ? -180.f : 180.f, 0.01f);  // the first step is in it: from the angle before
        in.look_x = 0;
        player::update(p, in, 0.1f, f.world);
        CHECK_NEAR(p.yaw, was, 1e-4f);
    }
}

// v1.0.6 the last life ([Bin] +0x2e6c): it begins when somebody is helped up with the count reached, its heart is heard until a
// kit ends it, and going down then is the end.
TEST(the_last_life) {
    Roof r;
    player::Player p;
    const float at[3] = {0, 0, 0};
    player::spawn(p, at, 0.f, r.f.world);
    CHECK(!player::last_life(p) && !player::heart_beats(p));
    dmg::Info hit;
    hit.amount = 200.f;
    for (int n = 1; n <= 2; ++n) {
        player::take_damage(p, hit);
        CHECK(p.life == player::Life::Incapacitated);
        CHECK(!player::heart_beats(p));
        player::revive(p, &r.f.world, nullptr);
        p.safe_for = 0;  // the moment in which nothing hurts who was just helped up
        CHECK(p.life == player::Life::Alive);
        CHECK_EQ(p.incap_count, n);
        CHECK_EQ(player::last_life(p), n == 2);
        CHECK_EQ(player::heart_beats(p), n == 2);
    }
    player::Player q = p;
    player::take_damage(q, hit);
    CHECK(q.life == player::Life::Dead);
    CHECK(!player::heart_beats(q));
    player::use_kit(p);
    CHECK(!player::last_life(p) && !player::heart_beats(p));
    CHECK_EQ(p.incap_count, 0);
    player::take_damage(p, hit);
    CHECK(p.life == player::Life::Incapacitated);
}

// v1.0.6 [Data] cm_TempHealthOnly ([Bin] 0x1031d100): all their health is of the kind that fades.
TEST(only_health_that_fades) {
    Roof r;
    player::Player p;
    const float at[3] = {0, 0, 0};
    player::spawn(p, at, 0.f, r.f.world);
    player::fade(p);
    CHECK_NEAR(p.health, 1.f, 1e-3f);
    CHECK_NEAR(p.temp_health, 100.f, 1e-3f);
    CHECK(p.fading);
    p.temp_health = 30.f;
    player::soothe(p, 10.f);
    CHECK_NEAR(p.temp_health, 40.f, 1e-3f);
    player::soothe(p, 500.f);
    CHECK_NEAR(p.health + p.temp_health, 100.f, 1e-3f);
}

TEST_MAIN()
