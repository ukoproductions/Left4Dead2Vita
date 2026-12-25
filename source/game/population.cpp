// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "population.h"

#include <ctype.h>
#include <stdlib.h>
#include <strings.h>

namespace population {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

// KeyValues tokens: words or quoted strings, { and }; // comments.
std::vector<std::string> tokens(const char* t, size_t n) {
    std::vector<std::string> out;
    size_t i = 0;
    while (i < n) {
        const char c = t[i];
        if (isspace(static_cast<unsigned char>(c))) { ++i; continue; }
        if (c == '/' && i + 1 < n && t[i + 1] == '/') {
            while (i < n && t[i] != '\n') ++i;
            continue;
        }
        if (c == '{' || c == '}') {
            out.emplace_back(1, c);
            ++i;
            continue;
        }
        if (c == '"') {
            size_t j = i + 1;
            while (j < n && t[j] != '"') ++j;
            out.emplace_back(t + i + 1, j - i - 1);
            i = j + 1;
            continue;
        }
        size_t j = i;
        while (j < n && !isspace(static_cast<unsigned char>(t[j])) && t[j] != '{' && t[j] != '}' && t[j] != '"') ++j;
        out.emplace_back(t + i, j - i);
        i = j;
    }
    return out;
}

}  // namespace

bool Table::load(const char* text, size_t size) {
    sets_.clear();
    const std::vector<std::string> t = tokens(text, size);
    size_t i = 0;
    // "Population" { <set> { <model> <weight> ... } ... }
    while (i < t.size() && t[i] != "{") ++i;
    ++i;
    while (i + 1 < t.size() && t[i] != "}") {
        Set s;
        s.name = lower(t[i]);
        if (t[i + 1] != "{") { ++i; continue; }
        i += 2;
        while (i + 1 < t.size() && t[i] != "}") {
            Entry e;
            e.model = lower(t[i]);
            e.weight = static_cast<float>(atof(t[i + 1].c_str()));
            if (e.weight > 0) {
                s.total += e.weight;
                s.entries.push_back(e);
            }
            i += 2;
        }
        ++i;  // }
        sets_.push_back(s);
    }
    return !sets_.empty();
}

int Table::find(const char* name) const {
    if (!name || !*name) return -1;
    for (size_t k = 0; k < sets_.size(); ++k)
        if (strcasecmp(sets_[k].name.c_str(), name) == 0) return static_cast<int>(k);
    return -1;
}

int Table::pick_set(const char* place, const char* region, bool mob) const {
    const char* const order[3] = {place, region, "default"};
    for (const char* n : order) {
        if (!n || !*n) continue;
        const int base = find(n);
        if (base < 0) continue;
        if (mob) {
            const int m = find((std::string(n) + "_mob").c_str());
            if (m >= 0) return m;
        }
        return base;
    }
    return -1;
}

}  // namespace population
