// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "expresser.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

namespace talker {

namespace {
constexpr float kFollowupMaxDist = 1800.f;  // [SDK] rr_followup_maxdist
constexpr float kNoLength = 3.f;            // [SDK] NoteSpeaking: a line of no length blocks for 3 s

bool same(const std::string& a, const char* b) { return strcasecmp(a.c_str(), b) == 0; }

const std::string* value(const Facts& f, const char* key) {
    for (size_t i = f.size(); i-- > 0;)
        if (same(f[i].key, key)) return &f[i].value;
    return nullptr;
}

void put(Facts* f, const Fact& x) {  // the later one holds, as AppendCriteria and Merge do
    for (Fact& o : *f)
        if (o.key.size() == x.key.size() && strcasecmp(o.key.c_str(), x.key.c_str()) == 0) {
            o.value = x.value;
            return;
        }
    f->push_back(x);
}
}  // namespace

int priority(const std::string& c) {
    static const struct {
        const char* concept;
        int prio;
    } k[] = {{"PlayerReloading", 0}, {"TLK_IDLE", 0},         {"TLK_REMARK", 0},       {"PlayerExertionMajor", 0},
             {"PlayerExertionMinor", 0}, {"CallForRescue", 0}, {"PlayerTaunt", 2},      {"PlayerDeath", 3},
             // v1.0.6 [Bin] 0x1033b52b what "vocalize smartlook" says
             {"PlayerLook", 2},          {"PlayerLookHere", 2}, {"PlayerSpotWeapon", 2}, {"PlayerIncoming", 2},
             {"PlayerTransition", 3},    {"PlayerPickup", 3},  {"PlayerOutsideCheckpoint", 3}};
    for (const auto& x : k)
        if (same(c, x.concept)) return x.prio;
    return 1;
}

void split_facts(const std::string& spec, Facts* out) {
    size_t p = 0;
    while (p < spec.size()) {
        while (p < spec.size() && (spec[p] == ' ' || spec[p] == ',')) ++p;
        size_t e = p;
        while (e < spec.size() && spec[e] != ' ' && spec[e] != ',') ++e;
        const std::string item = spec.substr(p, e - p);
        p = e;
        const size_t c = item.find(':');
        if (c != std::string::npos && c != 0) out->push_back({item.substr(0, c), item.substr(c + 1)});
    }
}

void Speech::say_log(const char* fmt, ...) {
    if (!log) return;
    char b[384];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    log(b);
}

bool Speech::speaking(int id) const {
    const auto it = voices_.find(id);
    return it != voices_.end() && (it->second.until > now_ || it->second.accepted == now_);
}

void Speech::clear() {
    for (auto& v : voices_)
        if (v.second.playing) cast_.stop(v.first);
    voices_.clear();
    queue_.clear();
}

void Speech::hush(int id) {
    const auto it = voices_.find(id);
    if (it == voices_.end()) return;
    if (it->second.playing && it->second.until > now_) cast_.stop(id);
    voices_.erase(it);
}

void Speech::busy(int id, float seconds) {
    Voice& v = voices_[id];
    v = Voice();
    v.until = now_ + static_cast<double>(seconds);
    v.prio = 1 << 20;
}

Facts Speech::gather(int id, const std::string& concept, const Facts& extra, int issuer) {
    Facts f;
    put(&f, {"concept", concept});
    Facts state;
    cast_.facts(id, &state);
    for (const Fact& x : state) put(&f, x);
    put(&f, {"speaking", speaking(id) ? "1" : "0"});
    for (const Fact& x : extra) put(&f, x);
    float a[3], b[3];
    char num[24];
    auto distance = [&](int other, const char* key) {
        if (other == kNobody || !cast_.position(id, a) || !cast_.position(other, b)) return;
        snprintf(num, sizeof num, "%.1f", sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2])));
        put(&f, {key, num});
    };
    // [Bin] ModifyOrAppendDerivedCriteria: how far the one it is about is.
    if (const std::string* s = value(f, "Subject")) distance(cast_.find(*s), "dist_from_subject");
    distance(issuer, "dist_from_issuer");
    return f;
}

bool Speech::say(int id, const std::string& concept, const Facts& extra, int prio) {
    if (!cast_.alive(id)) return false;
    const auto it = voices_.find(id);
    if (it != voices_.end() && it->second.until > now_ && prio < it->second.prio) {
        say_log("talker: %s not speaking %s: priority %d is too low to interrupt", cast_.name(id).c_str(), concept.c_str(), prio);
        return false;
    }
    return speak(id, concept, extra, prio);
}

void Speech::last_words(int id, const std::string& concept, const Facts& extra) {
    dying_ = id;
    speak(id, concept, extra, priority(concept));
    dying_ = kNobody;
}

bool Speech::speak(int id, const std::string& concept, const Facts& extra, int prio) {
    if (id != dying_ && !cast_.alive(id)) return false;  // [SDK] FindResponse: the dead match nothing
    Line line;
    if (!rules_.find(cast_.name(id), gather(id, concept, extra, kNobody), &line)) {
        say_log("talker: %s has nothing to say to %s", cast_.name(id).c_str(), concept.c_str());
        return false;
    }
    dispatch(id, concept, line, extra, prio);
    return true;
}

void Speech::dispatch(int id, const std::string& concept, const Line& line, const Facts& extra, int prio) {
    float scene = 0, speech = 0;
    const bool silent = line.what.empty();  // a "print" answer, or none: nothing is played
    if (!silent) {
        if (line.scene && !cast_.length(line, &scene, &speech)) {
            say_log("talker: scene %s is not in scenes.txt (run sndconv)", line.what.c_str());
            return;
        }
        Voice& v = voices_[id];
        if (speaking(id)) {
            if (v.playing) cast_.stop(id);
            for (size_t i = queue_.size(); i-- > 0;)
                if (queue_[i].to == To::One && queue_[i].target == id) queue_.erase(queue_.begin() + static_cast<long>(i));
        }
        v.until = now_ + static_cast<double>(scene > 0 ? scene + line.predelay : kNoLength);
        v.accepted = now_;
        v.prio = prio;
        v.playing = true;
        v.last = id == dying_;
        say_log("talker: %s says %s to %s (rule %s)%s%s", cast_.name(id).c_str(), line.what.c_str(), concept.c_str(), line.rule.c_str(),
                line.has_fire ? ", fires" : "", line.has_then ? ", then more" : "");
        cast_.start(id, line);
    }
    rules_.said(cast_.name(id), line);
    if (line.has_fire) cast_.fire(line);
    if (!line.has_then) return;
    double at = now_ + static_cast<double>(line.then_delay);
    if (line.then_delay < 0) at = now_ - static_cast<double>(line.then_delay);
    else if (!silent) at += static_cast<double>(speech > 0 ? speech : scene);
    follow(id, line, extra, at);
}

void Speech::follow(int id, const Line& line, const Facts& extra, double at) {
    Later l;
    l.concept = line.then_concept;
    l.at = at;
    l.issuer = id;
    l.extra.push_back({"From", cast_.name(id)});
    split_facts(line.then_contexts, &l.extra);
    const std::string& who = line.then_who;
    const bool subject = same(who, "subject");
    if (same(who, "any")) l.to = To::Any;
    else if (same(who, "all")) l.to = To::All;
    else if (same(who, "self")) l.target = id;
    else if (subject || same(who, "from")) {
        if (const std::string* v = value(extra, subject ? "Subject" : "From")) l.target = cast_.find(*v);
    } else l.target = cast_.find(who);
    if (l.to == To::One && l.target == kNobody) {
        say_log("talker: follow-up %s for %s: no such speaker here", l.concept.c_str(), who.c_str());
        return;
    }
    queue_.push_back(std::move(l));
}

void Speech::any(const std::string& concept, const Facts& extra, int issuer, float delay) {
    Later l;
    l.concept = concept;
    l.extra = extra;
    l.at = now_ + static_cast<double>(delay);
    l.to = To::Any;
    l.issuer = issuer;
    queue_.push_back(std::move(l));
}

void Speech::after(int id, const std::string& concept, const Facts& extra, float delay) {
    Later l;
    l.concept = concept;
    l.extra = extra;
    l.at = now_ + static_cast<double>(delay);
    l.target = id;
    queue_.push_back(std::move(l));
}

void Speech::deliver(const Later& l) {
    if (l.to == To::One) {
        speak(l.target, l.concept, l.extra);
        return;
    }
    std::vector<int> ids;
    cast_.speakers(&ids);
    float from[3], at[3];
    const bool placed = l.issuer != kNobody && cast_.position(l.issuer, from);
    struct Answer {
        int id;
        Line line;
    };
    std::vector<Answer> best;
    float top = 0;
    for (const int id : ids) {
        if (id == l.issuer || !cast_.alive(id)) continue;
        if (placed) {
            if (!cast_.position(id, at)) continue;
            const float d2 = (at[0] - from[0]) * (at[0] - from[0]) + (at[1] - from[1]) * (at[1] - from[1]) + (at[2] - from[2]) * (at[2] - from[2]);
            if (d2 > kFollowupMaxDist * kFollowupMaxDist) continue;
        }
        Line line;
        if (!rules_.find(cast_.name(id), gather(id, l.concept, l.extra, l.issuer), &line)) continue;
        if (l.to == To::All) {
            dispatch(id, l.concept, line, l.extra, 1);
            continue;
        }
        if (line.score <= 0 || line.score < top) continue;
        if (line.score > top) best.clear();
        top = line.score;
        best.push_back({id, std::move(line)});
    }
    if (best.empty()) return;
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    const Answer& a = best[rng % best.size()];
    dispatch(a.id, l.concept, a.line, l.extra, 1);
}

void Speech::update(double now) {
    now_ = now;
    for (auto& v : voices_) {
        if (v.second.until <= now_) v.second.playing = false;
        else if (!v.second.last && !cast_.alive(v.first)) {
            if (v.second.playing) cast_.stop(v.first);
            v.second.until = 0;
            v.second.playing = false;
        }
    }
    // What is due now. What these lines queue waits for a later frame.
    std::vector<Later> due;
    for (size_t i = 0; i < queue_.size();) {
        if (queue_[i].at > now_) {
            ++i;
            continue;
        }
        due.push_back(std::move(queue_[i]));
        queue_.erase(queue_.begin() + static_cast<long>(i));
    }
    for (const Later& l : due) deliver(l);
}

}  // namespace talker
