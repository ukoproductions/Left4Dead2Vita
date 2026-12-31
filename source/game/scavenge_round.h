// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 Scavenge's match: two teams fetch gas cans in turn, against the clock.
//
// [Bin] server.dll, facts only:
// - 0x102868b0: 45 seconds to get ready (scavenge_round_setup_time). Leaving the start begins the round earlier (0x10286600).
// - 0x102862d0: the clock starts at 90 s (scavenge_round_initial_time, or the script's ScavengeRoundInitialTime).
// - 0x102859d0: a can poured in adds 20 s (scavenge_score_bonus_time, ScavengeScoreBonusTime) and the moment is kept. If the clock was
//   at zero already, it has these 20 s again.
// - 0x102869f0, 0x10286aa0: at zero the round goes on while a survivor holds a can; a second without one (scavenge_overtime_grace_time)
//   ends it.
// - 0x10286c80: it is over at once when no can is left, and in the second half as soon as the second team has more than the first.
//   When they become level this is told, once.
// - 0x10286d60: a team's time is that of its last can. More cans win; as many: the shorter time; none at all or the same time: both get
//   the round. Who has more than half of the rounds wins the match. The next round begins with the loser as survivors (0x10270210).
// - 0x102860e0: the clock has ten levels (the last 5 s are level 1, more than 90 s level 10): music and the map's outputs follow them.
//   They only go down, until a can is poured in.
#pragma once

#include <stdint.h>

namespace scavenge {

constexpr float kSetupTime = 45.f, kInitialTime = 90.f, kCanTime = 20.f, kGrace = 1.f;
constexpr float kRestart = 10.f, kRestartTied = 15.f, kMatchOver = 5.f;  // scavenge_round_restart_delay, ..._tied, scavenge_match_finished_delay
constexpr int kMaxRounds = 5;                                            // [Data] a single one, best of three, best of five
constexpr float kClusterTime = 15.f;                                     // the bonus for a whole cluster, where there is only one at a time

enum class Phase : uint8_t { Idle, Setup, Running, Overtime, HalfOver, RoundOver, MatchOver, kCount };

struct Score {
    uint8_t cans = 0;
    float time = 0;  // of the last can; none: how long the half was
    bool played = false;
};

// 1 to 10 (0: at zero).
int level(float clock);

struct Match {
    // What this step brought.
    struct Now {
        bool started = false, overtime = false, extended = false;  // extended: a can in overtime
        bool level_changed = false, tied = false, ended = false;
    };
    void begin(int rounds, int first_survivors = 0);  // 1, 3 or 5
    void set_up(float setup = kSetupTime);            // a half's map stands: the wait
    void start(float initial = kInitialTime);         // the half runs
    // `left`: somebody left the start; `holding`: a survivor has a can in hand; `remaining`: cans not yet poured in (-1: not known).
    Now update(float dt, bool left, bool holding, int remaining, float initial = kInitialTime);
    Now can(float bonus = kCanTime);  // one was poured in
    void lost() { end(); }            // nobody is standing any more
    // After `over()`, when the restart's delay has passed: teams swap, or the next round, or nothing (the match is over: false).
    bool next();

    bool over() const { return phase == Phase::HalfOver || phase == Phase::RoundOver || phase == Phase::MatchOver; }
    bool live() const { return phase == Phase::Running || phase == Phase::Overtime; }
    float restart_delay() const;
    int infected() const { return 1 - survivors; }
    const Score& now_playing() const { return score[round][survivors]; }
    int wins(int team) const;
    bool tied_round(int r) const { return winner[r] == 2; }
    int champion() const;  // -1 nobody yet, 2 level

    int rounds = 1, round = 0;
    bool second = false;
    int survivors = 0;  // which team plays them
    Phase phase = Phase::Idle;
    float clock = 0, elapsed = 0;
    int at_level = 11;
    Score score[kMaxRounds][2];
    int8_t winner[kMaxRounds] = {-1, -1, -1, -1, -1};  // 0, 1, or 2: both

private:
    void end();
    float grace_ = -1;
    bool told_tied_ = false;
};

}  // namespace scavenge
