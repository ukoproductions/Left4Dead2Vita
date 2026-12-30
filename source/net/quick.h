// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.2 Quick Match's decisions: which game to go to, and when to open a lobby instead. [Ours]
// [Data] "#L4D360UI_QuickMatch_Tip": "Join a game online that best matches your experience level". There are no levels
// here: the fullest game, then (v1.0.6) one that hasn't begun before one that is on, then the nearest.
//
// It looks for a time drawn by lot and then opens a lobby of its own. For two who press the button at about the same
// moment the lot is not enough: a new lobby takes a second or so to get onto the other one's list, and who gives up
// looking within that second opens another one. Then both wait, each alone ([Obs] the first try on the real internet,
// 2026-12-26). So the lobby is open to others at once, but its owner goes on looking for a few seconds more. If there is
// another one like it by then, one of the two closes theirs and goes over.
#pragma once

#include <stdint.h>

#include <functional>
#include <utility>
#include <vector>

#include "meet.h"
#include "session.h"

namespace net {

class Quick {
public:
    using Fits = std::function<bool(const Info&)>;  // is it a game of the right kind, with room?
    enum class Do : uint8_t { Look, Join, Host, Again, Stay };

    // `online`: over the internet too. `seed`: for the lots.
    void start(bool online, uint32_t seed, double now);
    void stop() { on_ = false; }
    bool on() const { return on_; }
    double left(double now) const { return until_ - now; }

    // Every frame while it looks for a game. Look: nothing yet. Join: go to `to`. Host: nobody has one, open a lobby.
    Do look(double now, const Browser& list, const Meet& meet, const Fits& fits, Browser::Game* to);
    // The one it went to did not take it (full by now, or out of reach): look again, but not at that one.
    void refused(double now);
    // Every frame once its lobby is open. `shown`: the others can see it. `others`: the games that are open besides it (and
    // it itself, maybe). Look: it isn't settled yet. Again: close it and look again, there is one to go to. Stay: this is
    // the lobby now.
    Do host(double now, uint32_t lobby, int players, bool shown, const std::vector<Info>& others, const Fits& fits);

private:
    double lot(const double range[2]);

    bool on_ = false;
    uint64_t rng_ = 0;
    double until_ = 0;       // looks for so long...
    double served_ = 0;      // ... and only for so long once a message server is reached (0: that was so already, or nothing to wait for)
    double seen_ = -1;       // since when there is a game that fits
    double pick_ = 0;        // so long a better one is waited for then
    uint32_t to_ = 0;        // the lobby it went to last
    double opened_ = 0, shown_ = -1;
    std::vector<uint32_t> no_;    // lobbies that did not take it
    std::vector<uint32_t> been_;  // lobbies that its own was closed for: once each
    std::vector<std::pair<uint32_t, double>> there_;  // the others, and since when they are known
};

}  // namespace net
