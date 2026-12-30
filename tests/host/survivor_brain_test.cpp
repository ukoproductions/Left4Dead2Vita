// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: the survivor bots' judgement (source/game/survivor_brain.*) and where they back off to
// (source/game/retreat.*). The numbers are the game's ([Bin], docs/SPEC_survivor_bots.md).
#include <math.h>
#include <string.h>

#include <vector>

#include "retreat.h"
#include "survivor_brain.h"
#include "test.h"

using sbot::Foe;
using sbot::Heal;
using sbot::Hand;
using sbot::GunType;
using sbot::Save;
using sbot::Verdict;
using special::Class;

namespace {

sbot::Subject subject(int id = 0) {
    sbot::Subject s;
    s.id = id;
    return s;
}
// An infected `d` units along +X, facing the survivor at the origin (or away).
Foe foe(Class c, float d, Foe::Mood m = Foe::Angry, bool facing = true) {
    Foe f;
    f.cls = c;
    f.pos[0] = d;
    f.yaw = facing ? 180.f : 0.f;
    f.mood = m;
    return f;
}

// A 10 x 10 floor of 100-unit areas from (0,0) to (1000,1000), all joined to their neighbours.
struct Floor {
    static constexpr int kN = 10;
    vnavfmt::VnavHeader h{};
    std::vector<vnavfmt::VnavArea> areas;
    std::vector<vnavfmt::VnavConnection> conns;
    navm::NavMesh nav;
    explicit Floor(int wall_x = -1) {  // wall_x: this column of areas joins nothing
        areas.resize(kN * kN);
        for (int y = 0; y < kN; ++y)
            for (int x = 0; x < kN; ++x) {
                vnavfmt::VnavArea& a = areas[static_cast<size_t>(y * kN + x)];
                memset(&a, 0, sizeof a);
                a.x0 = x * 100.f, a.x1 = a.x0 + 100.f, a.y0 = y * 100.f, a.y1 = a.y0 + 100.f;
                a.nav_id = static_cast<uint32_t>(y * kN + x);
                a.conn_first = static_cast<uint32_t>(conns.size());
                auto join = [&](int bx, int by, uint32_t dir) {
                    if (bx < 0 || by < 0 || bx >= kN || by >= kN || bx == wall_x || x == wall_x) return;
                    conns.push_back({static_cast<uint32_t>(by * kN + bx), dir});
                };
                join(x, y - 1, 0), join(x + 1, y, 1), join(x, y + 1, 2), join(x - 1, y, 3);
                a.conn_count = static_cast<uint32_t>(conns.size()) - a.conn_first;
            }
        memcpy(h.magic, "VNAV", 4);
        h.version = vnavfmt::kVnavVersion;
        h.bounds_max[0] = h.bounds_max[1] = 1000.f;
        h.areas.count = static_cast<uint32_t>(areas.size());
        h.connections.count = static_cast<uint32_t>(conns.size());
        vnavfmt::VnavView v;
        v.header = &h;
        v.areas = areas.data();
        v.connections = conns.data();
        nav.init(v);
    }
};

}  // namespace

TEST(danger_now_by_class) {
    const sbot::Subject me = subject();
    sbot::Situation calm, tank;
    tank.tanks = 1;
    // A common: within 100, raging and facing the survivor; within 36 while a Tank is about.
    CHECK(sbot::dangerous_now(me, foe(Class::None, 90), calm) == Verdict::IfSeen);
    CHECK(sbot::dangerous_now(me, foe(Class::None, 110), calm) == Verdict::No);
    CHECK(sbot::dangerous_now(me, foe(Class::None, 90, Foe::Alert), calm) == Verdict::No);
    CHECK(sbot::dangerous_now(me, foe(Class::None, 90, Foe::Angry, false), calm) == Verdict::No);
    CHECK(sbot::dangerous_now(me, foe(Class::None, 90), tank) == Verdict::No);
    CHECK(sbot::dangerous_now(me, foe(Class::None, 30), tank) == Verdict::IfSeen);
    // The Smoker: a quarter past its tongue's reach while it can use it; else within 300.
    Foe s = foe(Class::Smoker, 900);
    CHECK(sbot::dangerous_now(me, s, calm) == Verdict::No);
    s.ready = true;
    CHECK(sbot::dangerous_now(me, s, calm) == Verdict::IfSeen);
    s.holds = 0;
    CHECK(sbot::dangerous_now(me, s, calm) == Verdict::Yes);
    s.holds = 2;  // someone else's problem
    CHECK(sbot::dangerous_now(me, s, calm) == Verdict::No);
    // The Boomer: twice its vomit's reach while it can vomit, else 1.2 of its burst.
    Foe b = foe(Class::Boomer, 500);
    CHECK(sbot::dangerous_now(me, b, calm) == Verdict::No);
    b.ready = true;
    CHECK(sbot::dangerous_now(me, b, calm) == Verdict::IfSeen);
    // The Hunter: about to pounce at the survivor, at any range and unseen.
    Foe h = foe(Class::Hunter, 700);
    CHECK(sbot::dangerous_now(me, h, calm) == Verdict::No);
    h.lunging = true;
    CHECK(sbot::dangerous_now(me, h, calm) == Verdict::Yes);
    h.yaw = 90.f;
    CHECK(sbot::dangerous_now(me, h, calm) == Verdict::No);
    // The Witch: calm never, angry always, in between only when she looks at the survivor.
    CHECK(sbot::dangerous_now(me, foe(Class::Witch, 60, Foe::Calm), calm) == Verdict::No);
    CHECK(sbot::dangerous_now(me, foe(Class::Witch, 900, Foe::Angry, false), calm) == Verdict::Yes);
    CHECK(sbot::dangerous_now(me, foe(Class::Witch, 200, Foe::Alert), calm) == Verdict::Yes);
    CHECK(sbot::dangerous_now(me, foe(Class::Witch, 200, Foe::Alert, false), calm) == Verdict::No);
    // The Tank: always within 300; out to 750 when it comes at the survivor; with a rock, seen.
    CHECK(sbot::dangerous_now(me, foe(Class::Tank, 290, Foe::Angry, false), calm) == Verdict::Yes);
    CHECK(sbot::dangerous_now(me, foe(Class::Tank, 700), calm) == Verdict::IfSeen);
    CHECK(sbot::dangerous_now(me, foe(Class::Tank, 800), calm) == Verdict::No);
    Foe r = foe(Class::Tank, 1200, Foe::Angry, false);
    r.throwing = true;
    CHECK(sbot::dangerous_now(me, r, calm) == Verdict::IfSeen);
}

TEST(worth_a_shot) {
    const sbot::Tuning t;
    sbot::Subject me = subject();
    sbot::Situation calm, tank;
    tank.tanks = 1;
    CHECK(sbot::worth_firing(me, foe(Class::Tank, 5000), calm, 0, t) == Verdict::Yes);
    CHECK(sbot::worth_firing(me, foe(Class::Spitter, 1400), calm, 0, t) == Verdict::Yes);
    CHECK(sbot::worth_firing(me, foe(Class::Spitter, 1600), calm, 0, t) == Verdict::No);
    CHECK(sbot::worth_firing(me, foe(Class::None, 1400), calm, 0, t) == Verdict::IfSeen);
    CHECK(sbot::worth_firing(me, foe(Class::None, 400, Foe::Calm), calm, 2, t) == Verdict::No);
    CHECK(sbot::worth_firing(me, foe(Class::None, 400, Foe::Calm), calm, 3, t) == Verdict::IfSeen);
    CHECK(sbot::crowd_matters(me, foe(Class::None, 400, Foe::Calm), t));
    CHECK(!sbot::crowd_matters(me, foe(Class::None, 200, Foe::Calm), t));
    CHECK(!sbot::crowd_matters(me, foe(Class::None, 400), t));
    // One clawing at a helpless survivor, with a Tank about: no need to see it.
    me.helpless = true;
    CHECK(sbot::worth_firing(me, foe(Class::None, 40), tank, 0, t) == Verdict::Yes);
    CHECK(sbot::worth_firing(me, foe(Class::None, 40), calm, 0, t) == Verdict::IfSeen);
}

TEST(the_more_dangerous_of_two) {
    const sbot::Ranked near_calm{false, false, Class::None, 100}, far_now{true, true, Class::None, 90},
        close_now{true, true, Class::Boomer, 50}, tank{false, true, Class::Tank, 1000}, worth{false, true, Class::None, 900};
    CHECK(sbot::more_dangerous(far_now, near_calm));
    CHECK(sbot::more_dangerous(close_now, far_now));
    CHECK(!sbot::more_dangerous(far_now, close_now));
    CHECK(sbot::more_dangerous(tank, near_calm));   // a Tank before another class, however far
    CHECK(sbot::more_dangerous(far_now, tank));     // but not before one dangerous right now
    CHECK(sbot::more_dangerous(worth, near_calm));  // worth a shot before not
}

TEST(backs_off_by_class) {
    const sbot::Tuning t;
    CHECK_NEAR(sbot::danger_range(foe(Class::Tank, 0), false, 0, t), 450.f, 1e-3f);
    CHECK_NEAR(sbot::danger_range(foe(Class::Witch, 0), false, 0, t), 300.f, 1e-3f);
    CHECK_NEAR(sbot::danger_range(foe(Class::Boomer, 0), false, 0, t), 220.f, 1e-3f);
    Foe b = foe(Class::Boomer, 0);
    b.ready = true;
    CHECK_NEAR(sbot::danger_range(b, false, 0, t), 500.f, 1e-3f);
    // v1.0.6 out of view; so close that a shove does better; but not when that shove would burst it, nor while it staggers.
    CHECK_NEAR(sbot::danger_range(b, false, 0, t, 300.f, false), 450.f, 1e-3f);
    CHECK_NEAR(sbot::danger_range(b, false, 0, t, 90.f), 0.f, 1e-3f);
    b.fragile = true;
    CHECK_NEAR(sbot::danger_range(b, false, 0, t, 90.f), 500.f, 1e-3f);
    CHECK(!sbot::want_shove(b, true, false, 0));
    b.fragile = false, b.busy = true;
    CHECK_NEAR(sbot::danger_range(b, false, 0, t, 90.f), 220.f, 1e-3f);
    CHECK(sbot::want_shove(b, true, false, 0));
    CHECK_NEAR(sbot::danger_range(foe(Class::None, 0), false, 4, t), 0.f, 1e-3f);
    CHECK_NEAR(sbot::danger_range(foe(Class::None, 0), false, 5, t), 125.f, 1e-3f);
    CHECK_NEAR(sbot::danger_range(foe(Class::None, 0), true, 0, t), 125.f, 1e-3f);  // reloading
}

TEST(in_combat_while_firing_at_something_or_hurt) {
    sbot::Combat c;
    CHECK(!c.in(10.f));
    c.fired_at = 8.f;
    CHECK(!c.in(10.f));  // at nothing
    c.sighted_at = 5.f;
    CHECK(c.in(10.f));
    CHECK(!c.in(10.f, true));
    c.hurt_at = 9.f;
    CHECK(c.in(10.f, true));
    CHECK(!c.in(12.5f, true));
}

TEST(steady_aim_takes_longer_far_away) {
    CHECK_NEAR(sbot::steady_time(100.f), 0.3f, 1e-4f);
    CHECK_NEAR(sbot::steady_time(1750.f), 0.65f, 1e-4f);
    CHECK_NEAR(sbot::steady_time(4000.f), 1.f, 1e-4f);
}

TEST(guns_by_range) {
    const Class n = Class::None;
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, true, false, true, n, 800) == Hand::Pistol);
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, false, false, true, n, 600) == Hand::Keep);
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, false, false, true, n, 400) == Hand::Primary);
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, true, false, true, Class::Tank, 900) == Hand::Primary);
    CHECK(sbot::best_gun(GunType::Sniper, true, true, true, false, true, n, 200) == Hand::Pistol);
    // v1.0.6 a melee weapon beside it: drawn close by, but not in a finale
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, true, false, true, n, 800, true) == Hand::Keep);
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, true, false, true, n, 170, true) == Hand::Pistol);
    CHECK(sbot::best_gun(GunType::Shotgun, true, true, true, false, true, n, 170, true, true) == Hand::Primary);
    CHECK(sbot::best_gun(GunType::Sniper, true, true, true, false, true, n, 200, true) == Hand::Keep);
    CHECK(sbot::best_gun(GunType::Sniper, true, true, true, false, true, n, 170, true) == Hand::Pistol);
    CHECK(sbot::best_gun(GunType::Sniper, true, true, false, false, true, n, 600) == Hand::Primary);
    CHECK(sbot::best_gun(GunType::Other, true, true, false, false, true, n, 50) == Hand::Primary);
    CHECK(sbot::best_gun(GunType::Other, true, true, false, true, false, n, 0) == Hand::Keep);  // mid-reload
    CHECK(sbot::best_gun(GunType::Other, false, true, true, false, true, n, 50) == Hand::Pistol);  // dry
}

TEST(shoves_by_class) {
    CHECK(sbot::want_shove(foe(Class::None, 40), true, false, 0));
    CHECK(!sbot::want_shove(foe(Class::None, 40), false, false, 0));
    CHECK(sbot::want_shove(foe(Class::None, 40), false, true, 0));
    CHECK(sbot::want_shove(foe(Class::Smoker, 40), false, false, 99));
    CHECK(!sbot::want_shove(foe(Class::Charger, 40), true, true, 0));
    CHECK(!sbot::want_shove(foe(Class::Tank, 40), true, true, 0));
    CHECK(!sbot::want_shove(foe(Class::Jockey, 40), true, true, 30));
    CHECK(sbot::want_shove(foe(Class::Jockey, 40), true, true, 20));
    Foe h = foe(Class::Hunter, 40);
    CHECK(sbot::want_shove(h, false, false, 99));
    h.holds = 1;
    CHECK(!sbot::want_shove(h, false, false, 99));
}

TEST(the_head_turns_eased_and_settles) {
    sbot::Head h;
    const float eye[3] = {0, 0, 0}, left[3] = {0, 1000.f, 0}, up[3] = {1000.f, 0, 1000.f};
    float now = 0;
    CHECK(h.look(left, sbot::Head::Important, 1.f, now));
    // At 1000 degrees a second a quarter turn takes 0.09 s flat out: the easing makes it longer,
    // and it lands on the point without passing it.
    float prev = 0;
    int steps = 0;
    while (!h.on_target() && steps < 200) {
        now += 1.f / 60.f;
        h.update(eye, 1000.f, now, 1.f / 60.f);
        CHECK(h.yaw >= prev - 1e-3f && h.yaw <= 90.01f);
        prev = h.yaw;
        ++steps;
    }
    CHECK(steps > 8 && steps < 30);
    // A look no more important is refused until this one has settled; a lesser one while it lasts.
    CHECK(!h.look(up, sbot::Head::Important, 1.f, now));
    CHECK(!h.look(up, sbot::Head::Boring, 1.f, now));
    CHECK(h.look(up, sbot::Head::Critical, 1.f, now));
    for (int i = 0; i < 90; ++i) {
        now += 1.f / 60.f;
        h.update(eye, 1000.f, now, 1.f / 60.f);
    }
    CHECK_NEAR(h.yaw, 0.f, 1.5f);
    CHECK_NEAR(h.pitch, -45.f, 1.5f);
    CHECK(h.steady_for(now) > 0.3f);
    CHECK(h.look(left, sbot::Head::Boring, 1.f, now));  // the other look is over
}

TEST(sounds_carry_so_far) {
    CHECK_NEAR(sbot::hear_chance(400.f), 1.f, 1e-4f);
    CHECK_NEAR(sbot::hear_chance(1000.f), 0.5f, 1e-4f);
    CHECK_NEAR(sbot::hear_chance(1600.f), 0.f, 1e-4f);
}

TEST(who_is_saved_first) {
    sbot::Helper h;  // Normal: 2 s before a held friend is helped
    sbot::Mate m[3];
    m[0].id = -1, m[0].human = true, m[0].dist = 400;
    m[1].id = 1, m[1].dist = 100;
    m[2].id = 2, m[2].dist = 200;
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::None);
    m[1].held_by = Class::Hunter;
    m[1].held_for = 1.f;
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::None);
    h.rescuer = true;  // the designated one waits 1 s at the most
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::Dislodge);
    h.rescuer = false;
    h.difficulty = 3;
    CHECK(sbot::save_in_trouble(m, 3, h).who == 1);
    // A pummelled friend comes after the pounced one, and is shot free, not shoved.
    m[1].held_by = Class::Charger;
    m[1].held_for = 0;
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::Dispatch);
    m[1].held_by = Class::None;
    // The downed human before the nearer downed bot; with a Tank about the human waits for the calmer check.
    m[0].down = m[2].down = true;
    CHECK(sbot::save_in_trouble(m, 3, h).who == -1);
    h.tanks = 1;
    CHECK(sbot::save_in_trouble(m, 3, h).who == 2);
    CHECK(sbot::rescue_friend(m, 3, h).who == -1);
    // Not while it is being clawed, unless this bot is the designated rescuer.
    m[0].hurt_ago = 1.f;
    m[2].hurt_ago = 1.f;
    CHECK(sbot::rescue_friend(m, 3, h).what == Save::None);
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::None);
    h.rescuer = true;
    CHECK(sbot::rescue_friend(m, 3, h).who == -1);
    m[0].being_revived = true;
    CHECK(sbot::rescue_friend(m, 3, h).what == Save::None);
    // A Witch on a downed friend is dealt with first.
    h.tanks = 0;
    m[2].witch = true;
    CHECK(sbot::save_in_trouble(m, 3, h).what == Save::Dispatch);
    CHECK_NEAR(sbot::reach_of_friend(false, true, true, false, 0), 50.f, 1e-3f);
    CHECK_NEAR(sbot::reach_of_friend(true, true, false, false, 0), 24.f, 1e-3f);
    CHECK_NEAR(sbot::reach_of_friend(false, false, true, false, 14.f), 24.f, 1e-3f);
}

TEST(who_is_healed) {
    const sbot::Tuning t;
    sbot::Healer me;
    me.kit = true;
    sbot::Patient p;
    p.id = -1, p.health = 25, p.dist = 200;
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::HealFriend);
    p.health = 40;  // hurt, but not enough for a kit
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::None);
    me.pills = true;
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::GivePills);
    p.health = 25;
    me.near_exit = true;  // the kits of the saferoom are near
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::GivePills);
    p.pills_slot_free = false;
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::None);
    // Itself, worse off than its friend by more than the toughness buffer.
    me.near_exit = false;
    me.pills = false;
    me.health = 5;
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::HealSelf);
    me.human_dist = 500;  // too far from the human to stop
    CHECK(sbot::choose_heal(me, &p, t).what == Heal::None);
    me.adrenaline = true;
    me.hurt_ago = 1.f;
    CHECK(sbot::choose_heal(me, nullptr, t).what == Heal::None);
    me.hurt_ago = 3.f;
    CHECK(sbot::choose_heal(me, nullptr, t).what == Heal::TakePills);
}

TEST(retreats_to_the_area_farthest_from_the_threat) {
    Floor fl;
    const float me[3] = {450, 450, 0}, threat[3] = {700, 450, 0};
    navm::Path p;
    CHECK(sbot::retreat_path(fl.nav, me, threat, 450.f, 18.f, 48.f, &p));
    const float* end = p.pts[p.count - 1];
    const float d0 = 250.f, d1 = hypotf(end[0] - threat[0], end[1] - threat[1]);
    CHECK(d1 > d0 + 300.f);
    CHECK(end[0] < me[0]);                                        // away from it
    CHECK(hypotf(end[0] - me[0], end[1] - me[1]) <= 450.f);       // no farther than the danger range
    for (int i = 0; i < p.count; ++i) CHECK(p.pts[i][0] < 700.f);  // and never past it
    // A wall behind the bot: along it, not into the threat.
    Floor walled(3);
    CHECK(sbot::retreat_path(walled.nav, me, threat, 450.f, 18.f, 48.f, &p));
    CHECK(p.pts[p.count - 1][0] >= 400.f);
    CHECK(fabsf(p.pts[p.count - 1][1] - 450.f) > 200.f);
    // Off the mesh: nowhere to go.
    const float off[3] = {5000, 5000, 0};
    CHECK(!sbot::retreat_path(fl.nav, off, threat, 450.f, 18.f, 48.f, &p));
}

TEST(steps_out_of_fire_to_the_nearest_clear_area) {
    Floor fl;
    const float me[3] = {450, 450, 0};
    // Fire over the columns from x 300 to 700: the nearest clear ground is to the left.
    auto clear = [&](int a) { return fl.areas[static_cast<size_t>(a)].x1 <= 300.f || fl.areas[static_cast<size_t>(a)].x0 >= 700.f; };
    float to[3] = {0, 0, 0};
    CHECK(sbot::nearest_area(fl.nav, me, 1000.f, 48.f, clear, to));
    CHECK_NEAR(to[0], 250.f, 1.f);
    CHECK(fabsf(to[1] - 450.f) < 60.f);
    // Out of walking range, or nowhere clear: none.
    CHECK(!sbot::nearest_area(fl.nav, me, 100.f, 48.f, clear, to));
    CHECK(!sbot::nearest_area(fl.nav, me, 1000.f, 48.f, [](int) { return false; }, to));
}
