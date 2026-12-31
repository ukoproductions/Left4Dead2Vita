// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Versus' match (game/versus_round.h).
#include <cstdio>

#include "../../source/game/versus_round.h"

using namespace versus;
static int fails = 0;
#define CHECK(x) \
    do { \
        if (!(x)) { \
            printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); \
            ++fails; \
        } \
    } while (0)

int main() {
    CHECK(survivor_points(500, 0.5f, false) == 62 && survivor_points(500, 0.1f, true) == 125 && survivor_points(500, 2.f, false) == 125);
    CHECK(survivor_points(500, -1.f, false) == 0 && finale_way(1, 0) == 0.5f && finale_way(1, 1) == 1.f && finale_way(5, -3) == 0.5f);
    const int each[4] = {100, 100, 0, 0};
    CHECK(chapter_points(each, 2, 0, true) == 250 && chapter_points(each, 2, 1, false) == 175);
    const int none[4] = {};
    CHECK(chapter_points(none, 0, 3, true) == 0);

    Match m;
    m.begin(400);
    CHECK(m.survivors == 0 && m.infected() == 1);
    CHECK(m.reach(0, 0.1f, false) == 0 && m.reach(1, 0.3f, false) == 1 && m.reach(0, 0.3f, false) == 0);  // a mark is told once
    CHECK(m.reach(1, 0.8f, false) == 3 && m.reach(1, 0.2f, false) == 0 && m.way[1] == 0.8f);              // the best counts
    CHECK(m.points(4, false) == 30 + 80);
    m.end(4, 0);  // all down on the way: nobody made it
    CHECK(m.half[0].points == 110 && m.over && !m.half[0].all_made_it);
    CHECK(m.next_half() && m.survivors == 1 && m.second && !m.over && m.way[1] == 0);
    for (int i = 0; i < 4; ++i) m.reach(i, 1.f, true);
    m.defib();
    m.end(4, 4);
    CHECK(m.half[1].points == 400 + 100 - 25 && !m.tiebreak && !m.next_half());
    CHECK(m.total(0) == 110 && m.total(1) == 475);
    m.next_chapter(600);  // who leads is first again
    CHECK(m.survivors == 1 && m.campaign[1] == 475 && !m.second && m.completion == 600 && m.half[1].points == 0 && m.champion() == 1);

    // Everybody makes it twice: the infected's damage decides.
    m.begin(400, 1);
    for (int i = 0; i < 4; ++i) m.reach(i, 1.f, true);
    m.hurt(300);  // team 0, as infected
    m.end(4, 4);
    m.next_half();
    for (int i = 0; i < 4; ++i) m.reach(i, 1.f, true);
    m.hurt(200);
    m.end(4, 4);
    CHECK(m.tiebreak && m.half[0].points == 525 && m.half[1].points == 500);
    m.next_chapter(400);
    CHECK(m.survivors == 0);
    // Level: the sides change.
    m.begin(400);
    m.end(0, 0);
    m.next_half();
    m.end(0, 0);
    m.next_chapter(400);
    CHECK(m.survivors == 0 && m.champion() == 2);
    printf(fails ? "%d checks failed\n" : "versus round: OK\n", fails);
    return fails != 0;
}
