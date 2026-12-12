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

bool SoundMixers::load(const char* text, size_t size, const char* mixer) {
    rules_.clear();
    const std::vector<Line> ls = lines_of(text, text + size);
    // Top level: "MixGroups" { rows }, "SoundMixers" { "<name>" { rows } ... }, "MixLayers" ...
    std::string top, sub;
    int depth = 0;
    std::string pending;  // a lone token waiting for its "{"
    struct MixerRow {
        std::string group;
        float vol, level;
    };
    std::vector<MixerRow> vols;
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
        if (depth == 1 && strcasecmp(top.c_str(), "MixGroups") == 0 && l.tok.size() >= 6) {
            // group, wave substring, classname substring, channel, sndlvl min, sndlvl max, ...
            Rule r;
            r.group = l.tok[0];
            r.wave = l.tok[1];
            r.classname = l.tok[2];
            r.channel = l.tok[3];
            r.lvl_min = l.tok[4].empty() ? -1.f : static_cast<float>(atof(l.tok[4].c_str()));
            r.lvl_max = l.tok[5].empty() ? -1.f : static_cast<float>(atof(l.tok[5].c_str()));
            rules_.push_back(r);
        } else if (depth == 2 && strcasecmp(top.c_str(), "SoundMixers") == 0 && strcasecmp(sub.c_str(), mixer) == 0 &&
                   l.tok.size() >= 2) {
            // [Bin engine.dll] the columns are volume, level, dsp, solo, mute; each read value
            // below 0 counts as 0, a missing one as 1.
            auto col = [&](size_t k) { return l.tok.size() > k ? std::max(0.f, static_cast<float>(atof(l.tok[k].c_str()))) : 1.f; };
            vols.push_back({l.tok[0], col(1), col(2)});
        }
    }
    for (Rule& r : rules_)
        for (const auto& v : vols)
            if (strcasecmp(v.group.c_str(), r.group.c_str()) == 0) {
                r.vol = v.vol;
                r.level = v.level;
            }
    return !rules_.empty();
}

float SoundMixers::volume(const MixSource& s, float* level) const {
    if (level) *level = 1.f;
    for (const Rule& r : rules_) {
        if (r.vol < 0.f) continue;  // a group the active mixer does not set
        if (!contains_nocase(s.wave, r.wave)) continue;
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
        if (level) *level = r.level;
        return r.vol;
    }
    return 1.f;
}

}  // namespace snd
