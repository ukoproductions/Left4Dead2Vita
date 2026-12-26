// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 18: the pistol and shove rules (source/game/weapon.*), against the game's own
// scripts/weapon_pistol.txt when the install is there.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "gamefs.h"
#include "mounted_gun.h"
#include "test.h"
#include "weapon.h"

namespace {

weapon::Script pistol_script() {
    weapon::Script w;
    gamefs::GameFS fs;
    std::string err;
    std::vector<uint8_t> b;
    if (fs.mount_gameinfo(L4D2_GAME_DIR, "left4dead2", &err) && fs.read("scripts/weapon_pistol.txt", b)) {
        weapon::Script p;
        if (weapon::parse_script(reinterpret_cast<const char*>(b.data()), b.size(), &p)) {
            std::printf("    weapon_pistol.txt: damage %.0f, cycle %.3f, clip %d, deploy %.2f, punch %.1f, spread %.1f..%.0f\n", p.damage,
                        p.cycle_time, p.clip_size, p.deploy, p.vertical_punch, p.min_standing, p.max_spread);
            return p;
        }
    }
    std::printf("    (no install: script defaults)\n");
    return w;
}

}  // namespace

TEST(pistol_script_fields_come_from_the_game) {
    const weapon::Script w = pistol_script();
    CHECK(w.damage == 36.f);
    CHECK(std::fabs(w.cycle_time - 0.175f) < 1e-4f);  // the active CycleTime, not the commented one
    CHECK(w.clip_size == 15);
    CHECK(w.semi_auto);
}

TEST(pistol_fires_once_per_press_no_faster_than_its_cycle_then_reloads) {
    const weapon::Script w = pistol_script();
    const weapon::ShoveTuning st;
    weapon::State s;
    weapon::Events ev;
    weapon::deploy(&s, w, &ev);
    CHECK(ev.anim == weapon::Anim::Deploy);
    const float dt = 1.f / 60.f;
    weapon::Input in;
    // Held from the start: nothing during the deploy, then exactly one shot (semi-automatic).
    in.fire = true;
    int shots = 0;
    for (int i = 0; i < 120; ++i) {
        weapon::update(&s, w, st, in, dt, &ev);
        shots += ev.shots;
    }
    CHECK(shots == 0);  // the press happened during the deploy and was used up
    // Tapping as fast as possible (press every other frame): limited by CycleTime.
    shots = 0;
    for (int i = 0; i < 60; ++i) {
        in.fire = (i % 2) == 0;
        weapon::update(&s, w, st, in, dt, &ev);
        shots += ev.shots;
    }
    std::printf("    %d shots in 1 s of tapping\n", shots);
    CHECK(shots >= 5 && shots <= 6);  // 1 / 0.175 = 5.7
    // Empty the clip: an automatic reload, then a full clip again.
    in.fire = false;
    for (int i = 0; i < 2000 && !(s.clip == 0 || weapon::reloading(s)); ++i) {
        in.fire = (i % 2) == 0;
        weapon::update(&s, w, st, in, dt, &ev);
    }
    in.fire = false;
    for (int i = 0; i < 60 && !weapon::reloading(s); ++i) weapon::update(&s, w, st, in, dt, &ev);
    CHECK(weapon::reloading(s));
    for (int i = 0; i < 180; ++i) weapon::update(&s, w, st, in, dt, &ev);
    CHECK(!weapon::reloading(s) && s.clip == w.clip_size);
}

TEST(shove_waits_its_interval_and_spread_grows_and_decays) {
    const weapon::Script w = pistol_script();
    const weapon::ShoveTuning st;
    weapon::State s;
    weapon::Events ev;
    weapon::deploy(&s, w, &ev);
    const float dt = 1.f / 60.f;
    weapon::Input in;
    for (int i = 0; i < 60; ++i) weapon::update(&s, w, st, in, dt, &ev);
    int shoves = 0;
    for (int i = 0; i < 120; ++i) {  // 2 s of mashing
        in.shove = (i % 2) == 0;
        weapon::update(&s, w, st, in, dt, &ev);
        shoves += ev.shove;
    }
    std::printf("    %d shoves in 2 s of mashing\n", shoves);
    CHECK(shoves == 3);  // z_gun_swing_interval 0.7
    in.shove = false;
    const float rest = s.spread;
    in.fire = true;
    weapon::update(&s, w, st, in, dt, &ev);
    CHECK(ev.shots == 1 && std::fabs(ev.spread - rest) < 1e-3f);
    CHECK(std::fabs(s.spread - (rest + w.spread_per_shot)) < 1e-3f);  // SpreadPerShot added
    in.fire = false;
    for (int i = 0; i < 600; ++i) weapon::update(&s, w, st, in, dt, &ev);
    CHECK(std::fabs(s.spread - rest) < 1e-3f);
    CHECK(std::fabs(weapon::damage_at(w, 500.f) - w.damage * w.range_modifier) < 1e-3f);
}

// v0.47: a shotgun loads shell by shell: the start, one ReloadDuration per shell, the end; fire
// pressed while loading stops after the shell going in.
TEST(a_downed_survivor_shoots_and_reloads_slower_and_wider) {
    const weapon::Script w = pistol_script();
    const weapon::ShoveTuning st;
    const float dt = 1.f / 60.f;
    float per_shot[2] = {0, 0}, reload[2] = {0, 0}, rest[2] = {0, 0};
    for (int down = 0; down < 2; ++down) {
        weapon::State s;
        weapon::Events ev;
        weapon::deploy(&s, w, &ev);
        weapon::Input in;
        in.down = down != 0;
        in.ducking = down != 0;  // counts for nothing on the ground
        for (int i = 0; i < 60; ++i) weapon::update(&s, w, st, in, dt, &ev);
        rest[down] = s.spread;
        float first = -1, last = -1;
        int shots = 0;
        for (int i = 0; i < 1200 && shots < 11; ++i) {  // the trigger as fast as it goes
            in.fire = !in.fire;
            weapon::update(&s, w, st, in, dt, &ev);
            if (!ev.shots) continue;
            ++shots;
            if (first < 0) first = s.now;
            last = s.now;
        }
        per_shot[down] = (last - first) / 10.f;
        in.fire = false;
        for (int i = 0; i < 60; ++i) weapon::update(&s, w, st, in, dt, &ev);
        in.reload = true;
        weapon::update(&s, w, st, in, dt, &ev);
        in.reload = false;
        const float from = s.now;
        while (weapon::reloading(s)) weapon::update(&s, w, st, in, dt, &ev);
        reload[down] = s.now - from;
    }
    std::printf("    a shot every %.3f s, down %.3f; reload %.2f s, down %.2f; spread %.1f, down %.1f\n", per_shot[0], per_shot[1], reload[0], reload[1], rest[0], rest[1]);
    CHECK(per_shot[0] < 0.21f);
    CHECK(per_shot[1] >= 0.3f - 1e-3f && per_shot[1] < 0.34f);
    CHECK(std::fabs(reload[1] / reload[0] - 1.25f) < 0.03f);
    CHECK(std::fabs(rest[1] - rest[0] - 4.f) < 1e-3f);
}

TEST(shotgun_reloads_shell_by_shell_and_fire_cuts_it_short) {
    weapon::Script w;
    w.clip_size = 8;
    w.reload_duration = 0.473f;  // [Data] weapon_pumpshotgun.txt
    w.semi_auto = false;
    w.cycle_time = 0.5f;
    weapon::State s;
    weapon::Events ev;
    weapon::deploy(&s, w, &ev);
    s.reserve = 56;
    s.clip = 2;
    s.reload_start_time = 0.475f;
    s.reload_end_time = 0.6f;
    const weapon::ShoveTuning st;
    weapon::Input in;
    const float dt = 1.f / 120.f;
    for (int i = 0; i < 200; ++i) weapon::update(&s, w, st, in, dt, &ev);  // deploy over
    in.reload = true;
    weapon::update(&s, w, st, in, dt, &ev);
    in.reload = false;
    CHECK(ev.anim == weapon::Anim::Reload && s.shell_phase == 1);
    bool loop = false, end = false;
    float t = 0;
    while (weapon::reloading(s) && t < 10.f) {
        weapon::update(&s, w, st, in, dt, &ev);
        t += dt;
        loop |= ev.anim == weapon::Anim::ReloadLoop;
        end |= ev.anim == weapon::Anim::ReloadEnd;
    }
    std::printf("    6 shells in %.2f s (start 0.475 + 6 x 0.473 + end 0.6 = %.2f)\n", t, 0.475f + 6 * 0.473f + 0.6f);
    CHECK(loop && end && s.clip == 8 && s.reserve == 50);
    CHECK(std::fabs(t - (0.475f + 6 * 0.473f + 0.6f)) < 0.05f);
    // Again from 2, with fire pressed after the second shell.
    s.clip = 2;
    in.reload = true;
    weapon::update(&s, w, st, in, dt, &ev);
    in.reload = false;
    t = 0;
    while (t < 0.475f + 1.5f * 0.473f) {
        weapon::update(&s, w, st, in, dt, &ev);
        t += dt;
    }
    in.fire = true;
    weapon::update(&s, w, st, in, dt, &ev);
    in.fire = false;
    while (weapon::reloading(s)) weapon::update(&s, w, st, in, dt, &ev);
    std::printf("    cut short at %d shells\n", s.clip);
    CHECK(s.clip == 4);
}

// v0.50.1 [Bin] the desert rifle: a tap fires 3 shots one CycleTime apart; holding fires a
// burst every 0.35 s.
TEST(desert_rifle_fires_three_round_bursts) {
    weapon::Script w;
    w.semi_auto = false;
    w.burst = 3;
    w.cycle_time = 0.07f;
    w.clip_size = 60;
    const weapon::ShoveTuning st;
    weapon::State s;
    weapon::Events ev;
    weapon::deploy(&s, w, &ev);
    const float dt = 1.f / 120.f;
    weapon::Input in;
    for (int i = 0; i < 120; ++i) weapon::update(&s, w, st, in, dt, &ev);  // deploy over
    // One tap of a single frame: still three shots.
    int shots = 0;
    for (int i = 0; i < 120; ++i) {
        in.fire = i == 0;
        weapon::update(&s, w, st, in, dt, &ev);
        shots += ev.shots;
    }
    CHECK_EQ(shots, 3);
    // Held for 1.05 s: bursts start at 0, 0.35, 0.70 (and 1.05 at the edge): 9 to 12 shots.
    shots = 0;
    in.fire = true;
    for (int i = 0; i < 126; ++i) {
        weapon::update(&s, w, st, in, dt, &ev);
        shots += ev.shots;
    }
    std::printf("    %d shots held for 1.05 s\n", shots);
    CHECK(shots >= 9 && shots <= 12);
}

// v0.62.8 the mounted guns: their rates, heat and arc.
TEST(mounted_guns_fire_heat_and_turn_like_the_game) {
    const float dt = 1.f / 60.f;
    mgun::Gun g;
    int shots = 0;
    bool started = false, hot = false;
    float hot_at = 0;
    for (int i = 0; i < 60 * 16; ++i) {
        const mgun::Step s = mgun::update(g, true, dt);
        if (i < 60) shots += s.shots;
        started |= s.started;
        if (s.overheated) { hot = true; hot_at = i * dt; CHECK(s.stopped); }
        if (hot) CHECK_EQ(s.shots, 0);
    }
    CHECK(started && hot);
    CHECK(shots >= 8 && shots <= 9);
    CHECK(std::fabs(hot_at - 15.f) < 0.1f);
    for (int i = 0; i < 60 * 30; ++i) mgun::update(g, false, dt);
    CHECK(g.hot);  // half cold is not cold
    for (int i = 0; i < 60 * 31; ++i) mgun::update(g, false, dt);
    CHECK(!g.hot);

    mgun::Gun m;
    m.minigun = true;
    shots = 0;
    for (int i = 0; i < 57; ++i) shots += mgun::update(m, true, dt).shots;
    CHECK_EQ(shots, 0);  // spinning up
    for (int i = 0; i < 60; ++i) shots += mgun::update(m, true, dt).shots;
    std::printf("    minigun: %d shots in the second after\n", shots);
    CHECK(shots >= 23 && shots <= 26);

    mgun::Gun a;
    a.yaw0 = 170;
    mgun::limits(a, 45, 0, 80);
    CHECK_EQ(a.max_pitch, 60.f);
    CHECK_EQ(a.min_pitch, -30.f);
    float yaw = -170, pitch = 5;  // 20 degrees round the back
    mgun::aim(a, &yaw, &pitch);
    CHECK(std::fabs(a.aim_yaw - 20.f) < 0.01f && std::fabs(a.aim_pitch - 5.f) < 0.01f);
    yaw = 90; pitch = -80;
    mgun::aim(a, &yaw, &pitch);
    CHECK(std::fabs(a.aim_yaw + 45.f) < 0.01f && std::fabs(a.aim_pitch + 30.f) < 0.01f);
}

TEST_MAIN()
