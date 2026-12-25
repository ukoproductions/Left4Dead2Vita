// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 the campaign's gameplay statistics and the finale's stats crawl.
//
// [Data] scripts/stats_crawl.txt: "Params" (scroll and title timing, colours, the title image)
// and "OuttroTemplate", the crawl's lines: blank lines, "header" (a centred title), "statline"
// (title and one value: STAT_MISSION_TIME, STAT_DIFFICULTY, STAT_RESTARTS) and "statblock"
// (title and the top "numplayers" survivors for one STAT_* type, "format" for its numbers).
// [Bin] client.dll CStatsCrawl (facts only):
//   - the title block (0x102c2bc0), in InstructorTitle: "#L4D_Scenario_Finale_Won" when no
//     survivor died, else "#L4D_InMemoryOf" ("%s1:") and each dead survivor's name;
//   - then the survivors (0x102c30b0): "#L4D360UI_Survivors" in OuttroStatsCrawlUnderline, a
//     blank line, and per survivor its player name with "as <character>"
//     (#L4D360UI_Loading_As_<Name>), or for a bot its character's name with "as Himself" /
//     "as Herself"; a dead one's role reads "%s1 (%s2)" with "#L4D_Deceased";
//   - then the template (0x102c3580), ending with "#L4D_Stat_Tagline" (the infected killed).
// Statblock order: MOST_ types highest first, LEAST_ types lowest first [Est: from the type
// names; the sort's own code is not read]. MOST_ACCURATE is hits per shot and
// MOST_HEADSHOT_PERCENT headshots per hit, as percentages.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

namespace cstats {

enum Stat : uint8_t {
    Deaths, Incaps, MedkitsUsed, PillsUsed, AdrenalinesUsed, DefibsUsed, PipebombsUsed, MolotovsUsed, BilesUsed,
    MeleeKills, HuntersKilled, BoomersKilled, SmokersKilled, ChargersKilled, JockeysKilled, SpittersKilled, TanksKilled,
    WitchesKilled, SpecialsKilled, CommonKilled, DamageTaken, FriendlyFire, WitchDisturbances, Saves, Protects, HealOther,
    Shots, Hits, Headshots, TankDamage, WitchDamage,
    kStats
};

// One survivor of the campaign, by character (the talker name: "Gambler", "Producer", ...).
struct Survivor {
    std::string character;  // talker name
    std::string player;     // the player's name (PSN name), "" for a bot
    bool local = false;     // this Vita's player
    bool alive = true;      // at the escape
    int32_t v[kStats] = {};
};

class Campaign {
public:
    void reset() {
        survivors.clear();
        mission_time = 0;
        restarts = 0;
    }
    // The survivor's slot, made when first seen.
    Survivor& at(const char* character);
    void add(const char* character, Stat s, int n = 1) { at(character).v[s] += n; }
    int32_t total(Stat s) const;

    std::vector<Survivor> survivors;
    float mission_time = 0;  // seconds played in the campaign
    int restarts = 0;
};

// One crawl line. `a` alone is centred; with `b` (or rows), `a` ends 8 pixels left of the centre
// and `b` starts 8 right of it ([Bin] 0x102c0710). Rows: each a value and a name, one line apart.
struct Line {
    enum Font : uint8_t { Crawl, Titles, Underline, Title };  // OuttroStatsCrawl / ...Titles / ...Underline / InstructorTitle
    Font font = Crawl;
    std::string a, b;
    struct Row {
        std::string value, name;
        bool local = false;  // drawn in "localtextcolor"
    };
    std::vector<Row> rows;
    bool title = false;      // the title block's (shown still, with the title image)
};

struct Params {
    float scroll_delay = 0, scroll_time = 57.f, separation = 5.f;           // [Bin] defaults
    float title_fade_start = 0, title_fade_in = 3.f, title_visible = 3.f, title_fade_out = 8.f;
    float max_title_alpha = 255.f, background_fade_in = 3.f, skippable = 8.f;
    uint32_t text_rgba = 0xFF0000FFu, local_rgba = 0xFF0000FFu;
    std::string image;
};

// Looks up a "#token" (else returns the text itself), UTF-8.
using Localize = std::function<std::string(const char*)>;

// Reads stats_crawl.txt's Params and builds its lines for `c`. `difficulty` is the
// "#L4D360UI_Difficulty_..." token of the game's difficulty; a character's shown name comes
// from `shown_name(talker)` ("Nick") and its gender from `female(talker)`.
bool build_crawl(const char* text, size_t size, const Campaign& c, const char* difficulty_token, const Localize& loc,
                 const std::function<std::string(const char*)>& shown_name, const std::function<bool(const char*)>& female,
                 Params* params, std::vector<Line>* lines);

// "%s1 hours, %s2 minutes" or "N minute(s)" for the campaign's time ([Data] L4D_MissionTime_Format_Hours,
// L4D_Minute / L4D_Minutes).
std::string mission_time_text(float seconds, const Localize& loc);

// The survivors sorted for a STAT_ type ("STAT_MOST_DEATHS"); false if the type is unknown.
bool ranked(const Campaign& c, const char* type, std::vector<std::pair<int, int32_t>>* out);

}  // namespace cstats
