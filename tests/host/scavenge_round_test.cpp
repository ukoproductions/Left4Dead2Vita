// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Scavenge's match (game/scavenge_round.h).
#include <cstdio>

#include "../../source/game/scavenge_round.h"

using namespace scavenge;
static int fails = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            ++fails; \
        } \
    } while (0)

// Lets the clock run for `sec`; true when the half ended.
static bool run(Match& m, float sec, bool holding = false, int remaining = 16) {
    for (float t = 0; t < sec; t += 0.1f)
        if (m.update(0.1f, false, holding, remaining).ended) return true;
    return false;
}

static void setup() {
    Match m;
    m.begin(3);
    m.set_up();
    CHECK(m.phase == Phase::Setup && m.clock == 45.f && !m.live());
    CHECK(!m.update(1.f, false, false, 16).started && m.clock == 44.f);
    CHECK(m.update(0.1f, true, false, 16).started && m.live() && m.clock == 90.f);  // left the start
    m.set_up();
    for (int i = 0; i < 44; ++i) CHECK(!m.update(1.f, false, false, 16).started);
    CHECK(m.update(1.f, false, false, 16).started);  // the wait is over
}

static void clock_and_overtime() {
    Match m;
    m.begin(1);
    m.set_up();
    m.start();
    CHECK(!run(m, 80.f));
    m.can();
    CHECK(m.clock > 29.f && m.clock < 31.f && m.now_playing().cans == 1 && m.now_playing().time > 79.f);
    CHECK(run(m, 40.f));  // nobody holds one: over at zero
    CHECK(m.phase == Phase::HalfOver && !m.live() && m.restart_delay() == kRestart);

    m.set_up();
    m.start();
    bool over = false;
    for (int i = 0; i < 1000 && !over; ++i) over = m.update(0.1f, false, true, 16).overtime;
    CHECK(over && m.phase == Phase::Overtime);
    CHECK(!run(m, 60.f, true));          // as long as one is held
    CHECK(m.can().extended && m.phase == Phase::Running && m.clock == 20.f);  // the clock runs again
    for (int i = 0; i < 300; ++i) m.update(0.1f, false, true, 16);
    CHECK(m.phase == Phase::Overtime);
    CHECK(!run(m, 0.8f));                // put down: a second's grace
    CHECK(!run(m, 0.3f, true));          // and up again
    CHECK(run(m, 1.5f));
}

static void levels() {
    CHECK(level(120) == 10 && level(90.5f) == 10 && level(90) == 9 && level(60) == 8 && level(45) == 7 && level(30) == 6 && level(5) == 1 && level(0.5f) == 1 && level(0) == 0);
    Match m;
    m.begin(1);
    m.start();
    int n = 0, last = 11;
    for (int i = 0; i < 890; ++i)
        if (m.update(0.1f, false, false, 16).level_changed) {
            CHECK(m.at_level < last);
            last = m.at_level;
            ++n;
        }
    CHECK(n == 9 && last == 1);
    m.can();
    CHECK(m.update(0.1f, false, false, 16).level_changed && m.at_level == level(m.clock));
}

static void winners() {
    Match m;
    m.begin(3);
    // Round 1: team 0 fetches 2, team 1 is level (told once) and then ahead: over at once.
    m.start();
    m.can();
    run(m, 5);
    m.can();
    CHECK(run(m, 200));
    CHECK(m.next() && m.second && m.survivors == 1);
    m.start();
    run(m, 1);
    m.can();
    CHECK(!m.update(0.1f, false, false, 14).tied);
    m.can();
    CHECK(m.update(0.1f, false, false, 13).tied && !m.update(0.1f, false, false, 13).tied);
    m.can();
    CHECK(m.update(0.1f, false, false, 12).ended && m.phase == Phase::RoundOver && m.winner[0] == 1 && m.wins(1) == 1);
    // Round 2: the loser is first. As many, but quicker.
    CHECK(m.next() && !m.second && m.round == 1 && m.survivors == 0);
    m.start();
    run(m, 30);
    m.can();
    CHECK(run(m, 200) && m.next());
    m.start();
    run(m, 10);
    m.can();
    CHECK(run(m, 200) && m.winner[1] == 1 && m.phase == Phase::MatchOver && m.champion() == 1);
    CHECK(!m.next() && m.restart_delay() == kMatchOver);
}

static void nobody_scores() {
    Match m;
    m.begin(1, 1);
    m.start();
    run(m, 3);
    m.lost();
    CHECK(m.phase == Phase::HalfOver && m.score[0][1].time > 2.f && m.next() && m.survivors == 0);
    m.start();
    CHECK(run(m, 100) && m.winner[0] == 2 && m.phase == Phase::MatchOver && m.champion() == 2);
    m.begin(5);
    m.start();
    m.lost();
    m.next();
    m.start();
    m.lost();
    CHECK(m.phase == Phase::RoundOver && m.restart_delay() == kRestartTied && m.next() && m.survivors == 0 && m.round == 1);
    // Every can poured in: over.
    m.start();
    m.can();
    CHECK(m.update(0.1f, false, false, 0).ended);
}

int main() {
    setup();
    clock_and_overtime();
    levels();
    winners();
    nobody_scores();
    printf(fails ? "%d checks failed\n" : "scavenge round: OK\n", fails);
    return fails != 0;
}
