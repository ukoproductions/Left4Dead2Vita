// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: the survivors' lines (game/talker, game/expresser) in the running game: what each
// speaker's rules are told, the game's events that make someone speak, and the idle talk,
// remarks and warnings they come up with themselves. The events are the hints' own
// (demo::HintFeed::heard); main.cpp keeps the files, the sounds and the faces.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <vector>

#include "../game/entities.h"
#include "../game/expresser.h"
#include "../game/instructor.h"
#include "../game/navmesh.h"
#include "infected_crowd.h"
#include "survivor_bots.h"

namespace demo {

class TalkFeed : public talker::Cast {
public:
    // Speaker ids: map entities by index, ent::kPlayerEntity, then the bots and The Passing's four.
    static constexpr int kBot = -1000, kOther = -1100;
    static bool survivor(int id) { return id == ent::kPlayerEntity || id <= kBot; }

    struct Frame {
        player::Player* self = nullptr;
        const items::Inventory* inv = nullptr;
        SurvivorBots* bots = nullptr;
        SurvivorBots* others = nullptr;      // the L4D1 survivors of The Passing
        InfectedCrowd* crowd = nullptr;
        ent::System* ents = nullptr;
        const coll::World* world = nullptr;
        const navm::NavMesh* nav = nullptr;
        std::string self_name, map, mode = "coop";
        int chapter = 0;                     // in its campaign, from 0
        float eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};
        float intensity[4] = {0, 0, 0, 0};   // the director's, by survivor
        bool talk = true;                    // the game is under way (no intro, no menu)
        bool remote = false;                 // the host says who speaks: this Vita only asks
        // v1.0.6 what this player's crosshair rests on (the thing the client would make glow), and what they press.
        int looked_at = instr::kNull;
        std::string looked_item;             // item_name(), "" when it is none
        float looked_dist = 0;               // from the eye
        bool speak = false;                  // the talk button went down
        bool back = false, moves = false;    // walks backwards; any way at all
        bool fog = false;                    // the fog, for what is too deep in it to be called out
        float fog_start = 0, fog_end = 0, fog_density = 1;
        bool rescue_here = false;            // the finale's rescue waits
    };
    explicit TalkFeed(talker::System& rules) : speech(rules, *this), rules_(rules) {}

    std::function<bool(const talker::Line&, float* scene, float* speech)> on_length;
    std::function<void(int id, const talker::Line&)> on_start;
    std::function<void(int id)> on_stop;
    std::function<void(const talker::Line&)> on_fire;
    std::function<void(const std::string& concept, const talker::Facts&)> on_ask;  // remote: to the host

    void start();  // a new map or round
    void spot(const float at[3], const std::string& about);  // v1.0.6 after start(): one of game/map_notes.h's to remark on
    void update(float dt, const Frame& f);
    void heard(const instr::Event& ev);
    void say(int id, const char* concept, const talker::Facts& extra = {});
    void killed(uint32_t uid, special::Class cls, int by);        // survivor `by`, -1 this one
    void hurt(int who, special::Class cls);                       // whose blow the next health drop is
    void fired(int who);                                          // a gun: -1 this one, or a bot
    void cried(uint32_t uid, special::Class cls, const float at[3]);  // v1.0.6 a special infected's voice
    void spits(const float at[3]);                                // v1.0.6 a Spitter lets go
    void campaign_roll(uint32_t seed) { campaign_random_ = static_cast<int>(seed % 101u); }

    // [Bin] an item's name in the rules ("FirstAidKit"), from its class.
    static std::string item_name(const items::Kind* k);

    void speakers(std::vector<int>* ids) override;
    int find(const std::string& name) override;
    std::string name(int id) override;
    bool alive(int id) override;
    bool position(int id, float out[3]) override;
    void facts(int id, talker::Facts* out) override;
    bool length(const talker::Line& l, float* scene, float* sp) override { return on_length && on_length(l, scene, sp); }
    void start(int id, const talker::Line& l) override { if (on_start) on_start(id, l); }
    void stop(int id) override { if (on_stop) on_stop(id); }
    void fire(const talker::Line& l) override { if (on_fire) on_fire(l); }

    const player::Player* body(int id) const;
    bool eye(int id, float at[3], float fwd[3]);

    talker::Speech speech;

private:
    struct State {  // per survivor: 0 this one, b + 1
        bool known = false;
        float health = 0, incap = 0;
        player::Life life = player::Life::Alive;
        special::Class hit_by = special::Class::None;
        double hit_by_at = -10;
        double seen = -1e5, shot = -1e5, hit = -1e5;  // the three combat clocks
        double pain_ok = 0, scream_ok = 0, idle_ok = 0, look_ok = 0, dead_ok = 0, doomed_ok = 0;
        bool scream = false, left_checkpoint = false, was_checkpoint = false;
        bool hangs = false;   // v0.65.0 from an edge
        double help_ok = 0;   // v0.65.0 the next "PlayerHelp"
        float view[3] = {0, 0, 0};
        double still_since = -1;
        uint32_t warned[special::kClassCount + 1] = {};
        double warned_at[special::kClassCount + 1] = {};
        uint8_t saw_dead = 0;
        // v1.0.6
        double look_out_ok = 0, ears_ok = 0, rescue_ok = 0;
        uint32_t heard = 0;   // the special infected last called out by its voice
    };
    int count() const;
    static int slot(int id) { return id == ent::kPlayerEntity ? 0 : id <= kBot && id > kOther ? kBot - id + 1 : -1; }
    static int id_of(int slot) { return slot == 0 ? ent::kPlayerEntity : kBot - (slot - 1); }
    static int id_of_handle(int h) { return instr::is_survivor(h) ? id_of(h - instr::kSurvivor) : talker::kNobody; }
    const items::Inventory* inventory(int id) const;
    float since_combat(const State& s) const;
    bool in_combat(const State& s, bool tight) const;
    bool sees(const float from[3], const float to[3]) const;
    uint32_t attr(const float at[3]) const;
    void think(int s);
    void watch(int s);
    bool remark(int id);
    bool warn(int s, const float at[3], const float fwd[3]);
    bool look_out(int s, const float at[3], const float fwd[3]);
    void listen(int s);
    void look(bool by_hand);
    void looks();
    void blocked();
    void door_talk();
    float in_fog(float dist) const;
    void track();
    const float* pace(uint32_t uid) const;
    float frand();

    Frame f_;
    talker::System& rules_;
    State st_[4];
    double now_ = 0, think_at_ = 0, near_at_ = 0;
    int think_ = 0, campaign_random_ = 0;
    bool near_said_ = false, spots_read_ = false;
    struct Spot {  // an info_remarkable
        int entity;  // the map's own; -1 from its notes
        float at[3];
        std::string about;
        bool done;
    };
    std::vector<Spot> spots_;
    // v1.0.6
    struct Cry {
        uint32_t uid;
        special::Class cls;
        float at[3];
        double until;
    };
    std::vector<Cry> cries_;
    struct Pace {  // how an infected moves, from where it was at the last look (a joined player's are only drawn: no speed)
        uint32_t uid;
        float at[3], vel[3];
    };
    std::vector<Pace> paces_, paces_next_;
    double paces_at_ = -1;
    int stare_ = instr::kNull, stared_ = instr::kNull;   // what the crosshair rests on; what was last remarked on by itself
    double stare_since_ = 0, look_said_ = -10, blocked_since_ = -1, blocked_ok_ = 0, door_at_ = -1, doors_at_ = 0;
    uint32_t rng_ = 0x6B43A9B5u;
};

}  // namespace demo
