// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0: what the game instructor (game/instructor.h) is told and may ask. The game sends its
// hints' events from all over its code ([Data] resource/modevents.res lists them and their
// fields); here most come from comparing each survivor, special and item with the frame before,
// which also works on a client, whose world is the host's word. The rest the app raises itself.
// [Bin] server.dll's visibility monitor is here too: which items, doors, buttons, Boomers and
// dead friends this survivor has come to see (vismon_poll_frequency 0.5, vismon_trace_limit 12).
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "../game/entities.h"
#include "../game/instructor.h"
#include "../game/items.h"
#include "../game/player.h"
#include "../game/special_class.h"
#include "../net/game_msgs.h"

class SurvivorBots;
class Pickups;
namespace coll { class World; }
namespace navm { class NavMesh; }

namespace demo {

class InfectedCrowd;

class HintFeed : public instr::World {
public:
    struct Frame {
        bool walking = false;                 // in the game with a body
        player::Player* self = nullptr;
        const items::Inventory* inv = nullptr;
        SurvivorBots* bots = nullptr;
        InfectedCrowd* crowd = nullptr;
        Pickups* pickups = nullptr;
        ent::System* ents = nullptr;
        const coll::World* world = nullptr;
        const navm::NavMesh* nav = nullptr;
        const char* self_name = "";           // its talker name
        const char* mode = "coop";            // mp_gamemode
        std::string campaign;                 // the finale events' "campaign" ([Data] "L4D2C7")
        float eye[3] = {0, 0, 0}, fwd[3] = {1, 0, 0};
        net::BodyAction action = net::BodyAction::None;
        int action_on = -2;                   // whom it helps: -1 itself, 0.. a bot
        bool reloading = false, on_gun = false;
        int clip = 0, clip_size = 0, reserve = 0;   // the gun in hand as it is now
        bool laser = false;
        // v0.66.0 handles: what USE would act on within reach, and what is outlined for being looked at
        // (the app's one search, game/use_search.h).
        int use = instr::kNull, looked_at = instr::kNull;
    };
    explicit HintFeed(instr::Instructor& i) : ins_(i) {}
    // A new map or round.
    void start(const ent::System& ents);
    void update(float dt, const Frame& f, bool show);
    // An event the app raises. Players by "userid": 1 this one, 2.. the bots.
    void fire(const instr::Event& ev) {
        // v0.65.0 a heal or a lift that went through: seeing it end is not an interruption. [Bin]
        // server.dll 0x1031f2a0 sends revive_end only when a lift is broken off.
        if (const instr::Event::Field* of = ev.find("subject")) {
            if (ev.name == "heal_success") healed_[static_cast<int>(of->n)] = now_;
            else if (ev.name == "revive_success" || ev.name == "defibrillator_used") revived_[static_cast<int>(of->n)] = now_;
        }
        ins_.event(ev, *this);
        if (heard) heard(ev);
    }
    std::function<void(const instr::Event&)> heard;  // v0.63.0 the survivors' lines (app/talk_feed.h)
    void (*lap)(const char* part) = nullptr;  // v0.63.3 times each part (main's frame laps)
    static int player(int userid) { return userid <= 0 ? instr::kNull : instr::kSurvivor + userid - 1; }
    static int who(int bot) { return instr::kSurvivor + bot + 1; }  // -1 this survivor
    // An infected was hurt, killed or shoved by survivor `by` (-1 this one, -2 nobody).
    void infected_hurt(uint32_t uid, special::Class cls, int by, float amount, int group, bool died);
    void infected_shoved(uint32_t uid, special::Class cls, int by);
    // Survivor `s` (-1 this one) was hurt by the infected at `from`.
    void survivor_hurt(int s, const float from[3], special::Class cls, int type, float amount);
    void set_frame(const Frame& f) { f_ = f; }

    bool exists(int h) override;
    bool drawn(int h) override;
    bool is_player(int h) override;
    bool alive(int h) override;
    float health(int h) override;
    int team(int h) override;
    void eye(int h, float out[3]) override;
    void center(int h, float out[3]) override;
    void forward(int h, float out[3]) override;
    std::string classname(int h) override;
    std::string model(int h) override;
    std::string player_name(int h) override;
    bool has_weapon(int h, const std::string& cls) override;
    std::string active_weapon(int h) override;
    int weapon_handle(int h) override;
    bool slot_filled(int h, int slot) override;
    float ammo_percent(int h, int slot) override;
    float clip_percent(int h) override;
    int use_target(int h) override { return h == instr::kLocalPlayer ? use_ : instr::kNull; }
    int potential_use_target(int h) override { return h == instr::kLocalPlayer ? potential_ : instr::kNull; }
    std::string convar(const std::string& name) override;
    bool occluded(const float eye[3], const float at[3], int h) override;

private:
    struct Was {
        bool hangs = false;  // v0.65.0 from an edge
        bool known = false;
        player::Life life = player::Life::Alive;
        uint8_t pin = 0;
        uint32_t pinner = 0;
        net::BodyAction action = net::BodyAction::None;
        int on = instr::kNull;
        bool biled = false, acid = false, hurt = false;
        float health = 0;
        const items::Kind* slot[items::kSlots] = {};
        int reserve = 0;
        bool dual = false;
    };
    player::Player* body(int h);
    const items::Inventory* inventory(int h);
    int agent_of(int h);
    int agent_near(const float from[3], special::Class cls, float within);
    int special_handle(uint32_t uid) const { return instr::kInfected + static_cast<int>(uid & 0xFFFFFFu); }
    void watch_survivor(int s);      // 0 this one, b + 1
    void watch_infected();
    void watch_self();
    void find_targets();
    bool worth_taking(int item) const;
    void look();                     // the visibility monitor
    bool sight(const float from[3], const float to[3], int own_model);
    void act_changed(int s, Was& w, net::BodyAction now, int on);

    instr::Instructor& ins_;
    Frame f_;
    double now_ = 0;
    Was was_[4];
    int use_ = instr::kNull, potential_ = instr::kNull, told_ = -2;
    bool was_reloading_ = false, was_on_gun_ = false, in_checkpoint_ = false;
    int was_clip_ = 0, shots_ = 0;
    double look_at_ = 0;
    size_t look_next_ = 0;
    std::unordered_set<int> seen_;
    std::vector<int> watch_;         // the map entities the monitor follows
    std::vector<int> doors_;         // the checkpoint doors
    std::unordered_set<uint32_t> tanks_, witches_, pools_;
    struct Blow { uint32_t uid = 0; int by = -2; bool shove = false; double at = -10; };
    Blow blows_[8];                  // who last struck a special
    int blow_next_ = 0;
    std::unordered_map<int, double> healed_, revived_;  // when it was done to whom
    // Within the last half second (the end of the action is seen a frame or two after the event).
    bool lately(const std::unordered_map<int, double>& done, int h) const {
        const auto i = done.find(h);
        return i != done.end() && now_ - i->second < 0.5;
    }
};

}  // namespace demo
