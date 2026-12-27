// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.61.0 playing together (docs/PLAN_multiplayer.md). [Ours]
//
// The host runs the game as it does alone: the director, the scripts, the map's entities, the
// infected and every survivor's health. A player on another Vita takes the place of the bot
// playing their survivor: that body follows their movement and look (checked), and still takes
// the infected's claws and pins. Each frame the host sends the four survivors and every infected
// (their place and animation), the appearance of new infected, and the map entities' inputs in
// order; it sends the map at each chapter and the campaign's statistics every two seconds.
//
// A client loads the same map from its own files, runs no director, no scripts and no entity
// outputs of its own ("follower" mode), and shows the infected as the host has them. It moves
// its own survivor, and sends its hits, shoves, uses and items up; the host does them. Nothing
// the network carries is run as code or read as a file name outside this Vita's own lists.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <deque>
#include <vector>

#include "../game/damage.h"
#include "../net/interp.h"
#include "../net/game_msgs.h"
#include "../net/session.h"

namespace player { struct Player; }
namespace items { class Catalog; class Inventory; struct Kind; }
namespace ent { class System; }
namespace cstats { class Campaign; }
class SurvivorBots;
class Pickups;

namespace demo {

class InfectedCrowd;

class NetGame {
public:
    enum class Role : uint8_t { Off, Host, Client };

    // What the game is made of, for this frame (pointers kept until the next set_world).
    struct World {
        ent::System* ents = nullptr;
        InfectedCrowd* crowd = nullptr;
        SurvivorBots* bots = nullptr;
        player::Player* self = nullptr;          // this Vita's survivor
        items::Inventory* self_inv = nullptr;
        const items::Catalog* catalog = nullptr;
        cstats::Campaign* stats = nullptr;
        const char* self_name = "";              // this Vita's survivor's talker name
        const char* const* who = nullptr;        // the four talker names of this map's survivor set
        Pickups* pickups = nullptr;               // v0.62.0 the world items
        const char* data_dir = "";
        net::BodyAction self_action = net::BodyAction::None;  // v0.62.8
        bool self_laser = false;
        // v0.62.8 the host: a survivor's numbers this chapter (end_screens.h kChapterStats).
        std::function<void(const char* character, int32_t out[net::kNetChapterStats])> chapter;
    };
    // The app's part.
    struct Hooks {
        // A client: load this map (a new game when !next_chapter). Returns false if it is not
        // in this Vita's own list (the game then ends).
        std::function<bool(const char* map, bool next_chapter, uint32_t seed)> load_map;
        std::function<void(const char* why)> ended;  // the game is over for this Vita
        // The host: a client used pills / adrenaline / a kit on itself (its survivor's body).
        std::function<void(player::Player& who, const char* character, net::ItemUse item)> item_used;
        // A client: the host's word on its own survivor's state changed (life).
        std::function<void(int from_life, int to_life)> life_changed;
        // v0.62.0 the host: what a client did with an item (taken, thrown, ...; for its sounds
        // and statistics), a teammate it helped, an explosive it set off.
        std::function<void(const char* character, const net::NetItem& done)> item_done;
        std::function<void(const char* helper, net::HelpKind kind, const char* target)> help;
        // Both: an explosive prop went off (the host's own, or on a client the host's word).
        std::function<void(const items::Kind* kind, const float pos[3])> go_off;
        // The host: a client shot world item `index` (an explosive: it goes off, or whines first).
        std::function<void(int index)> shoot_item;
        // A client: an item the host gave it (TakeOk), a line, a kill feed line, the outro skip.
        std::function<void(const net::NetItem& got, const items::Kind* kind)> took;
        std::function<void(const char* character, const char* sound)> speak;
        std::function<void(int cls, const char* by)> feed;
        std::function<void(const net::MusicMsg& m)> music;  // v0.66.0
        std::function<void(float amount, const dmg::By& by)> hurt;  // v1.0.3 a client: who hurt its survivor
        // v0.63.0 the host: a client's survivor has something to say (a concept of its rules).
        std::function<void(const char* character, const char* concept)> ask;
        // Both: another survivor fired (its gun's sound at its place).
        std::function<void(const char* character, const items::Kind* weapon, const float pos[3])> gunfire;
    };

    void begin_host(net::Host* h, const Hooks& hooks, const int character_of_slot[net::kMaxPlayers]);
    void begin_client(net::Client* c, const Hooks& hooks);
    void end();
    Role role() const { return role_; }
    bool active() const { return role_ != Role::Off; }
    bool client() const { return role_ == Role::Client; }
    bool host() const { return role_ == Role::Host; }

    void set_world(const World& w) { w_ = w; }

    // The host: a map is starting (sent to everyone). The simulation waits (waiting()) until
    // each client says it has the map loaded, or 60 s.
    void host_map(const char* map, bool next_chapter, uint32_t seed, double now);
    // A client: its map is loaded.
    void client_ready(const char* map);
    bool waiting(double now) const;

    // Each frame after the simulation: messages in, then out.
    void update(double now, float dt);
    // A client: its own survivor's +use target (from the entity system) and item use.
    void client_use(int entity);
    void client_item(net::ItemUse item);
    // The character (0..3) of the survivor a lobby slot plays.
    // A client: the host has this Vita's survivor held (a special's pin, a Tank's throw).
    bool self_held() const { return role_ == Role::Client && self_held_; }
    int character_of(int slot) const { return slot >= 0 && slot < net::kMaxPlayers ? slot_char_[slot] : -1; }

    // v0.62.0
    // A client: ask the host for an item operation (take, drop, throw, deploy, destroy) or to
    // help a teammate.
    void client_item_req(const net::NetItem& req);
    void client_help(net::HelpKind kind, const char* target);
    // Both: a survivor fired (counted for the others' gunfire sounds).
    void note_shot(const char* character);
    // The host: a line a survivor speaks, a kill feed line, an explosive gone off (to everyone).
    void speak(const char* character, const char* sound);
    // v0.63.0 a client: its own survivor has something to say about `concept` (the host decides).
    void client_ask(const char* concept);
    void feed(int cls, const char* by);
    // v0.66.0 the host: what everybody's music answers to (app/game_music.h).
    void music(const net::MusicMsg& m);
    // A client: what the host's last snapshot says holds a survivor, and whether it is covered in bile, stands
    // in spit or falls from an edge. False: nothing yet.
    struct Plight {
        uint8_t held = 0;  // music::Fate::Hold
        bool biled = false, burned = false, falling = false;
    };
    bool plight(const char* character, Plight* out) const;
    void go_off(const items::Kind* kind, const float pos[3]);
    // The outro's vote ([Bin] COuttroStats: it ends when the skips reach the players). This
    // Vita's own vote; true once everyone has voted (the host's word on a client).
    void vote_skip();
    bool skip_now();
    int players_in_game() const;
    // v0.62.8 a client: the host's word on a survivor's numbers this chapter.
    bool chapter_stats(const char* character, int32_t out[net::kNetChapterStats]) const;

private:
    void host_receive(double now);
    void host_send(double now);
    void host_drain();  // each client's queue, while its link has room
    void client_receive(double now);
    bool client_handle(net::GameMessage& g);
    std::deque<net::GameMessage> held_;  // v0.62.2 the new map's messages while it loads
    bool synced_ = false;               // v0.62.2 a snapshot has come since the map loaded
    void client_send();
    int bot_of_slot(int slot) const;  // the host: the bot index a client's survivor is (-1 none)
    const items::Kind* weapon_kind(const char* cls) const;

    Role role_ = Role::Off;
    net::Host* host_ = nullptr;
    net::Client* client_ = nullptr;
    Hooks hooks_;
    World w_;
    int slot_char_[net::kMaxPlayers] = {-1, -1, -1, -1};
    // The host.
    bool ready_[net::kMaxPlayers] = {};
    double wait_until_ = 0;
    std::string map_;
    std::vector<uint32_t> sent_uids_;           // infected whose appearance has gone out
    // v0.66.2 the spits and pools the clients know of, with the pool's pieces.
    struct SentSpit { uint32_t id; int pieces; };
    std::vector<SentSpit> sent_spits_, sent_pools_;
    void host_spits();
    // v0.62.0 each client's reliable messages in order (inputs, spawns, items, lines, ...),
    // sent as its queue has room.
    struct Queued {
        uint8_t type;
        std::vector<uint8_t> body;
    };
    std::vector<Queued> pending_[net::kMaxPlayers];
    template <class M> void queue_all(net::GameMsg t, const M& m, int only = 0);  // `only`: to one slot
    void host_hurts();            // v1.0.3
    int shots_[4] = {};           // by character (who[]): shots fired
    int seen_shots_[4] = {};      // the counts last heard
    bool vote_[net::kMaxPlayers] = {};
    bool skip_ = false;
    int character_index(const char* name) const;
    player::Player* body_named(const char* name);
    void hear_shots(const char* character, uint8_t count, const float pos[3], const items::Kind* weapon);
    net::NetStatRow chapter_[net::kMaxPlayers];  // v0.62.8 a client's
    double snap_at_ = 0, stats_at_ = 0;
    uint32_t tick_ = 0;
    // A client.
    net::HitsMsg hits_;
    std::vector<net::ShoveMsg> shoves_;
    int use_ = -1;
    int item_ = -1;
    uint32_t cmd_seq_ = 0;
    bool loaded_ = false;
    bool self_held_ = false;
    Plight plight_[4];  // v0.66.0 by character
    bool self_placed_ = false;
    // v0.62.5 the senders' clocks (net/interp.h): the host's, here on a client; each player's on
    // the host. now_ the time this update began.
    netinterp::Clock host_clock_;
    netinterp::Clock slot_clock_[net::kMaxPlayers];
    double now_ = 0;  // v0.62.1 placed where the host has it, this map
    unsigned unapplied_ = 0;
    // v0.62.1 what came and went, by message type, logged every 5 s.
    unsigned got_[64] = {}, bad_[64] = {};
    double log_at_ = 0;
    void log_traffic(double now);
    double cmd_at_ = 0;
};

}  // namespace demo
