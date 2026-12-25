// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.60.0 game/campaign_stats.h (the finale's stats crawl) and game/time_scale.h (func_timescale).
#include <string.h>

#include <string>
#include <vector>

#include "test.h"
#include "campaign_stats.h"
#include "time_scale.h"

namespace {

// A crawl script in stats_crawl.txt's layout (our own text, not the game's file).
const char kScript[] =
    "\"StatsCrawl\"\n{\n"
    "  \"Params\"\n  {\n    \"scrolldelay\" \"5\"\n    \"scrolltime\" \"60\"\n    \"separation\" \"3\"\n"
    "    \"textcolor\" \"255 255 255 255\"\n    \"localtextcolor\" \"235 235 97 255\"\n    \"skippabletime\" \"8\"\n"
    "    \"image\" \"vgui/title\"\n  }\n"
    "  \"OuttroTemplate\"\n  {\n"
    "    \" \" \" \"\n"
    "    \"header\" { \"title\" \"#Head\" \"font\" \"OuttroStatsCrawlTitles\" }\n"
    "    \"statline\" { \"title\" \"#Restarts\" \"type\" \"STAT_RESTARTS\" }\n"
    "    \"statblock\" { \"title\" \"#Deaths\" \"type\" \"STAT_MOST_DEATHS\" \"numplayers\" \"2\" }\n"
    "    \"statblock\" { \"title\" \"#FF\" \"type\" \"STAT_LEAST_FRIENDLY_FIRE\" \"numplayers\" \"4\" }\n"
    "    \"statblock\" { \"title\" \"#Acc\" \"type\" \"STAT_MOST_ACCURATE\" \"format\" \"%d%%\" \"numplayers\" \"1\" }\n"
    "  }\n}\n";

std::string loc(const char* t) {
    if (!strcmp(t, "#L4D_Stat_Tagline")) return "%s1 harmed.";
    if (!strcmp(t, "#L4D_InMemoryOf")) return "In Memory of";
    if (!strcmp(t, "#L4D_Deceased")) return "Deceased";
    if (!strcmp(t, "#L4D360UI_Loading_As_Himself")) return "as Himself";
    if (!strcmp(t, "#L4D360UI_Loading_As_Nick")) return "as Nick";
    return t;
}
std::string shown(const char* c) { return !strcmp(c, "Gambler") ? "Nick" : !strcmp(c, "Coach") ? "Coach" : c; }
bool female(const char*) { return false; }

cstats::Campaign team() {
    cstats::Campaign c;
    c.at("Gambler").player = "Me";
    c.at("Gambler").local = true;
    c.at("Coach");
    c.add("Coach", cstats::Deaths, 2);
    c.add("Gambler", cstats::Deaths, 1);
    c.add("Gambler", cstats::FriendlyFire, 3);
    c.add("Gambler", cstats::Shots, 10);
    c.add("Gambler", cstats::Hits, 4);
    c.add("Coach", cstats::Shots, 10);
    c.add("Coach", cstats::Hits, 9);
    c.add("Gambler", cstats::CommonKilled, 1200);
    c.add("Coach", cstats::SpecialsKilled, 34);
    c.restarts = 2;
    c.at("Coach").alive = false;
    return c;
}

}  // namespace

TEST(crawl_reads_params_and_template) {
    const cstats::Campaign c = team();
    cstats::Params p;
    std::vector<cstats::Line> lines;
    CHECK(cstats::build_crawl(kScript, sizeof kScript - 1, c, "#Normal", loc, shown, female, &p, &lines));
    CHECK_NEAR(p.scroll_delay, 5.f, 1e-6);
    CHECK_NEAR(p.scroll_time, 60.f, 1e-6);
    CHECK_NEAR(p.separation, 3.f, 1e-6);
    CHECK_NEAR(p.title_fade_in, 3.f, 1e-6);  // not in the file: the code's default
    CHECK_EQ(p.local_rgba, 0xEBEB61FFu);
    CHECK(p.image == "vgui/title");
    // The title block: a survivor died, so "In Memory of:" and the dead one's name.
    CHECK(lines.size() > 2);
    CHECK(lines[0].title && lines[0].a == "In Memory of:");
    CHECK(lines[1].title && lines[1].a == "Coach");
}

TEST(crawl_survivors_and_blocks) {
    const cstats::Campaign c = team();
    cstats::Params p;
    std::vector<cstats::Line> lines;
    cstats::build_crawl(kScript, sizeof kScript - 1, c, "#Normal", loc, shown, female, &p, &lines);
    const cstats::Line* me = nullptr;
    const cstats::Line* coach = nullptr;
    const cstats::Line* deaths = nullptr;
    const cstats::Line* ff = nullptr;
    const cstats::Line* acc = nullptr;
    const cstats::Line* restarts = nullptr;
    for (const cstats::Line& l : lines) {
        if (l.a == "Me") me = &l;
        if (l.a == "Coach" && !l.title) coach = &l;
        if (l.a == "#Deaths") deaths = &l;
        if (l.a == "#FF") ff = &l;
        if (l.a == "#Acc") acc = &l;
        if (l.a == "#Restarts") restarts = &l;
    }
    CHECK(me && me->b == "as Nick");
    CHECK(coach && coach->b == "as Himself (Deceased)");
    CHECK(restarts && restarts->b == "2");
    // MOST_: highest first, cut to numplayers.
    CHECK(deaths && deaths->rows.size() == 2);
    CHECK(deaths->rows[0].name == "Coach" && deaths->rows[0].value == "2");
    CHECK(deaths->rows[1].name == "Me" && deaths->rows[1].local);
    // LEAST_: lowest first.
    CHECK(ff && ff->rows.size() == 2 && ff->rows[0].name == "Coach" && ff->rows[1].value == "3");
    // Accuracy: hits per shot, as a percentage.
    CHECK(acc && acc->rows.size() == 1 && acc->rows[0].value == "90%");
    // The tagline last, the kills grouped in threes.
    CHECK(lines.back().a == "1,234 harmed.");
}

TEST(mission_time_text) {
    auto l = [](const char* t) -> std::string {
        if (!strcmp(t, "#L4D_MissionTime_Format_Hours")) return "%s1 hours, %s2 minutes";
        if (!strcmp(t, "#L4D_Minute")) return "minute";
        return "minutes";
    };
    CHECK(cstats::mission_time_text(61.f, l) == "1 minute");
    CHECK(cstats::mission_time_text(45.f * 60.f, l) == "45 minutes");
    CHECK(cstats::mission_time_text(125.f * 60.f, l) == "2 hours, 5 minutes");
}

TEST(time_scale_blends_on_real_time) {
    // c1m4's timeScalein: desiredTimescale .035, acceleration 0.1, minBlendRate 0.033,
    // blendDeltaMultiplier 3.
    timescale::Blend b;
    CHECK_NEAR(b.update(1.f / 30.f), 1.f, 1e-6);  // nothing asked: 1
    b.blend_to(0.035f, 0.1f, 0.033f, 3.f);
    float prev = 1.f;
    float t = 0;
    for (int i = 0; i < 600 && prev > 0.0351f; ++i) {
        const float v = b.update(1.f / 30.f);
        CHECK(v <= prev + 1e-6f);
        prev = v;
        t += 1.f / 30.f;
    }
    CHECK_NEAR(prev, 0.035f, 1e-4);
    CHECK(t > 0.5f);  // a blend, not a jump
    b.blend_to(1.f, 0.1f, 0.033f, 3.f);
    for (int i = 0; i < 2000; ++i) prev = b.update(1.f / 30.f);
    CHECK_NEAR(prev, 1.f, 1e-4);
    b.blend_to(0.2f, 0.1f, 0.033f, 3.f);
    b.update(1.f / 30.f);
    b.reset();
    CHECK_NEAR(b.update(1.f / 30.f), 1.f, 1e-6);
}

TEST_MAIN()
