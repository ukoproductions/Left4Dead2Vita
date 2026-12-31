// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 playing as the infected (the rules: game/player_zombie.h; docs/SPEC_modes.md). The host keeps what every infected player
// is: waiting, a ghost that looks for a place to come to life, or one of the special infected, which is in the crowd like any
// other and is steered (infected::drive). Every Vita moves its own player's infected, as it does its survivor, and shows the
// game's panels for it (resource/ui HudGhostPanel, ZombiePanel, ZombieHealthLeft..., FrustrationMeter).
#pragma once

#include <stdint.h>

#include <functional>

#include "../game/movement.h"
#include "../game/navmesh.h"
#include "../game/player_zombie.h"
#include "../net/game_msgs.h"
#include "infected_crowd.h"
#include "res_panel.h"

namespace demo {

class PlayInfected {
public:
    static constexpr int kSlots = net::kMaxPlayers;
    struct Survivor {
        float feet[3] = {0, 0, 0}, eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};
        bool alive = false, up = false;
        bool loud = false;  // noise::Level::can_warp
        int area = -1;
        float flow = -1e30f;
    };
    struct Place {  // the map; the same for everybody
        const coll::World* solid = nullptr;
        const navm::NavMesh* nav = nullptr;
        InfectedCrowd* crowd = nullptr;
        const move::Ladder* ladders = nullptr;
        int ladder_count = 0;
        const ent::System* ents = nullptr;  // the host's: where a ghost dies
    };
    struct Rules {  // the host's, each frame
        bool running = true;         // the round is on (no board is up)
        bool left_start = false, begun = true, tank_battle = false, escaped = false, disabled = false;
        pz::Numbers n;
        int limit[special::kClassCount] = {};
        bool tanks_too = true;       // the director's Tank goes to a player
        bool run = false;            // the Tank run (cm_TankRun): Tanks only, behind the survivors, at once
        float run_delay = 30.f, run_behind = 2000.f;  // TankRunSpawnDelay (tank_run_spawn_delay), SpawnBehindSurvivorsDistance
    };
    struct Hooks {
        std::function<void(const char* name)> sound;                      // on this Vita alone
        std::function<std::string(const char* token, const char* a1)> text;
        std::function<void(int slot, const net::PzSelfMsg& m)> tell;      // the host: to that player
        std::function<void(int slot, const net::GhostsMsg& m)> tell_ghosts;
        std::function<void(const net::BoardMsg& m)> tell_board;           // the host: once a second, for the score table
        std::function<void(const net::PzActMsg& m)> ask;                  // a joined Vita: to the host
        std::function<void(int slot, special::Class c, uint32_t uid)> born;  // the host: it came to life (events, notices)
        // The picture of this Vita's button for a [Data] binding, `h` pixels high, its right edge at (right, mid).
        std::function<void(const char* binding, float right, float mid, float h)> key;
        std::function<void(int slot)> tank;                                // ... that player becomes the Tank
    };
    void init(const Hooks& h) { h_ = h; }

    // --- The host ---
    void new_game() { for (One& o : one_) o.did = 0; }  // a campaign or a match begins
    void begin();                                      // a half begins: nobody is anything yet
    void set_player(int slot, bool infected);          // who plays them now
    bool infected(int slot) const { return slot >= 0 && slot < kSlots && one_[slot].on; }
    int players() const;
    void host_frame(float dt, const Rules& r, const Place& w, const Survivor* team, int n);
    void moves(int slot, const net::CmdMsg& m);        // a joined player's word on where they are
    void acts(int slot, const net::PzActMsg& m);
    void hatch(int slot, special::Class c);            // a test: that player's ghost comes to life as one, right there
    void hurt_by(int slot, float amount) { if (slot >= 0 && slot < kSlots) one_[slot].tickets += amount, one_[slot].did += amount; }  // damage they did: the Tank's lottery
    int slot_of(uint32_t uid) const;                   // whose infected that is, -1 nobody's
    // Infected that are somebody's though they are not in the crowd (waiting, ghosts), for the director's limits.
    void add_waiting(int about[special::kClassCount]) const;

    // --- This Vita's player ---
    struct Input {
        float forward = 0, right = 0, yaw = 0, pitch = 0;
        bool jump = false, duck = false;               // pressed; held
        bool attack = false, claw = false, use = false;  // pressed
    };
    void heard(const net::PzSelfMsg& m);
    // The other players' ghosts. [Bin] m_isGhost: only the infected see them, as bodies like any other.
    void heard(const net::GhostsMsg& m) { ghosts_ = m, ghosts_age_ = 0; }
    int ghosts(float dt, InfectedCrowd::Ghost out[InfectedCrowd::kGhosts]);  // where they are now
    void self_frame(float dt, const Input& in, const Place& w, bool host);
    bool on() const { return me_.state != net::PzState::None; }
    bool ghost() const { return me_.state == net::PzState::Ghost; }
    bool alive() const { return me_.state == net::PzState::Alive; }
    bool out() const { return ghost() || alive(); }    // there is a body to look from
    special::Class cls() const { return static_cast<special::Class>(me_.cls < special::kClassCount ? me_.cls : 0); }
    const net::PzSelfMsg& told() const { return me_; }
    const move::State& body() const { return mv_; }
    float eye_height() const;
    bool outside() const { return alive() && third_ > 0; }  // seen from behind: it holds somebody, or reels
    uint32_t uid() const { return alive() ? me_.uid : 0; }
    net::CmdMsg cmd(const Input& in) const;            // what a joined Vita tells the host of it
    void set_self(int slot) { self_ = slot; }
    void draw(int w, int h);                           // its panels
    // Counting up, for the hands on the screen: with each blow of the claws, with each use of what its class can do.
    int clawed() const { return swings_; }
    int used() const { return used_; }
    // The host put this player somewhere: which way they look there.
    bool take_turned(float* yaw) { if (!turned_) return false; turned_ = false; *yaw = me_.yaw; return true; }

private:
    struct One {
        bool on = false;
        net::PzState state = net::PzState::None;
        special::Class cls = special::Class::None, last = special::Class::None;
        float wait = 0, look_in = 0;
        int beside = 0;                                // put_beside: whose turn it was
        uint16_t blocks = 0;
        uint32_t uid = 0;
        uint8_t placed = 0;
        float died_at[3] = {0, 0, 0};
        bool died = false;
        float put[3] = {0, 0, 0}, put_yaw = 0;         // where the host put them last
        infected::Drive d;
        float attack = 0, claw = 0, let_go = 0;        // seconds that a press still counts
        float settle = 0;                              // since an ability moved it: until its player is there too
        pz::Frustration hold;
        bool forced = false;                           // hatch
        float tickets = 0, tank_in = -1;               // until the Tank is theirs
        uint32_t tank = 0;
        float did = 0;                                 // damage to survivors in this campaign (the score table)
    };
    void tell(int slot, const Place& w, const pz::Numbers& n);
    net::GhostsMsg ghosts_but(int slot) const;
    void show_others(float dt);
    // `behind`: that much of the way behind the survivors, where none of them sees it (0: a ghost's place, near the first of them).
    bool put_near(One* o, const Place& w, const Survivor* team, int n, float behind = 0);
    void put_beside(One* o, const Place& w, const Survivor* team, int n);  // PzDo::Closer
    pz::Ghost look(const One& o, const Rules& r, const Place& w, const Survivor* team, int n) const;
    void offer_tank(float dt, const Rules& r, const Place& w);
    float frand();

    Hooks h_;
    One one_[kSlots];
    uint32_t tank_ = 0, rng_ = 1;                      // the Tank that was offered last
    int passes_ = 0;
    bool had_[kSlots] = {};                            // ... and who has had it
    int self_ = 0;
    // This Vita's
    net::PzSelfMsg me_;
    move::State mv_;
    move::Params mp_;
    Input in_;
    uint8_t placed_ = 0;
    bool set_down_ = false;
    float third_ = 0;
    int swings_ = 0, used_ = 0;
    bool turned_ = false, was_moved_ = false;
    float bad_ = 0;
    ui::ResPanel ghost_, dead_, health_, meter_;
    int health_of_ = -1;
    net::GhostsMsg ghosts_;
    float ghosts_age_ = 1e9f, tell_in_ = 0, board_in_ = 0;
};

}  // namespace demo
