// The survivor's gun and shove (task 18): rules from the game's own weapon script
// (scripts/weapon_<name>.txt, [Data]) and the server's shove settings ([Bin] z_gun_*). Timing
// and ammunition only; tracing, damage and drawing are done by the caller. Platform-independent
// and host-tested.
#pragma once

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
    int clip_size = 15;            // "clip_size"
    float deploy = 0.5f;           // "DeployDuration"
    float vertical_punch = 2.f;    // "VerticalPunch": view kick per shot (degrees up)
    // Spread (degrees): "SpreadPerShot", "MaxSpread", "SpreadDecay" (per second),
    // "MinDuckingSpread", "MinStandingSpread", "MinInAirSpread", "MaxMovementSpread".
    float spread_per_shot = 1, max_spread = 30, spread_decay = 5;
    float min_ducking = 0.5f, min_standing = 1.5f, min_in_air = 3.f, max_movement = 3.f;
    float max_player_speed = 250;  // "MaxPlayerSpeed"
    bool semi_auto = true;         // pistols fire once per press [Ours: by "WeaponType" pistol]
    char viewmodel[96] = "models/v_models/v_pistolA.mdl";
    char muzzle_flash_fp[64] = "weapon_muzzle_flash_pistol_FP";  // "MuzzleFlashEffect_1stPerson"
};

// Reads a weapon script (KeyValues text "WeaponData { ... }"). Missing fields keep defaults.
bool parse_script(const char* text, size_t size, Script* out);

// [Bin] shove: z_gun_swing_interval (seconds between shoves), z_gun_swing_duration, z_gun_range
// (reach from the eye), z_gun_stun_duration.
struct ShoveTuning {
    float interval = 0.7f;
    float duration = 0.2f;
    float range = 75.f;
    float stun = 1.25f;
    float damage = 10.f;       // [Bin] z_gun_damage: DMG_CLUB to what the shove reaches that is not a player
    float cone_cos = 0.7071f;  // [Ours] within 45 degrees of the aim
};

// Viewmodel activity to play (the app maps it to a sequence of the viewmodel).
enum class Anim : uint8_t { None, Deploy, Idle, Fire, FireLast, Reload, ReloadEmpty, Shove };
const char* anim_activity(Anim a);  // e.g. "ACT_VM_PRIMARYATTACK"

struct Input {
    bool fire = false;          // held
    bool shove = false;         // held
    bool reload = false;        // pressed
    bool ducking = false, in_air = false;
    float speed = 0;            // horizontal, units/s
};

struct Events {
    int shots = 0;              // bullets to trace this step (with `spread` degrees)
    float spread = 0;
    float punch = 0;            // view kick (degrees, pitch up)
    bool shove = false;         // apply a shove now
    Anim anim = Anim::None;     // start this viewmodel activity
};

struct State {
    int clip = 0;
    float next_attack = 0;      // time the gun can fire again
    float next_shove = 0;
    float reload_done = -1;     // >= 0 while reloading
    float spread = 0;
    bool fire_was_down = false, shove_was_down = false;
    float now = 0;
    // Durations of the reload clips (the viewmodel's sequences; [SDK] the next attack waits for
    // the sequence), set by the app; defaults: v_pistolA's reload 1.70 s, reload_empty 2.03 s.
    float reload_time = 1.70f, reload_empty_time = 2.03f;
};

// Draws the weapon: full clip, deploy time.
void deploy(State* s, const Script& w, Events* ev);
void update(State* s, const Script& w, const ShoveTuning& st, const Input& in, float dt, Events* ev);
bool reloading(const State& s);

// [SDK] (CS rule kept by the game's scripts) damage after `distance` units.
float damage_at(const Script& w, float distance);

}  // namespace weapon
