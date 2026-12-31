// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.61.0 the in-game messages: what a client sends up (its survivor's movement and look, its
// hits, shoves, uses and items) and what the host sends down (the survivors, the infected, the
// map's entity inputs, map changes and the campaign's statistics). [Ours]
//
// docs/PLAN_multiplayer.md: no code or files cross the network. A map is sent by name and
// loaded only from the receiver's own list; entity inputs name an entity by its index in the
// receiver's own map and an input by its name, applied through the same input handling the
// map's own outputs use. Every decoder is strict: exact lengths, values in range, finite
// floats, printable strings, counts within fixed maximums. A message that fails is dropped.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "../game/blow.h"
#include "protocol.h"
#include "wire.h"

namespace net {

enum class GameMsg : uint8_t {
    // client -> host
    Cmd = kGameFirst,  // unreliable, each frame: the survivor's movement and look
    Hits,              // reliable: a frame's damage to infected
    Shove,             // reliable: a shove
    Use,               // reliable: +use on a map entity
    Item,              // reliable: pills, adrenaline or a kit on itself
    Ready,             // reliable: the map is loaded
    ItemReq,           // v0.62.0 reliable: take, drop, throw, deploy or set off a world item
    EntDamage,         // reliable: damage to a map entity (a door, a breakable)
    EntOutput,         // reliable: a use target's output (a pour started, finished, cancelled)
    Help,              // reliable: a teammate healed, revived or brought back
    Vote,              // reliable: the vote to skip the outro
    RoundAsk,          // v1.1.0 reliable: this player's best time on the map, the team they want
    PzAct,             // v1.1.0 reliable: a player infected spawns, attacks, claws
    PropPush,          // v1.1.0 reliable: what a shot or a blow of its own does to a physics prop
    // host -> client
    Survivors = 32,    // unreliable: the four survivors
    Infected,          // unreliable: every infected (absent: gone)
    Spawn,             // reliable: new infected's models
    Inputs,            // reliable: the map's entity inputs, in order
    Map,               // reliable: load this map
    Stats,             // reliable: the campaign's statistics
    ItemOps,           // v0.62.0 reliable: the world items' changes, in order
    TakeOk,            // reliable: an item a client asked for is its own
    EntSpawn,          // reliable: an entity the host's scripts made
    Speak,             // reliable: a survivor's line
    Feed,              // reliable: a kill feed line
    Skip,              // reliable: everyone voted: the outro ends
    Music,             // v0.66.0 reliable: what the music of every player answers to
    Spit,              // v0.66.2 reliable: a Spitter's spit in the air, a pool of her acid
    Hurt,              // v1.0.3 reliable, only to whom it concerns: who hurt its survivor (older versions pass over it)
    Rock,              // v1.0.6 reliable: a Tank's rock in the air, and where it burst (older versions pass over it)
    Closet,            // v1.0.6 reliable: who waits in a rescue closet, calls from it or is free (older versions pass over it)
    Past,              // v1.0.6 reliable, only to who came in while the map was on: what it has been through
    Carry,             // v1.0.6 reliable, both ways: what a survivor carries
    Holds,             // v1.0.7 unreliable: who is held, thrown, getting up or stumbling (older versions pass over it)
    Round,             // v1.1.0 unreliable, again and again: Survival's, Scavenge's or Versus' round
    PzSelf,            // v1.1.0 unreliable, only to whom it concerns: the infected this player is or will be
    Ghosts,            // v1.1.0 unreliable, only to who plays the infected: the other infected players' ghosts
    Board,             // v1.1.0 unreliable, once a second: what the score table says of each player
    Gore,              // v1.1.0 the blood of the hits, and the wounds they leave: reliable when there is one of those
    Props,             // v1.1.0 where the physics props are that move: reliable for those that have come to rest
    kLast
};

constexpr size_t kClsMax = 31;        // a weapon's class name ("weapon_rifle_ak47")
constexpr size_t kCharMax = 15;       // a survivor's character ("Gambler")
constexpr size_t kInputMax = 47, kParamMax = 95;
constexpr size_t kModelMax = 63;
constexpr uint8_t kMaxMood = 7;      // v0.66.0 infected::Mood's last, all that three bits hold
constexpr int kNetMaxInfected = 32;   // InfectedCrowd's agent slots
constexpr int kNetMaxTongues = 4;     // v1.0.1
constexpr int kNetStatCount = 31;     // cstats::kStats
constexpr float kMaxCoord = 65536.f;  // the map's extent and then some
constexpr float kMaxDamage = 10000.f;

// v0.62.8 what a survivor's body is doing, for the others to see.
enum class BodyAction : uint8_t { None, HealSelf, HealFriend, Revive, PourGas, PlaceCola, MountedGun, PressButton, Saw, kCount };  // PressButton v0.66.0; Saw v1.0.6: a chainsaw cuts

struct CmdMsg {
    uint32_t seq = 0;
    uint32_t time_ms = 0;  // v0.62.5 the sender's clock when it was made (wrapping), for interpolation
    float pos[3] = {}, vel[3] = {};
    float yaw = 0, pitch = 0;
    bool ducked = false, on_ground = true;
    char weapon[kClsMax + 1] = {};
    uint8_t shots = 0;  // v0.62.0 shots fired, counted (wrapping), for the others' gunfire sounds
    BodyAction action = BodyAction::None;  // v0.62.8
    bool laser = false;  // v0.62.8 a laser sight on the gun held
    uint8_t upgrade = 0;  // v1.1.0 its rounds: 1 incendiary, 2 explosive
};
struct HitMsg {
    uint32_t uid = 0;
    float amount = 0;
    bool headshot = false;
    uint8_t round = 0;    // v0.66.0 InfectedCrowd::Round; v1.1.0 with 8: no hit but the burst of an explosive round at `from`, that did
                          // `amount` to `uid` (0: nobody), `group` 1: off the world
    uint8_t group = 0;
    float from[3] = {};
    blow::Blow blow;      // v1.1.0 what struck, and where (kind None: nothing that bleeds)
};
constexpr int kNetMaxHits = 18;       // (v1.1.0: 24 until they said where)
struct HitsMsg {  // a frame's hits, in one message
    uint8_t count = 0;
    HitMsg h[kNetMaxHits];
};
struct ShoveMsg {
    float eye[3] = {}, fwd[3] = {};
};
struct UseMsg {
    uint16_t entity = 0;
};
enum class ItemUse : uint8_t { Pills, Adrenaline, KitSelf, kCount };
struct ItemMsg {
    ItemUse item = ItemUse::Pills;
};
struct ReadyMsg {
    char map[kMapMax + 1] = {};
    uint16_t round = 0;      // v1.0.6 MapMsg's
    bool caught_up = false;  // v1.0.6 ... and it has been through all that Past told it
};

struct NetSurvivor {
    char character[kCharMax + 1] = {};
    uint8_t owner = 255;  // the lobby slot playing it, 255 a bot
    float pos[3] = {}, vel[3] = {};
    float yaw = 0, pitch = 0;
    uint8_t life = 0;  // player::Life
    bool ducked = false, on_ground = true, pinned = false;
    uint16_t health = 0, temp_health = 0, incap_health = 0;
    uint8_t incap_count = 0;
    uint16_t chapter_kills = 0;
    char weapon[kClsMax + 1] = {};
    uint8_t shots = 0;  // v0.62.0 as CmdMsg::shots
    BodyAction action = BodyAction::None;  // v0.62.8
    bool laser = false;  // v0.62.8 a laser sight on the gun held
    uint8_t upgrade = 0;  // v1.1.0 its rounds: 1 incendiary, 2 explosive
    bool hanging = false;  // v0.65.0 from a ledge (life 1): `yaw` is the way its body faces, at the wall
    bool helped = false;   // v0.65.0 down or hanging, and someone is lifting it
    // v0.66.0 for the music on every Vita (music::Fate): who holds it, 0 nobody; covered in bile, standing in
    // spit; it lost its hold on an edge and falls.
    uint8_t held = 0;
    bool biled = false, burned = false, falling = false;
};
constexpr uint8_t kMaxHeld = 6;  // music::Fate::kHolds - 1
struct SurvivorsMsg {
    uint32_t tick = 0;
    uint32_t time_ms = 0;  // v0.62.5 as CmdMsg::time_ms
    uint8_t count = 0;
    NetSurvivor s[kMaxPlayers];
};

// v1.0.7 what has a survivor in its hands, or keeps it from doing anything, on every Vita: until 1.0.6 only the host knew, and
// whoever joined saw themselves standing there. With each snapshot while there is something to tell, and for a second
// after that with nothing in it; a message that is lost is made good by the next one.
constexpr uint8_t kMaxPin = 7, kMaxPound = 2, kMaxRise = 7;  // the last of held::Pin, Pound and Rise
constexpr float kMaxHoldTime = 3600.f;                       // seconds, [Ours]
struct NetHold {
    uint8_t who = 0;                          // the survivor, by character 0..3
    uint8_t pin = 0;                          // held::Pin, 0 nothing holds it; the rest of this line only with one:
    uint32_t by = 0;                          // the infected that does
    uint8_t pound = 0;                        // held::Pound
    bool carried = false;                     // slammed by the Charger that had carried it
    float since = 0;                          // for how long
    uint8_t rise = 0;                         // held::Rise, thrown or getting up:
    bool flung = false;                       // still in the air
    float getup = 0, rise_t = 0;              // how much longer it lies there; for how long this has gone on
    bool body_held = false;                   // its body lies along `body_yaw`
    float body_yaw = 0;
    float outside = 0;                        // the view stays outside for this much longer
    float stumble = 0, stumble_yaw = 0;       // it stumbles for this much longer, that way (degrees)
};
struct HoldsMsg {
    uint32_t time_ms = 0;  // as SurvivorsMsg::time_ms
    uint8_t count = 0;     // by rising `who`
    NetHold h[kMaxPlayers];
};

struct NetInfected {
    uint32_t uid = 0;
    float pos[3] = {};
    float yaw = 0;
    int8_t lib = -1;
    int16_t seq = -1;
    float cycle = 0;  // 0..1
    float rate = 1;   // 0..4
    int8_t glib = -1;  // the gesture, -1 none
    int16_t gseq = -1;
    float gcycle = 0;
    bool dead = false, burning = false;
    // v0.66.0 for its voice and the music on every Vita (infected::Mood), and how it died.
    uint8_t mood = 0;
    bool sees = false, fallen = false, head_shot = false;
    // v1.0.1 a Smoker's tongue: 0 in, 1 on its way, 2 it holds somebody; and its tip.
    uint8_t tongue = 0;
    float tip[3] = {};
};
struct InfectedMsg {
    uint32_t tick = 0;
    uint32_t time_ms = 0;  // v0.62.5 as CmdMsg::time_ms
    uint8_t count = 0;
    NetInfected a[kNetMaxInfected];
};

struct NetSpawn {
    uint32_t uid = 0;
    uint8_t cls = 0;  // special::Class
    char model[kModelMax + 1] = {};
    uint8_t variant = 0;
    uint32_t body = 0;
};
constexpr int kNetMaxSpawns = 12;
struct SpawnMsg {
    uint8_t count = 0;
    NetSpawn s[kNetMaxSpawns];
};

struct NetInput {
    uint16_t entity = 0;
    char input[kInputMax + 1] = {};
    char param[kParamMax + 1] = {};
};
constexpr int kNetMaxInputs = 24;
struct InputsMsg {
    uint8_t count = 0;
    NetInput in[kNetMaxInputs];
};

struct MapMsg {
    char map[kMapMax + 1] = {};
    bool next_chapter = false;  // a chapter change (the team keeps its things), not a new game
    uint32_t seed = 0;          // v0.62.0 the round's item choices (Pickups::setup)
    uint16_t round = 0;         // v1.0.6 counts the host's rounds: a map can start over while somebody loads it
    bool late = false;          // v1.0.6 it has been on for a while: Past comes once it is loaded
    bool brought = false;       // v1.0.6 the team came to it from the chapter before (also when it starts over)
    uint8_t infected = 0;       // v1.1.0 the places of the lobby that play the infected in this half, a bit each
};

constexpr int kNetChapterStats = 6;  // app/end_screens.h kChapterStats
struct NetStatRow {
    char character[kCharMax + 1] = {};
    int32_t v[kNetStatCount] = {};
    int32_t chapter[kNetChapterStats] = {};  // v0.62.8 this chapter's, for the saferoom panel
};
struct StatsMsg {
    float mission_time = 0;
    uint16_t restarts = 0;
    uint8_t count = 0;
    NetStatRow row[kMaxPlayers];
};

// v0.62.0 a world item (app/pickups.h), as an operation on the host's list or a client's ask.
enum class ItemOp : uint8_t {
    Add,         // host: a new item at the end of the list (dropped, thrown, a deployed box)
    AddRuntime,  // host: the item of a run-time weapon spawn (entity)
    Gone,        // host: item `index` is gone
    Count,       // host: item `index` has `count` left
    Turn,        // host: item `index` is a `cls` now (v1.0.6)
    Blank,       // host: an empty place at the end of the list, where something was before one came in (v1.0.6)
    GoOff,       // host: an explosive prop (cls) went off at pos (the client shows it)
    Take,        // client: take item `index` (held: what its slot has, put down in its place)
    Drop,        // client: put held down at pos, facing vec[1]
    Throw,       // client: throw held from pos at velocity vec (flags kLive)
    Deploy,      // client: an upgrade pack's box (box) at pos, facing vec[1]
    Destroy,     // client: item `index` was shot (an explosive)
    kCount
};
struct NetItem {
    static constexpr uint8_t kFlying = 1, kLive = 2, kHasHeld = 4, kDual = 8, kAmmo = 16, kLaser = 32, kGlows = 64;  // kLaser v0.62.8, kGlows v0.66.0
    // v1.0.6 an Add: the last chapter's (Pickups::bring): `count` of them, `vec` three angles, `entity` its spawnflags (0 to 15);
    // no `cls`: a pile of ammunition, `box` which.
    static constexpr uint8_t kLeft = 128;
    ItemOp op = ItemOp::Add;
    uint16_t index = 0;
    int16_t entity = -1;
    char cls[kClsMax + 1] = {};
    float pos[3] = {}, vec[3] = {};
    uint8_t flags = 0;
    int16_t clip = -1, reserve = -2;  // -1 not drawn yet; -2 unlimited
    uint8_t upgrade = 0;
    uint16_t upgrade_left = 0;
    uint8_t box = 0;
    uint16_t count = 1;
};
constexpr int kNetMaxItemOps = 8;
struct ItemOpsMsg {
    uint8_t count = 0;
    NetItem op[kNetMaxItemOps];
};
struct ItemReqMsg {
    NetItem item;
};
struct TakeOkMsg {
    NetItem item;  // index: the item taken; cls, flags kAmmo, held state, box
};
struct EntDamageMsg {
    uint16_t entity = 0;
    float amount = 0;
};
// The outputs a client may ask the host to fire (the app's own use of fire_output).
enum class EntOutputName : uint8_t { UseStarted, UseFinished, UseCancelled, TeamScored, FireStart, FireStop, TouchedActiveWeapon, kCount };
struct EntOutputMsg {
    uint16_t entity = 0;
    EntOutputName output = EntOutputName::UseStarted;
};
enum class HelpKind : uint8_t { HealOther, Revive, Defib, kCount };
struct HelpMsg {
    HelpKind kind = HelpKind::HealOther;
    char target[kCharMax + 1] = {};  // the teammate's character
};
struct VoteMsg {
    bool skip = true;
};
struct SkipMsg {
    bool skip = true;
};
constexpr int kNetMaxKeys = 48;
constexpr size_t kKeyMax = 63, kValueMax = 255;
struct EntSpawnMsg {
    uint16_t entity = 0;  // the index it must get
    char cls[kModelMax + 1] = {};
    uint8_t count = 0;
    char key[kNetMaxKeys][kKeyMax + 1] = {};
    char value[kNetMaxKeys][kValueMax + 1] = {};
};
constexpr size_t kSoundMax = 95;
struct SpeakMsg {
    char character[kCharMax + 1] = {};
    char sound[kSoundMax + 1] = {};  // a sound entry or wave in this Vita's own bank
};
struct FeedMsg {
    uint8_t cls = 0;  // special::Class killed
    char by[kCharMax + 1] = {};
};

// v0.66.0 what everybody's music answers to (app/game_music.h). No name crosses the network: a piece is the
// hash of one in the receiver's own table.
enum class Cue : uint8_t { State, Mob, MobBehind, MegaMob, Revealed, Stage, FinalBattle, SafeRoom, SurvivalStart, Won, Lost,
    ScavengeStart, ScavengeHalf, ScavengeEnd, ScavengeOvertime, ScavengeOvertimeEnd, ScavengeLevel, kCount };  // v1.1.0; ScavengeLevel: `piece`, 1 to 10
struct MusicMsg {
    Cue cue = Cue::State;
    uint32_t piece = 0;                      // Stage: its hash
    bool finale = false, resting = false;    // State: a finale runs; the director rests
    uint8_t spawn = 25, stop = 8, scan = 3;  // State: how many commons make a horde (music::World)
};

// v0.66.2 a Spitter's spit as it flies (each Vita flies it on), its end, or a pool of her acid: sent when it
// comes and again with every piece it gains. Each Vita ends a pool by its age. Whom it hurts the host decides.
enum class SpitWhat : uint8_t { Flies, Burst, Pool, kCount };
constexpr int kNetMaxPieces = 10;      // fire::kAcid's
constexpr float kMaxSpitAge = 60.f;    // seconds
struct SpitMsg {
    SpitWhat what = SpitWhat::Flies;
    uint32_t id = 0;
    float age = 0;                             // Flies, Pool
    float pos[3] = {}, vel[3] = {};            // Flies
    float turn[2] = {};                        // Flies: how it tumbles, degrees a second
    bool falls = false, slowed = false;        // Flies: spit::Blob's
    uint8_t count = 0;                         // Pool: 1..kNetMaxPieces
    float at[kNetMaxPieces][3] = {};
};

// v1.0.3 the client's own survivor was hurt: how much, and by whom (dmg::By), for the marks round its
// crosshair ([Bin] the game's "Damage" message: 7 bits of damage, at most 100, and who did it).
struct HurtMsg {
    uint8_t amount = 1;   // 1..100
    uint8_t kind = 0;     // dmg::By::Kind
    uint32_t id = 0;      // Infected: its uid; Survivor: 0..3, the character; else 0
};

// v1.0.6 a Tank's rock (rock::Rock): thrown it flies on every Vita by itself until the host says where it burst.
// `id` is one of the infected's numbers: a shot at it is sent as one at them.
constexpr float kMaxRockAge = 20.f;    // seconds
struct RockMsg {
    bool burst = false;
    uint32_t id = 0;
    float pos[3] = {};
    // Not when it has burst:
    uint32_t by = 0;                   // the Tank's number, 0 the map's
    uint8_t kind = 0;                  // rock::Kind
    float age = 0;
    float vel[3] = {}, ang[3] = {}, turn[2] = {};
};

// v1.1.0 the hits' blood (game/blow.h).
constexpr int kNetMaxBleeds = 24;
constexpr uint8_t kMaxWound = 63;  // [Bin] a list has at most 50
struct GoreMsg {
    uint8_t count = 0;
    blow::Bleed b[kNetMaxBleeds];  // `by`: -2 nobody's, else a lobby slot; `own` is not sent
};

// v1.1.0 the physics props (game/prop_physics.h): only the host works them out.
constexpr int kNetMaxProps = 32;
constexpr float kMaxPush = 400000.f;  // kg in/s on each axis: more than any weapon's
struct PropsMsg {
    uint32_t time_ms = 0;              // the host's: an older one that comes later is nothing
    uint8_t count = 0;
    struct One {
        uint16_t entity = 0;
        bool rests = false;
        float pos[3] = {}, q[4] = {0, 0, 0, 1};  // where its model stands
    } p[kNetMaxProps];
};
struct PropPushMsg {
    uint16_t entity = 0;
    bool middle = false;               // through its middle: `at` is nothing
    float impulse[3] = {}, at[3] = {};
};

// v1.0.6 the rescue closets (game/rescue.h). "Calls" says all of it again, for whoever came later.
enum class ClosetWhat : uint8_t { Waits, Calls, Free, Abandoned, kCount };
struct ClosetMsg {
    ClosetWhat what = ClosetWhat::Waits;
    char who[kCharMax + 1] = "";       // the dead survivor
    char by[kCharMax + 1] = "";        // Free: who freed them; "": nobody did
    // Not when the place is given up:
    float pos[3] = {};
    float yaw = 0;                     // degrees
    uint16_t entity = 0;               // the place's, in the map's own list
};

// v1.0.6 what the map's entities were told and which ones its scripts made (Inputs, EntSpawn), in order, each with the map's
// time in ms (ent::System::now). Whoever comes in late lets the world on their Vita run up to each of them, unseen.
enum class PastStep : uint8_t {
    More,    // there is more
    Answer,  // that is all until `now`: say so (ReadyMsg::caught_up) when you have got there
    Here,    // go on from `now` with everybody else
    kCount
};
struct PastEntry {
    uint32_t ms = 0;
    GameMsg what = GameMsg::Inputs;  // or EntSpawn
    const uint8_t* body = nullptr;
    size_t size = 0;
};
constexpr size_t kPastHead = 7;      // what an entry needs besides its body
constexpr size_t kPastRoom = 995;    // a whole message's body but for `step` and `now`
constexpr uint32_t kMaxMapTime = 24u * 3600u * 1000u;  // [Ours]
struct PastMsg {
    PastStep step = PastStep::More;
    uint32_t now = 0;                // the map's time at the end of it
    uint16_t size = 0;
    uint8_t data[kPastRoom] = {};
};
// One more entry at the end of `m`; false: it has no room for it (one that is too big for any goes by itself, as Inputs or
// EntSpawn, behind a Past that ends at its time).
bool past_add(PastMsg* m, const PastEntry& e);
// The entry at *at (0: the first), which then is the next one's; false at the end. `out` points into `data`.
bool past_next(const uint8_t* data, size_t size, size_t* at, PastEntry* out);

// v1.0.6 all that a survivor carries: a joined player says it of its own, the host of everybody's. So a bot goes on with it
// when its player leaves, and whoever comes in has what the bot had.
constexpr int kNetSlots = 6;         // items::kSlots; one more: the first weapon it died with (`reserve` its rounds)
struct CarryMsg {
    char who[kCharMax + 1] = {};
    uint8_t active = 0;              // the slot in hand
    uint8_t count = 0;
    NetItem item[kNetSlots + 1];     // `index` the slot (each once), `cls`, `flags` kDual, kLaser, kGlows, what is in it; `entity` Held::spawner
};

// Each writes the body (false: it did not fit); each read fails unless the body is exactly one
// well-formed message.
// v1.1.0 the round of a mode with rounds, as everybody shows it (the host tells it when it changes and twice a second).
enum class RoundKind : uint8_t { None, Survival, Scavenge, Versus, kCount };
constexpr int kNetRounds = 5;             // scavenge::kMaxRounds
constexpr int kNetKillClasses = 9;        // special::Class: the commons, then the special ones, the Witch
constexpr uint8_t kNetRoundPhases = 7;    // scavenge::Phase
constexpr float kMaxRoundTime = 86400.f;  // seconds
constexpr uint32_t kMaxPoints = 100000;
struct RoundMsg {
    RoundKind kind = RoundKind::None;
    uint8_t phase = 0;        // scavenge::Phase, for every kind (Setup: not begun; Running; HalfOver, RoundOver, MatchOver: its board is up)
    bool second = false;
    uint8_t survivors = 0;    // which team plays them
    uint8_t team[kMaxPlayers] = {};  // of each lobby slot
    float clock = 0;
    // Survival: each lobby slot's best time (0 none), the team's, in versus the time to beat, and the team's kills by class.
    float best[kMaxPlayers] = {}, team_best = 0, to_beat = 0;
    uint16_t kills[kNetKillClasses] = {};
    // Scavenge
    uint8_t rounds = 1, round = 0;
    uint8_t left = 0;     // cans not yet poured in
    bool wiped = false;   // the half ended because nobody stood any more
    struct Half {
        uint8_t cans = 0;
        float time = 0;
        bool played = false;
    } half[kNetRounds][2];
    uint8_t winner[kNetRounds] = {3, 3, 3, 3, 3};  // 0, 1, 2 both, 3 not yet
    // Versus: the chapters before this one, this chapter, and how far each of the four survivors came, in percent.
    uint32_t campaign[2] = {}, chapter[2] = {};
    uint8_t way[4] = {};
    uint16_t bonus[2] = {}, damage[2] = {};  // for the survivors alive; done as infected
    uint8_t defibs[2] = {};
    bool tiebreak = false;
};
struct RoundAskMsg {
    float best = 0;       // this player's own best time in this mode on this map
    uint8_t team = 2;     // 0, 1; 2: whichever
};
// What a player infected does (where they are and look comes with Cmd).
enum class PzDo : uint8_t { Spawn, Attack, Release, Claw, Closer, kCount };  // Closer: put me near the survivors again (a ghost)
struct PzActMsg {
    PzDo what = PzDo::Spawn;
    float yaw = 0, pitch = 0;
};
enum class PzState : uint8_t { None, Waiting, Ghost, Alive, kCount };
constexpr uint16_t kNetPzBlocks = 0x7FF;  // pz::Block: why a ghost can't become real here
struct PzSelfMsg {
    PzState state = PzState::None;
    uint8_t cls = 0;          // special::Class
    float wait = 0;           // Waiting: seconds until the ghost
    uint16_t blocks = 0;      // Ghost
    uint32_t uid = 0;         // Alive: which of the infected it is
    uint16_t health = 0, max_health = 0;
    uint8_t control = 100;    // a Tank's, in percent
    float ready = 0;          // seconds until the ability is there again
    uint8_t busy = 0;         // kMoves: its ability moves it now, not the player; kStands: ... holds it to the spot; kOutside: it is seen from behind
    static constexpr uint8_t kMoves = 1, kStands = 2, kOutside = 4;
    uint8_t placed = 0;       // counts up when the player was put somewhere
    float pos[3] = {}, yaw = 0;
};
struct GhostsMsg {
    struct One {
        uint8_t slot = 0, cls = 1;  // a lobby slot; special::Class, up to the Tank
        bool on_ground = true, low = false;
        float pos[3] = {}, vel[3] = {}, yaw = 0;
    } who[kMaxPlayers - 1];
    uint8_t n = 0;
};
struct BoardMsg {
    struct One {
        PzState state = PzState::None;
        uint8_t cls = 0;
        uint32_t score = 0;    // [Bin] m_missionSurvivorDamage: what this player did to survivors in this campaign
        uint16_t ping = 0;     // milliseconds
    } who[kMaxPlayers];
};

bool write(Writer& w, const CmdMsg& m);
bool write(Writer& w, const HitsMsg& m);
bool write(Writer& w, const ShoveMsg& m);
bool write(Writer& w, const UseMsg& m);
bool write(Writer& w, const ItemMsg& m);
bool write(Writer& w, const ReadyMsg& m);
bool write(Writer& w, const SurvivorsMsg& m);
bool write(Writer& w, const InfectedMsg& m);
bool write(Writer& w, const SpawnMsg& m);
bool write(Writer& w, const InputsMsg& m);
bool write(Writer& w, const MapMsg& m);
bool write(Writer& w, const StatsMsg& m);
bool write(Writer& w, const ItemOpsMsg& m);
bool write(Writer& w, const ItemReqMsg& m);
bool write(Writer& w, const TakeOkMsg& m);
bool write(Writer& w, const EntDamageMsg& m);
bool write(Writer& w, const EntOutputMsg& m);
bool write(Writer& w, const HelpMsg& m);
bool write(Writer& w, const VoteMsg& m);
bool write(Writer& w, const SkipMsg& m);
bool write(Writer& w, const EntSpawnMsg& m);
bool write(Writer& w, const SpeakMsg& m);
bool write(Writer& w, const FeedMsg& m);
bool write(Writer& w, const MusicMsg& m);
bool write(Writer& w, const SpitMsg& m);
bool write(Writer& w, const HurtMsg& m);
bool write(Writer& w, const GoreMsg& m);
bool write(Writer& w, const PropsMsg& m);
bool write(Writer& w, const PropPushMsg& m);
bool write(Writer& w, const RockMsg& m);
bool write(Writer& w, const HoldsMsg& m);
bool write(Writer& w, const ClosetMsg& m);
bool write(Writer& w, const PastMsg& m);
bool write(Writer& w, const CarryMsg& m);
bool read(Reader& r, CmdMsg* m);
bool read(Reader& r, HitsMsg* m);
bool read(Reader& r, ShoveMsg* m);
bool read(Reader& r, UseMsg* m);
bool read(Reader& r, ItemMsg* m);
bool read(Reader& r, ReadyMsg* m);
bool read(Reader& r, SurvivorsMsg* m);
bool read(Reader& r, InfectedMsg* m);
bool read(Reader& r, SpawnMsg* m);
bool read(Reader& r, InputsMsg* m);
bool read(Reader& r, MapMsg* m);
bool read(Reader& r, StatsMsg* m);
bool read(Reader& r, ItemOpsMsg* m);
bool read(Reader& r, ItemReqMsg* m);
bool read(Reader& r, TakeOkMsg* m);
bool read(Reader& r, EntDamageMsg* m);
bool read(Reader& r, EntOutputMsg* m);
bool read(Reader& r, HelpMsg* m);
bool read(Reader& r, VoteMsg* m);
bool read(Reader& r, SkipMsg* m);
bool read(Reader& r, EntSpawnMsg* m);
bool read(Reader& r, SpeakMsg* m);
bool read(Reader& r, FeedMsg* m);
bool read(Reader& r, MusicMsg* m);
bool read(Reader& r, SpitMsg* m);
bool read(Reader& r, HurtMsg* m);
bool read(Reader& r, GoreMsg* m);
bool read(Reader& r, PropsMsg* m);
bool read(Reader& r, PropPushMsg* m);
bool read(Reader& r, RockMsg* m);
bool read(Reader& r, HoldsMsg* m);
bool read(Reader& r, ClosetMsg* m);
bool read(Reader& r, PastMsg* m);
bool read(Reader& r, CarryMsg* m);

bool write(Writer& w, const RoundMsg& m);
bool write(Writer& w, const RoundAskMsg& m);
bool write(Writer& w, const PzActMsg& m);
bool write(Writer& w, const PzSelfMsg& m);
bool write(Writer& w, const GhostsMsg& m);
bool write(Writer& w, const BoardMsg& m);
bool read(Reader& r, RoundMsg* m);
bool read(Reader& r, RoundAskMsg* m);
bool read(Reader& r, PzActMsg* m);
bool read(Reader& r, PzSelfMsg* m);
bool read(Reader& r, GhostsMsg* m);
bool read(Reader& r, BoardMsg* m);

// How many NetInput fit in one message after the ones already counted (the host batches).
size_t input_size(const NetInput& in);

}  // namespace net
