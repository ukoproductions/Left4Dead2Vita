// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The survivor's gun and shove (task 18): rules from the game's own weapon script
// (scripts/weapon_<name>.txt, [Data]) and the server's shove settings ([Bin] z_gun_*). Timing
// and ammunition only; tracing, damage and drawing are done by the caller. Platform-independent
// and host-tested.
#pragma once

#include <math.h>
#include <stddef.h>
#include <stdint.h>

namespace weapon {

// [Data] the weapon script's fields we use (defaults: weapon_pistol.txt).
struct Script {
    float damage = 36;             // "Damage"
    float range = 2500;            // "Range"
    float range_modifier = 0.75f;  // "RangeModifier": damage x this per 500 units ([Bin] x^(d*0.002))
    // [Bin] "GainRange": past it the damage also tapers to 0 at Range ((1 - t)^0.8); 0 = none.
    float gain_range = 0;
    // [Bin] CTerrorPlayer::FireBullet: a bullet goes on through what it hits; each hit uses one
    // of "PenetrationNumLayers" (default 1), except a character (an infected) hit within
    // "CharacterPenetrationMaxDistance" (default 0 = none). "PenetrationPower" (default 0) and
    // "PenetrationMaxDistance" (default 0 = no limit) govern going through world surfaces.
    int penetration_layers = 2;
    float penetration_power = 30, penetration_max_distance = 0, character_penetration_max_distance = 0;
    int bullets = 1;               // "Bullets"
    float cycle_time = 0.175f;     // "CycleTime": seconds between shots
    float music_speed = 0;         // v0.66.0 "MusicDynamicSpeed": how much a shot counts in the music (music.h)
    int clip_size = 15;            // "clip_size"
    // v0.47: "ReloadDuration" on the shotguns' scripts ([Data] pump/chrome 0.473, auto/spas
    // 0.396): they load one shell at a time, this long each ([SDK] the shotguns' reload start,
    // a shell per loop, then the end). 0 (or the grenade launcher's -1): a magazine reload.
    float reload_duration = 0;
    float deploy = 0.5f;           // "DeployDuration"
    float vertical_punch = 2.f;    // "VerticalPunch": view kick per shot (degrees up)
    // Spread (degrees): "SpreadPerShot", "MaxSpread", "SpreadDecay" (per second),
    // "MinDuckingSpread", "MinStandingSpread", "MinInAirSpread", "MaxMovementSpread".
    float spread_per_shot = 1, max_spread = 30, spread_decay = 5;
    float min_ducking = 0.5f, min_standing = 1.5f, min_in_air = 3.f, max_movement = 3.f;
    float max_player_speed = 250;  // "MaxPlayerSpeed"
    // v0.50.1 [Bin] shots per trigger pull for a burst gun (the desert rifle 3; 0 none): they
    // follow one CycleTime apart even if the trigger is let go; the next burst no sooner than
    // kBurstInterval after the first shot.
    int burst = 0;
    // v0.50.2 "primary_ammo": [Bin] server.dll's ammo table gives each type's damage type; the
    // magnum, assault rifle, shotgun, auto shotgun, hunting and sniper rifle, M60 and minigun
    // ones carry the flag that lets a bullet wound the commons (not the pistol's or SMG's).
    bool wound_ammo = false;
    bool sniper_ammo = false;      // AMMO_TYPE_HUNTINGRIFLE / AMMO_TYPE_SNIPERRIFLE
    bool magnum = false;           // v1.0.1 AMMO_TYPE_PISTOL_MAGNUM
    bool heavy_ammo = false;       // v1.0.6 AMMO_TYPE_M60 / AMMO_TYPE_MINIGUN (both mounted guns): 0x1000000 in their damage type
    // v0.56.1 [Bin] AMMO_TYPE_SHOTGUN / AMMO_TYPE_AUTOSHOTGUN: their damage type (0xa0000002)
    // carries DMG_BUCKSHOT (0x20000000), which gets tune::shotgun_bonus on the infected.
    bool buckshot_ammo = false;
    float scatter_pitch = 0, scatter_yaw = 0;  // v1.1.0 "PelletScatterPitch", "PelletScatterYaw": pellet() below
    float push = 2400.f;           // v1.1.0 [Bin] the ammo table's force of one bullet on a physics prop: SMGs 2000, a pellet 800
    bool semi_auto = true;         // pistols fire once per press [Ours: by "WeaponType" pistol]
    char viewmodel[96] = "models/v_models/v_pistolA.mdl";
    char muzzle_flash_fp[64] = "weapon_muzzle_flash_pistol_FP";  // "MuzzleFlashEffect_1stPerson"
    char muzzle_flash_tp[64] = "", brass[64] = "";  // v1.1.0 in another's hands: "MuzzleFlashEffect_3rdPerson", "EjectBrassEffect"
};

// v1.1.0 [Bin] server.dll 0x103c7650, client.dll 0x102f5ce0: a shot goes off its aim once, by the gun's spread; its first pellet
// goes just there, each other one somewhere round it. `r` and `a`: two numbers from 0 to 1. Degrees.
inline void pellet(const Script& w, int n, float r, float a, float* pitch, float* yaw) {
    if (n <= 0 || w.scatter_yaw == 0.f) return;
    const float off = (r * 2.f - 1.f) * w.scatter_yaw, round = a * 3.14159265f;
    *pitch += sinf(round) * off * (w.scatter_pitch != 0.f ? w.scatter_pitch / w.scatter_yaw : 1.f);
    *yaw += cosf(round) * off;
}

// v1.1.0 [Bin] 0x103c4c30: how far an explosive round's burst reaches, of the damage the round did (a shotgun's is one slug that
// does what all its pellets do); farther off the world than off whoever it hit.
inline float burst_radius(float damage, bool world) { return damage * 0.5f + (world ? 64.f : 32.f); }

struct State;
// v1.1.0 [Bin] 0x103e7a80, 0x103521e0, 0x10352360: a box of special rounds (1 incendiary, 2 explosive) into this gun. The rounds of
// the last box go; what is loaded goes back to what it carries, and the magazine is full of the new ones. (An M60: what it has loaded.)
void take_upgrade(State* s, int kind, int clip_size, int most_carried, bool m60);

// Reads a weapon script (KeyValues text "WeaponData { ... }"). Missing fields keep defaults.
bool parse_script(const char* text, size_t size, Script* out);

// [Bin] shove: z_gun_swing_interval (seconds between shoves), z_gun_swing_duration, z_gun_range
// (reach from the eye), z_gun_stun_duration.
constexpr float kBurstInterval = 0.35f;  // [Bin]
// v1.0.1 [Bin] server.dll, somebody down on the ground: survivor_incapacitated_cycle_time for every gun (0x103e73f0),
// survivor_incapacitated_reload_multiplier (0x103ef9ad), and survivor_incapacitated_accuracy_penalty 0.4 x 10 degrees of spread more,
// but not for the Magnum (0x103e90b7).
constexpr float kDownCycle = 0.3f, kDownReload = 1.25f, kDownSpread = 4.f;

// v1.0.6 [Bin] server.dll 0x103e8f30: how far off a shot may go (degrees, each way, up and down as well as to the sides).
// With every step of the game's clock the spread closes "SpreadDecay" of its distance to what the survivor's stance asks for:
// the stance's own, and from there towards "MaxMovementSpread" by their speed on the ground (out of 220, x 0.75, crouched
// x 0.5); in the air all the way. A laser sight leaves 0.4 of it, and a view narrowed by a scope asks for none at all.
constexpr float kClock = 30.f;           // steps a second
constexpr float kLaserSpread = 0.4f;     // [Bin] upgrade_laser_sight_spread_factor
constexpr float kDraggedSpread = 1.33f;  // [Bin] tongue_victim_accuracy_penalty 0.133 x 10
struct Stance {
    float speed = 0;        // units a second
    bool on_ground = true;  // (nor on a ladder)
    bool ducked = false, down = false;
    bool dragged = false;   // by a Smoker's tongue
    bool laser = false;
    float view = 1.f;       // the view's angle by the usual one (game/zoom.h)
};

struct ShoveTuning {
    float interval = 0.7f;
    float duration = 0.2f;
    float range = 75.f;
    float stun = 1.25f;
    float damage = 10.f;       // [Bin] z_gun_damage: DMG_CLUB to what the shove reaches that is not a player
    float cone_cos = 0.7071f;  // [Ours] within 45 degrees of the aim
};

// Viewmodel activity to play (the app maps it to a sequence of the viewmodel).
enum class Anim : uint8_t { None, Deploy, Idle, Fire, FireLast, Reload, ReloadEmpty, Shove, ReloadLoop, ReloadEnd };
const char* anim_activity(Anim a);  // e.g. "ACT_VM_PRIMARYATTACK"

struct Input {
    bool fire = false;          // held
    bool shove = false;         // held
    bool reload = false;        // pressed
    bool ducking = false, in_air = false;
    bool down = false;          // v1.0.1 incapacitated
    bool dragged = false;       // v1.0.6 by a Smoker's tongue
    float speed = 0;            // units/s
    float view = 1.f;           // v1.0.6 Stance::view
};

struct Events {
    int shots = 0;              // bullets to trace this step (with `spread` degrees)
    float spread = 0;
    float punch = 0;            // view kick (degrees, pitch up)
    bool shove = false;         // apply a shove now
    Anim anim = Anim::None;     // start this viewmodel activity
};

struct State {
    int clip = -1;              // -1: not drawn yet (deploy fills it)
    int reserve = -2;           // v0.44: ammo beyond the clip; -2 unlimited ([Bin] ammo_pistol_max)
    bool dual = false;          // v0.44: two pistols, twice the clip
    int upgrade = 0;            // v0.44: upgrade pack ammo: 1 incendiary, 2 explosive
    int upgrade_left = 0;       // rounds of it left
    bool laser = false;         // v0.62.8: a laser sight
    float next_attack = 0;      // time the gun can fire again
    float next_shove = 0;
    float reload_done = -1;     // >= 0 while reloading
    float spread = 0;
    bool fire_was_down = false, shove_was_down = false;
    int burst_left = 0;         // v0.50.1: burst shots still to fire
    float burst_next = 0;       // time the next burst may start
    float now = 0;
    // Durations of the reload clips (the viewmodel's sequences; [SDK] the next attack waits for
    // the sequence), set by the app; defaults: v_pistolA's reload 1.70 s, reload_empty 2.03 s.
    float reload_time = 1.70f, reload_empty_time = 2.03f;
    // v0.47: a shotgun's reload: 1 the start sequence, 2 loading shells, 3 the end sequence.
    // Lengths of the start and end (the viewmodel's ACT_VM_RELOAD / _END, set by the app).
    int shell_phase = 0;
    bool shell_cancel = false;  // fire pressed while loading: stop after this shell
    float reload_start_time = 0.475f, reload_end_time = 0.6f;
};

// Draws the weapon: full clip, deploy time.
void deploy(State* s, const Script& w, Events* ev);
void update(State* s, const Script& w, const ShoveTuning& st, const Input& in, float dt, Events* ev);
bool reloading(const State& s);
// v1.0.6 the spread: what the stance asks for, a while of it, and what a shot (0x103e7160) and a shove (0x103e70a0) add.
float wanted_spread(const Script& w, const Stance& s);
void settle_spread(float* spread, const Script& w, const Stance& s, float dt);
void widen_by_shot(float* spread, const Script& w, const Stance& s);
void widen_by_shove(float* spread, const Script& w);
int clip_cap(const State& s, const Script& w);  // clip_size, doubled for dual pistols

// [SDK] (CS rule kept by the game's scripts) damage after `distance` units.
float damage_at(const Script& w, float distance);

// [SDK] VecCheckToss: the velocity that lobs something from `from` to land on `to`, its apex at
// most `height_ratio` x the throw's length above the higher end (and under any ceiling over the
// midpoint, found with `trace`, which returns the fraction and writes the end point). Returns
// false, `vel` zero, when no toss fits (target too high or too close).
using TraceFn = float (*)(void* ctx, const float a[3], const float b[3], float out[3]);
bool check_toss(const float from[3], const float to[3], float height_ratio, float gravity, TraceFn trace, void* ctx, float vel[3]);

}  // namespace weapon
