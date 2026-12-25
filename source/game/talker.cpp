// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

#include "talker.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

namespace talker {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
    return s;
}

bool ieq(const std::string& a, const char* b) { return strcasecmp(a.c_str(), b) == 0; }

// Tokens of the talker grammar: quoted strings, { }, words; "\n" marks a line end (the
// response and rule entries are line based). // comments run to the line end.
struct Tok {
    std::string s;
    bool quoted = false;
    bool nl = false;
};

std::vector<Tok> tokenize(const std::string& t) {
    std::vector<Tok> out;
    size_t i = 0;
    const size_t n = t.size();
    while (i < n) {
        const char c = t[i];
        if (c == '\n') {
            Tok k;
            k.nl = true;
            out.push_back(k);
            ++i;
            continue;
        }
        if (isspace(static_cast<unsigned char>(c))) { ++i; continue; }
        if (c == '/' && i + 1 < n && t[i + 1] == '/') {
            while (i < n && t[i] != '\n') ++i;
            continue;
        }
        Tok k;
        if (c == '"') {
            size_t j = i + 1;
            while (j < n && t[j] != '"' && t[j] != '\n') ++j;
            k.s = t.substr(i + 1, j - i - 1);
            k.quoted = true;
            i = j < n && t[j] == '"' ? j + 1 : j;
        } else if (c == '{' || c == '}') {
            k.s = std::string(1, c);
            ++i;
        } else {
            size_t j = i;
            while (j < n && !isspace(static_cast<unsigned char>(t[j])) && t[j] != '"' && t[j] != '{' && t[j] != '}') {
                if (t[j] == '/' && j + 1 < n && t[j + 1] == '/') break;
                ++j;
            }
            k.s = t.substr(i, j - i);
            i = j;
        }
        out.push_back(k);
    }
    return out;
}

bool is_number(const std::string& s, float* v) {
    if (s.empty()) return false;
    char* end = nullptr;
    const double d = strtod(s.c_str(), &end);
    if (end == s.c_str() || *end != 0) return false;
    *v = static_cast<float>(d);
    return true;
}

}  // namespace

float System::frand() {
    rng ^= rng << 13;
    rng ^= rng >> 17;
    rng ^= rng << 5;
    return static_cast<float>(rng >> 8) / 16777216.f;
}

size_t System::responses() const {
    size_t n = 0;
    for (const Group& g : groups_) n += g.r.size();
    return n;
}

bool System::load(const std::function<bool(const std::string&, std::string*)>& read, const std::vector<std::string>& roots) {
    bool any = false;
    for (const std::string& r : roots) {
        std::string text;
        if (!read(r, &text)) continue;
        any = true;
        parse(text, read, 0);
    }
    index_rules();
    return any;
}

// v0.63.3: every query used to score all the rules (8,922 in the game's files, about 290 us a
// query on a PC, milliseconds on the Vita, and a survivor's turn can ask four speakers). A rule
// whose required criterion is "concept" equal to a word can only match a query of that concept
// (test(): a word that is not a number compares case-blind), so it is filed under it.
void System::index_rules() {
    by_concept_.clear();
    any_concept_.clear();
    fact_ids_.clear();
    for (Criterion& c : crit_) {
        c.any.clear();
        for (const std::string& n : c.any_of) {
            const int k = find_crit(n);
            if (k >= 0) c.any.push_back(k);
        }
        c.fact = c.any_of.empty() ? fact_ids_.emplace(lower(c.key), static_cast<int>(fact_ids_.size())).first->second : -1;
        c.is_num = is_number(c.m.text, &c.num);
    }
    known_.assign(fact_ids_.size(), Known());
    said_.assign(crit_.size(), 0);
    for (size_t ri = 0; ri < rules_.size(); ++ri) {
        int gate = -1;
        for (int c : rules_[ri].crit) {
            const Criterion& cr = crit_[static_cast<size_t>(c)];
            float v;
            if (cr.required && cr.any_of.empty() && !cr.m.numeric && !cr.m.negate && ieq(cr.key, "concept") && !is_number(cr.m.text, &v)) {
                gate = c;
                break;
            }
        }
        if (gate >= 0) by_concept_[lower(crit_[static_cast<size_t>(gate)].m.text)].push_back(static_cast<int>(ri));
        else any_concept_.push_back(static_cast<int>(ri));
    }
}

System::Matcher System::make_matcher(const std::string& raw) const {
    // [SDK] "value", "!=value", ">n", ">=n", "<n", "<=n", "a,b" (both bounds), enumeration
    // references "[Enum::Name]" inside any of them.
    Matcher m;
    std::string s = raw;
    // Enumerations.
    for (size_t p = s.find('['); p != std::string::npos; p = s.find('[')) {
        const size_t q = s.find(']', p);
        if (q == std::string::npos) break;
        const auto it = enums_.find(lower(s.substr(p + 1, q - p - 1)));
        char b[32];
        snprintf(b, sizeof b, "%g", it == enums_.end() ? 0.f : it->second);
        s = s.substr(0, p) + b + s.substr(q + 1);
    }
    if (s.size() >= 2 && s[0] == '!' && s[1] == '=') {
        m.negate = true;
        s = s.substr(2);
    }
    const bool rel = !s.empty() && (s[0] == '<' || s[0] == '>');
    if (rel) {
        m.numeric = true;
        size_t start = 0;
        while (start < s.size() && m.nb < 2) {
            size_t end = s.find(',', start);
            if (end == std::string::npos) end = s.size();
            std::string part = s.substr(start, end - start);
            int op = 5;
            if (part.compare(0, 2, "<=") == 0) { op = 2; part = part.substr(2); }
            else if (part.compare(0, 2, ">=") == 0) { op = 4; part = part.substr(2); }
            else if (!part.empty() && part[0] == '<') { op = 1; part = part.substr(1); }
            else if (!part.empty() && part[0] == '>') { op = 3; part = part.substr(1); }
            m.op[m.nb] = op;
            m.v[m.nb] = static_cast<float>(atof(part.c_str()));
            ++m.nb;
            start = end + 1;
        }
    } else {
        m.text = s;
    }
    return m;
}

bool System::test(const Matcher& m, const std::string& value) const {
    bool ok;
    if (m.numeric) {
        // A missing fact reads as "" = 0. [SDK]
        const float x = static_cast<float>(atof(value.c_str()));
        ok = true;
        for (int i = 0; i < m.nb && ok; ++i) {
            switch (m.op[i]) {
                case 1: ok = x < m.v[i]; break;
                case 2: ok = x <= m.v[i]; break;
                case 3: ok = x > m.v[i]; break;
                case 4: ok = x >= m.v[i]; break;
                default: ok = x == m.v[i]; break;
            }
        }
    } else {
        float a, b;
        if (is_number(m.text, &a) && is_number(value.empty() ? std::string("0") : value, &b)) ok = a == b;
        else ok = strcasecmp(m.text.c_str(), value.c_str()) == 0;
    }
    return ok != m.negate;
}

int System::find_crit(const std::string& name) const {
    const auto it = crit_index_.find(lower(name));
    return it == crit_index_.end() ? -1 : it->second;
}

bool System::crit_matches(int ci, const Facts& f, int depth) const {
    const Criterion& c = crit_[static_cast<size_t>(ci)];
    if (!c.any_of.empty()) {
        if (depth > 8) return false;
        for (const std::string& n : c.any_of) {
            const int k = find_crit(n);
            if (k >= 0 && crit_matches(k, f, depth + 1)) return true;
        }
        return false;
    }
    const std::string* v = nullptr;
    for (const Fact& x : f)
        if (strcasecmp(x.key.c_str(), c.key.c_str()) == 0) { v = &x.value; break; }
    static const std::string kEmpty;
    return test(c.m, v ? *v : kEmpty);
}

// v0.67.0 The same answers as crit_matches(), for one query after another: the facts are filed under the numbers of their
// keys once, and a criterion that many rules share is tested once. Before, each rule compared each of its criteria's keys
// with each of up to 100 facts by name; on a Vita the survivors asked for one line took 28 to 266 ms of a single frame
// (the logs of 0.66.0: "talk").
void System::look_up(const Facts& f) {
    if (++query_ >= 0x7FFFFFFFu) {
        query_ = 1;
        for (Known& k : known_) k.query = 0;
        std::fill(said_.begin(), said_.end(), 0u);
    }
    std::string key;
    for (const Fact& x : f) {
        key.assign(x.key);
        for (char& c : key) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
        const auto it = fact_ids_.find(key);
        if (it == fact_ids_.end()) continue;
        Known& k = known_[static_cast<size_t>(it->second)];
        if (k.query == query_) continue;  // the first of that name counts
        k = Known();
        k.value = &x.value;
        k.query = query_;
    }
}

bool System::holds(int ci, int depth) {
    uint32_t& said = said_[static_cast<size_t>(ci)];
    if (said >> 1 == query_) return (said & 1) != 0;
    const Criterion& c = crit_[static_cast<size_t>(ci)];
    bool ok = false;
    if (!c.any_of.empty()) {
        if (depth > 8) return false;
        for (size_t i = 0; i < c.any.size() && !ok; ++i) ok = holds(c.any[i], depth + 1);
        if (depth == 0) said = query_ << 1 | (ok ? 1u : 0u);  // deeper, the limit above may have had a say
        return ok;
    }
    Known& k = known_[static_cast<size_t>(c.fact)];
    const bool there = k.query == query_;  // a missing fact reads as "" = 0. [SDK]
    if (there && !k.read && (c.m.numeric || c.is_num)) {
        k.read = true;
        k.is_num = k.value->empty() || is_number(*k.value, &k.num);
        k.lead = k.is_num ? k.num : static_cast<float>(atof(k.value->c_str()));
    }
    if (c.m.numeric) {
        const float x = there ? k.lead : 0.f;
        ok = true;
        for (int i = 0; i < c.m.nb && ok; ++i) {
            switch (c.m.op[i]) {
                case 1: ok = x < c.m.v[i]; break;
                case 2: ok = x <= c.m.v[i]; break;
                case 3: ok = x > c.m.v[i]; break;
                case 4: ok = x >= c.m.v[i]; break;
                default: ok = x == c.m.v[i]; break;
            }
        }
    } else if (c.is_num && (!there || k.is_num)) {
        ok = c.num == (there ? k.num : 0.f);
    } else {
        ok = strcasecmp(c.m.text.c_str(), there ? k.value->c_str() : "") == 0;
    }
    ok = ok != c.m.negate;
    said = query_ << 1 | (ok ? 1u : 0u);
    return ok;
}

bool System::parse(const std::string& text, const std::function<bool(const std::string&, std::string*)>& read, int depth) {
    const std::vector<Tok> t = tokenize(text);
    size_t i = 0;
    const size_t n = t.size();
    auto skip_nl = [&]() { while (i < n && t[i].nl) ++i; };
    auto rest_of_line = [&]() {
        std::vector<std::string> v;
        while (i < n && !t[i].nl) v.push_back(t[i++].s);
        return v;
    };
    // One response entry: type, what, then parameters to the end of the line.
    auto parse_response = [&](const std::vector<std::string>& w, Response* r) -> bool {
        if (w.empty()) return false;
        if (ieq(w[0], "scene")) r->scene = true;
        else if (ieq(w[0], "speak")) r->scene = false;
        else if (ieq(w[0], "print") || ieq(w[0], "sentence") || ieq(w[0], "response") || ieq(w[0], "entityio")) r->none = true;
        else return false;
        if (w.size() > 1) r->what = w[1];
        for (size_t k = 2; k < w.size(); ++k) {
            const std::string& p = w[k];
            auto num = [&](size_t at) { return at < w.size() ? static_cast<float>(atof(w[at].c_str())) : 0.f; };
            if (ieq(p, "predelay") && k + 1 < w.size()) {
                const std::string& v = w[++k];
                const size_t c = v.find(',');
                r->predelay_lo = static_cast<float>(atof(v.c_str()));
                r->predelay_hi = c != std::string::npos ? static_cast<float>(atof(v.c_str() + c + 1)) : r->predelay_lo;
            } else if (ieq(p, "odds")) {
                r->odds = num(++k);
            } else if (ieq(p, "weight")) {
                r->weight = num(++k);
            } else if (ieq(p, "speakonce")) {
                r->speakonce = true;
            } else if (ieq(p, "fire") && k + 3 < w.size()) {
                // [Data] fire <target> <input> <delay>
                r->has_fire = true;
                r->fire_target = w[k + 1];
                r->fire_input = w[k + 2];
                r->fire_delay = num(k + 3);
                k += 3;
            } else if (ieq(p, "then") && k + 4 < w.size()) {
                // [Data] then <who> <concept> <contexts> <delay>
                r->has_then = true;
                r->then_who = w[k + 1];
                r->then_concept = w[k + 2];
                r->then_contexts = w[k + 3];
                r->then_delay = num(k + 4);
                k += 4;
            } else if (ieq(p, "delay") || ieq(p, "respeakdelay") || ieq(p, "weapondelay") || ieq(p, "soundlevel") ||
                       ieq(p, "displayfirst") || ieq(p, "displaylast")) {
                ++k;  // not used [Ours]
            }
        }
        return true;
    };
    while (i < n) {
        skip_nl();
        if (i >= n) break;
        const std::string kw = t[i].s;
        ++i;
        if (kw.size() > 1 && kw[0] == '#' && ieq(kw, "#include")) {
            if (i < n && depth < 16) {
                std::string path = "scripts/" + t[i].s;
                ++i;
                std::string inc;
                if (read(path, &inc)) parse(inc, read, depth + 1);
                else if (log) {
                    char b[256];
                    snprintf(b, sizeof b, "talker: #include %s not found", path.c_str());
                    log(b);
                }
            }
            continue;
        }
        if (ieq(kw, "enumeration")) {
            if (i >= n) break;
            const std::string en = t[i++].s;
            skip_nl();
            if (i < n && t[i].s == "{" && !t[i].quoted) {
                ++i;
                while (i < n && !(t[i].s == "}" && !t[i].quoted)) {
                    if (t[i].nl) { ++i; continue; }
                    const std::string k = t[i++].s;
                    while (i < n && t[i].nl) ++i;
                    if (i < n) enums_[lower(en + "::" + k)] = static_cast<float>(atof(t[i++].s.c_str()));
                }
                ++i;
            }
            continue;
        }
        if (ieq(kw, "criterion") || ieq(kw, "criteria")) {
            std::vector<std::string> w;
            Criterion c;
            if (i >= n) break;
            c.name = t[i++].s;
            if (i < n && t[i].s == "{" && !t[i].quoted) {
                ++i;
                while (i < n && !(t[i].s == "}" && !t[i].quoted)) {
                    if (!t[i].nl) c.any_of.push_back(t[i].s);
                    ++i;
                }
                ++i;
                w = rest_of_line();
            } else {
                w = rest_of_line();
                if (w.size() >= 2) {
                    c.key = w[0];
                    c.m = make_matcher(w[1]);
                }
                if (!w.empty()) w.erase(w.begin(), w.begin() + (w.size() >= 2 ? 2 : 1));
            }
            for (size_t k = 0; k < w.size(); ++k) {
                if (ieq(w[k], "required")) c.required = true;
                else if (ieq(w[k], "weight") && k + 1 < w.size()) c.weight = static_cast<float>(atof(w[++k].c_str()));
            }
            const std::string key = lower(c.name);
            const auto it = crit_index_.find(key);
            if (it != crit_index_.end()) {
                crit_[static_cast<size_t>(it->second)] = c;  // a later definition replaces it [Ours]
            } else {
                crit_index_[key] = static_cast<int>(crit_.size());
                crit_.push_back(c);
            }
            continue;
        }
        if (ieq(kw, "response")) {
            if (i >= n) break;
            Group g;
            g.name = t[i++].s;
            if (i < n && !t[i].nl && !(t[i].s == "{" && !t[i].quoted)) {
                // One line: response Name scene "x" ...
                Response r;
                if (parse_response(rest_of_line(), &r)) g.r.push_back(r);
            } else {
                skip_nl();
                if (i < n && t[i].s == "{" && !t[i].quoted) {
                    ++i;
                    while (i < n && !(t[i].s == "}" && !t[i].quoted)) {
                        if (t[i].nl) { ++i; continue; }
                        std::vector<std::string> w;
                        bool closed = false;
                        while (i < n && !t[i].nl) {
                            if (t[i].s == "}" && !t[i].quoted) { closed = true; break; }
                            w.push_back(t[i++].s);
                        }
                        if (!w.empty()) {
                            if (ieq(w[0], "norepeat")) g.norepeat = true;
                            else if (ieq(w[0], "sequential")) g.sequential = true;
                            else if (ieq(w[0], "permitrepeats")) g.permitrepeats = true;
                            else {
                                Response r;
                                if (parse_response(w, &r)) g.r.push_back(r);
                            }
                        }
                        if (closed) break;
                    }
                    if (i < n) ++i;
                }
            }
            const std::string key = lower(g.name);
            const auto it = group_index_.find(key);
            if (it != group_index_.end()) {
                groups_[static_cast<size_t>(it->second)] = g;
            } else {
                group_index_[key] = static_cast<int>(groups_.size());
                groups_.push_back(g);
            }
            continue;
        }
        if (ieq(kw, "rule")) {
            if (i >= n) break;
            Rule r;
            r.name = t[i++].s;
            skip_nl();
            if (i < n && t[i].s == "{" && !t[i].quoted) {
                ++i;
                while (i < n && !(t[i].s == "}" && !t[i].quoted)) {
                    if (t[i].nl) { ++i; continue; }
                    std::vector<std::string> w;
                    bool closed = false;
                    while (i < n && !t[i].nl) {
                        if (t[i].s == "}" && !t[i].quoted) { closed = true; break; }
                        w.push_back(t[i++].s);
                    }
                    if (w.empty()) { if (closed) break; continue; }
                    if (ieq(w[0], "criteria") || ieq(w[0], "criterion")) {
                        for (size_t k = 1; k < w.size(); ++k) {
                            const int c = find_crit(w[k]);
                            if (c >= 0) r.crit.push_back(c);
                            else if (verbose && log) {
                                char b[256];
                                snprintf(b, sizeof b, "talker: rule %s: unknown criterion %s", r.name.c_str(), w[k].c_str());
                                log(b);
                            }
                        }
                    } else if (ieq(w[0], "response")) {
                        for (size_t k = 1; k < w.size(); ++k) r.groups.push_back(w[k]);
                    } else if (ieq(w[0], "applycontext") && w.size() > 1) {
                        r.apply = r.apply.empty() ? w[1] : r.apply + "," + w[1];
                    } else if (ieq(w[0], "applycontexttoworld")) {
                        r.to_world = true;
                    } else if (ieq(w[0], "matchonce")) {
                        r.matchonce = true;
                    }
                    if (closed) break;
                }
                if (i < n) ++i;
            }
            rules_.push_back(r);
            continue;
        }
        // Anything else: skip the line.
        while (i < n && !t[i].nl) ++i;
    }
    return true;
}

int System::pick(Group& g) {
    const int nr = static_cast<int>(g.r.size());
    if (nr == 0) return -1;
    if (g.sequential) {
        if (g.next >= nr) {
            if (g.norepeat) { g.disabled = true; return -1; }
            g.next = 0;
        }
        return g.next++;
    }
    // [SDK] random among the responses not yet used (all of them with permitrepeats); once all
    // are used they become available again, unless norepeat (the group is then spent).
    float total = 0;
    for (const Response& r : g.r)
        if (!(r.speakonce && r.used) && (g.permitrepeats || !r.used)) total += r.weight > 0 ? r.weight : 1;
    if (total <= 0) {
        if (g.norepeat) { g.disabled = true; return -1; }
        for (Response& r : g.r)
            if (!r.speakonce) r.used = false;
        for (const Response& r : g.r)
            if (!(r.speakonce && r.used)) total += r.weight > 0 ? r.weight : 1;
        if (total <= 0) return -1;
    }
    float x = frand() * total;
    for (int k = 0; k < nr; ++k) {
        const Response& r = g.r[static_cast<size_t>(k)];
        if ((r.speakonce && r.used) || (!g.permitrepeats && r.used)) continue;
        x -= r.weight > 0 ? r.weight : 1;
        if (x <= 0) return k;
    }
    for (int k = nr - 1; k >= 0; --k)
        if (!(g.r[static_cast<size_t>(k)].speakonce && g.r[static_cast<size_t>(k)].used) && (g.permitrepeats || !g.r[static_cast<size_t>(k)].used))
            return k;
    return -1;
}

bool System::speak(const std::string& speaker, Facts f, Line* out) {
    if (!find(speaker, std::move(f), out)) return false;
    said(speaker, *out);
    return true;
}

void System::said(const std::string& speaker, const Line& line) {
    if (!line.apply.empty()) apply_contexts(speaker, line.apply, line.to_world);
}

bool System::find(const std::string& speaker, Facts f, Line* out) {
    // The speaker's contexts as they are, the world's with the "world" prefix. [SDK]
    auto add_ctx = [&](const std::string& who, const char* prefix) {
        const auto it = ctx_.find(lower(who));
        if (it == ctx_.end()) return;
        for (const auto& kv : it->second) {
            if (kv.second.until >= 0 && kv.second.until <= time_) continue;
            f.push_back({prefix + kv.first, kv.second.value});
        }
    };
    add_ctx(speaker, "");
    add_ctx("", "world");
    char rn[16];
    snprintf(rn, sizeof rn, "%d", static_cast<int>(frand() * 100.f));
    f.push_back({"randomnum", rn});
    std::vector<int> best;
    float best_score = -1;
    auto score_rule = [&](size_t ri) {
        const Rule& r = rules_[ri];
        if (r.disabled || r.crit.empty()) return;
        float score = 0;
        for (int c : r.crit) {
            const Criterion& cr = crit_[static_cast<size_t>(c)];
            if (reference_ ? crit_matches(c, f, 0) : holds(c, 0)) score += cr.weight;
            else if (cr.required) return;
        }
        if (score > best_score) { best_score = score; best.clear(); }
        if (score == best_score) best.push_back(static_cast<int>(ri));
    };
    if (reference_) {
        for (size_t ri = 0; ri < rules_.size(); ++ri) score_rule(ri);
    } else {
        look_up(f);
        // The query's concept as crit_matches reads it: the first fact of that name.
        const std::string* cv = nullptr;
        for (const Fact& x : f)
            if (ieq(x.key, "concept")) { cv = &x.value; break; }
        static const std::vector<int> kNone;
        const auto it = by_concept_.find(lower(cv ? *cv : std::string()));
        const std::vector<int>& a = it == by_concept_.end() ? kNone : it->second;
        const std::vector<int>& b = any_concept_;
        // Both lists in rule order, merged: the same rules scored in the same order as the
        // full scan, so ties and the random picks after it come out the same.
        size_t i = 0, j = 0;
        while (i < a.size() || j < b.size()) {
            if (j >= b.size() || (i < a.size() && a[i] < b[j])) score_rule(static_cast<size_t>(a[i++]));
            else score_rule(static_cast<size_t>(b[j++]));
        }
    }
    if (best.empty()) return false;
    // Ties at random; a rule whose groups are all spent gives way to the next one. [SDK]
    while (!best.empty()) {
        const size_t pi = static_cast<size_t>(frand() * static_cast<float>(best.size())) % best.size();
        Rule& r = rules_[static_cast<size_t>(best[pi])];
        best.erase(best.begin() + static_cast<long>(pi));
        for (const std::string& gn : r.groups) {
            const auto it = group_index_.find(lower(gn));
            if (it == group_index_.end()) continue;
            Group& g = groups_[static_cast<size_t>(it->second)];
            if (g.disabled) continue;
            const int k = pick(g);
            if (k < 0) continue;
            Response& resp = g.r[static_cast<size_t>(k)];
            if (resp.odds < 100.f && frand() * 100.f >= resp.odds) return false;  // [SDK] odds: no line this time
            resp.used = true;
            if (g.sequential == false && g.norepeat) {
                bool all = true;
                for (const Response& x : g.r) all = all && x.used;
                if (all) g.disabled = true;
            }
            out->apply = r.apply;
            out->to_world = r.to_world;
            out->score = best_score;
            if (r.matchonce) r.disabled = true;
            out->speaker = speaker;
            out->rule = r.name;
            out->group = g.name;
            out->scene = resp.scene && !resp.none;
            out->what = resp.none ? std::string() : resp.what;
            out->predelay = resp.predelay_lo + (resp.predelay_hi - resp.predelay_lo) * frand();
            out->has_fire = resp.has_fire;
            out->fire_target = resp.fire_target;
            out->fire_input = resp.fire_input;
            out->fire_param = resp.fire_param;
            out->fire_delay = resp.fire_delay;
            out->has_then = resp.has_then;
            out->then_who = resp.then_who;
            out->then_concept = resp.then_concept;
            out->then_contexts = resp.then_contexts;
            out->then_delay = resp.then_delay;
            if (verbose && log) {
                char b[384];
                snprintf(b, sizeof b, "talker: %s -> rule %s (score %.1f), %s", speaker.c_str(), r.name.c_str(), best_score, out->what.c_str());
                log(b);
            }
            return true;
        }
        // A rule with nothing left to say still applies its contexts? No: it gives way. [Ours]
    }
    return false;
}

void System::set_context(const std::string& speaker, const std::string& key, const std::string& value, float duration) {
    Ctx c;
    c.value = value;
    c.until = duration > 0 ? time_ + duration : -1.f;
    ctx_[lower(speaker)][lower(key)] = c;
}

void System::apply_contexts(const std::string& speaker, const std::string& spec, bool world) {
    size_t s = 0;
    while (s < spec.size()) {
        size_t e = spec.find(',', s);
        if (e == std::string::npos) e = spec.size();
        const std::string item = spec.substr(s, e - s);
        s = e + 1;
        const size_t a = item.find(':');
        if (a == std::string::npos) continue;
        const size_t b = item.find(':', a + 1);
        std::string key = item.substr(0, a);
        while (!key.empty() && isspace(static_cast<unsigned char>(key[0]))) key.erase(0, 1);
        const std::string value = item.substr(a + 1, b == std::string::npos ? std::string::npos : b - a - 1);
        const float dur = b == std::string::npos ? 0.f : static_cast<float>(atof(item.c_str() + b + 1));
        set_context(world ? std::string() : speaker, key, value, dur);
    }
}

void System::reset_contexts() { ctx_.clear(); }

std::string System::context(const std::string& speaker, const std::string& key) const {
    const auto it = ctx_.find(lower(speaker));
    if (it == ctx_.end()) return std::string();
    const auto k = it->second.find(lower(key));
    if (k == it->second.end() || (k->second.until >= 0 && k->second.until <= time_)) return std::string();
    return k->second.value;
}

std::string normalize_scene(const std::string& file) {
    std::string s = lower(file);
    for (char& c : s)
        if (c == '\\') c = '/';
    return s;
}

bool Scenes::load(const char* text, size_t size) {
    // Lines: "<scene>" <milliseconds> <sound> [<sound> ...]
    map_.clear();
    of_maps_.clear();
    size_t i = 0;
    while (i < size) {
        size_t e = i;
        while (e < size && text[e] != '\n') ++e;
        std::string line(text + i, e - i);
        i = e + 1;
        if (line.empty() || line[0] != '"') continue;
        const size_t q = line.find('"', 1);
        if (q == std::string::npos) continue;
        Scene sc;
        mapscene::Info part;
        bool of_map = false;
        const std::string name = normalize_scene(line.substr(1, q - 1));
        size_t p = q + 1;
        int field = 0;
        while (p < line.size()) {
            while (p < line.size() && isspace(static_cast<unsigned char>(line[p]))) ++p;
            size_t w = p;
            while (w < line.size() && !isspace(static_cast<unsigned char>(line[w]))) ++w;
            if (w > p) {
                const std::string tok = line.substr(p, w - p);
                if (field++ == 0) {  // "2561" or, from 0.63.0's sndconv, "2561/1613"; "-1" (0.66.0): no such scene
                    of_map = part.missing = tok[0] == '-';
                    sc.seconds = static_cast<float>(atof(tok.c_str())) / 1000.f;
                    const size_t sl = tok.find('/');
                    if (sl != std::string::npos) sc.speech = static_cast<float>(atof(tok.c_str() + sl + 1)) / 1000.f;
                }
                else if (tok[0] == '=') {
                    of_map = true;
                    part.cast.push_back(tok.substr(1));
                }
                else if (tok[0] == '!') {
                    mapscene::Event ev;
                    const size_t a = tok.find('@'), b = a == std::string::npos ? a : tok.find('@', a + 1);
                    ev.output = atoi(tok.c_str() + 1);
                    if (a != std::string::npos) ev.at = static_cast<float>(atof(tok.c_str() + a + 1)) / 1000.f;
                    if (b != std::string::npos) ev.actor = tok.substr(b + 1);
                    of_map = true;
                    if (ev.output > 0) part.events.push_back(std::move(ev));
                }
                else {
                    Sound x;
                    const size_t a = tok.find('@'), b = a == std::string::npos ? a : tok.find('@', a + 1);
                    x.name = tok.substr(0, a);
                    if (a != std::string::npos) {
                        x.timed = true;
                        x.at = static_cast<float>(atof(tok.c_str() + a + 1)) / 1000.f;
                        if (b != std::string::npos) x.actor = tok.substr(b + 1);
                    }
                    sc.sounds.push_back(std::move(x));
                }
            }
            p = w;
        }
        if (of_map) {
            for (const Sound& x : sc.sounds) part.events.push_back({x.at, 0, x.actor, x.name});
            std::stable_sort(part.events.begin(), part.events.end(), [](const mapscene::Event& a, const mapscene::Event& b) { return a.at < b.at; });
            part.seconds = sc.seconds;
            of_maps_[name] = part;
        }
        if (!part.missing) map_[name] = sc;
    }
    return !map_.empty();
}

bool Scenes::map_scene(const std::string& file, mapscene::Info* out) const {
    const auto it = of_maps_.find(normalize_scene(file));
    if (it == of_maps_.end()) return false;
    *out = it->second;
    return true;
}

const Scenes::Scene* Scenes::find(const std::string& file) const {
    const auto it = map_.find(normalize_scene(file));
    return it == map_.end() ? nullptr : &it->second;
}

}  // namespace talker
