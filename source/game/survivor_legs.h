// v0.48: the survivor bots' movement layer ("legs"), clean-room from the game's behaviour
// structure (docs/SPEC_survivor_bots.md): the behaviours, what starts and ends each one, and
// their [Bin] ranges are facts read from server.dll; the code is our own. Platform-independent
// and host-tested (survivor_legs_test).
//
// A bot's legs run a small behaviour stack. The bottom behaviour, StayClose, normally contains
// Wait: with a human on the team a bot stands still until something sets it off. It may then:
// - suspend itself for another behaviour (Regroup, CoverFriendInCombat, Retreat), which runs
//   until done and then resumes StayClose;
// - change into MoveOn near the end saferoom.
#pragma once

#include <stdint.h>

#include "survivor_bot.h"

namespace sbot {

enum class Legs : uint8_t { StayClose, Wait, MoveOn, Regroup, Retreat, CoverFriendInCombat, BattleStations, CoverOrphan, kCount };
const char* legs_name(Legs l);

constexpr float kNoFlow = -9999.f;  // v0.66.0 [Bin] where the map's end cannot be reached from (navmesh.h)

// What a bot knows this tick (filled by the caller from the world).
struct LegsSense {
    float now = 0;           // seconds
    float self_pos[3] = {0, 0, 0};  // the bot's feet
    int character = 0;       // [Bin] survivor character 0..7 (Gambler, Producer, Coach, Mechanic, NamVet, TeenGirl, Biker, Manager)
    bool down = false;       // incapacitated or pinned: the legs do nothing
    bool in_combat = false;  // the bot itself is fighting
    // The closest living human survivor.
    bool human = false;
    float human_pos[3] = {0, 0, 0};
    float human_dist = 0;          // straight-line
    bool human_alive = true;
    bool human_in_combat = false;
    bool human_reachable = true;   // a nav path exists
    float teammate_seen_ago = 0;   // seconds since a teammate was last in sight
    // The end saferoom is near: this bot or a human is within 1500 flow of it.
    bool move_on = false;
    float goal_pos[3] = {0, 0, 0};  // the end saferoom (MoveOn's destination)
    bool goal = false;
    float flow_self = kNoFlow, flow_lead = kNoFlow;  // this bot's and the farthest human's flow
    // The bot's primary threat.
    bool threat = false;
    int threat_id = -1;
    float threat_pos[3] = {0, 0, 0};
    float threat_dist = 0;
    bool threat_visible = false;
    float threat_unseen = 0;        // v0.65.0 seconds since it was last in view
    bool threat_dangerous = false;  // dangerous right now (sbot::dangerous_now)
    float danger_range = 0;         // its class's retreat range, 0 when it never makes a bot retreat
    // v0.65.0 a live pipe bomb.
    bool bomb = false;
    float bomb_pos[3] = {0, 0, 0};
    float bomb_dist = 0;
    // v0.48 battle stations: the bot or the human stands in a FINALE or BATTLEFIELD nav area;
    // the station the caller picked for this bot (see SPEC_survivor_bots.md), if any.
    bool in_battlefield = false, human_in_battlefield = false;
    bool station = false, station_reachable = true;
    float station_pos[3] = {0, 0, 0};
    // v0.48 an orphaned teammate this bot is the closest to (the caller decides), if any.
    bool orphan = false;
    int orphan_id = -1;
    float orphan_pos[3] = {0, 0, 0};
    float orphan_dist = 0;
    bool orphan_alive = true, orphan_still = true, orphan_reachable = true, orphan_seen = false;
};

// What the legs want this tick.
struct LegsOut {
    enum Move : uint8_t { Stand, To, Away };
    Move move = Stand;
    float to[3] = {0, 0, 0};  // To: the destination; Away: the threat's position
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
        float until = 0;            // Wait / child Wait: when it ends; MoveOn: pace hold end
        float next_check = 0;       // MoveOn: the next battlefield check
        float subject[3] = {0, 0, 0};
        int subject_id = -1;
    };
    static constexpr int kDepth = 4;
    Frame stack_[kDepth];
    int depth_ = 0;
    void push(Legs k, float now, const LegsSense& s);
};

// [Bin] the distance past which StayClose sends a bot to regroup: sb_separation_danger_min_range
// plus 10 units for each survivor character number, so the bots set off one after another.
float regroup_range(int character, const Tuning& t);

}  // namespace sbot
