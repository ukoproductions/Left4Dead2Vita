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
//
// v1.0.6 Somebody may come in while a map is on. Their Vita loads the map from the start as everybody's did, then goes
// through what the host has written down since: every input of the map's entities with its time (Past), run ahead as fast
// as it can; then what there is of the items (ItemOps) and what everybody carries (Carry). Once it is as far as the host,
// its survivor, a bot until then, is theirs. When a player leaves, a bot goes on with that survivor and its things.
#pragma once

#include <stdint.h>

#include <functional>
#include <string>
#include <deque>
#include <vector>

#include "../game/damage.h"
#include "../game/items.h"
#include "../game/talker.h"
#include "../net/interp.h"
#include "../net/game_msgs.h"
#include "../net/session.h"

namespace player { struct Player; }
namespace ent { class System; }
namespace cstats { class Campaign; }
class SurvivorBots;
class Pickups;
namespace demo { class PhysicsFeed; }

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
        PhysicsFeed* physics = nullptr;           // v1.1.0
        net::BodyAction self_action = net::BodyAction::None;  // v0.62.8
        bool self_laser = false;
        uint8_t self_upgrade = 0;  // v1.1.0 the rounds in it (net::CmdMsg)
        // v0.62.8 the host: a survivor's numbers this chapter (end_screens.h kChapterStats).
        std::function<void(const char* character, int32_t out[net::kNetChapterStats])> chapter;
    };
    // The app's part.
    struct Hooks {
        // A client: load this map (a new game when !next_chapter). Returns false if it is not
        // in this Vita's own list (the game then ends).
        std::function<bool(const net::MapMsg& m)> load_map;
        // v1.0.6 A client that came in late: the map's things run until its time is `to` (seconds), without a picture or a
        // sound; it is there now, and goes on with everybody else.
        std::function<void(double to)> run_ahead;
        std::function<void()> arrived;
        // ... what its own survivor has, by the host.
        std::function<void(const items::Inventory::Whole& has)> carries;
        // The host: the player in `slot` is in the game now (what goes on is to be told to them); `bot`, a player's survivor
        // until now, goes on by itself.
        std::function<void(int slot)> seated;
        std::function<void(int bot)> left;
        std::function<void(const char* why)> ended;  // the game is over for this Vita
        // The host: a client used pills / adrenaline / a kit on itself (its survivor's body).
        std::function<void(player::Player& who, const char* character, net::ItemUse item)> item_used;
        // v0.62.0 the host: what a client did with an item (taken, thrown, ...; for its sounds
        // and statistics), a teammate it helped, an explosive it set off.
        std::function<void(const char* character, const net::NetItem& done)> item_done;
        std::function<void(const char* helper, net::HelpKind kind, const char* target)> help;
        // Both: an explosive prop went off (the host's own, or on a client the host's word).
        std::function<void(const items::Kind* kind, const float pos[3])> go_off;
        // The host: a client shot world item `index` (an explosive: it goes off, or whines first).
        std::function<void(int index)> shoot_item;
        // v1.1.0 the host: a joined player's explosive round burst here (that of teammate `by`; `spare`: the infected it hit).
        std::function<void(const float at[3], float damage, bool world, uint32_t spare, int by)> round_burst;
        // A client: an item the host gave it (TakeOk), a line, a kill feed line, the outro skip.
        std::function<void(const net::NetItem& got, const items::Kind* kind)> took;
        std::function<void(const char* character, const char* sound)> speak;
        std::function<void(int cls, const char* by)> feed;
        std::function<void(const net::MusicMsg& m)> music;  // v0.66.0
        std::function<void(float amount, const dmg::By& by)> hurt;  // v1.0.3 a client: who hurt its survivor
        std::function<void(const net::ClosetMsg& m)> closet;        // v1.0.6 a client: of the rescue closets
        // v0.63.0 the host: a client's survivor has something to say (game/asks.h).
        std::function<void(const char* character, const char* concept, const talker::Facts& facts)> ask;
        // v1.1.0 the round of a mode with rounds (app/round_play.h): a client hears it, the host what a client asks for. The
        // infected a player is (app/play_infected.h): the host hears what they do and where they are, a client what became of it.
        std::function<void(const net::RoundMsg& m)> round;
        std::function<void(int slot, const net::RoundAskMsg& m)> round_ask;
        std::function<void(int slot, const net::PzActMsg& m)> pz_act;
        std::function<void(int slot, const net::CmdMsg& m, double t)> pz_moves;
        std::function<void(const net::PzSelfMsg& m)> pz_self;
        std::function<void(const net::GhostsMsg& m)> ghosts;
        std::function<void(const net::BoardMsg& m)> board;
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
    // v1.0.6 `brought`: the team came here from the chapter before (also when this one starts over).
    void host_map(const char* map, bool next_chapter, bool brought, uint32_t seed, double now);
    // A client: its map is loaded.
    void client_ready(const char* map);
    bool waiting(double now) const;

    // v1.0.6 The host: the player in lobby slot `slot` came in while the game is on, and gets survivor `character` (0..3).
    // `open`: they can go through what it has been through; otherwise, or when that was too much to keep, they wait for the
    // next map.
    void join(int slot, int character, bool open);
    // Whether that player plays by now, and whether they wait for the next map.
    bool seated(int slot) const { return slot > 0 && slot < net::kMaxPlayers && seat_[slot] == Seat::In; }
    // A client that came in late: not there yet.
    bool catching_up() const { return role_ == Role::Client && came_late_ && (late_ || !self_placed_); }

    // Each frame after the simulation: messages in, then out.
    void update(double now, float dt);
    // A client: its own survivor's +use target (from the entity system) and item use.
    void client_use(int entity);
    void client_item(net::ItemUse item);
    // The character (0..3) of the survivor a lobby slot plays.
    // A client: the host has this Vita's survivor held (a special's pin, a Tank's throw).
    bool self_held() const { return role_ == Role::Client && self_held_; }
    // v1.0.7 A client: while the host moves its survivor (held, thrown, getting up), where that is in the picture now: between
    // two of the host's places, at the same moment as the infected that has it. After the player's own step, which it undoes.
    bool place_self(player::Player* p) const;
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
    void client_ask(const std::string& concept, const talker::Facts& facts);
    void feed(int cls, const char* by);
    // v0.66.0 the host: what everybody's music answers to (app/game_music.h). v1.0.6 `only`: that slot alone is told.
    void music(const net::MusicMsg& m, int only = 0);
    // A client: what the host's last snapshot says holds a survivor, and whether it is covered in bile, stands
    // in spit or falls from an edge. False: nothing yet.
    struct Plight {
        uint8_t held = 0;  // music::Fate::Hold
        bool biled = false, burned = false, falling = false;
    };
    bool plight(const char* character, Plight* out) const;
    void go_off(const items::Kind* kind, const float pos[3]);
    // v1.0.6 the host: what a rescue closet's rule decided, to everyone.
    void closet(const net::ClosetMsg& m, int only = 0);
    // A joined player: what falls out of its survivor's hands or off its body, by the host's list.
    void client_throw(const items::Held& what, const float from[3], const float vel[3]);
    // ... its survivor is out of a closet: a snapshot from before that must not make it dead again.
    void self_back();
    // The outro's vote ([Bin] COuttroStats: it ends when the skips reach the players). This
    // Vita's own vote; true once everyone has voted (the host's word on a client).
    void vote_skip();
    // v1.1.0 the host: the round, to everybody when it changed and twice a second; to one player, the infected they are.
    void round(const net::RoundMsg& m, double now);
    void pz_self(int slot, const net::PzSelfMsg& m);
    void ghosts(int slot, const net::GhostsMsg& m);
    void board(net::BoardMsg m);  // (the pings are added here)
    // A client: its best time and its team; what its infected does. While it plays the infected (`on`) its Cmd says where that is.
    void round_ask(const net::RoundAskMsg& m);
    void pz_act(const net::PzActMsg& m);
    void pz_moves(bool on, const net::CmdMsg& m) { pz_on_ = on, pz_cmd_ = m; }
    // The host: the player in `slot` plays the infected, so their survivor is a bot's.
    void set_infected(int slot, bool on) { if (slot >= 0 && slot < net::kMaxPlayers) pz_slot_[slot] = on; }
    uint8_t pz_places() const { uint8_t m = 0; for (int s = 0; s < net::kMaxPlayers; ++s) m = static_cast<uint8_t>(m | (pz_slot_[s] ? 1u << s : 0u)); return m; }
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
    int may_fall_[net::kMaxPlayers] = {};  // v1.0.6 the host: how many things a dead client's survivor may still lose
    const items::Kind* weapon_kind(const char* cls) const;

    Role role_ = Role::Off;
    net::Host* host_ = nullptr;
    net::Client* client_ = nullptr;
    Hooks hooks_;
    World w_;
    int slot_char_[net::kMaxPlayers] = {-1, -1, -1, -1};
    // v1.0.6 The host: where each player is.
    enum class Seat : uint8_t {
        None,     // nobody, or not let in yet
        In,       // in the game
        Later,    // waits for the next map
        Loading,  // loads this one
        Asked,    // has it loaded, and is to hear what it has been through
        Past,     // goes through that
    };
    Seat seat_[net::kMaxPlayers] = {};
    bool caught_[net::kMaxPlayers] = {};     // ... and says that it is through
    bool owes_[net::kMaxPlayers] = {};       // has no things of its own for this map: it is told at every start of it
    bool due_[net::kMaxPlayers] = {};        // ... which is now
    bool in(int slot) const;
    void take_seat(int slot);
    void gone(int slot);
    // What the map's entities were told since it began, for who comes later: entries as in net::PastMsg.
    std::vector<uint8_t> past_;
    bool past_lost_ = false;                 // it became too much
    size_t past_at_[net::kMaxPlayers] = {};  // so far each has it
    void remember(net::GameMsg what, const uint8_t* body, size_t size);
    void send_past(int slot, net::PastStep last);
    uint32_t map_ms() const;
    uint16_t round_ = 0;                     // both: the host's count of its rounds
    uint32_t seed_ = 0;
    bool brought_ = false;
    // Both: what the survivors carry, as it was last told (by character), and when.
    struct Told {
        net::CarryMsg m;
        bool any = false;
        double at = 0;
    };
    Told told_[4];
    double carry_at_ = 0;
    bool changed(int character, const net::CarryMsg& m);
    void host_carry(int only);
    void client_carry();
    // A client.
    bool late_ = false, came_late_ = false;  // goes through a map's past; this map was on already when it came
    // The host.
    bool ready_[net::kMaxPlayers] = {};
    double wait_until_ = 0;
    std::string map_;
    std::vector<uint32_t> sent_uids_;           // infected whose appearance has gone out
    // v0.66.2 the spits and pools the clients know of, with the pool's pieces.
    struct SentSpit { uint32_t id; int pieces; };
    std::vector<SentSpit> sent_spits_, sent_pools_;
    void host_spits();
    std::vector<uint32_t> sent_rocks_;  // v1.0.6 the rocks they have in the air
    void host_rocks();
    void host_gore();                 // v1.1.0
    std::vector<blow::Bleed> gore_;   // ... the hits since the last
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
    // v1.0.7 who is held, thrown, getting up or stumbles (net::HoldsMsg): the host tells it, a client keeps it by the host's
    // clock and shows it with the snapshots of that moment.
    struct HoldsAt {
        double t = 0;
        net::HoldsMsg m;
    };
    struct SelfAt {
        double t = 0;
        bool moved = false;  // by the host
        float pos[3] = {}, vel[3] = {};
        bool ducked = false, on_ground = true;
    };
    void host_holds(uint32_t time_ms, double now);
    void show_holds(double show);
    void show_self(double show);
    void forget_holds();
    double holds_until_ = 0;  // the host: told until then
    netinterp::History<HoldsAt, 16> holds_;
    netinterp::History<SelfAt, 16> selves_;
    SelfAt self_at_;          // now; `moved` false: the player's own step counts
    bool told_rise_[4] = {};
    float told_stumble_[4] = {};
    bool self_placed_ = false;
    net::RoundMsg round_told_;    // v1.1.0
    double round_at_ = -10;
    bool pz_on_ = false, pz_slot_[net::kMaxPlayers] = {};
    net::CmdMsg pz_cmd_;
    double self_back_until_ = 0;  // v1.0.6 (self_back)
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
