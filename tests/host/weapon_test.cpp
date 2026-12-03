// Task 18: the pistol and shove rules (source/game/weapon.*), against the game's own
// scripts/weapon_pistol.txt when the install is there.
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include "gamefs.h"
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

TEST_MAIN()
