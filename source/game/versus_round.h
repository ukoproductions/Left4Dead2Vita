// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Versus' match: each chapter is played twice, the teams change sides in between, and what counts is how far the survivors came.
//
// [Bin] server.dll, facts only:
// - 0x102dddc0: each of the four survivors is worth a quarter of the chapter's VersusCompletionScore ([Data] the missions files): all of
//   it in the end saferoom or the rescue, else the part of the way they came at best (0x102df080 adds the four up). On a finale the way
//   counts for a part of it and the stages passed for the rest.
// - 0x102dfae0: 25 more for each survivor alive at the end, 25 less for each defibrillator used, never below zero.
// - 0x102914a0: when all four of both teams made it with the same score, 25 go to who did more harm as infected (vs_tiebreak_bonus).
// - 0x10270210: after the first half the same chapter again with the sides changed; after the second the next one. There the sides
//   change once more, unless the present survivors lead: who leads plays the survivors first (versus_winning_team_goes_last).
// - versus_marker_num 3: the way has four parts; passing each of the three marks between them is told.
#pragma once

#include <stdint.h>

namespace versus {

constexpr int kSurvivorBonus = 25, kDefibCost = 25, kTiebreak = 25;
constexpr int kMarkers = 3;
constexpr float kForceStart = 90.f;  // versus_force_start_time: then the start counts as left
constexpr float kRestart = 15.f, kRestartFinale = 10.f, kNextChapter = 4.f;  // versus_round_restarttimer, ..._finale, versus_level_restart_delay

// One survivor's part of the chapter: `way` 0..1, the best they came; `safe`: they are in the end saferoom or were rescued.
int survivor_points(int completion, float way, bool safe);
// On a finale: `approach` the way to it, 0..1, `stages` how much of the finale itself is done, 0..1. [Est] half and half.
float finale_way(float approach, float stages);
int chapter_points(const int each[4], int alive, int defibs, bool over);

struct Half {
    int points = 0;
    int damage = 0;      // what this team did as infected in the other half
    int bonus = 0, defibs = 0;
    bool all_made_it = false;
    bool played = false;
};

struct Match {
    void begin(int completion, int first_survivors = 0);  // the campaign's first chapter
    // The survivors came as far as this (kept: the best); tells the marks passed (0 none, 1 to 3).
    int reach(int slot, float way, bool safe);
    int points(int alive, bool over) const;  // of the half being played
    void defib() { ++defibs; }
    void hurt(int amount) { half[infected()].damage += amount; }  // the infected did
    // The half is over: everybody down, or safe.
    void end(int alive, int made_it);
    // Afterwards: the other half (true), or the chapter is done (false: next_chapter).
    bool next_half();
    void next_chapter(int completion);

    int infected() const { return 1 - survivors; }
    int total(int team) const { return campaign[team] + half[team].points; }
    int champion() const { return campaign[0] == campaign[1] ? 2 : campaign[0] > campaign[1] ? 0 : 1; }

    int survivors = 0;
    bool second = false, over = false, tiebreak = false;
    int completion = 400, defibs = 0, marker = 0;
    int campaign[2] = {0, 0};  // the chapters before this one
    Half half[2];              // by team, of this chapter
    float way[4] = {};
    bool safe[4] = {};
};

}  // namespace versus
