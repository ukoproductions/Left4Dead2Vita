// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.43: who the common infected are, by place ([Data] scripts/population.txt: named sets of
// common models with weights). A nav area's place name picks its set; an area without a
// matching place uses the .nav's region name (the L4D2 header string, e.g. "c1streets"), else
// "default" [Ours: the fallback order]. Mobs use "<set>_mob" when the file has one ([Data] the
// "_mob" sets, e.g. defaultmilltown_mob). Platform-independent; host-tested.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

namespace population {

struct Entry {
    std::string model;  // lower case, e.g. "common_male_ceda"
    float weight = 0;
};

struct Set {
    std::string name;   // lower case
    std::vector<Entry> entries;
    float total = 0;
};

class Table {
public:
    bool load(const char* text, size_t size);
    size_t count() const { return sets_.size(); }
    int find(const char* name) const;  // any case; -1 if none
    const Set& set(int i) const { return sets_[static_cast<size_t>(i)]; }
    // The set for an area: its place, else the region, else "default"; mob: "<set>_mob" first.
    int pick_set(const char* place, const char* region, bool mob) const;
    // A weighted pick from set `i` among models for which `usable(model)` is true; "" if none.
    template <class F>
    std::string pick_model(int i, float r01, F usable) const {
        if (i < 0) return std::string();
        const Set& s = sets_[static_cast<size_t>(i)];
        float total = 0;
        for (const Entry& e : s.entries)
            if (usable(e.model)) total += e.weight;
        if (total <= 0) return std::string();
        float x = r01 * total;
        for (const Entry& e : s.entries) {
            if (!usable(e.model)) continue;
            x -= e.weight;
            if (x <= 0) return e.model;
        }
        for (size_t k = s.entries.size(); k-- > 0;)
            if (usable(s.entries[k].model)) return s.entries[k].model;
        return std::string();
    }

private:
    std::vector<Set> sets_;
};

}  // namespace population
