// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "pill_change.h"

#include <algorithm>

namespace pills {

Needs needs(const One* team, int n) {
    Needs out;
    bool last = false, have = false;
    for (int k = 0; k < n; ++k) {
        const One& s = team[k];
        if (!s.alive) continue;
        if (s.health < kCritical) out.kits += !s.kit;
        else out.kits -= s.kit;
        last = last || s.last_life;
        have = have || s.defibrillator;
    }
    out.defibrillator = last && !have;
    return out;
}

void Change::start(std::vector<Thing> medicine) {
    things_ = std::move(medicine);
    std::stable_sort(things_.begin(), things_.end(), [](const Thing& a, const Thing& b) { return a.flow < b.flow; });
    wait_ = 0;
}

size_t Change::left() const {
    size_t n = 0;
    for (const Thing& t : things_) n += !t.done;
    return n;
}

void Change::step(float dt, float leader, const One* team, int n, const World& w) {
    if ((wait_ -= dt) > 0) return;
    wait_ = kEvery;
    Needs want = needs(team, n);
    for (Thing& t : things_) {
        if (t.done) continue;
        if (t.flow <= leader - kBehind) {
            t.done = true;
            continue;
        }
        if (t.flow > leader + kAhead) break;
        const Is is = w.is(t.item);
        if (is == Is::Gone) continue;
        if (is == Is::Defibrillator) {
            want.defibrillator = false;
        } else if (is == Is::Kit) {
            --want.kits;
        } else if (w.seen(t.item)) {
            t.done = true;
        } else if (want.kits > 0) {
            w.become(t.item, Is::Kit);
            --want.kits;
        } else if (want.defibrillator) {
            w.become(t.item, Is::Defibrillator);
            want.defibrillator = false;
        }
    }
}

}  // namespace pills
