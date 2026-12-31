// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the rules for a player on the infected's side (game/player_zombie.h).
#include <stdio.h>

#include "../../source/game/player_zombie.h"

static int fails = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            ++fails; \
        } \
    } while (0)
#define CHECK_NEAR(a, b, e) CHECK(((a) - (b)) < (e) && ((b) - (a)) < (e))

int main() {
    using namespace pz;
    const Numbers n;
    {  // The wait: longest for who died beside a survivor, by how many play, sooner behind a runner.
        const Runner none;
        CHECK(ghost_delay(n, false, 0, 1000, 4, 4, none) == 0);
        CHECK_NEAR(ghost_delay(n, true, 0, 1000, 4, 4, none), 30.f, 1e-3f);
        CHECK_NEAR(ghost_delay(n, true, 2000, 1000, 4, 4, none), 20.f, 1e-3f);
        CHECK_NEAR(ghost_delay(n, true, 500, 1000, 4, 4, none), 25.f, 1e-3f);
        CHECK_NEAR(ghost_delay(n, true, 0, 1000, 2, 4, none), 15.f, 1e-3f);
        Numbers quick = n;
        quick.delay_min = quick.delay_max = 2.f;
        CHECK_NEAR(ghost_delay(quick, true, 0, 1000, 1, 4, none), 3.f, 1e-3f);
        Runner r;
        r.free = true, r.ahead = 3500, r.away = 1300;
        CHECK_NEAR(ghost_delay(n, true, 0, 1000, 4, 4, r), 15.f, 1e-3f);
        r.away = 1000;
        CHECK_NEAR(ghost_delay(n, true, 0, 1000, 4, 4, r), 30.f, 1e-3f);
    }
    {  // Where a ghost can't come to life.
        Ghost g;
        CHECK(blocks(n, g) == 0);
        g.flat = 150, g.up = 0, g.walk = 200;
        CHECK(blocks(n, g) == kClose);
        g.up = 450;
        CHECK(blocks(n, g) == 0);  // two floors above them
        g.up = 0, g.walk = 1500;
        CHECK(blocks(n, g) == 0);  // behind a wall, a long way round
        g.seen = true, g.left_start = false;
        CHECK(blocks(n, g) == (kSeen | kStart));
    }
    {  // The Tank slips away after 2 s out of sight, within 20 more; a look at a survivor stops that.
        Frustration f;
        f.begin(n);
        float t = 0;
        for (; t < 9.9f; t += 0.1f) CHECK(!f.update(n, 0.1f, false, true));
        CHECK(f.control == 100.f);
        bool gone = false;
        for (t = 0; t < 40.f && !gone; t += 0.1f) gone = f.update(n, 0.1f, false, true);
        CHECK(gone && t > 21.f && t < 23.f && f.lost());
        CHECK(!f.update(n, 0.1f, false, true));  // told once
        f.begin(n);
        for (int i = 0; i < 1000; ++i) CHECK(!f.update(n, 0.1f, i % 15 == 0, true));
        CHECK(f.control == 100.f);
        Numbers off = n;
        off.frustration = false;
        f.begin(off);
        for (int i = 0; i < 1000; ++i) CHECK(!f.update(off, 0.1f, false, true));
    }
    {  // The lottery.
        const float t[4] = {0, 3, 1, 9};
        const bool may[4] = {true, true, true, false};
        CHECK(lottery(t, may, 0.f) == 1);
        CHECK(lottery(t, may, 0.74f) == 1);
        CHECK(lottery(t, may, 0.76f) == 2);
        CHECK(lottery(t, may, 1.f) == 2);
        const float none[4] = {};
        CHECK(lottery(none, may, 0.f) == 0 && lottery(none, may, 0.99f) == 2);
        const bool nobody[4] = {};
        CHECK(lottery(t, nobody, 0.5f) == -1);
    }
    {  // The next class: what is free, and something new when there is.
        int about[special::kClassCount] = {}, limit[special::kClassCount] = {0, 1, 1, 1, 1, 1, 1, 1, 1};
        for (float r = 0; r < 1.f; r += 0.05f) CHECK(next_class(about, limit, special::Class::Hunter, r) != special::Class::Hunter);
        for (int c = 1; c <= 6; ++c) about[c] = 1;
        CHECK(next_class(about, limit, special::Class::None, 0.5f) == special::Class::None);
        about[3] = 0;
        CHECK(next_class(about, limit, special::Class::Hunter, 0.5f) == special::Class::Hunter);  // nothing else is left
    }
    CHECK_NEAR(claw_range(0), 52.f, 1e-3f);
    CHECK_NEAR(claw_range(90), 70.f, 1e-3f);
    CHECK(pounce_bonus(200) == 0 && pounce_bonus(1200) == 24.f);
    CHECK_NEAR(pounce_bonus(650), 12.f, 1e-3f);
    printf(fails ? "%d checks failed\n" : "player zombie: OK\n", fails);
    return fails != 0;
}
