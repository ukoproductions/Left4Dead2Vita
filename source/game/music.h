// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 the music, in the game's two halves:
//
// - Player ([Bin] server.dll's class Music, one for every survivor): what happens to a survivor and
//   what is around them starts and stops pieces. It thinks ten times a second.
// - Deck ([Bin] client.dll) the named tracks the pieces play on. A track plays one piece at a time and
//   queues the next; a queued piece waits for its delay, or for a beat of the piece another track
//   plays; pieces quieten, block and stop other tracks.
//
// [Data] a piece is a sound script with a "GameData" block (scripts/game_sounds_music*.txt and a few
// others); sndconv writes those blocks to sound/music.txt, which Table reads.
//
// The horde's music has no "start the horde track" event: it starts once the survivor has noticed two
// commons that are not calm while more than MusicDynamicMobSpawnSize live, and ends when nobody has
// been in sight or shot at for long enough. Its second and third tracks play all the time it lasts and
// are only as loud as the player is dealing damage and as near as the attackers are (Levels, which the
// app passes to the mix layers of soundmix.h).
//
// Every number is [Bin] unless it says otherwise. Not here: the infected player's side of versus.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <deque>
#include <string>
#include <vector>

namespace music {

// [Data] "MusicPriority" (LOW when there is none).
enum Priority : uint8_t { kLow = 1, kMedium = 2, kHigh = 3, kCritical = 4 };

struct Piece {
    const char* name = "";
    const char* track = "main";     // "MusicTrack"
    const char* queue = "";         // "MusicAutoQueue": the piece that follows it
    const char* tag_track = "";     // "MusicTagTrack": it starts on a beat of what plays there
    const char* block = "";         // "MusicBlockTrackList": tracks nothing may start on while it plays
    const char* duck = "";          // "MusicDuckTrackList": tracks that are quiet while it plays
    const char* stop = "";          // "MusicStopTrackList": tracks that end when it starts
    float tags[8] = {};             // "MusicMasterTags": its beats, seconds from its start
    uint8_t tag_count = 0;
    uint8_t div = 0;                // "MusicMasterDivTags": that many beats, evenly spread
    uint8_t priority = kLow;
    bool to_end = false;            // "MusicMaster" PLAY_TO_END: it is not cut off, it plays on beside the next
    bool after_death = false;       // "MusicParameters": also for a dead survivor
    bool after_end = false;         // ... and once the game is over
    bool silent = false;            // its wave is common/null.wav: nothing starts
    int tag_index = -1;             // "MusicTagIndex": the beat it starts on; -1: by tag_delay
    float tag_delay[2] = {0, 0};    // "MusicTagDelay": how many beats after the next one
    float tag_mult = 1.f;           // "MusicTagDelayMult"
    float delay[2] = {0, 0};        // "MusicDelayTime": seconds before it starts
    float fade = 0.f;               // "MusicFadeOut": seconds; 0: cut off
};

// sound/music.txt: a line per piece, its name and then key=value fields, tabs between them.
class Table {
public:
    // False: nothing in it.
    bool load(const char* text, size_t size);
    const Piece* find(const char* name) const;  // in any case; null: not there
    size_t size() const { return pieces_.size(); }
    const Piece& at(size_t k) const { return pieces_[k]; }

private:
    std::vector<char> text_;     // the pieces' strings point into it
    std::vector<Piece> pieces_;  // by name
};

// Whether a track list ("a, b, c", or "all") names `track`.
bool lists(const char* list, const char* track);

// What the deck plays through (snd::Sounds in the app).
class Output {
public:
    struct Clock {
        bool playing = false;   // false: it has ended (or never was)
        double played = -1;     // seconds since it began to sound, loops counted; < 0: not yet
        double length = 0;      // of its wave
        bool loops = false;
    };
    virtual ~Output() = default;
    // Gets `script` ready without a sound, at `at` (null: everywhere). 0: it cannot be played.
    virtual int prepare(const char* script, const float* at) = 0;
    virtual void go(int id) = 0;
    virtual void stop(int id, float fade) = 0;  // fade 0: at once
    virtual void volume(int id, float v) = 0;   // times the script's own
    virtual Clock clock(int id) = 0;
};

class Deck {
public:
    void open(const Table* t, Output* o) { table_ = t, out_ = o; }
    // A piece on its track, at `at` (null: everywhere).
    void play(const char* name, const float* at = nullptr);
    // A piece, or "all"; fade < 0: its own fade (and a PLAY_TO_END piece plays on).
    void stop(const char* name, float fade);
    void stop_track(const char* track, float fade);
    void track_volume(const char* track, float v);
    void set_dead(bool dead) { dead_ = dead; }
    void set_game_over() { over_ = true; }
    bool game_over() const { return over_; }
    // Every track empty, the flags cleared ("Reset").
    void reset();
    void update(double now);  // every frame, `now` in seconds

    // For tests and the log: what a track plays now ("" nothing), and what waits on it.
    const char* playing(const char* track) const;
    const char* queued(const char* track) const;
    // The pieces started since the last call.
    std::vector<std::string> take_started();

private:
    struct Clip {
        std::string name;
        Piece p;                // as it was when it was played (a piece without data: only a name)
        int id = 0;             // the output's, 0: not made yet
        bool placed = false;
        float at[3] = {0, 0, 0};
        double due = -1;        // when its delay is over, -1: not rolled yet
        double target = -1;     // the time of its beat, -1: not known yet
    };
    struct Track {
        std::string name;
        float volume = 1.f;
        bool on = false;        // `clip` plays
        Clip clip;
        std::vector<Clip> queue;
        std::vector<int> ending;  // fading out, or playing on to their end
    };
    Track* find(const char* name);
    Track& track(const char* name);
    bool blocked(const char* track) const;
    void put(Track& t, const char* name, const Piece& p, const float* at);
    void step(Track& t);
    void start(Track& t);
    void end(Track& t, float fade);          // its clip
    void clear_queue(Track& t);
    double beat(const Clip& waits, const Clip& on, const Output::Clock& c);
    Clip make(const char* name, const Piece& p, const float* at) const;
    float loudness(const Track& t) const;
    float random(float lo, float hi);

    const Table* table_ = nullptr;
    Output* out_ = nullptr;
    std::deque<Track> tracks_;  // (one that is added moves none)
    std::vector<std::string> started_;
    double now_ = 0;
    bool dead_ = false, over_ = false;
    int depth_ = 0;
    uint32_t rng_ = 0x9E3779B9u;
};

// ---- What a survivor's music knows ----------------------------------------------------------------

enum class Special : uint8_t { Smoker = 1, Boomer, Hunter, Spitter, Jockey, Charger };  // [Bin] the game's class numbers

struct Common {
    float distance = 0;    // from the survivor
    bool intense = false;  // its body is at its most aroused: it attacks
    bool calm = false;
    bool sees = false;     // it sees the one it is after
    float pos[3] = {0, 0, 0};
};
struct Near {            // a special infected that is alive
    Special kind = Special::Smoker;
    float distance = 0;
    float pos[3] = {0, 0, 0};
};
struct Witch {
    bool attacking = false, burning = false, bride = false;
    float walk = 1e9f;       // the way to her, huge: too far
    float patience = 2.f;    // 1 .. 0: what a wandering one has left; more: none lost
    float pos[3] = {0, 0, 0};
};

struct World {
    double now = 0;            // seconds
    float health = 100;
    bool alive = true, down = false;  // hanging counts as down
    bool left_start = false;   // the survivor has left the first safe area once
    int tanks = 0;             // alive
    bool finale = false, resting = false;  // a finale runs; the director's tempo is RELAX
    bool survival = false, scavenge = false, versus = false, day = false;  // day: Witches wander
    bool boss_music = true;    // what the map's ShouldPlayBossMusic says, else: no finale runs
    const Common* commons = nullptr;  // not dying, the nearest first
    int common_count = 0;
    const Near* specials = nullptr;
    int special_count = 0;
    const Witch* witches = nullptr;
    int witch_count = 0;
    int living = 0;            // commons in all
    int mob_spawn = 25, mob_stop = 8, scan_stop = 3;  // director_music_dynamic_..., MusicDynamicMob... options
    // Whether the survivor may notice common k: its area can be seen from theirs, and ahead().
    bool (*noticed)(void* ctx, int k) = nullptr;
    void* ctx = nullptr;
};

// The mix layers' amounts (soundmix.h) and the ambient track's volume.
struct Levels {
    float beating = 0;     // mobBeatingLayer: the infected themselves quieter
    float rules = 1;       // mobRulesLayer
    float witch = 1;       // witchRageLayer
    float zombat = 0;      // zombatMusicLayer
    float zombat2 = 1;     // zombatMusic2Layer
    float zombat3 = 1;     // zombatMusic3Layer
    float adrenaline = 0;  // adrenalineLayer
};

// [Bin] Whether something at `target` counts as ahead of a survivor (0x1034caa0): the game hands the
// way to it, not the place itself, to the test for a place, so it is the direction from the eyes to
// that point near the map's origin which has to be in front.
bool ahead(const float eye[3], const float forward[3], const float target[3]);

enum class Scavenge : uint8_t { Start, Half, End, Overtime, OvertimeEnd, Level };  // v1.1.0

class Player {
public:
    // `postfix`: [Data] worldspawn "musicpostfix". `start_type`: "startmusictype" (0 none).
    void set_map(const char* postfix, int start_type) { postfix_ = postfix, start_type_ = start_type; }
    void set_l4d1(bool on) { l4d1_ = on; }  // the first game's survivors have their own versions
    void set_seed(uint32_t s) { rng_ = s ? s : 1; }

    // The survivor stands in a saferoom (or its start) as the map or the round begins: 1 the campaign's
    // first, 2 another, 3 a finale's, 4 survival.
    void enter(Deck& d, int kind, double now);
    // They left it; `first`: the campaign's start.
    void leave(Deck& d, bool first, const World& w);
    void safe_room(Deck& d);          // the chapter is over
    void survival_start(Deck& d);
    void scavenge(Deck& d, Scavenge what, int level = 0);  // v1.1.0
    void final_battle(Deck& d);       // the rescue is there
    void won(Deck& d);
    void lost(Deck& d);
    void credits(Deck& d);            // the credits are over: the win's music, which played through them, ends
    void mob(Deck& d, const World& w, bool behind);    // a mob comes
    void ambient_mob(Deck& d);
    void revealed(Deck& d, double now);  // a large new part of the map came into sight
    void wandering_witch(Deck& d, const float at[3]);
    void finale_stage(Deck& d, const char* piece) { d.play(piece); }

    // What befalls a survivor. `at` null: this one; else a teammate at that place, for whom only the
    // others' sting sounds.
    void ledge(Deck& d, int stage, const float* at);  // 0 both hands, 1 one hand, 2 fingers, 3 about to fall
    void ledge_fall(Deck& d);
    void ledge_done(Deck& d);
    void down(Deck& d, const float* at);
    void bleeding(Deck& d, const float* at);
    void up(Deck& d);
    void killed(Deck& d, const float* at, bool was_bleeding);
    void back(Deck& d);               // alive again
    void biled(Deck& d, const float* at);
    void bile_gone(Deck& d);
    void tongue(Deck& d, const float* at);
    void choke(Deck& d, const float* at);
    void tongue_gone(Deck& d);
    void pounced(Deck& d, const float* at);
    void pounce_gone(Deck& d);
    void ridden(Deck& d, const float* at);
    void ride_gone(Deck& d);
    void charged(Deck& d, const float* at);  // carried
    void charge_gone(Deck& d);
    void pummeled(Deck& d, const float* at);
    void pummel_gone(Deck& d);
    void spit_burns(Deck& d) { d.play("Event.SpitterBurn"); }
    void spit_gone(Deck& d) { d.stop("Event.SpitterBurn", 1.f); }
    void adrenaline(bool on) { adrenaline_ = on; }

    // Weapon fire and damage since the last think.
    void fired(float speed) { if (speed > fired_) fired_ = speed; }  // [Data] "MusicDynamicSpeed" of what was fired or swung
    void dealt(float damage) { dealt_ += damage; }      // to commons and Witches

    // Every frame; it thinks when music_dynamic_update_interval (0.1 s) has passed. True if it did.
    bool think(Deck& d, const World& w);
    // The attackers that say "Zombie.RageAtVictim" at this think, if their voice is free: the three
    // nearest within 2400 units, by their place in World::commons. Returns how many.
    int raging(int out[3]) const;

    Levels levels() const;
    float ambient_volume() const { return ambient_volume_; }
    bool horde() const { return horde_; }
    // For the log and tests.
    struct Inside {
        float damage, gunfire, slow_gunfire, dealt, sight, action, threat, calm, ambient;
    };
    Inside inside() const {
        return {damage_.value, fire_.value, slow_fire_.value, dealt_level_.value, sight_.value, action_.value, threat_.value, calm_.value, ambient_.value};
    }

private:
    struct Level {  // a value and the time at which it is back where it rests
        float value = 0;
        double until = 0;
    };
    float push(Level& l, float count, float step, float decay) const;
    void rise(Level& l, float x, float decay) const;
    void sink(Level& l, float x, float decay) const;
    void fresh(double now);
    const char* named(const char* piece, char out[96]) const;  // "<piece>_<the map's own>"
    void sighted(const World& w);
    void witches(Deck& d, const World& w);
    void alerts(Deck& d, const World& w);
    void horde_music(Deck& d, const World& w);
    void atmosphere(Deck& d, const World& w);
    void tank(Deck& d, const World& w);
    float random(float lo, float hi);
    int random_int(int lo, int hi);

    std::string postfix_;
    int start_type_ = 0;
    bool l4d1_ = false;
    uint32_t rng_ = 0x51F15EEDu;
    double now_ = 0, think_at_ = 0;

    Level damage_, fire_, slow_fire_, dealt_level_, sight_, mobbed_, action_, threat_, calm_, ambient_;
    float health_ = 0, fired_ = 0, dealt_ = 0;
    float damage_moved_ = 0;
    float close_ = 0, very_close_ = 0;      // smoothed
    float close_now_ = 0;
    int attackers_ = 0, attackers_near_ = 0, attackers_seeing_ = 0, calm_near_ = 0;
    bool special_near_ = false;
    int sighted_ = 0;
    double sight_at_ = 0;
    bool horde_ = false, horde_over_ = false;
    bool tank_here_ = false, tank_told_ = false;
    bool witch_here_ = false, witch_attacks_ = false, witch_burns_ = false, choir_on_ = false;
    double warning_at_ = 0;
    float witch_rage_ = 0;
    float duck_ = 1, rules_ = 0, close_level_ = 0, ambient_volume_ = 0;
    bool held_[5] = {};                      // bile, tongue, Hunter, Jockey, Charger
    bool adrenaline_ = false;
    double alert_at_[7] = {};                // by class number
    double choir_at_ = 0, choir_in_ = 0;
    bool choir_waits_ = false;
    float choir_pos_[3] = {0, 0, 0};
    int raging_[3] = {0, 0, 0}, raging_n_ = 0;
    double calm_at_ = 0, danger_at_ = 0, wish_at_ = 0, revealed_at_ = -1e9;
    bool danger_ = false;
};

// ---- What becomes of the survivors ----------------------------------------------------------------

struct Fate {
    bool here = false;                          // there is somebody in this place of the team
    bool dead = false, down = false, hanging = false;
    bool falling = false;                       // it lost its hold and is in the air
    float grip = 1.f;                           // down or hanging: what is left of that health, 0..1
    bool fading = false;                        // ... and it is less than 30 points
    enum Hold : uint8_t { Free, Dragged, Choked, Pounced, Ridden, Carried, Pummeled, kHolds };
    Hold held = Free;
    bool biled = false, burned = false;         // burned: it stands in spit
    float pos[3] = {0, 0, 0};
};
// Tells the music what has changed for one of the team since `was`: for `self` its own pieces, for a
// teammate the sting the others hear from where it is.
void befall(Deck& d, Player& p, const Fate& was, const Fate& now, bool self);

}  // namespace music
