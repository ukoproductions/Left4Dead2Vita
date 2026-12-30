// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See soundmix.h.
#include "soundmix.h"

#include <ctype.h>
#include <algorithm>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

namespace snd {

namespace {

// Splits the text into lines of quoted tokens; braces and // comments are dropped, and a line
// with a lone token followed by "{" opens a block.
struct Line {
    std::vector<std::string> tok;
    bool open = false, close = false;
};

std::vector<Line> lines_of(const char* p, const char* end) {
    std::vector<Line> out;
    Line cur;
    auto flush = [&]() {
        if (!cur.tok.empty() || cur.open || cur.close) out.push_back(cur);
        cur = Line();
    };
    while (p < end) {
        const char c = *p;
        if (c == '\n') {
            flush();
            ++p;
        } else if (c == '/' && p + 1 < end && p[1] == '/') {
            while (p < end && *p != '\n') ++p;
        } else if (c == '"') {
            const char* q = ++p;
            while (p < end && *p != '"' && *p != '\n') ++p;
            cur.tok.emplace_back(q, p);
            if (p < end && *p == '"') ++p;
        } else if (c == '{') {
            flush();
            cur.open = true;
            flush();
            ++p;
        } else if (c == '}') {
            flush();
            cur.close = true;
            flush();
            ++p;
        } else {
            ++p;
        }
    }
    flush();
    return out;
}

bool contains_nocase(const char* hay, const std::string& needle) {
    if (needle.empty()) return true;
    const size_t n = needle.size();
    for (const char* h = hay; *h; ++h)
        if (strncasecmp(h, needle.c_str(), n) == 0) return true;
    return false;
}

}  // namespace

int SoundMixers::group_index(const std::string& name) {
    for (size_t k = 0; k < groups_.size(); ++k)
        if (strcasecmp(groups_[k].name.c_str(), name.c_str()) == 0) return static_cast<int>(k);
    Group g;
    g.name = name;
    groups_.push_back(g);
    return static_cast<int>(groups_.size()) - 1;
}

SoundMixers::Layer* SoundMixers::find_layer(const char* name) {
    for (Layer& l : layers_)
        if (strcasecmp(l.name.c_str(), name) == 0) return &l;
    return nullptr;
}

bool SoundMixers::load(const char* text, size_t size, const char* mixer) {
    rules_.clear();
    set_of_.clear();
    sets_.clear();
    groups_.clear();
    layers_.clear();
    last_update_ = -1;
    const std::vector<Line> ls = lines_of(text, text + size);
    // Top level: "MixGroups" { rows }, "SoundMixers" { "<name>" { rows } ... },
    // "MixLayers" { "<name>" { rows } ... }, "LayerTriggers" { rows }.
    std::string top, sub;
    int depth = 0;
    std::string pending;  // a lone token waiting for its "{"
    for (const Line& l : ls) {
        if (l.open) {
            ++depth;
            if (depth == 1) top = pending;
            else if (depth == 2) sub = pending;
            pending.clear();
            continue;
        }
        if (l.close) {
            if (depth == 2) sub.clear();
            if (depth == 1) top.clear();
            if (depth > 0) --depth;
            continue;
        }
        if (l.tok.size() == 1) {
            pending = l.tok[0];
            continue;
        }
        // [Bin] a missing volume, level or dsp column counts as 1, a missing solo or mute as 0;
        // a value below 0 as 0.
        auto col = [&](size_t k, float missing) {
            return l.tok.size() > k ? std::max(0.f, static_cast<float>(atof(l.tok[k].c_str()))) : missing;
        };
        if (depth == 1 && strcasecmp(top.c_str(), "MixGroups") == 0 && l.tok.size() >= 6) {
            // group, wave substring, classname substring, channel, sndlvl min, sndlvl max, ...
            Rule r;
            r.group = l.tok[0];
            r.wave = l.tok[1];
            r.classname = l.tok[2];
            r.channel = l.tok[3];
            r.lvl_min = l.tok[4].empty() ? -1.f : static_cast<float>(atof(l.tok[4].c_str()));
            r.lvl_max = l.tok[5].empty() ? -1.f : static_cast<float>(atof(l.tok[5].c_str()));
            r.index = group_index(r.group);
            rules_.push_back(r);
        } else if (depth == 2 && strcasecmp(top.c_str(), "SoundMixers") == 0 && strcasecmp(sub.c_str(), mixer) == 0 &&
                   l.tok.size() >= 2) {
            Group& g = groups_[static_cast<size_t>(group_index(l.tok[0]))];
            g.vol = col(1, 1.f);
            g.level = col(2, 1.f);
            g.dsp = col(3, 1.f);
            g.solo = col(4, 0.f);
            g.mute = col(5, 0.f);
        } else if (depth == 2 && strcasecmp(top.c_str(), "MixLayers") == 0 && l.tok.size() >= 2) {
            Layer* y = find_layer(sub.c_str());
            if (!y) {
                layers_.emplace_back();
                y = &layers_.back();
                y->name = sub;
            }
            y->groups.push_back({group_index(l.tok[0]), col(1, 1.f), col(2, 1.f), col(3, 1.f), col(4, 0.f), col(5, 0.f)});
        } else if (depth == 1 && strcasecmp(top.c_str(), "LayerTriggers") == 0 && l.tok.size() >= 2) {
            if (Layer* y = find_layer(l.tok[0].c_str()))
                y->triggers.push_back({group_index(l.tok[1]), col(2, 0.f), col(3, 1.f), col(4, 0.f), col(5, 0.f)});
        }
    }
    apply_layers();
    return !rules_.empty();
}

void SoundMixers::rules_of(const char* wave, std::vector<uint16_t>* out) const {
    out->clear();
    for (size_t k = 0; k < rules_.size() && k < 0xFFFF; ++k)
        if (contains_nocase(wave, rules_[k].wave)) out->push_back(static_cast<uint16_t>(k));
}

MixMatch SoundMixers::match(const MixSource& s) const {
    MixMatch m;
    std::vector<uint16_t> own;
    const std::vector<uint16_t>* of = &own;
    if (s.wave_id < 0) {
        rules_of(s.wave, &own);
    } else {
        const size_t id = static_cast<size_t>(s.wave_id);
        if (set_of_.size() <= id) set_of_.resize(id + 256, 0);
        if (!set_of_[id]) {
            rules_of(s.wave, &own);
            size_t k = 0;
            while (k < sets_.size() && sets_[k] != own) ++k;
            if (k == sets_.size()) sets_.push_back(own);
            set_of_[id] = static_cast<uint16_t>(k + 1);
        }
        of = &sets_[set_of_[id] - 1u];
    }
    for (const uint16_t at : *of) {
        const Rule& r = rules_[at];
        if (!r.classname.empty()) {
            if (strcasecmp(r.classname.c_str(), "localPlayer") == 0) {
                if (!s.local_player) continue;
            } else if (!contains_nocase(s.classname, r.classname)) {
                continue;
            }
        }
        if (!r.channel.empty() && atoi(r.channel.c_str()) != s.channel) continue;
        if (r.lvl_min >= 0.f && s.soundlevel < r.lvl_min) continue;
        if (r.lvl_max >= 0.f && s.soundlevel > r.lvl_max) continue;
        if (m.mix < 0 && groups_[static_cast<size_t>(r.index)].vol >= 0.f) m.mix = static_cast<int16_t>(r.index);
        bool have = false;
        for (int k = 0; k < m.count; ++k) have |= m.groups[k] == r.index;
        if (!have && m.count < kMaxMixGroups) m.groups[m.count++] = static_cast<int16_t>(r.index);
    }
    return m;
}

float SoundMixers::factor(int mix) const {
    if (mix < 0 || static_cast<size_t>(mix) >= groups_.size()) return 1.f;
    const Group& g = groups_[static_cast<size_t>(mix)];
    float v = g.vol * g.lvol;
    v *= 1.f - (1.f - g.lmute) * g.mute;
    if (solo_total_ > 0.f) v *= 1.f - solo_total_ + std::max(g.solo, g.lsolo);
    return v;
}

float SoundMixers::level(int mix) const {
    if (mix < 0 || static_cast<size_t>(mix) >= groups_.size()) return 1.f;
    const Group& g = groups_[static_cast<size_t>(mix)];
    return g.level * g.llevel;
}

float SoundMixers::volume(const MixSource& s, float* level) const {
    const MixMatch m = match(s);
    if (level) *level = this->level(m.mix);
    return factor(m.mix);
}

void SoundMixers::apply_layers() {
    auto clamp01 = [](float x) { return x < 0.f ? 0.f : x > 1.f ? 1.f : x; };
    std::vector<float> total(groups_.size(), 0.f);
    for (Group& g : groups_) {
        g.lvol = g.llevel = 1.f;
        g.lsolo = g.lmute = 0.f;
    }
    for (const Layer& y : layers_)
        for (const LayerGroup& e : y.groups) total[static_cast<size_t>(e.group)] += y.amount;
    for (const Layer& y : layers_)
        for (const LayerGroup& e : y.groups) {
            Group& g = groups_[static_cast<size_t>(e.group)];
            const float t = total[static_cast<size_t>(e.group)];
            if (!(t > 0.f)) continue;
            const float w = y.amount / t * y.amount;
            g.lvol = clamp01(g.lvol + (e.vol - 1.f) * w);
            g.llevel = clamp01(g.llevel + (e.level - 1.f) * w);
            g.lsolo = clamp01(g.lsolo + e.solo * w);
            g.lmute = clamp01(g.lmute + e.mute * w);
        }
    solo_total_ = 0.f;
    for (const Group& g : groups_) solo_total_ = std::max(solo_total_, std::max(g.vol >= 0.f ? g.solo : 0.f, g.lsolo));
}

void SoundMixers::update(const float* totals, double now) {
    if (last_update_ >= 0 && now - last_update_ < 0.1 && now >= last_update_) return;
    const double dt = 0.1;
    last_update_ = now;
    for (Layer& y : layers_) {
        if (y.triggers.empty()) continue;  // set by the game (set_layer)
        float most = 0, target = 0, attack = 0, release = 0;
        for (const Trigger& t : y.triggers) {
            most = std::max(most, t.amount);
            if (totals && totals[t.group] > t.threshold) target = std::max(target, t.amount);
            attack = std::max(attack, t.attack);
            release = std::max(release, t.release);
        }
        if (target == y.amount) continue;
        const float time = target > y.amount ? attack : release;
        if (time <= 0.f) {
            y.amount = target;
            continue;
        }
        const float step = static_cast<float>(dt) / time * most;
        if (target > y.amount) y.amount = std::min(target, y.amount + step);
        else y.amount = std::max(target, y.amount - step);
    }
    apply_layers();
}

void SoundMixers::set_layer(const char* name, float amount) {
    if (Layer* y = find_layer(name)) {
        y->amount = amount;
        apply_layers();
    }
}

float SoundMixers::layer(const char* name) const {
    for (const Layer& y : layers_)
        if (strcasecmp(y.name.c_str(), name) == 0) return y.amount;
    return 0.f;
}

}  // namespace snd
