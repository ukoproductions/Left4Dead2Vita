// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// See score_table.h.
#include "score_table.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace demo {

namespace {
constexpr uint32_t kWhite = 0xFFFFFFFFu, kGrey = 0x808080FFu;  // [Bin] 0x102e4940: a dead survivor's row is grey

std::string lower(const char* s) {
    std::string o = s;
    for (char& c : o) c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + 32 : c);
    return o;
}
}  // namespace

// [Data] the scheme's font "GameUIButtons" is the picture vgui/fonts/buttons_32, 256 x 256, of which buttons_32.vbf says
// where each letter is: 32 x 32.
void ScoreTable::buttons(char letter, float x, float y, float size, uint32_t rgba) {
    if (!font_tried_) {
        font_tried_ = true;
        font_ = ui::panel_picture("vgui/fonts/buttons_32");
    }
    static const struct { char letter; short x, y; } kAt[] = {{'M', 224, 64}, {'N', 0, 96}, {'O', 32, 96}, {'r', 128, 192}};
    for (const auto& k : kAt)
        if (font_ && k.letter == letter) {
            const float u = static_cast<float>(k.x) / 256.f, v = static_cast<float>(k.y) / 256.f;
            render::hud_image(font_, x, y, size, size, u, v, u + 0.125f, v + 0.125f, rgba);
        }
}

// [Bin] 0x102e4940: nothing without a ping, then three pictures, up to 70, up to 140 and above.
void ScoreTable::ping(int ms, float x, float y, float s) {
    if (ms > 0) buttons(ms <= 70 ? 'O' : ms <= 140 ? 'N' : 'M', x, y, 16.f * s, kWhite);
}

void ScoreTable::draw(const Page& g, RoundPlay* rounds, int h) {
    const float s = static_cast<float>(h) / 480.f, top = 42.f * s;  // [Data] "scores" ypos 42
    if (!table_.tried()) {
        table_.load("resource/ui/scoreboard.res", static_cast<float>(960.0 * 480.0 / 544.0), 480);
        row_.load("resource/ui/scoreboardsurvivor.res", 311, 50);
        bar_.load("resource/ui/scoreboardsurvivor.res", 311, 50);
        pz_.load("resource/ui/scoreboardinfectedplayer.res", 311, 34);
        // [Bin] 0x102d85b0: what stands for a player that can be picked (a kick, a gamer card) is not here.
        for (const char* n : {"MoveSelectionButton", "MoveSelectionLabel", "VoteKickButton", "VoteKickLabel", "GamerCardButton", "GamerCardLabel", "Spectators",
                              "CurrentMapArrow", "RescueMapArrow", "ServerName", "OpponentMap"})
            table_.show(n, false);
        for (const auto& c : bar_.layout().controls) bar_.show(c.name.c_str(), c.name == "SurvivorStatsHealth");
        for (const char* n : {"SurvivorStatsAvatar", "SurvivorStatsName", "SurvivorStatsStatus", "PingImage", "SurvivorStatsHealth"}) row_.show(n, false);
        for (const char* n : {"Name", "PingImage"}) pz_.show(n, false);
    }
    if (!table_.ok() || !row_.ok()) {  // data from before 1.1.0
        if (const render::HudFont* f = ui::panel_font("FrameTitle")) render::hud_text(*f, 60.f * s, 65.f * s, kWhite, g.title.c_str(), true);
        return;
    }
    const bool halves = g.infected && rounds && rounds->on();
    table_.show("MissionTitle", true).text("MissionTitle", g.title);
    table_.show("MissionObjective", !g.chapter.empty()).text("MissionObjective", g.chapter);
    const char* const kMedal[3][2] = {{"ImgGoldMedal", "LblGoldMedalTime"}, {"ImgSilverMedal", "LblSilverMedalTime"}, {"ImgBronzeMedal", "LblBronzeMedalTime"}};
    for (int k = 0; k < 3; ++k) {
        char t[16];
        snprintf(t, sizeof t, "%d:%02d", static_cast<int>(g.medal[k]) / 60, static_cast<int>(g.medal[k]) % 60);
        table_.show(kMedal[k][0], g.survival).show(kMedal[k][1], g.survival).text(kMedal[k][1], t);
    }
    // [Bin] 0x102d77e0: one chapter is shown large; of more than five, those from the one before this.
    const int all = halves ? 0 : static_cast<int>(g.images.size());
    table_.show("ImgLevelLargeImage", all == 1).show("ImgLevelLargeImageFrame", all == 1);
    if (all == 1) table_.image("ImgLevelLargeImage", ("vgui/" + g.images[0]).c_str());
    const int from = all <= 5 ? 0 : std::clamp(g.current - 1, 0, all - 5);
    static const float kMapX[5] = {65, 127, 189, 251, 313};
    for (int k = 0; k < 5; ++k) {
        const std::string name = "Map" + std::to_string(k + 1);
        const bool there = all > 1 && from + k < all;
        table_.show(name.c_str(), there);
        if (there) table_.image(name.c_str(), ("vgui/" + g.images[static_cast<size_t>(from + k)]).c_str());
    }
    const int now = g.current - from, last = all - 1 - from;
    const bool here = all > 1 && now >= 0 && now < 5, rescue = all > 1 && last < 5 && last != now;
    table_.show("CurrentMap", here).show("RescueMap", rescue);
    if (here) table_.at("CurrentMap", kMapX[now] + 30.f - 45.f, 120);
    if (rescue) table_.at("RescueMap", kMapX[last] + 30.f - 40.f, 120);
    const bool pz = g.infected;
    table_.show("InfectedBackground", pz);
    table_.draw(0, top, h);
    if (here) buttons('r', (kMapX[now] + 22.f) * s, top + 111.f * s, 16.f * s, kWhite);
    if (rescue) buttons('r', (kMapX[last] + 22.f) * s, top + 111.f * s, 16.f * s, kWhite);
    if (halves) rounds->draw_embedded(h, top);

    for (size_t k = 0; k < g.survivors.size() && k < 4; ++k) {
        const Survivor& o = g.survivors[k];
        if (!o.p) continue;
        const player::Player& p = *o.p;
        const float x = 20.f * s, y = top + (138.f + 30.f * static_cast<float>(k)) * s;
        const bool dead = p.life == player::Life::Dead, down = p.life == player::Life::Incapacitated;
        row_.show("PlayerBackground", !o.me).show("PlayerBackground_Selected", o.me);
        row_.image("SurvivorStatsHead", ("vgui/s_panel_" + lower(o.who)).c_str()).tint("SurvivorStatsHead", dead ? kGrey : kWhite);
        row_.text("SurvivorStatsNoAvatarName", o.name).tint("SurvivorStatsNoAvatarName", dead ? kGrey : kWhite);
        row_.text("SurvivorStatsNoAvatarStatus", dead ? ui::panel_word("#L4D_Scoreboard_Dead") : down ? ui::panel_word("#L4D_Scoreboard_Incapacitated") : std::string());
        row_.tint("SurvivorStatsNoAvatarStatus", dead ? kGrey : kWhite);
        const char* const slot[3][2] = {{"IconForSlot_Grenade", o.throwable}, {"IconForSlot_FirstAid", o.kit}, {"IconForSlot_Pills", o.pills}};
        for (const auto& i : slot) {
            row_.show(i[0], !dead && i[1]);
            if (!dead && i[1]) row_.icon(i[0], i[1]);
        }
        const bool timed = g.survival && o.best > 0;
        row_.show("SurvivorSurvivalRecordImage", timed).show("SurvivorSurvivalRecord", timed);
        if (timed) {
            const int c = static_cast<int>(o.best * 100.f);
            char t[24];
            snprintf(t, sizeof t, "%02d:%02d.%02d", c / 6000, c / 100 % 60, c % 100);
            const char* const medal = o.best >= g.medal[0] ? "icon_gold_medal_small" : o.best >= g.medal[1] ? "icon_silver_medal_small" : "icon_bronze_medal_small";
            row_.text("SurvivorSurvivalRecord", t).icon("SurvivorSurvivalRecordImage", medal).show("SurvivorSurvivalRecordImage", o.best >= g.medal[2]);
        }
        row_.draw(x, y, h);
        if (!dead) {
            const float full = down ? p.tune.incap_health : p.tune.max_health, own = (down ? p.incap_health : p.health) / full;
            const float total = down ? own : fminf(1.f, own + p.temp_health / full);
            const float points = player::total_health(p);
            const char* const bar = down || points < 25.f ? "vgui/hud/healthbar_withglow_red" : points >= p.tune.limp_health ? "vgui/hud/healthbar_withglow_green"
                                                                                                                             : "vgui/hud/healthbar_withglow_orange";
            if (total > own) bar_.image("SurvivorStatsHealth", "vgui/hud/healthbar_withglow_white").bar("SurvivorStatsHealth", total).draw(x, y, h);
            bar_.image("SurvivorStatsHealth", bar).bar("SurvivorStatsHealth", std::clamp(own, 0.f, 1.f)).draw(x, y, h);
        }
        ping(o.ping, x + 280.f * s, y + 28.f * s, s);
    }
    if (!pz || !pz_.ok()) return;
    std::vector<const Infected*> by;
    for (const Infected& i : g.pz) by.push_back(&i);
    std::stable_sort(by.begin(), by.end(), [](const Infected* a, const Infected* b) { return a->score > b->score; });
    for (size_t k = 0; k < by.size() && k < 5; ++k) {
        const Infected& i = *by[k];
        const float x = 20.f * s, y = top + (273.f + 20.f * static_cast<float>(k)) * s;
        pz_.show("PlayerBackground", !i.me).show("PlayerBackground_Selected", i.me);
        pz_.text("NoAvatarName", i.name).tint("NoAvatarName", kWhite).text("Score", std::to_string(i.score)).tint("Score", kWhite);
        pz_.draw(x, y, h);
        ping(i.ping, x + 280.f * s, y + 16.f * s, s);
    }
}

}  // namespace demo
