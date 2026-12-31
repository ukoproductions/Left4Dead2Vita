// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "scavenge_round.h"

namespace scavenge {

int level(float clock) {
    // [Bin] the marks at 0x107a61c0, over the clock in whole seconds, rounded up (0x1055ff00).
    static const int kMark[11] = {0, 5, 10, 15, 20, 25, 30, 45, 60, 90, 600};
    int t = static_cast<int>(clock);
    if (static_cast<float>(t) < clock) ++t;
    for (int i = 1; i <= 10; ++i)
        if (t > kMark[i - 1] && t <= kMark[i]) return i;
    return t > 0 ? 10 : 0;
}

void Match::begin(int n, int first_survivors) {
    *this = Match();
    rounds = n < 1 ? 1 : n > kMaxRounds ? kMaxRounds : n;
    survivors = first_survivors ? 1 : 0;
}

void Match::set_up(float setup) {
    if (phase == Phase::MatchOver) return;
    phase = Phase::Setup;
    clock = setup;
    elapsed = 0;
    at_level = 11;
    grace_ = -1;
    told_tied_ = false;
    score[round][survivors] = Score();
}

void Match::start(float initial) {
    phase = Phase::Running;
    clock = initial;
    elapsed = 0;
    at_level = 11;
    grace_ = -1;
    score[round][survivors].played = true;
}

Match::Now Match::update(float dt, bool left, bool holding, int remaining, float initial) {
    Now n;
    if (phase == Phase::Setup) {
        clock -= dt;
        if (left || clock <= 0) {
            start(initial);
            n.started = true;
        }
        return n;
    }
    if (!live()) return n;
    elapsed += dt;
    clock = clock > dt ? clock - dt : 0.f;
    const int l = level(clock);
    if (l > 0 && l < at_level) {
        at_level = l;
        n.level_changed = true;
    }
    if (clock <= 0) {
        if (phase == Phase::Running && holding) {
            phase = Phase::Overtime;
            grace_ = -1;
            n.overtime = true;
        } else if (phase == Phase::Running) {
            end();
            n.ended = true;
            return n;
        } else if (holding) {
            grace_ = -1;
        } else if (grace_ < 0) {
            grace_ = kGrace;
        } else if ((grace_ -= dt) <= 0) {
            end();
            n.ended = true;
            return n;
        }
    }
    const Score &mine = score[round][survivors], &theirs = score[round][infected()];
    if (remaining == 0 && mine.cans > 0) {
        end();
        n.ended = true;
        return n;
    }
    if (second) {
        if (mine.cans > theirs.cans) {
            end();
            n.ended = true;
        } else if (mine.cans == theirs.cans && theirs.cans > 0) {
            if (!told_tied_) n.tied = true;
            told_tied_ = true;
        } else {
            told_tied_ = false;
        }
    }
    return n;
}

Match::Now Match::can(float bonus) {
    Now n;
    if (!live()) return n;
    Score& s = score[round][survivors];
    if (s.cans < 255) ++s.cans;
    s.time = elapsed;
    if (phase == Phase::Overtime) {
        phase = Phase::Running;
        grace_ = -1;
        n.extended = true;
    }
    clock += bonus;
    at_level = 11;
    return n;
}

void Match::end() {
    if (!live() && phase != Phase::Setup) return;
    Score& s = score[round][survivors];
    s.played = true;
    if (!s.cans) s.time = elapsed;
    clock = 0;
    if (!second) {
        phase = Phase::HalfOver;
        return;
    }
    const Score &a = score[round][0], &b = score[round][1];
    winner[round] = a.cans != b.cans ? (a.cans > b.cans ? 0 : 1) : !a.cans || a.time == b.time ? 2 : a.time < b.time ? 0 : 1;
    phase = Phase::RoundOver;
    const int need = rounds / 2 + 1;
    if (wins(0) >= need || wins(1) >= need || round + 1 >= rounds) phase = Phase::MatchOver;
}

bool Match::next() {
    if (phase == Phase::HalfOver) {
        second = true;
        survivors = infected();
    } else if (phase == Phase::RoundOver) {
        // The loser plays the survivors first; after a round both got, the teams swap as ever.
        const int w = winner[round];
        survivors = w == 2 ? infected() : 1 - w;
        second = false;
        ++round;
    } else {
        return false;
    }
    phase = Phase::Idle;
    return true;
}

float Match::restart_delay() const {
    if (phase == Phase::MatchOver) return kMatchOver;
    return phase == Phase::RoundOver && winner[round] == 2 ? kRestartTied : kRestart;
}

int Match::wins(int team) const {
    int n = 0;
    for (int r = 0; r < rounds; ++r) n += winner[r] == team || winner[r] == 2;
    return n;
}

int Match::champion() const {
    if (phase != Phase::MatchOver) return -1;
    const int a = wins(0), b = wins(1);
    return a == b ? 2 : a > b ? 0 : 1;
}

}  // namespace scavenge
