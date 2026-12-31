// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 the modes that are played in rounds: Survival against the clock (game/survival_goals.h), Scavenge's match
// (game/scavenge_round.h) and Versus' (game/versus_round.h). The host keeps the rules; every Vita shows the round from the same
// net::RoundMsg, the host its own.
//
// What is drawn are the game's own panels (resource/ui, app/res_panel.h): HudSurvivalTimer and HudScavengeTimer at the top, and what
// stands over the picture when a round is over: fullscreen_survival_scoreboard, fullscreen_scavenge_scoreboard,
// fullscreen_vs_scoreboard. How they behave: docs/SPEC_modes.md.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>

#include "../game/scavenge_round.h"
#include "../game/survival_goals.h"
#include "../game/versus_round.h"
#include "../net/game_msgs.h"
#include "res_panel.h"

namespace demo {

class RoundPlay {
public:
    using Kind = net::RoundKind;
    struct Hooks {
        std::function<void(const char* name)> sound;                                       // on this Vita alone
        std::function<std::string(const char* token, const char* a1, const char* a2)> text;  // "%s1" filled in
        std::function<std::string(int slot)> name;                                         // who sits in that place of the lobby; "" nobody
    };
    void init(const char* data_dir, const Hooks& h);

    // --- The host ---
    // A game begins (from the menu or the lobby): `rounds` Scavenge's, `points` the first chapter's VersusCompletionScore.
    void new_game(Kind k, bool versus_survival, int rounds, int points);
    void next_chapter(int points);       // Versus' next map
    // The map stands, at its start and again after each half. `own_mode`: "survival:c2m5_concert", what the best times are kept under.
    // `host` false: a joined Vita, which hears the rest.
    void set_up(const std::string& own_mode, bool host = true);
    struct In {
        bool left_start = false;          // a survivor left the start area
        bool holding = false;             // a survivor holds a can
        int cans_left = -1;               // -1: not known
        float initial_time = scavenge::kInitialTime;
        float setup_time = 0;             // Versus Survival: until it begins by itself (SurvivalSetupTime)
        bool survival_on = false;         // the director's round runs
        float survival_time = 0;
        float way[4] = {};                // each survivor's part of the way, 0..1
        bool safe[4] = {}, alive[4] = {};
    };
    struct Out {
        bool start = false;               // Scavenge's half begins now
        bool ended = false;               // the round is over: nothing goes on until `again`
        bool again = false;               // the map is to be set up again (teams have changed)
        bool match_over = false;          // ...and the board has been seen: back to the lobby
        bool overtime = false, extended = false, overtime_over = false, tied = false;
        int level = 0;                    // Scavenge's clock came to this level (0: did not)
        int marker = 0;                   // Versus: the survivors passed this mark
    };
    Out host_frame(float dt, const In& in);
    void can_poured(float bonus = scavenge::kCanTime);
    void defib_used();
    void damage_done(int amount);         // by the infected to the survivors (the tie-break)
    void lost(const int kills[net::kNetKillClasses]);  // nobody stands any more
    void won(const bool safe[4], const bool alive[4]);  // Versus: they are all in the saferoom, or rescued
    // A lobby slot's own best time; which team it wants (2: whichever).
    void asked(int slot, const net::RoundAskMsg& m);
    void seat(int slot, bool here);
    void seat_late(int slot);             // somebody comes into the running game: a team is found for them
    void set_team(int slot, int team);    // the lobby's: 0 plays the survivors first
    const net::RoundMsg& told() const { return v_; }

    // --- Everybody ---
    void heard(const net::RoundMsg& m);   // a joined Vita: the host's word
    void set_self(int slot) { self_ = slot; }
    void frame(float dt);                 // the clock runs on between two words, the panels move
    void draw(int w, int h);
    void draw_embedded(int h, float top);  // its score in the score table (app/score_table.h)
    bool on() const { return v_.kind != Kind::None; }
    Kind kind() const { return v_.kind; }
    bool halves() const { return v_.kind == Kind::Scavenge || v_.kind == Kind::Versus || versus_survival_; }  // two teams
    bool board_up() const { return over(v_.phase); }
    int team_of(int slot) const { return slot >= 0 && slot < net::kMaxPlayers ? v_.team[slot] : 0; }
    bool infected(int slot) const { return halves() && on() && team_of(slot) != v_.survivors; }  // plays them now
    float own_best() const { return own_best_; }
    float restart_in() const { return restart_; }
    const scavenge::Match& scavenge() const { return sm_; }
    const versus::Match& versus() const { return vm_; }
    // The best times, as the file on the memory card has them.
    survival::Records& records() { return records_; }
    bool take_records_changed() { const bool c = records_changed_; records_changed_ = false; return c; }

private:
    static bool over(uint8_t phase) { return phase >= static_cast<uint8_t>(scavenge::Phase::HalfOver); }
    void tell();
    void take(const net::RoundMsg& m, bool own);
    void goals();
    void survival_frame(float dt);
    void round_ended(const net::RoundMsg& was);
    std::string clock(float t) const;
    void draw_survival(int w, int h);
    void draw_survival_board(int w, int h);
    void draw_scavenge(int w, int h);
    void draw_scavenge_board(int w, int h);
    void draw_versus_board(int w, int h);
    ui::ResPanel& panel(ui::ResPanel& p, const char* res, float wide, float tall);

    Hooks h_;
    std::string data_dir_, key_;
    survival::Records records_;
    bool records_changed_ = false;
    float own_best_ = 0;
    int self_ = 0;
    net::RoundMsg v_;                     // what is shown
    bool versus_survival_ = false;
    int points_ = 400;
    bool here_[net::kMaxPlayers] = {true, false, false, false};
    bool fresh_ = true;                   // set_up of a new game, not of the next half
    float setup_ = -1;                    // Versus Survival's setup time, -1: not begun
    float restart_ = 0;                   // the board is up: until it goes on
    bool lost_ = false;
    scavenge::Match sm_;
    versus::Match vm_;
    // Survival's panel
    survival::Clock goals_;
    bool goals_set_ = false;
    float flash_ = 9.f, moved_ = 9.f, done_ = -1.f;  // since: a counted second, a goal reached, the last one
    std::string old_time_;                // the goal just reached, sliding out
    // Scavenge's
    float warn_ = 0, board_ = 0;
    ui::ResPanel in_table_;
    ui::ResPanel timer_, board_back_, board_p_, entry_[4], scav_, scav_board_, scav_round_, tie_, vs_, vs_left_, vs_right_, vs_tie_;
};

}  // namespace demo
