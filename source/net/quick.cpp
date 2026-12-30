// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See quick.h.
#include "quick.h"

#include <algorithm>

namespace net {

namespace {

// [Ours] seconds. It looks for a time in one of these ranges, by lot: of two who look at once, the first to give up hosts
// and the other one finds it. kServed: through the message servers (net/meet.h), from when one of them is reached: all
// lobbies there are known at once, and a new one within a second. kOnline: when none is. kHere: on this Wi-Fi only.
constexpr double kOnline[2] = {14.0, 24.0}, kHere[2] = {3.0, 7.0}, kServed[2] = {4.0, 9.0};
constexpr double kPick = 1.5;       // after the first game that fits: a better one may answer
constexpr double kPickAgain = 0.3;  // ... when it came for one that it knows of
constexpr double kRefused = 5.0;    // at least so long after a game that did not take it
constexpr double kOpen = 3.0;       // its lobby is on the others' lists for so long before it settles there,
constexpr double kOpenMost = 8.0;   // or open for so long, if it never gets there
constexpr double kComes = 2.5;      // so long another one's owner has to come over
constexpr size_t kGoes = 4;         // so often its lobby is closed for another one
constexpr size_t kThere = 64;

bool has(const std::vector<uint32_t>& v, uint32_t x) { return std::count(v.begin(), v.end(), x) != 0; }

}  // namespace

double Quick::lot(const double range[2]) {
    uint64_t z = (rng_ += 0x9E3779B97F4A7C15ull);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return range[0] + (range[1] - range[0]) * static_cast<double>((z ^ (z >> 31)) >> 44) / 1048575.0;
}

void Quick::start(bool online, uint32_t seed, double now) {
    *this = Quick();
    on_ = true;
    rng_ = seed;
    until_ = now + lot(online ? kOnline : kHere);
    served_ = online ? lot(kServed) : 0;
    pick_ = kPick;
}

Quick::Do Quick::look(double now, const Browser& list, const Meet& meet, const Fits& fits, Browser::Game* to) {
    if (served_ > 0 && meet.up()) {  // it won't be long now
        until_ = std::min(until_, now + served_);
        served_ = 0;
    }
    const Browser::Game* best = nullptr;
    for (const Browser::Game& g : list.games()) {
        if (!fits(g.info) || has(no_, g.info.lobby)) continue;
        const bool on = g.info.state != LobbyState::Lobby;
        const auto better = [&](const Browser::Game& o) {
            if (g.info.players != o.info.players) return g.info.players > o.info.players;
            if (on != (o.info.state != LobbyState::Lobby)) return !on;
            return g.ping < o.ping;
        };
        if (!best || better(*best)) best = &g;
    }
    if (best) {
        if (seen_ < 0) seen_ = now;
        if (now - seen_ < pick_) return Do::Look;
        *to = *best;
        to_ = best->info.lobby;
        return Do::Join;
    }
    if (now < until_) return Do::Look;
    for (const Meet::Far& g : meet.far(now, list))  // the way to one that fits is just being opened
        if (!g.hopeless && fits(g.info) && !has(no_, g.info.lobby)) return Do::Look;
    opened_ = now;
    shown_ = served_ > 0 ? now : -1;  // no server was reached all the time: nobody out there will see it soon
    there_.clear();
    return Do::Host;
}

void Quick::refused(double now) {
    no_.push_back(to_);
    until_ = std::max(until_, now + kRefused);
    seen_ = -1;
}

Quick::Do Quick::host(double now, uint32_t lobby, int players, bool shown, const std::vector<Info>& others, const Fits& fits) {
    if (players > 1 || been_.size() >= kGoes) return Do::Stay;
    if (shown && shown_ < 0) shown_ = now;
    bool comes = false;
    for (const Info& o : others) {
        if (o.lobby == lobby || o.state != LobbyState::Lobby || !fits(o) || has(been_, o.lobby) || has(no_, o.lobby)) continue;
        double since = -1;
        for (const auto& t : there_)
            if (t.first == o.lobby) since = t.second;
        if (since < 0) {
            if (there_.size() >= kThere) continue;
            there_.push_back({o.lobby, since = now});
        }
        // Only one of two may go, or they would just change places: the one with the higher number, and always to one that
        // isn't alone. The other one's owner may not know of this (another version, or a lobby that was opened by hand):
        // who should have come by now, doesn't.
        const bool ours = o.players > 1 || o.lobby < lobby;
        if (!ours && now - since < kComes) {
            comes = true;
            continue;
        }
        been_.push_back(o.lobby);
        until_ = now + lot(kServed);
        seen_ = -1;
        pick_ = kPickAgain;
        return Do::Again;
    }
    if (comes) return Do::Look;
    return now - opened_ >= kOpenMost || (shown_ >= 0 && now - shown_ >= kOpen) ? Do::Stay : Do::Look;
}

}  // namespace net
