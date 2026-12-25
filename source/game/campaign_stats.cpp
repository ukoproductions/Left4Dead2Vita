// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 the campaign's statistics and the stats crawl (see campaign_stats.h).
#include "campaign_stats.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>

#include "../shared/kv_text.h"

namespace cstats {

Survivor& Campaign::at(const char* character) {
    for (Survivor& s : survivors)
        if (strcasecmp(s.character.c_str(), character) == 0) return s;
    survivors.emplace_back();
    survivors.back().character = character;
    return survivors.back();
}

int32_t Campaign::total(Stat s) const {
    int32_t n = 0;
    for (const Survivor& v : survivors) n += v.v[s];
    return n;
}

namespace {

// A STAT_ type: the counter it reads (-1 computed), whether higher ranks first.
struct Type {
    const char* name;
    int stat;
    bool most;
};
constexpr int kInfectedKilled = -2, kAccuracy = -3, kHeadshotPercent = -4;
const Type kTypes[] = {
    {"STAT_MOST_DEATHS", Deaths, true},
    {"STAT_LEAST_INCAPS", Incaps, false},
    {"STAT_MOST_MEDKITS_USED", MedkitsUsed, true},
    {"STAT_MOST_PILLS_USED", PillsUsed, true},
    {"STAT_MOST_ADRENALINES_USED", AdrenalinesUsed, true},
    {"STAT_MOST_DEFIBRILLATORS_USED", DefibsUsed, true},
    {"STAT_MOST_PIPEBOMBS_USED", PipebombsUsed, true},
    {"STAT_MOST_MOLOTOVS_USED", MolotovsUsed, true},
    {"STAT_MOST_BOOMER_BILES_USED", BilesUsed, true},
    {"STAT_MOST_MELEE_KILLS", MeleeKills, true},
    {"STAT_MOST_HUNTERS_KILLED", HuntersKilled, true},
    {"STAT_MOST_BOOMERS_KILLED", BoomersKilled, true},
    {"STAT_MOST_SMOKERS_KILLED", SmokersKilled, true},
    {"STAT_MOST_CHARGERS_KILLED", ChargersKilled, true},
    {"STAT_MOST_JOCKEYS_KILLED", JockeysKilled, true},
    {"STAT_MOST_SPITTERS_KILLED", SpittersKilled, true},
    {"STAT_MOST_TANKS_KILLED", TanksKilled, true},
    {"STAT_MOST_WITCHES_KILLED", WitchesKilled, true},
    {"STAT_MOST_SPECIAL_INFECTED_KILLED", SpecialsKilled, true},
    {"STAT_MOST_COMMON_INFECTED_KILLED", CommonKilled, true},
    {"STAT_MOST_INFECTED_KILLED", kInfectedKilled, true},
    {"STAT_LEAST_DAMAGE_TAKEN", DamageTaken, false},
    {"STAT_LEAST_FRIENDLY_FIRE", FriendlyFire, false},
    {"STAT_MOST_WITCH_DISTURBANCES", WitchDisturbances, true},
    {"STAT_MOST_SAVES", Saves, true},
    {"STAT_MOST_PROTECTS", Protects, true},
    {"STAT_MOST_HEAL_OTHER", HealOther, true},
    {"STAT_MOST_ACCURATE", kAccuracy, true},
    {"STAT_MOST_HEADSHOT_PERCENT", kHeadshotPercent, true},
};

int32_t value_of(const Survivor& s, int stat) {
    switch (stat) {
        case kInfectedKilled: return s.v[CommonKilled] + s.v[SpecialsKilled];
        case kAccuracy: return s.v[Shots] > 0 ? s.v[Hits] * 100 / s.v[Shots] : 0;
        case kHeadshotPercent: return s.v[Hits] > 0 ? s.v[Headshots] * 100 / s.v[Hits] : 0;
        default: return stat >= 0 && stat < kStats ? s.v[stat] : 0;
    }
}

const kvt::Node* find(const std::vector<kvt::Node>& kids, const char* key) {
    for (const kvt::Node& n : kids)
        if (strcasecmp(n.key.c_str(), key) == 0) return &n;
    return nullptr;
}
std::string get(const kvt::Node& n, const char* key) {
    const kvt::Node* k = find(n.kids, key);
    return k ? k->value : std::string();
}
uint32_t color(const std::string& v, uint32_t dflt) {
    int r, g, b, a;
    if (sscanf(v.c_str(), "%d %d %d %d", &r, &g, &b, &a) != 4) return dflt;
    return (static_cast<uint32_t>(r & 255) << 24) | (static_cast<uint32_t>(g & 255) << 16) | (static_cast<uint32_t>(b & 255) << 8) |
           static_cast<uint32_t>(a & 255);
}
// [SDK] the localised "%s1" / "%s2" substitution.
std::string fill(std::string fmt, const std::string& s1, const std::string& s2 = std::string()) {
    for (size_t at; (at = fmt.find("%s1")) != std::string::npos;) fmt.replace(at, 3, s1);
    for (size_t at; (at = fmt.find("%s2")) != std::string::npos;) fmt.replace(at, 3, s2);
    return fmt;
}
Line::Font font_of(const std::string& f) {
    if (strcasecmp(f.c_str(), "OuttroStatsCrawlTitles") == 0) return Line::Titles;
    if (strcasecmp(f.c_str(), "OuttroStatsCrawlUnderline") == 0) return Line::Underline;
    return Line::Crawl;
}

}  // namespace

bool ranked(const Campaign& c, const char* type, std::vector<std::pair<int, int32_t>>* out) {
    out->clear();
    const Type* t = nullptr;
    for (const Type& k : kTypes)
        if (strcasecmp(k.name, type) == 0) t = &k;
    if (!t) return false;
    for (size_t i = 0; i < c.survivors.size(); ++i) out->emplace_back(static_cast<int>(i), value_of(c.survivors[i], t->stat));
    const bool most = t->most;
    std::stable_sort(out->begin(), out->end(),
                     [most](const std::pair<int, int32_t>& x, const std::pair<int, int32_t>& y) { return most ? x.second > y.second : x.second < y.second; });
    return true;
}

std::string mission_time_text(float seconds, const Localize& loc) {
    const int mins = static_cast<int>(seconds / 60.f);
    char h[16], m[16];
    snprintf(h, sizeof h, "%d", mins / 60);
    snprintf(m, sizeof m, "%d", mins % 60);
    if (mins >= 60) return fill(loc("#L4D_MissionTime_Format_Hours"), h, m);
    return std::string(m) + " " + loc(mins == 1 ? "#L4D_Minute" : "#L4D_Minutes");
}

bool build_crawl(const char* text, size_t size, const Campaign& c, const char* difficulty_token, const Localize& loc,
                 const std::function<std::string(const char*)>& shown_name, const std::function<bool(const char*)>& female,
                 Params* params, std::vector<Line>* lines) {
    lines->clear();
    std::vector<kvt::Node> root;
    kvt::KvLexer lx(text, text + size);
    kvt::parse_block(lx, root, 0);
    const kvt::Node* top = root.empty() ? nullptr : &root[0];
    if (!top) return false;
    Params p;
    if (const kvt::Node* pn = find(top->kids, "Params")) {
        auto f = [&](const char* k, float* v) {
            const std::string s = get(*pn, k);
            if (!s.empty()) *v = static_cast<float>(atof(s.c_str()));
        };
        f("titlefadestarttime", &p.title_fade_start);
        f("titlefadeintime", &p.title_fade_in);
        f("titlevisibletime", &p.title_visible);
        f("titlefadeouttime", &p.title_fade_out);
        f("maxtitlealpha", &p.max_title_alpha);
        f("backgroundfadeintime", &p.background_fade_in);
        f("skippabletime", &p.skippable);
        f("scrolldelay", &p.scroll_delay);
        f("scrolltime", &p.scroll_time);
        f("separation", &p.separation);
        p.text_rgba = color(get(*pn, "textcolor"), p.text_rgba);
        p.local_rgba = color(get(*pn, "localtextcolor"), p.local_rgba);
        p.image = get(*pn, "image");
    }
    *params = p;

    // The title block.
    int dead = 0;
    for (const Survivor& s : c.survivors) dead += s.alive ? 0 : 1;
    {
        Line l;
        l.font = Line::Title;
        l.title = true;
        l.a = dead == 0 ? loc("#L4D_Scenario_Finale_Won") : fill("%s1:", loc("#L4D_InMemoryOf"));
        lines->push_back(l);
        for (const Survivor& s : c.survivors) {
            if (s.alive) continue;
            Line n;
            n.font = Line::Title;
            n.title = true;
            n.a = s.player.empty() ? shown_name(s.character.c_str()) : s.player;
            lines->push_back(n);
        }
    }
    // The survivors.
    {
        Line h;
        h.font = Line::Underline;
        h.a = loc("#L4D360UI_Survivors");
        lines->push_back(h);
        lines->push_back(Line());
        for (const Survivor& s : c.survivors) {
            Line l;
            const std::string name = shown_name(s.character.c_str());
            std::string role;
            if (s.player.empty()) {
                l.a = name;
                role = loc(female(s.character.c_str()) ? "#L4D360UI_Loading_As_Herself" : "#L4D360UI_Loading_As_Himself");
            } else {
                l.a = s.player;
                role = loc(("#L4D360UI_Loading_As_" + name).c_str());
            }
            l.b = s.alive ? role : fill("%s1 (%s2)", role, loc("#L4D_Deceased"));
            lines->push_back(l);
        }
    }
    // The template.
    const kvt::Node* tpl = find(top->kids, "OuttroTemplate");
    if (tpl) {
        for (const kvt::Node& n : tpl->kids) {
            Line l;
            if (!n.block) {  // " " " ": a blank line
                l.a = n.key == " " ? std::string() : loc(n.key.c_str());
                lines->push_back(l);
                continue;
            }
            l.font = font_of(get(n, "font"));
            l.a = loc(get(n, "title").c_str());
            const std::string type = get(n, "type");
            if (strcasecmp(n.key.c_str(), "header") == 0) {
                lines->push_back(l);
            } else if (strcasecmp(n.key.c_str(), "statline") == 0) {
                char b[32];
                if (strcasecmp(type.c_str(), "STAT_MISSION_TIME") == 0) l.b = mission_time_text(c.mission_time, loc);
                else if (strcasecmp(type.c_str(), "STAT_DIFFICULTY") == 0) l.b = loc(difficulty_token);
                else if (strcasecmp(type.c_str(), "STAT_RESTARTS") == 0) {
                    snprintf(b, sizeof b, "%d", c.restarts);
                    l.b = b;
                }
                lines->push_back(l);
            } else if (strcasecmp(n.key.c_str(), "statblock") == 0) {
                std::vector<std::pair<int, int32_t>> order;
                if (!ranked(c, type.c_str(), &order)) continue;
                const int count = atoi(get(n, "numplayers").c_str());
                std::string fmt = get(n, "format");
                if (fmt.empty()) fmt = "%d";
                for (size_t i = 0; i < order.size() && static_cast<int>(i) < count; ++i) {
                    const Survivor& s = c.survivors[static_cast<size_t>(order[i].first)];
                    Line::Row r;
                    char b[32];
                    snprintf(b, sizeof b, fmt.c_str(), static_cast<int>(order[i].second));
                    r.value = b;
                    r.name = s.player.empty() ? shown_name(s.character.c_str()) : s.player;
                    r.local = s.local;
                    l.rows.push_back(r);
                }
                lines->push_back(l);
            }
        }
        // The tagline: every infected the survivors killed, its digits grouped in threes with
        // commas ([Bin] 0x102c3780). [Est] placed last, after the template's blank lines.
        Line t;
        char b[32];
        snprintf(b, sizeof b, "%d", static_cast<int>(c.total(CommonKilled) + c.total(SpecialsKilled)));
        std::string grouped;
        const size_t len = strlen(b);
        for (size_t i = 0; i < len; ++i) {
            grouped += b[i];
            const size_t left = len - 1 - i;
            if (left > 0 && left % 3 == 0) grouped += ',';
        }
        t.a = fill(loc("#L4D_Stat_Tagline"), grouped);
        lines->push_back(t);
    }
    return true;
}

}  // namespace cstats
