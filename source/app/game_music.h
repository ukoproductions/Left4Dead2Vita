// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the game's music as this Vita's survivor hears it: the rules of game/music.h, fed from the crowd,
// the team and the director, played through the mixer.
//
// Every Vita works out its own player's music from what it sees. What only the host knows comes as a cue
// (net::MusicMsg): a mob, a finale's pieces, the rescue, what the director is at.
#pragma once

#include <stdint.h>

#include <string>
#include <vector>

#include "../game/collision.h"
#include "../game/entities.h"
#include "../game/music.h"
#include "../game/music_out.h"
#include "../game/navmesh.h"
#include "../game/player.h"
#include "../game/sound.h"
#include "../net/game_msgs.h"
#include "infected_crowd.h"

namespace demo {

class Spawning;

class GameMusic {
public:
    // [Data] the pieces (sound/music.txt, from sndconv), and the mixer. Without the file there is no music.
    void open(const char* table_path, snd::Sounds* sounds);
    bool ready() const { return table_.size() > 0; }

    struct Map {
        std::string postfix;         // [Data] worldspawn "musicpostfix"
        std::string survivor;        // who this Vita plays ("Gambler")
        int start_type = 0;          // "startmusictype"
        bool l4d1 = false;           // the first game's survivors
        bool first_chapter = true;   // of its campaign
        bool survival = false, scavenge = false, versus = false;
        bool late = false;           // v1.0.6 [Ours] this player comes in while the round is on: no start room's piece
    };
    // A round begins: everything stops, and the start room's piece plays.
    void start(const Map& m, double now);
    // The map is left.
    void silence();

    // What everybody hears, told by the game here or by the host.
    void cue(const net::MusicMsg& m, double now);
    static uint32_t hash(const char* name);
    // The stats begin: the win's music ends.
    void credits() { if (playing_) player_.credits(deck_); }
    // An ambient_music entity's piece.
    void map_piece(const ent::SoundCommand& c);

    // What this player did since the last frame.
    void fired(float speed) { player_.fired(speed); }
    void dealt(float damage) { player_.dealt(damage); }

    // What has befallen survivor `who` (-1 this player, k bot k) here on the host.
    static music::Fate fate_of(const InfectedCrowd& crowd, int who, const player::Player& p);

    struct Frame {
        double now = 0;
        const InfectedCrowd* crowd = nullptr;
        const navm::NavMesh* nav = nullptr;     // null: the map has none
        Spawning* spawning = nullptr;           // what the areas see
        const coll::World* world = nullptr;
        music::Fate team[InfectedCrowd::kSurvivors];  // this player's first
        int team_n = 0;
        float health = 100;                     // this player's: permanent, or what is left of it while down
        float eye[3] = {0, 0, 0}, look[3] = {1, 0, 0};
        bool adrenaline = false;
    };
    void update(const Frame& f);
    // The infected `i` is one of the three nearest attackers, whose voices the music asks for.
    bool raging(uint32_t uid) const;

    const music::Deck& deck() const { return deck_; }

private:
    void look_round(const Frame& f);
    void wandering(const Frame& f);
    float walk_to(const Frame& f, int i);
    static bool noticed(void* self, int k);

    music::Table table_;
    music::MixerOutput out_;
    music::Deck deck_;
    music::Player player_;
    snd::Sounds* sounds_ = nullptr;
    Map map_;
    net::MusicMsg state_;           // the last Cue::State
    bool playing_ = false;          // a map's music runs
    bool left_ = false;             // the start room
    int area_ = -1;                 // where this player stands, or stood last
    music::Fate was_[InfectedCrowd::kSurvivors];
    // What the music's thinking looks at, made anew for each.
    music::World w_;
    music::Common commons_[kMaxAgents];
    uint32_t common_uid_[kMaxAgents] = {};
    music::Near specials_[kMaxAgents];
    music::Witch witches_[8];
    const Frame* frame_ = nullptr;
    uint32_t raging_[3] = {0, 0, 0};
    // [Ours] the way to each Witch: twice a second.
    struct Way {
        uint32_t uid = 0;
        float in = 0, length = 1e9f;
    };
    Way way_[kMaxAgents];
    // [Bin] 0x10423e70 a Witch who walks about is heard: the last time by each, and the next for any.
    struct Told {
        uint32_t uid = 0;
        double at = 0;
    };
    Told told_[8];
    double tell_at_ = 0;
    double looked_at_ = 0;
    uint32_t rng_ = 0x6D2B79F5u;
};

}  // namespace demo
