// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "versus_round.h"

namespace versus {

int survivor_points(int completion, float way, bool safe) {
    const int part = completion / 4;
    if (safe) return part;
    if (!(way > 0)) return 0;
    return static_cast<int>(static_cast<float>(part) * (way > 1.f ? 1.f : way));
}

float finale_way(float approach, float stages) {
    const float a = approach < 0 ? 0.f : approach > 1 ? 1.f : approach, s = stages < 0 ? 0.f : stages > 1 ? 1.f : stages;
    return 0.5f * a + 0.5f * s;
}

int chapter_points(const int each[4], int alive, int defibs, bool over) {
    int n = 0;
    for (int i = 0; i < 4; ++i) n += each[i];
    if (over) n += alive * kSurvivorBonus;
    n -= defibs * kDefibCost;
    return n < 0 ? 0 : n;
}

void Match::begin(int c, int first_survivors) {
    *this = Match();
    completion = c > 0 ? c : 400;
    survivors = first_survivors ? 1 : 0;
}

int Match::reach(int slot, float w, bool in_safety) {
    if (slot < 0 || slot >= 4 || over) return 0;
    if (w > way[slot]) way[slot] = w > 1.f ? 1.f : w;
    safe[slot] = in_safety;
    // [Bin] the mark is that of the whole team: whoever is farthest along.
    int passed = 0;
    while (marker < kMarkers && w >= static_cast<float>(marker + 1) / static_cast<float>(kMarkers + 1)) passed = ++marker;
    return passed;
}

int Match::points(int alive, bool finished) const {
    int each[4];
    for (int i = 0; i < 4; ++i) each[i] = survivor_points(completion, way[i], safe[i]);
    return chapter_points(each, alive, defibs, finished);
}

void Match::end(int alive, int made_it) {
    if (over) return;
    over = true;
    // Who is not safe any more when it ends (dead on the way) keeps the way they came.
    Half& h = half[survivors];
    h.points = points(made_it > 0 ? alive : 0, true);
    h.bonus = made_it > 0 ? alive * kSurvivorBonus : 0;
    h.defibs = defibs;
    h.all_made_it = made_it >= 4;
    h.played = true;
    tiebreak = false;
    if (second && half[0].all_made_it && half[1].all_made_it && half[0].points == half[1].points && half[0].damage != half[1].damage) {
        half[half[0].damage > half[1].damage ? 0 : 1].points += kTiebreak;
        tiebreak = true;
    }
}

namespace {
void clear_half(Match* m) {
    m->over = false;
    m->defibs = m->marker = 0;
    for (int i = 0; i < 4; ++i) {
        m->way[i] = 0;
        m->safe[i] = false;
    }
}
}  // namespace

bool Match::next_half() {
    if (second) return false;
    second = true;
    survivors = infected();
    clear_half(this);
    return true;
}

void Match::next_chapter(int c) {
    for (int t = 0; t < 2; ++t) {
        campaign[t] += half[t].points;
        half[t] = Half();
    }
    if (campaign[survivors] <= campaign[infected()]) survivors = infected();  // who leads goes first; level: the sides change
    second = tiebreak = false;
    completion = c > 0 ? c : 400;
    clear_half(this);
}

}  // namespace versus
