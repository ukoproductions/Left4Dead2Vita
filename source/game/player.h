// The survivor the player controls (task 17, docs/SPEC_player.md): movement, view angles,
// and the game's health rules (permanent and temporary health, incapacitation, death), with
// the view effects a hit causes. Platform-independent and host-tested; the app turns input
// into Player::Input and draws from the eye and effects.
#pragma once

#include <stdint.h>

#include "collision.h"
#include "damage.h"
#include "movement.h"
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
    bool duck = false;                       // held
    const move::Ladder* ladders = nullptr;   // the map's ladders
    int ladder_count = 0;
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

    float yaw = 0, pitch = 0;      // degrees, Source convention

    Life life = Life::Alive;
    float health = 100;            // permanent health
    float temp_health = 0;         // temporary health (pills, revive), decays
    float damage_taken = 0;        // v0.60.0: all take_damage has taken, for the stats (the app empties it)
    float incap_health = 0;        // while incapacitated
    int incap_count = 0;           // times incapacitated since the last health kit
    float slow_for = 0;            // seconds left of the slow-down after an infected hit

    // View effects (degrees, seconds).
    float punch[2] = {0, 0};       // pitch, yaw offset
    float punch_vel[2] = {0, 0};
    float flash = 0;               // seconds left of the damage flash
    float fell = 0;                // v0.50: fall damage taken in the last update (0 none)
    // v0.51.1: thrown by a Tank's punch: no control in the air, then getting up (seconds left).
    bool flung = false;
    float getup = 0;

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
bool controlled(const Player& p);  // not flung and not getting up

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
float eye_height(const Player& p);
float current_max_speed(const Player& p);
float view_roll(const Player& p);              // degrees
float flash_alpha(const Player& p);
// v0.45: a teammate's help. revive: an incapacitated survivor stands up with 1 health and [Bin]
// survivor_revive_health 30 temporary health ([Obs] the bleeding bar). defibrillate: a dead
// survivor comes back with [Bin] z_survivor_respawn_health 50.
void revive(Player& p);
void defibrillate(Player& p);            // 0..1 of the screen tint

}  // namespace player
