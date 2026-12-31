// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "survival_goals.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace survival {

int medals(float time) {
    int n = 0;
    for (float m : kMedalTimes) n += time >= m;
    return n;
}

int targets(const float* best, int players, float team, float versus, Target out[kMaxTargets]) {
    int n = 0;
    if (versus > 0) {
        out[n++] = {Goal::Versus, versus, 0};
        return n;
    }
    float lowest = players > 0 ? 3.4e38f : 0.f;
    for (int p = 0; p < players && p < 5; ++p) {
        lowest = fminf(lowest, best[p]);
        if (best[p] > 0) out[n++] = {Goal::Player, best[p], p};
    }
    for (int m = 0; m < 3; ++m)
        if (kMedalTimes[m] > lowest) out[n++] = {Goal::Medal, kMedalTimes[m], m};
    if (team > 0) out[n++] = {Goal::Team, team, 0};
    std::stable_sort(out, out + n, [](const Target& a, const Target& b) { return a.time < b.time; });
    return n;
}

void Clock::start(const Target* t, int n) {
    n_ = n < 0 ? 0 : n > kMaxTargets ? kMaxTargets : n;
    for (int i = 0; i < n_; ++i) t_[i] = t[i];
    at_ = 0;
    told_ = -1;
    running = true;
    beaten = false;
}

Clock::Now Clock::update(float time) {
    Now now;
    if (!running || at_ >= n_) return now;
    const Target g = t_[at_];
    if (time >= g.time) {
        now.reached = true;
        now.goal = g;
        ++at_;
        told_ = -1;
        beaten = now.all = at_ >= n_;
        return now;
    }
    if (time > 0 && g.time - time <= kCountFrom) {
        const int s = static_cast<int>(time);
        now.second = s != told_;
        told_ = s;
    }
    return now;
}

float Clock::left(float time) const {
    if (at_ >= n_) return 0.f;
    const float whole = t_[at_].time - previous();
    if (whole <= 0) return 0.f;
    const float f = (t_[at_].time - time) / whole;
    return f < 0 ? 0 : f > 1 ? 1 : f;
}

void clock_text(float time, char out[16]) {
    const int cs = time > 0 && time < 360000.f ? static_cast<int>(time * 100.f + 0.001f) : 0;
    snprintf(out, 16, "%02d:%02d.%02d", cs / 6000 % 1000, cs / 100 % 60, cs % 100);
}

void Records::read(const char* text, size_t size) {
    v_.clear();
    for (size_t at = 0; at < size && v_.size() < 512;) {
        const char* from = text + at;
        const char* nl = static_cast<const char*>(memchr(from, '\n', size - at));
        const std::string line(from, nl ? static_cast<size_t>(nl - from) : size - at);
        at += line.size() + 1;
        const size_t tab = line.find('\t');
        if (tab == std::string::npos || !tab || line[0] == '/') continue;
        const float t = static_cast<float>(atof(line.c_str() + tab + 1));
        if (t > 0 && t < 360000.f) note(line.substr(0, tab), t);
    }
}

std::string Records::write() const {
    std::string s = "// Survival: the best time on each map, in seconds\n";
    for (const auto& r : v_) {
        char t[32];
        snprintf(t, sizeof t, "\t%.2f\n", static_cast<double>(r.second));
        s += r.first + t;
    }
    return s;
}

float Records::best(const std::string& key) const {
    for (const auto& r : v_)
        if (r.first == key) return r.second;
    return 0;
}

bool Records::note(const std::string& key, float time) {
    if (!(time > 0)) return false;
    for (auto& r : v_)
        if (r.first == key) {
            if (time <= r.second) return false;
            r.second = time;
            return true;
        }
    v_.push_back({key, time});
    return true;
}

std::string Records::team_key(const std::string& map, std::vector<std::string> names) {
    std::sort(names.begin(), names.end());
    std::string k = map + "|";
    for (std::string n : names) {
        for (char& c : n)
            if (c == '\t' || c == '\n' || c == '|') c = ' ';
        k += n + "|";
    }
    return k;
}

}  // namespace survival
