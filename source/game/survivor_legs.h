// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.48: the survivor bots' movement layer ("legs"), clean-room from the game's behaviour
// structure (docs/SPEC_survivor_bots.md): the behaviours, what starts and ends each one, and
// their [Bin] ranges are facts read from server.dll; the code is our own. Platform-independent
// and host-tested (survivor_legs_test).
//
// A bot's legs run a small behaviour stack. The bottom behaviour, StayClose, normally contains
// Wait: with a human on the team a bot stands still until something sets it off. It may then:
// - suspend itself for another behaviour (Regroup, CoverFriendInCombat, Retreat, ApproachElevator),
//   which runs until done and then resumes StayClose;
// - change into MoveOn near the end saferoom, or into one of the two for the rescue vehicle.
#pragma once

#include <stdint.h>

#include "survivor_bot.h"

namespace sbot {

enum class Legs : uint8_t {
    StayClose, Wait, MoveOn, Regroup, Retreat, CoverFriendInCombat, BattleStations, CoverOrphan,
    ApproachElevator, MeetRescueVehicle, EnterRescueVehicle,  // v0.66.3
    kCount
};
const char* legs_name(Legs l);

constexpr float kNoFlow = -9999.f;  // v0.66.0 [Bin] where the map's end cannot be reached from (navmesh.h)

// v0.66.3 a living teammate, as this bot has it.
struct LegsMate {
    int id = -1;                     // the caller's number for it
    bool human = false, down = false;
    float pos[3] = {0, 0, 0};        // its feet
    float dist = 0, flow = kNoFlow;  // straight there; how far on along the map it is
    int area = -1;                   // the nav area it was last in
    bool in_combat = false;
    bool strained = false;           // it fired, or was hurt, within the last 2 s
    bool in_sight = false;           // from the bot's eyes
    int platform = -1;               // the lift or train it stands on
};

// What a bot knows this tick (filled by the caller from the world).
struct LegsSense {
    float now = 0;           // seconds
    float self_pos[3] = {0, 0, 0};  // the bot's feet
    int self = -2;           // its own number among the mates' ids
    int character = 0;       // [Bin] survivor character 0..7 (Gambler, Producer, Coach, Mechanic, NamVet, TeenGirl, Biker, Manager)
    bool down = false;       // incapacitated or pinned: the legs do nothing
    bool in_combat = false;  // the bot itself is fighting
    bool free = true;        // [Bin] IsFreeToHelp
    bool hurries = false;    // [Bin] ShouldHurry says yes
    float fired_ago = 1e9f;
    float flow = kNoFlow;
    int platform = -1;
    bool off_ground = false; // in the air or on a ladder (v0.66.1)
    bool on_ladder = false;
    // The team, itself left out; and some of them by their place in `mate`, -1 for none.
    static constexpr int kMates = 7;
    LegsMate mate[kMates];
    int mates = 0;
    int human = -1;          // the closest living human
    int lead_human = -1;     // the human farthest on
    int leader = -1;         // [Bin] whoever leads the team: the human or the bot farthest on, the human when level; -1: the bot itself
    float teammate_seen_ago = 0;    // seconds since a teammate was last in sight
    // Is there a way to that teammate? Asked only when it matters. Null: always.
    bool (*reach)(void* ctx, int id) = nullptr;
    void* reach_ctx = nullptr;
    // The round.
    bool begun = true;       // it is under way
    bool bots_only = false;  // v1.1.0 nobody plays a survivor: StayClose contains MoveOn
    bool left_start = true;  // the lead human has left the starting saferoom
    bool near_exit = false;  // [Bin] the bot or a living teammate is within 1500 flow of the end saferoom
    bool scavenge = false, versus = false;
    bool tank = false;       // one is in play
    bool escorting = false;  // [Bin] 0x1038d370: a finale is on, or a mode where players play the infected; not on a team of bots
    bool human_in_room = false;     // a living human stands in a saferoom
    bool vehicle_comes = false;     // [Bin] 0x103bad80: the rescue is on its way
    bool escaping = false;          // [Bin] 0x10261da0: it is here
    int humans_at_vehicle = 0;
    // The end saferoom (MoveOn's destination), and the rescue's nav area.
    bool goal = false;
    float goal_pos[3] = {0, 0, 0};
    int goal_area = -1;
    bool rescue = false, in_rescue = false;  // there is one; the bot stands in it
    float rescue_pos[3] = {0, 0, 0}, meet_pos[3] = {0, 0, 0};  // its middle; where to wait for it
    int rescue_area = -1, meet_area = -1;
    // The bot's primary threat.
    bool threat = false;
    int threat_id = -1;
    float threat_pos[3] = {0, 0, 0};
    float threat_dist = 0;
    bool threat_visible = false;
    float threat_unseen = 0;        // v0.65.0 seconds since it was last in view
    bool threat_dangerous = false;  // dangerous right now (sbot::dangerous_now)
    bool threat_common = false, threat_calm_witch = false;
    float danger_range = 0;         // its class's retreat range, 0 when it never makes a bot retreat
    // v0.65.0 a live pipe bomb.
    bool bomb = false;
    float bomb_pos[3] = {0, 0, 0};
    float bomb_dist = 0;
    // v0.48 battle stations: the bot stands in a FINALE or BATTLEFIELD nav area no farther on than itself;
    // the station the caller picked for this bot (see SPEC_survivor_bots.md), if any.
    bool in_battlefield = false, off_mesh = false;
    bool station = false, station_reachable = true, at_station = false;  // (v0.66.3) it stands in that area
    float station_pos[3] = {0, 0, 0};
    int station_area = -1;
    // v0.48 an orphaned teammate this bot is the closest to (the caller decides), if any.
    bool orphan = false;
    int orphan_id = -1;
    float orphan_for = 1e9f;        // seconds nobody has been near it
    bool orphan_human = true;
    float orphan_pos[3] = {0, 0, 0};
    float orphan_dist = 0;
    bool orphan_alive = true, orphan_still = true, orphan_reachable = true, orphan_seen = false;

    const LegsMate* closest_human() const { return human >= 0 ? &mate[human] : nullptr; }
    const LegsMate* find(int id) const {
        for (int k = 0; k < mates; ++k)
            if (mate[k].id == id) return &mate[k];
        return nullptr;
    }
    bool can_reach(int id) const { return !reach || reach(reach_ctx, id); }
};

// What the legs want this tick.
struct LegsOut {
    enum Move : uint8_t { Stand, To, Away };
    static constexpr int kPlace = -1000;
    Move move = Stand;
    float to[3] = {0, 0, 0};  // To: the destination; Away: the threat's position
    int whom = kPlace;        // v0.66.3 To: the teammate it goes to (a LegsMate's id), or a place
    int area = -1;            // ... the nav area it is in, if known
    float again_lo = 0, again_hi = 0;  // ... a place: the way is worked out anew after a time between these
    bool paused = false;      // Stand: it goes on along the same way later
    float range = 0;          // v0.65.0 Away: the threat's danger range
    const char* speak = nullptr;  // a response-rule concept to speak, or null
    const char* reason = nullptr; // why the last transition happened (for the log)
};

class LegsBrain {
public:
    void reset();
    void update(const LegsSense& s, const Tuning& t, uint32_t* rng, LegsOut* out);
    Legs current() const { return depth_ ? stack_[depth_ - 1].kind : Legs::StayClose; }
    int depth() const { return depth_; }

private:
    struct Frame {
        Legs kind = Legs::StayClose;
        Legs child = Legs::kCount;  // a contained behaviour (StayClose's Wait), kCount if none
        float start = 0;            // when it began
        float until = 0;            // Wait / child Wait: when it ends; MoveOn: until when it stands
        float next_check = 0;       // MoveOn: the next battlefield check
        float next_look = 0;        // MoveOn: the next look at whether the team fights (v0.66.3)
        int subject_id = -1;        // whom it is about
        float seen_at = -1;         // Retreat: when it last saw what it backs off from (v0.66.1)
    };
    static constexpr int kDepth = 4;
    Frame stack_[kDepth];
    int depth_ = 0;
    void push(Legs k, float now, int subject);
    void change(Legs k, float now, LegsOut* out, const char* why);
    bool walk_on(const LegsSense& s, const Tuning& t, uint32_t* rng, Frame* f) const;
};

// [Bin] the distance past which StayClose sends a bot to regroup: sb_separation_danger_min_range
// plus 10 units for each survivor character number, so the bots set off one after another.
float regroup_range(int character, const Tuning& t);
// v0.66.3 [Bin] 0x1038bbf0: how far a bot that escorts the humans follows them.
float escort_range(const LegsSense& s, const Tuning& t);

}  // namespace sbot
