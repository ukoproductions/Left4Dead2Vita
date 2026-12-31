// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The score table, for as long as SELECT (BACK on the 360) is held.
//
// [Data] resource/ui/scoreboard.res, scoreboardsurvivor.res and scoreboardinfectedplayer.res, with the 360's values.
// [Bin] client.dll 0x102d85b0 and what it calls: the campaign with the difficulty (in Versus, Survival and Scavenge the
// mode's name), the chapters, five at a time, "Now Playing" under this one and "Rescue" under the last; the four
// survivors; the infected players, who did most to the survivors first. In Versus and Scavenge the round's score stands
// where the chapters are.
#pragma once

#include <string>
#include <vector>

#include "../game/player.h"
#include "../net/game_msgs.h"
#include "res_panel.h"
#include "round_play.h"

namespace demo {

class ScoreTable {
public:
    void heard(const net::BoardMsg& m) { board_ = m; }
    const net::BoardMsg& told() const { return board_; }

    struct Survivor {
        const player::Player* p = nullptr;
        const char *who = "", *name = "";                                 // the character ("Gambler"); the name shown
        const char *throwable = nullptr, *kit = nullptr, *pills = nullptr;  // their small icons
        int ping = 0;                                                     // milliseconds; 0: a bot, or this Vita
        bool me = false;
        float best = 0;                                                   // Survival: their best time here
    };
    struct Infected {
        const char* name = "";
        unsigned score = 0;
        int ping = 0;
        bool me = false;
    };
    struct Page {
        std::string title, chapter;         // "Dead Center, Normal"; the chapter's name, in the modes without teams
        std::vector<std::string> images;    // the chapters' ("maps/c1m1_hotel")
        int current = -1;
        float medal[3] = {0, 0, 0};         // Survival's times: gold, silver, bronze
        bool survival = false, infected = false;  // players play the infected in this mode
        std::vector<Survivor> survivors;
        std::vector<Infected> pz;
    };
    void draw(const Page& g, RoundPlay* rounds, int screen_h);

private:
    void buttons(char letter, float x, float y, float size, uint32_t rgba);
    void ping(int ms, float x, float y, float s);
    net::BoardMsg board_;
    ui::ResPanel table_, row_, bar_, pz_;
    unsigned font_ = 0;
    bool font_tried_ = false;
};

}  // namespace demo
