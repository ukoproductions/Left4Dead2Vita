// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The survivor the player controls (task 17, docs/SPEC_player.md): movement, view angles,
// and the game's health rules (permanent and temporary health, incapacitation, death), with
// the view effects a hit causes. Platform-independent and host-tested; the app turns input
// into Player::Input and draws from the eye and effects.
#pragma once

#include <stdint.h>

#include "collision.h"
#include "damage.h"
#include "held.h"
#include "ledge.h"
#include "movement.h"
#include "stress.h"
#include "tuning.h"

namespace player {

enum class Life : uint8_t { Alive, Incapacitated, Dead };

inline const char* life_name(Life l) {
    switch (l) {
        case Life::Alive: return "ALIVE";
        case Life::Incapacitated: return "INCAPACITATED";
        case Life::Dead: return "DEAD";
    }
    return "?";
}

struct Input {
    float forward = 0, right = 0;  // -1..1
    float look_x = 0, look_y = 0;  // right stick: +x turn right, +y look down
    bool jump = false;
    bool turn_around = false;                // v1.0.0 pressed: the quick half turn (Player::spin_left)
    bool duck = false;                       // held
    bool auto_duck = false;                  // v0.66.3 move::Input::auto_duck
    bool walk = false;                       // v0.66.0 held: no faster than Survivor::walk_speed (a map's walking area)
    const move::Ladder* ladders = nullptr;   // the map's ladders
    int ladder_count = 0;
    // v0.65.0 hanging and being down. `ledges`: what the search for an edge needs of the map (null:
    // it falls past every edge).
    const ledge::Env* ledges = nullptr;
    bool jump_held = false;     // [Bin] reaches for nothing
    int standing = 1;           // the team's survivors on their feet
    bool helped = false;        // someone is lifting it
    bool pounced = false, tongued = false;  // held so
    bool water_slows = true;    // [Bin] the script's WaterSlowsMovement
    const float* climb = nullptr;  // while pulled up: how far its clip has moved it (forward, left, up)
    bool climb_ducked = false;  // ... the clip that ends crouched
};

// v0.65.0 hanging from an edge, and the fall when it lets go ([Bin] docs/SPEC_ledges.md).
struct Hang {
    bool on = false;       // hanging by the hands (Life::Incapacitated too)
    bool falling = false;  // it let go at the end of its strength: what would put it down kills it
    bool was = false;      // the last time it was down it hung (kept once it is up: revive_success's ledge_hang)
    ledge::Hold hold;
    float since = 0;       // seconds it has hung
    float health = 0, temp = 0;  // its own, kept until it is up again
    float check = 0;       // to the next look for a floor within reach
    enum class Did : uint8_t { Nothing, Grabbed, Released, Slipped };
    Did did = Did::Nothing;  // in the last update
};

struct Player {
    move::State mv;
    move::Params mp;
    tune::Survivor tune;
    tune::ViewPunch punch_tune;
    tune::Difficulty difficulty = tune::Difficulty::Normal;
    // v0.56.0 [Bin] z_witch_always_kills (0; realism sets 1): see take_damage.
    bool witch_always_kills = false;
    float mob_hit_wait = 0;  // v0.56.0: seconds before a common's hit can hurt again (mob_hit_allowed)
    bool sawing = false;     // v0.66.1: a chainsaw cuts in its hands
    bool scoped = false;     // v1.0.6: the view is narrowed by a scope (game/zoom.h): it walks
    bool bot = false;        // v0.66.1: nobody plays it (acid does half to it)
    bool keeps_pace = false;  // v0.66.1 [Bin] a bot in a gauntlet: commons do not slow it
    // v0.66.1 [Bin] 0x1030b070: what commons took from it in the last tune::kCommonWindow seconds, a second.
    struct CommonHit { float amount = 0, left = 0; } common_hits[32];
    int common_next = 0;
    float common_dps = 0;

    float yaw = 0, pitch = 0;      // degrees, Source convention
    float spin_left = 0;           // v1.0.0 seconds left of the quick half turn
    float last_turn = 0;           // ... and which way the last turn went (+ left)

    Life life = Life::Alive;
    float health = 100;            // permanent health
    float temp_health = 0;         // temporary health (pills, revive), decays
    float damage_by_specials = 0;  // v1.1.0 ... of it from special infected (Versus' tie-break)
    float damage_taken = 0;        // v0.60.0: all take_damage has taken, for the stats (the app empties it)
    // v1.0.3 [Bin] (server.dll 0x1024a592) what the marks round the crosshair are told: a tick's first hit
    // (the app takes it each frame), whatever it was but the bleeding of whoever is down.
    struct Struck {
        float amount = 0;  // 0: none
        dmg::By by;
    } struck;
    float attacked_ago = 1e9f;     // v0.65.0 [Bin] seconds since an infected last hurt it (the "in combat" test)
    stress::Felt felt;             // v0.66.0 what wore it down since the director last asked (stress.h)
    float enemy_seen_ago = 1e9f;   // v0.66.0 [Bin] seconds since it saw an infected that is not calm near it
    float incap_health = 0;        // while incapacitated (or hanging: Hang)
    float drain_in = 0;            // v0.65.0 to the next second's loss while down
    Hang hang;                     // v0.65.0
    bool at_gun = false;           // v1.1.0 has a mounted gun: then the eye is there (mgun::eye)
    float gun_eye[3] = {0, 0, 0};
    float safe_for = 0;            // v0.65.0 [Bin] just lifted, or let go by a special: only a fall hurts it
    float ladder_ago = 1e9f;       // v0.65.0 seconds since it was on a ladder
    float room_for = 0;            // v0.65.0 [Bin] just pulled up: teammates do not push it aside
    // v0.66.0 [Bin] the map's inputs IgnoreFallDamage and IgnoreFallDamageWithoutReset (server.dll
    // 0x102fd410, 0x102fd460): seconds in which a fall costs nothing, and whether the first one ends them.
    float falls_free = 0;
    bool falls_free_once = false;
    int incap_count = 0;           // times incapacitated since the last health kit
    // v1.0.6 [Bin] m_bIsOnThirdStrike: helped up for the last time (0x1031fd06), or a mode's script says so. It stays until
    // a kit, a defibrillator or a new life.
    bool third = false;
    float slowed = 1.f;            // v0.65.0 how much of its speed a hit left it (1: all)
    float adrenaline = 0;          // v0.65.0 seconds of it left
    bool fading = false;           // v0.65.0 [Bin] m_isGoingToDie: only temporary health holds it up, until a kit
    bool in_water = false;         // v0.65.0 water that slows it, at its feet
    float water_in = 0;            // to the next look for it
    float drained = 0;             // v0.65.0 the health being down cost it in the last update

    // View effects (degrees, seconds).
    float punch[2] = {0, 0};       // pitch, yaw offset
    float punch_vel[2] = {0, 0};
    float flash = 0;               // seconds left of the damage flash
    float fell = 0;                // v0.50: fall damage taken in the last update (0 none)
    // v0.63.5 [SDK] SmoothViewOnStairs: the height the eye follows, and the eye height it was
    // measured with (see stair_view_offset).
    float view_old_z = 0, view_old_offset = 0;
    // v0.51.1: thrown: no control in the air, then getting up (seconds left). v0.66.1 also after a Charger's
    // slam and after what held it lets go (held::Rise): `rise_t` seconds of the clip that goes with it.
    bool flung = false;
    float getup = 0;
    held::Rise rise = held::Rise::None;
    float rise_t = 0;
    float body_yaw = 0;            // slammed: which way the body lies (body_held: not its own view's way)
    bool body_held = false;
    float seen_from_outside = 0;   // [Bin] thrown: 3 s
    held::Pin held_by = held::Pin::None;  // in the last step (note_hold)

    uint32_t rng = 0x9E3779B9u;
};

struct Result {
    float taken = 0;               // after the victim's factors
    bool went_down = false;
    bool died = false;
};

// Full health, standing at `feet` (nudged out of overlaps).
void spawn(Player& p, const float feet[3], float yaw, const coll::World& w);

// v0.56.0 [Bin] whether a common's claw hit lands now (tune::mob_hit_interval); one that lands
// starts the wait again.
bool mob_hit_allowed(Player& p);

// Applies the game's rules for a hit on this survivor.
// v0.56.0 [Bin] (server.dll 0x10332d60..0x10332ef3, the survivor's choice between going down
// and dying): a hit from the Witch that would put the survivor down kills instead on Expert,
// and with z_witch_always_kills on any difficulty but Easy. With that convar (not on Easy)
// the Witch's hit also carries a flag (0x1041b742) that makes the choice happen on every hit,
// whatever health is left: her every hit kills.
Result take_damage(Player& p, const dmg::Info& d);

// v0.51.1 [Bin] a Tank's punch on a standing survivor: thrown away from `from` along the
// ground direction with 0.2 up (normalised), at `force` (z_tank_throw_force), first lifted 18
// units when the hull fits. The survivor has no control until landing, then `getup` seconds
// (the caller's ACT_TERROR_TANKPUNCH_LAND clip).
void fling(Player& p, const float from[3], float force, float getup, const coll::World& w);
// v0.66.6 [Bin] 0x10411ec1: a running common pushes it aside: it goes where its velocity and the push together point,
// as fast as their sum but no faster than 220 units a second, and never slower than it went already.
void run_aside(Player& p, const float push[3]);
bool controlled(const Player& p);  // not flung and not getting up
// v0.66.1 the same along `dir` (unit length), with the clips of `how`: a Charger's too.
void hurl(Player& p, const float dir[3], float force, held::Rise how, float getup, const coll::World& w);
// It lies where it is for `secs`: slammed, or getting up from what held it.
void lie(Player& p, held::Rise how, float secs);
// What holds it now, once a step. True when a hold has just ended, and `*was` is the one: [Bin] after all but
// a Charger's carry two seconds follow in which only a fall hurts it.
bool note_hold(Player& p, held::Pin now, held::Pin* was);

// One step: looking, moving (not while down or dead), health decay, view effects.
void update(Player& p, const Input& in, float dt, const coll::World& w);
// v0.62.8 a teammate, for avoid_teammates.
struct Mate {
    const float* pos = nullptr;  // feet
    float height = 72.f;
    bool bot = true;
};
// v0.62.8 [Bin] how survivors get past each other (server.dll 0x102ca830, the client's copy for
// the player): not solid; the first teammate in the list whose hull overlaps shoves the mover
// sideways to its own movement, through its input. A player is never shoved by a bot.
void avoid_teammates(const Player& p, bool self_bot, const Mate* mates, int n, const coll::World& w, Input* in);

float total_health(const Player& p);           // permanent + temporary (alive)
bool limping(const Player& p);
bool last_life(const Player& p);               // "black and white": the next incap kills
// v1.0.6 [Bin] its heart is heard (0x1031fd46), by it alone: on the last life, hanging from an edge too.
bool heart_beats(const Player& p);
float eye_height(const Player& p);
void eye_at(const Player& p, float out[3]);  // v1.1.0 where the eye is: over the feet, or over the mounted gun one has
float current_max_speed(const Player& p);
float run_speed(const Player& p);  // v1.0.6 the same, however they stand and whatever a hit left of it
constexpr float kWalkSpeed = 85.f;  // [Bin] client.dll 0x10269e80: survivor_limp_walk_speed, survivor_fumes_walk_speed and the plain one
float standing(const Player& p);   // v1.0.6 the eye's height between ducked (0) and upright (1)
// v0.65.0 [Bin] 0x102c9a30: with a Jockey on its back, by its health but at least `least` of its
// speed; or what water leaves it.
float ridden_speed(const Player& p, float least);
float view_roll(const Player& p);              // degrees
// v0.63.5 [SDK] CBasePlayer::SmoothViewOnStairs (baseplayer_shared.cpp, smoothstairs 1), once a
// drawn frame: standing on the world (MOVETYPE_NONE ground; not a moving brush model) with the eye
// height unchanged, the eye follows a change of the feet's height at 150 units a second of frame
// time, never more than 18 units behind. Returns what to add to the eye's height; anything else
// resets it to the feet.
float stair_view_offset(Player& p, float frametime);
float flash_alpha(const Player& p);
// v0.65.0 a survivor whose movement comes from another Vita (its place is already set in p.mv): its
// health and timers, the edge it reaches for, and a landing at `landed` units/s (0: none).
void follow(Player& p, const Input& in, float landed, float dt, const coll::World& w);

// v0.45: a teammate's help. revive: an incapacitated survivor stands up with 1 health and [Bin]
// survivor_revive_health 30 temporary health ([Obs] the bleeding bar). v0.65.0 one that hangs from
// an edge keeps as much of its own health as it had strength left, and stands on top (`w`, `nav`
// find the free place; without a world, where it was going to stand). defibrillate: a dead survivor
// comes back with [Bin] z_survivor_respawn_health 50.
void revive(Player& p, const coll::World* w = nullptr, const navm::NavMesh* nav = nullptr);
void defibrillate(Player& p);
// v0.65.0 a first aid kit ([Bin] first_aid_heal_percent of what is missing), and with it a clean
// slate; pain pills or adrenaline ([Bin] pain_pills_health_value 50, adrenaline_health_buffer 25,
// never past 100 in all; adrenaline's 15 s).
void use_kit(Player& p);
// v1.0.6 (mutation.h) all health becomes temporary, and 1 besides; `amount` more temporary health, as far as there is room.
void fade(Player& p);
void soothe(Player& p, float amount);
void use_pills(Player& p, bool adrenaline);
// v0.65.0 the hold taken by another Vita's survivor, or shown on a client: hanging from here on.
void start_hanging(Player& p, const ledge::Hold& hold);
// ... and which way its body faces: at the wall.
float hang_yaw(const Player& p);

}  // namespace player
