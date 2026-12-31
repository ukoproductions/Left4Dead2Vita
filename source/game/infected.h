// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 14e: infected behaviour, implemented from the clean-room specification in
// docs/SPEC_infected_behaviour.md: the game's data, the public SDK, and tuning facts read from
// its server binary (no code copied). Platform-independent; host-tested.
//
// It decides which ACTIVITY to play and where to go; the sequences, their timing, ground
// speed and events come from the model data (anim::Animator, task 14c), and paths from the
// map's own navigation mesh (navm::NavMesh). Scope: wander, notice, chase, attack animations;
// no damage.
#pragma once

#include <stdint.h>

#include "held.h"
#include "common_mind.h"
#include "animator.h"
#include "collision.h"
#include "navmesh.h"
#include "obstacle.h"
#include "special_class.h"
#include "vmap_format.h"

namespace infected {

// v0.50: Ability is a special infected using its ability or holding a survivor (Agent::phase).
enum class State : uint8_t { Idle, Wander, Shamble, Sit, Lie, React, Chase, Attack, Lost, Land, Climb, Shoved, Dead, Ability,
                           Smash,  // v0.65.0 [Bin] PunchVictim on a door or something else in its way
                           kCount };
const char* state_name(State s);

// Tuning. Values tagged [Bin] are the game's own defaults, read from its server binary as data
// (docs/SPEC_infected_behaviour.md section 0); the rest are [Ours] (chosen to look right).
struct Tuning {
    // Perception while calm.
    float vision_range = 500.f;        // [Bin] z_vision_range
    float notice_near_range = 100.f;   // [Bin] z_notice_near_range: noticed regardless of facing
    float sight_half_angle_deg = 70.f; // [Ours]
    float hear_runner_near = 500.f;    // [Bin] z_hear_runner_near_range: a moving survivor is heard
    float hear_runner_far = 750.f;     // [Bin] z_hear_runner_far_range: ...if coming straight at us
    float hear_toward_dot = -0.9396f;  // [Bin] "straight at us": cos of about 20 degrees
    // v0.43.3: [Bin] the hearing ranges are named for a *runner* (z_hear_runner_*). [Ours] a
    // runner moves faster than this: walking (the stick part way) and crouching (75, [Bin]
    // survivor_crouch_speed) are not heard; running (220) is.
    float hear_min_speed = 150.f;
    float vision_range_alert = 1500.f; // [Bin] z_vision_range_alert: how far an alerted infected sees
    // Noise (v0.43): [Bin] z_hear_gunfire_range / z_force_attack_from_sound_range. [Ours] rule:
    // a gunshot is heard within the force range when nothing solid lies between the agent's ear
    // and the shot, and within the gunfire range even through walls. Footsteps (a moving
    // survivor, above) are heard through walls only within the gunfire range too.
    float hear_gunfire_range = 200.f;
    float force_attack_sound_range = 750.f;
    float attention_sitting = 0.35f;   // [Bin] z_attention_range_sitting_modifier
    float attention_lying = 0.15f;     // [Bin] z_attention_range_lying_modifier
    float perception_period = 0.25f;   // [Ours] seconds between checks (staggered per agent)
    // Alert (time from noticing to attacking), by distance.
    float acquire_near_range = 200.f, acquire_far_range = 2500.f;  // [Bin] z_acquire_*_range
    float acquire_near_time = 0.5f, acquire_far_time = 5.f;        // [Bin] z_acquire_*_time
    float acquire_variance = 0.25f;                                // [Bin] z_acquire_time_variance_factor
    // Attack. Ranges are from the agent to the nearest point of the survivor's hull.
    float attack_min_range = 10.f;      // [Bin] z_attack_min_range: start punching (survivor still)
    float attack_max_range = 20.f;      // [Bin] z_attack_max_range: stop punching; also a claw
                                        // hit's reach (the AE_ATTACK_HIT handler reads it)
    float attack_on_the_run_range = 35.f;  // [Bin] z_attack_on_the_run_range: swipe while chasing
    float attack_interval = 1.f;        // [Bin] z_attack_interval
    float victim_still_speed = 50.f;    // [Bin] survivor slower than this can be punched
    float player_hull_radius = 16.f, player_hull_height = 72.f;  // [SDK] player hull
    // Movement.
    float run_speed = 250.f;            // [Bin] z_speed, times a per-agent random 0.9..1.1
    float yaw_rate = 250.f;             // [Bin] nb_yaw_rate, degrees/s
    float gravity = 1000.f;             // [Bin] nb_gravity
    float land_speed = 200.f;           // [Bin] z_falling_land_hard_speed: landing clip above
    float step_height = 18.f;           // [SDK] StepHeight
    float max_climb = 168.f;            // [Data] the highest ACT_TERROR_CLIMB_<h>_FROM_STAND clip
    float climb_look_ahead = 32.f;      // [Ours] how far ahead a blocked chaser looks for a ledge
    float blocked_give_up = 3.f;        // [Ours] blocked with no ledge this long -> Lost
    float detour_time = 0.25f;          // [Ours] how long a detour heading is kept
    float hull_radius = 13.f, hull_height = 64.f, eye_height = 62.f;  // [Ours]
    float ambient_chance = 0.25f;       // [Ours] spawns that sit or lie, if the model can
    float wander_radius = 600.f;        // [Ours]
    float repath_period = 0.5f, give_up_after = 3.f, lost_for = 10.f;  // [Ours]
    float waypoint_reached = 24.f;      // [Ours]
    float separation = 30.f;            // [Bin] z_avoid_min_range: agents push apart closer than this
    // Combat (task 19).
    float health = 50.f;                // [Bin] z_health
    // [Bin] z_gun_stun_duration: how long a shoved common stays staggered. The game's stagger
    // clips run 2.6-5 s; the agent returns to the chase when this time is up (the clip
    // cross-fades out) or the clip ends, whichever comes first [Ours].
    float shove_stun = 1.25f;
    // Corpses (task 19b) are kept until far ([Bin] z_ragdoll_discard_range 2000) or their slot
    // is needed; v0.67.0 at most as many as the consoles show (body_limit.h).
    float corpse_discard_range = 2000.f;

    // v0.50 special infected. [Bin] the game's cvar defaults (name in the comment); [Ours] marked.
    struct Special {
        float health[special::kClassCount] = {0, 250.f, 50.f, 250.f, 100.f, 325.f, 600.f, 4000.f, 1000.f};  // z_gas_health,
                                            // z_exploding_health, z_hunter_health, z_spitter_health, z_jockey_health,
                                            // z_charger_health, z_tank_health, z_witch_health
        float speed[special::kClassCount] = {0, 210.f, 175.f, 300.f, 210.f, 250.f, 250.f, 210.f, 300.f};  // z_gas_speed,
                                            // z_exploding_speed, z_hunter_speed, z_spitter_speed, z_jockey_speed; the
                                            // Charger's [Ours] (z_speed); z_tank_speed, z_witch_speed
        float gravity = 800.f;              // [SDK] sv_gravity: specials are players and fly as players do
        // Hunter.
        float pounce_range = 750.f;         // v1.0.6 z_hunter_lunge_distance
        float pounce_crouch = 1.f;          // z_pounce_crouch_delay: crouched before the lunge
        float pounce_speed = 700.f;         // hunter_pounce_air_speed
        float pounce_max_loft = 45.f;       // hunter_pounce_max_loft_angle (degrees)
        float pounce_damage = 5.f;          // z_pounce_damage, every
        float pounce_interval = 0.5f;       // z_pounce_damage_interval, after
        float pounce_delay = 1.f;           // z_pounce_damage_delay
        float pounce_stagger = 0.5f;        // z_max_hunter_pounce_stagger_duration: knocked off
        float lunge_again = 1.f;            // [Ours] after a missed lunge
        float lunge_power = 600.f;          // v1.1.0 z_lunge_power: a player's
        // Smoker.
        float tongue_range = 750.f;         // tongue_range
        float tongue_aim = 1.5f;            // v1.0.6 smoker_tongue_delay (Easy: twice that)
        float tongue_speed = 1000.f;        // tongue_fly_speed
        float tongue_pull = 175.f;          // tongue_victim_max_speed
        float tongue_drag_damage = 3.f;     // tongue_drag_damage_amount ([Ours] each second while dragged)
        float tongue_choke_damage = 10.f;   // tongue_choke_damage_amount, every
        float tongue_choke_interval = 1.f;  // tongue_choke_damage_interval
        float tongue_break_damage = 50.f;   // tongue_break_from_damage_amount: damage to the Smoker that frees
        float tongue_no_progress = 25.f;    // tongue_no_progress_tolerance: dragged less than this ...
        float tongue_no_progress_time = 1.5f;  // tongue_no_progress_choke_early_delay ... this long: choked where they are
        float tongue_los_forgive = 1.f;     // tongue_los_forgiveness_time
        float tongue_miss_delay = 15.f;     // tongue_miss_delay
        float tongue_hit_delay = 20.f;      // tongue_hit_delay: after a pull ends
        float choke_range = 60.f;           // [Ours] reeled in this close: choked
        // Boomer.
        float vomit_range = 300.f;          // z_vomit_range
        float vomit_delay = 1.f;            // boomer_vomit_delay
        float vomit_duration = 1.5f;        // z_vomit_duration
        float vomit_interval = 30.f;        // z_vomit_interval
        float vomit_yaw = 10.f;             // z_vomit_hit_yaw_max (degrees either side)
        float vomit_pitch = 15.f;           // z_vomit_hit_pitch_max
        float bile_time = 20.f;             // v0.66.0 [Bin] survivor_it_duration
        float splat_radius = 200.f;         // z_exploding_splat_radius: biled when it bursts
        int female_boomers = 25;            // v1.0.6 z_female_boomer_spawn_chance: so many of a hundred are women, where the mission has them
        // v1.0.6 [Bin] 0x1032bc10 whatever makes a special stagger, a Smoker to a Charger, is counted for z_exploding_shove_interval;
        // the 4th or the 5th (which, is drawn anew whenever none is left, 0x1034b2f0) hurts it by 250 as a blow does.
        int shove_min = 4, shove_max = 5;   // z_exploding_shove_min, z_exploding_shove_max
        float shove_interval = 10.f;
        float shove_damage = 250.f;
        // Spitter.
        float spit_range = 850.f;           // z_spitter_range
        float spit_latency = 0.3f;          // z_spit_latency
        float spit_velocity = 900.f;        // z_spit_velocity
        float spit_interval = 20.f;         // z_spit_interval
        // Jockey.
        float leap_range = 200.f;           // z_jockey_leap_range
        float leap_speed = 700.f;           // jockey_pounce_air_speed
        float leap_again = 5.f;             // z_jockey_leap_again_timer
        float ride_damage = 4.f;            // z_jockey_ride_damage, every
        float ride_interval = 1.f;          // z_jockey_ride_damage_interval, after
        float ride_delay = 1.f;             // z_jockey_ride_damage_delay
        float ride_speed = 0.6f;            // z_jockey_min_mounted_speed: of the survivor's speed
        // Charger.
        // v0.66.1 [Bin] docs/SPEC_infected_behaviour.md section 8.
        float charge_near = 72.f, charge_far = 937.5f;  // charges at a survivor between these (0.75 of the way a charge goes)
        float charge_height = 120.f;        // no higher or lower than this
        float charge_aim = 0.9f;            // facing it this closely (cosine)
        float charge_react[2] = {0.1f, 0.33f};  // seconds before it goes (Normal; the crowd sets them by the difficulty);
                                            // v1.0.6 [Bin] the Hunter's lunge and the Jockey's leap wait as long
        float charge_max_speed = 500.f;     // z_charge_max_speed
        float charge_warmup = 0.5f;         // v1.1.0 z_charge_warmup: a player's
        float charge_duration = 2.5f;       // z_charge_duration
        float charge_interval = 12.f;       // z_charge_interval
        float charge_again = 0.2f;          // after it has pounded someone
        float charge_impact_radius = 120.f; // z_charge_impact_radius: a run into a wall makes these stumble
        float charge_impact_damage = 2.f;
        float charge_damage = 10.f;         // z_charge_max_damage: thrown aside (by the difficulty: 5, 10, 15, 20)
        float charge_force[2] = {550.f, 800.f};  // z_charge_min_force, z_charge_max_force
        float slam_damage = 10.f;           // by the difficulty: 10, 10, 15, 20
        float pound_damage = 15.f;          // z_charger_pound_dmg, each slam
        bool charger_shoved = false;        // v1.0.6 z_charger_allow_shove (0x10431110)
        // v0.51 Tank. [Bin] ZombieTankHealth: z_tank_health x 0.75 on Easy, x 1 on Normal, x 2 on
        // Advanced and Expert (the crowd sets the factor from the difficulty).
        float tank_health_scale = 1.f;
        float tank_swing_range = 56.f;      // tank_swing_range: a punch reaches this far
        float tank_attack_range = 50.f;     // tank_attack_range: starts a punch this close (hull to hull)
        float tank_swing_arc = 180.f;       // tank_swing_arc (degrees, centred on its facing)
        float tank_swing_interval = 1.5f;   // tank_swing_interval: after a punch that hit
        float tank_swing_miss = 1.f;        // tank_swing_miss_interval: after one that missed
        float tank_throw_range = 250.f;     // tank_throw_allow_range: throws only at survivors farther than this
        float tank_throw_interval = 8.f;    // v1.0.6 tank_throw_min_interval: from the start of one throw to the next
        float tank_throw_force = 800.f;     // z_tank_throw_force: the rock's speed (rock.h), and a punched survivor's
        float rock_health = 50.f;           // v1.0.6 z_tank_throw_health
        bool tank_misses = false;           // v1.0.6 Easy: he throws past them (rock::aim)
        float tank_burn_time[4] = {75.f, 75.f, 80.f, 85.f};  // tank_burn_duration(_hard/_expert): burns to death in
        // Witch. [Bin] the witch's anger: from 0 to 1 at z_witch_anger_rate a second, scaled by
        // the threat (below); at 1 she attacks it. With no threat it falls at z_witch_relax_rate.
        float witch_anger_rate = 0.2f;      // z_witch_anger_rate
        float witch_relax_rate = 0.05f;     // z_witch_relax_rate
        float witch_normal_range = 300.f;   // z_witch_threat_normal_range: full rate within, none past the hostile range
        float witch_hostile_range = 600.f;  // z_witch_threat_hostile_range: a hostile survivor counts this far (+50)
        float witch_personal_space = 100.f; // z_witch_personal_space: closer than this is hostile
        float witch_at_me_anger = 2.f;      // z_witch_hostile_at_me_anger: a hostile survivor looking at her (half if not)
        float witch_attack_range = 60.f;    // z_witch_attack_range
        float witch_damage = 100.f;         // z_witch_damage, each slash
        float witch_kill_hit = 30.f;        // z_witch_damage_per_kill_hit: slashes at a downed victim
        float witch_retreat_min = 750.f;    // z_witch_min_retreat_range
        float witch_retreat_exit = 1000.f;  // z_witch_retreat_exit_range: gone once this far from the survivors
        float witch_retreat_min_time = 10.f;     // z_witch_retreat_min_duration
        // v0.51.3 the wandering Witch ([Bin] WitchWander).
        float witch_wander_personal_space = 240.f;  // z_witch_wander_personal_space
        float witch_wander_personal_time = 10.f;    // z_witch_wander_personal_time
        float witch_wander_speed = 35.f;            // her walk's desired speed
        float witch_wander_area_range = 960.f;      // where she picks her next area
        float witch_retreat_hidden_time = 10.f;  // z_witch_retreat_exit_hidden_duration
        float witch_burn_time = 15.f;       // z_witch_burn_time
        float witch_easy_factor = 1.f;      // [Bin] the anger rate is halved on Easy (the crowd sets it)
        // v0.51.1 [Bin] her voice and pose by anger: GrowlLow below 0.3, GrowlMedium below 0.6,
        // GrowlHigh above, the next one 0.75-1.5 s later (1.5-2 s from 0.6 up), at once when the
        // level rises; ACT_TERROR_WITCH_ANGRY below 0.54, ANGRY_HIGH from it. Calm: Despair
        // every 4-6 s. Attacking: Rage every 1-2 s.
        float witch_growl_low = 0.3f, witch_growl_medium = 0.6f, witch_angry_high = 0.54f;
        // [Bin] a flashlight on her: hostile within 400 units, aimed within cos 0.98.
        float witch_flashlight_range = 400.f;
    } sp;
};

// What blocks infected: Source MASK_NPCSOLID without the runtime-only MONSTER bit.
constexpr uint32_t kMaskNpcSolid = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE | vmapfmt::CONTENTS_MONSTERCLIP |
                                   vmapfmt::CONTENTS_WINDOW | vmapfmt::CONTENTS_GRATE;
// What blocks sight.
constexpr uint32_t kMaskSight = vmapfmt::CONTENTS_SOLID | vmapfmt::CONTENTS_MOVEABLE;

// The world as behaviour sees it. `nav` and `player` may be null (no navigation mesh: straight
// lines; no player: nothing to notice).
struct Context {
    const coll::World* world = nullptr;
    const navm::NavMesh* nav = nullptr;
    const float* player = nullptr;  // feet
    const float* player_vel = nullptr;  // units/s (null: standing still)
    float player_eye_height = 64.f;
    bool player_down = false;  // incapacitated (or dead): punched low
    // v0.50: the survivor is held by another special (no other pins them).
    bool player_pinned = false;
    bool player_spared = false;  // v1.0.6 no Charger goes for them for now (mutation.h)
    bool baited = false;         // v1.0.6 `player` is no survivor but a pipe bomb or a biled infected
    // v0.51 the Witch: the target is hostile ([Bin] within z_witch_personal_space, ...) and looking
    // at her (the player's aim within cos 0.98 of her).
    const float* player_look = nullptr;  // unit view direction (null: not known)
    bool player_flashlight = false;      // v0.51.1: the player's flashlight is on
    float player_fired_ago = 1e9f;       // v0.51.2: seconds since the player last fired a weapon
    // v0.65.0 what brush or prop model `m` (a trace's Trace::model) is to an infected that runs
    // into it (game/obstacle.h); false: nothing it does anything about (null: none known). Only
    // reads: agents think on the job workers.
    bool (*obstacle)(int m, obst::By by, obst::Obstacle* out) = nullptr;
    // v0.66.1 the whole team, for a charge: slot 0 the player, k + 1 the others. `slot`: whose `player` is.
    struct Body {
        float feet[3] = {0, 0, 0};
        float height = 72.f;
        bool up = false;        // alive and not incapacitated
        int character = 0;      // the game's number (held.h)
        // v0.66.6 what the commons go by (common_mind.h)
        bool alive = false, held = false;          // on their feet, down or hanging; a special infected has them
        bool biled = false, flashlight = false, on_ladder = false;
        float eye = 64.f;                          // above the feet
        float look[3] = {1, 0, 0}, vel[3] = {0, 0, 0};
        float fired_ago = 1e9f, ran_for = 0;       // seconds since their last shot, and of running
        float hurt_ago = 1e9f;                     // v1.0.6 ... since an infected hurt them
        int area = -1;                             // where they stand on the navigation mesh
        float flow = -1e30f;                       // how far along the map that is
    };
    const Body* team = nullptr;
    int team_n = 0, slot = 0;
    const cmind::Around* around = nullptr;  // v0.66.6 the crowd, the lures, the time of day
    uint32_t self = 0;                      // its own number in the crowd
};

// v0.50: what a special is doing (Agent::phase).
enum class Phase : uint8_t { None, Windup, Fly, Pin, Recover, Punch, Throw };
// What a pinning special does to its survivor (Agent::pin).
using Pin = held::Pin;

struct Agent : anim::EventSink {
    const anim::Rig* rig = nullptr;
    anim::Animator anim;
    cmind::Mind mind;  // v0.66.6 a common's behaviours and legs
    lurk::Mind lurk;   // v1.0.6 a special's between its attacks
    uint32_t rng = 1;
    float pos[3] = {0, 0, 0};  // feet
    float yaw_deg = 0;         // facing (model +X)
    float vz = 0;              // vertical speed while falling
    bool on_ground = true;
    int ground_model = -1;     // v0.66.0 the brush model it stands on, -1 none or the world
    float fall_from = 0;       // height the current fall started at
    State state = State::Idle;
    State after_land = State::Idle;
    State reacted_from = State::Idle;
    float timer = 0;           // state timer (meaning per state)
    bool alert_close = false;  // React: alerted within z_acquire_near_range (commits to the attack)
    float perceive_in = 0;     // seconds to the next perception check
    float repath_in = 0;
    float no_path_for = 0;
    float attack_in = 0;       // seconds to the next swipe allowed
    bool victim_down = false;  // the survivor is down: the low punch (ctx.player_down)
    bool blocked = false;      // the last move went less than a quarter of the way, even with a detour
    float detour_yaw = 0, detour_for = 0;  // steering around an obstacle: heading and time left
    int8_t detour_side = 1;    // the side the last detour went (tried first next time)
    float sidestep_for = 0;    // seconds of sidestepping without getting forward
    float progress_best = 0;   // closest to the current waypoint so far
    float progress_for = 0;    // seconds without getting 16 units closer to it
    int progress_wp = -1;
    float progress_pos[2] = {0, 0};  // v0.62.9 where it last counted as moving (the last waypoint moves with the target)
    // v0.62.9 running straight at the survivor (infected.cpp, direct_chase).
    bool direct = false;
    float direct_in = 0;             // until the way is checked again
    float lead[2] = {0, 0};          // how far ahead of the survivor it aims
    float blocked_for = 0;
    // Climbing: start, facing, the ledge top, and the clip's root motion scaled onto it.
    float climb_from[3] = {0, 0, 0}, climb_to[3] = {0, 0, 0};
    float climb_yaw = 0, climb_scale_h = 1.f, climb_scale_v = 1.f;
    bool climb_synthetic = false;  // no climb clip (the hunter): a jump with a made-up path
    float climb_t = 0, climb_len = 0;
    float speed_scale = 1.f;   // this agent's run-speed factor (0.9..1.1)
    navm::Path path;
    int path_next = 0;
    const char* activity = "";
    uint32_t events = 0, footsteps = 0;
    uint8_t steps = 0;  // v0.65.0 footstep events not played yet: 1 left, 2 right (the app takes them)
    // Claw hits (task 19): AE_ATTACK_HIT events fired by the animation this tick, and those
    // that reached the player (within attack_max_range of the hull [Bin]); the app takes
    // `hits_on_player` and applies the damage.
    uint8_t pending_hits = 0, hits_on_player = 0;
    // v0.65.0 what this step ran into: the brush or prop model (-1 none), the face it met and the
    // way it was going (both in the plane, unit length).
    int hit_model = -1;
    float hit_normal[3] = {0, 0, 0}, hit_dir[2] = {0, 0};
    // Its blows on such things since the crowd last took them (ent::System::blow).
    struct Blow {
        int model = -1;
        obst::Striker who = obst::Striker::Common;
        uint8_t count = 0;
    };
    Blow blows[4];
    int blow_count = 0;
    const char* const* smash_clip = nullptr;
    int smash = -1;            // the model it beats on (Smash), punches (a Tank) or slashes (the Witch)
    float smash_t = 0;         // how long it has been at it
    float smash_yaw = 0;       // a special: which way that is
    float claw_in = 0;         // a special: until its next claw at it; a common: until it uses a func_door again
    // [SDK] ILocomotion::StuckMonitor: 100 units from here is getting somewhere.
    float stuck_at[3] = {0, 0, 0}, stuck_for = 0;
    bool stuck = false;
    float health = 50.f;       // set from Tuning::health at spawn
    float shove_dir[2] = {0, 0};  // Shoved: unit push direction (world), moved along by the clip
    uint8_t shove_n = 0, shove_most = 0;  // v1.0.6 a special: how often it was shoved of late (Special::shove_min), and how often is too often
    float shove_left[8] = {};             // for how long each of them counts, the oldest first
    float dead_for = 0;        // Dead: seconds since the death clip ended
    bool death_clip = false;   // Dead: a death clip is playing (none: straight to the ragdoll)
    const char* death_tag = "";  // Dead: the AE_HIT_* tag the death clip was chosen by ("" none)
    bool head_shot = false;    // v0.66.0 Dead: by a hit to the head
    // v0.66.0 [Bin] InfectedBurn (server.dll 0x10414a70): a common that catches fire counts as dead from
    // that moment, but runs on, alight, for 5 to 8 s; each time the flames reach it, it turns for a while.
    float burn_run = 0;        // Dead: seconds left to run
    float burn_turn = 0, burn_turn_for = 0;  // degrees a second, and for how long
    int model = 0;             // owner's bookkeeping
    uint32_t variant = 0;
    uint32_t body = 0;  // v0.50.2: sub-model per body part, 4 bits each (CharacterRenderer::draw)
    int wound[2] = {-1, -1};  // v0.50.2: cutout indices in its model's list (game/cutouts.h)
    // v0.50 special infected (cls None: a common).
    special::Class cls = special::Class::None;
    Phase phase = Phase::None;
    Pin pin = Pin::None;
    float phase_t = 0;         // seconds in the phase
    float cooldown = 0;        // until the ability may be used again
    float fly[3] = {0, 0, 0};  // velocity in a lunge, leap or charge
    float aim[3] = {0, 0, 0};  // where the ability goes (the survivor at its start)
    float tick = 0;            // pin damage timer
    float pin_damage = 0;      // damage to the held survivor this step (the crowd applies it)
    float pin_from[3] = {0, 0, 0};  // the Smoker: where the survivor's drag stood a moment ago
    float progress_t = 0;      // the Smoker: dragging without getting closer
    float los_lost = 0;        // the Smoker: seconds without sight of the survivor
    float hurt_in_pin = 0;     // damage taken while holding (the Smoker's tongue breaks)
    // v0.66.1 the Charger ([Bin] server.dll CCharge; section 8 of the spec).
    float pin_t = 0;           // seconds since `pin` became what it is
    uint8_t charge_met = 0;    // the survivors this charge has met, a bit for each slot
    float charge_from[3] = {0, 0, 0}, charge_look = 0;  // where it stood at the last look, and until the next
    float grab_z = 0;          // its height when it took hold of someone
    bool wall_slam = false;    // the last slam was against a wall
    bool slam_carried = false; // ... of someone it carried
    held::Pound pound = held::Pound::Down;
    struct Struck {            // what it did to survivors this step (the crowd sees to it)
        enum Kind : uint8_t { Grabbed, Flung, Slammed } kind = Grabbed;
        uint8_t slot = 0;
        bool drop = false;     // Slammed after falling more than 360 units with it
        float share = 0;       // Flung: how far into the charge (0.5 to 1)
        float dir[2] = {0, 0}; // ... and the way it was going
    };
    Struck struck[4];
    uint8_t struck_n = 0;
    bool crashed = false;      // it ran into a wall alone
    int8_t victim = -2;        // the survivor it locked on to (-1 the player, 0.. a bot; -2 none)
    uint8_t shots = 0;         // this step: 1 spit launched, 2 vomiting, 4 charge hit someone
    float ride_dir[2] = {1, 0};// the Jockey: where it steers (the crowd sets it)
    // v0.51 bosses. The Tank's punch timer; the Witch's anger (0..1) and whether her current target is
    // hostile ([Bin] see Tuning).
    float swing_in = 0;
    // v1.0.6 the Tank's throw (rock.h): his clip has let go (AE_ATTACK_END); where he looks as the rock leaves him
    // (`shots` 16: the crowd, which knows where his hands are, lets it fly); Easy's angle for this throw.
    uint8_t lets_go = 0;
    float rock_at[3] = {0, 0, 0}, rock_miss = 0;
    uint8_t rock_kind = 0;     // 0 not looked at yet, else 1 + rock::Kind (the crowd's)
    float anger = 0;
    bool startled = false;     // the Witch has attacked (never calms down again)
    bool retreating = false;   // the Witch: her victim is dead; she runs off
    // v0.51.1 the Witch's voice ([Bin] see Tuning): the line to start this step (the caller
    // plays it) and its timer.
    const char* say = nullptr;
    float say_in = 0;
    bool frenzy = false;       // RageBeforeKillingFrenzy said (her victim is down)
    // v0.51.2 [Bin] the Witch's kill (0: none, 1: ACT_TERROR_WITCH_KILL_DISPLAY, 2: the kill loop),
    // its KillingFrenzy timer and where the victim lay; her retreat's time and time unseen.
    uint8_t kill_phase = 0;
    // v0.51.2 [Bin] a special's mood (0 normal, 1 alert, 2 engaged), re-checked every 0.25 s; the
    // time since it last saw a survivor; the Tank's next voice line.
    uint8_t mood = 0;
    // v0.51.3 [Bin] WitchWander: she walks the map ([Data] worldspawn "timeofday" 2-4, or
    // witch_force_wander); her personal-space timer (< 0: not running), next-area and growl
    // timers, failed path count, where she stood last tick, and the survivor she will attack.
    bool wander = false, provoked = false;
    bool burning = false;  // v0.51.3: on fire (the crowd sets it before each update)
    // v0.51.3 [Bin] the mission is lost: a Tank plays its victory clip (0 none, 1 VICTORY, 2 VICTORY_B).
    uint8_t victory = 0;
    float personal_left = -1, wander_in = 0, growl_in = 2.f, last_pos[3] = {0, 0, 0};
    int wander_fails = 0;
    float mood_check = 0, seen_ago = 1e9f, voice_in = 0;
    float kill_t = 0, kill_at[2] = {0, 0};
    float retreat_t = 0, unseen_t = 0;
    // v0.59.1 [Bin] the specials' sounds (special_voice in infected.cpp). `say` is a voice line
    // (it replaces the one playing); `sfx` other sounds at the body this step; `loop` a looping
    // sound kept while set. The caller plays them, then clears say and sfx (consume_sounds).
    // The voice is held `voice_lock` seconds (with lock_to_clip: until the line ends, then 0.2 s);
    // the next idle line comes after `voice_in`; Pain at most every 0.7 s.
    const char* sfx[4] = {nullptr, nullptr, nullptr, nullptr};
    uint8_t sfx_n = 0;
    // v1.0.6 [SDK] AE_CL_CREATE_PARTICLE_EFFECT: the effects the clip started this step, with where on the model they are
    // ("hunter_claw follow_attachment lhand"). The crowd takes them.
    const char* clip_fx[4] = {nullptr, nullptr, nullptr, nullptr};
    uint8_t clip_fx_n = 0;
    const char* loop = nullptr;
    float voice_lock = 0;
    bool lock_to_clip = false, voice_busy = false;
    float pain_in = 0;
    float pounce_said = -1.f;  // the Hunter: seconds since HunterZombie.Pounce (< 0: not yet)
    bool spoke_spawn = false;

    // v1.1.0 a player is this one: their place in the lobby + 1 (0: nobody's). drive() moves it then, not update().
    uint8_t driver = 0;
    float look_pitch = 0;      // where they look (down is positive, as the view)
    float low_for = 0;         // seconds crouched (a Hunter is ready after z_pounce_crouch_delay)
    int8_t claw_at = -2;       // whom hits_on_player are for (-1 the player, 0.. a bot; -2: nobody)
    float leapt_from[3] = {0, 0, 0};  // where the Hunter's lunge began (the pounce's bonus goes by how far it was)
    float pounce_extra = 0;    // ... which the crowd takes
    // v1.1.0 [Bin] CLunge 0x10365030: a Hunter in the air that met the world may leap again for half a second, away from it.
    float wall_for = 0, wall[3] = {0, 0, 0};

    void on_event(const char* name, int32_t id, const char* options) override;
    void model_matrix(float m[12]) const;
};

// v0.66.0 [Bin] the special infected are players to the game, and stop at an env_player_blocker for their
// team too (BlockType 3); the commons and the Witch do not (0x103f4de0).
inline uint32_t solid_for(const Agent* a) {
    if (a->cls == special::Class::None || a->cls == special::Class::Witch) return kMaskNpcSolid;
    // v1.1.0 and one that somebody plays at the walls made for them (func_playerinfected_clip). [Est] those the computer
    // plays walk through: [Bin] their own way-finding counts a clip as nothing (0x102f5b10).
    return kMaskNpcSolid | vmapfmt::CONTENTS_TEAM2 | (a->driver ? static_cast<uint32_t>(vmapfmt::CONTENTS_TEAM1) : 0u);
}

// v0.66.6 a blow against part of the map or a prop: the crowd hands it on.
void strike(Agent* a, int model, obst::Striker who, int n = 1);

// Starts an agent at `feet` facing `yaw_deg` (Idle, or Sit/Lie by ambient_chance).
bool spawn(Agent* a, const anim::Rig* rig, const float feet[3], float yaw_deg, uint32_t seed, const Tuning& t);

// One behaviour, movement and animation step.
// v1.1.0 A special infected that a player is. Their movement is a player's (game/move.h) until an ability moves the body: then
// drives_itself says so, and the player's place follows the infected's.
struct Drive {
    float pos[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float yaw = 0, pitch = 0;             // where they look
    bool on_ground = true, low = false, on_ladder = false;
    bool attack = false, attack2 = false;  // held
    bool let_go = false;                   // the Smoker: off with the tongue
};
bool drives_itself(const Agent& a);
bool rooted(const Agent& a);              // it stays where it is meanwhile (the player still looks about)
bool ready(const Agent& a, const Tuning& t);  // its ability can be used now
void drive(Agent* a, float dt, const Drive& d, const Context& ctx, const Tuning& t);
void show(Agent* a, float dt, const Drive& d);  // v1.1.0 where another player's ghost is: its place and its legs, nothing else
void update(Agent* a, float dt, const Context& ctx, const Tuning& t);

// v1.0.1 Every activity the infected's code can ask a body for, for reading their animations before they are
// needed (anim/read_ahead.h). "X*": all that begin with X.
const char* const* activities(int* count);

// v0.62.9 [Bin] what a bullet's damage is multiplied by for where it lands (server.dll
// CTerrorPlayer::TraceAttack and its damage modifier, Infected::TraceAttack):
// - the player-like specials: head x4 (buckshot x1.25), stomach x1.25, legs x0.75;
// - the Tank: the same damage everywhere;
// - commons and the Witch: x1 to the head (which kills a common outright), `non_head`
//   (tune::non_head_damage_factor) elsewhere.
inline float bullet_factor(special::Class c, int group, bool buckshot, float non_head) {
    if (c == special::Class::Tank) return 1.f;
    if (c == special::Class::None || c == special::Class::Witch) return group == 1 ? 1.f : non_head;
    if (group == 1) return buckshot ? 1.25f : 4.f;
    if (group == 3) return 1.25f;                // [SDK] HITGROUP_STOMACH
    return group == 6 || group == 7 ? 0.75f : 1.f;  // HITGROUP_LEFTLEG / RIGHTLEG
}

// Task 19. Damage from a survivor's weapon at `from` (the shooter's position). [Bin] a headshot
// is fatal for a common; otherwise health goes down by `amount` (the caller applies the
// non-head factor). Returns true if this killed the agent.
// `group`: the hitbox group hit ([SDK] 1 head, 2 chest, 3 stomach, 4/5 left/right arm, 6/7
// left/right leg; 0 unknown): a death clip is chosen among those tagged for where the shot
// landed and from which side ([Data] the clips' AE_HIT_* events).
// v0.59.1 `short_pain`: [Bin] bullet or club damage (a special says its PainShort line; fire,
// blasts and slashes its Pain line).
bool damage(Agent* a, float amount, bool headshot, const float from[3], const Tuning& t, int group = 0, bool short_pain = true,
            uint32_t by_infected = 0);  // the number of the infected whose blow it was
// v0.66.0 pushed by the map (trigger_push) at `v` units/s for `dt`.
void push(Agent* a, const float v[3], float dt, const coll::World& w, const Tuning& t);
// v0.59.1: the caller played the agent's sounds; `busy` whether its voice line still plays.
void consume_sounds(Agent* a, bool busy);
// v1.0.6 [Bin] a Tank has the rock in his hands: his clip is between AE_ATTACK_HIT and AE_ATTACK_END.
bool holds_rock(const Agent& a);
// ... and that it is one of his throws ([Data] the clips with both).
bool throwing(const Agent& a);
// A shove from `from`: the stagger clip for the push direction relative to the agent's facing
// (ACT_TERROR_SHOVED_BACKWARD when pushed from the front, ...). Ignored when dead. v0.66.0 `blast`: a bomb
// did it, which moves a Tank and a Charger too ([Bin] 0x10331ae0; game/blast.h says when).
// v1.0.6 true: it was one too many, and the caller has it take Special::shove_damage.
bool shove(Agent* a, const float from[3], const Tuning& t, bool blast = false);
// v1.0.6 [Bin] 0x1038c840 a Boomer, a Smoker or a Hunter whom the next shove will be one too many.
bool almost_shoved_dead(const Agent& a);
// v0.50: makes a spawned agent a special infected of class `c` (health and speed), rushing.
void make_special(Agent* a, special::Class c, const Tuning& t);
// v0.50: drops the survivor it holds, if any (back to chasing; knocked off: staggered first).
void release(Agent* a, bool knocked, const Tuning& t);
// A mob member: spawned already after the survivors, it starts chasing at once ([Obs] the
// director's mobs rush in).
void rush(Agent* a, const Tuning& t);
// True in the unalerted states (idle, wandering, shambling, sitting, lying).
bool is_calm(State s);
// v1.1.0 One that stands around, as the rules of removal go by it ([Bin] 0x10400280: not after anybody). One of a mob never
// does: [Bin] (0x104059e0) its own update sends it on before it is ever looked at. Ours is looked at in the step that placed
// it, still calm: a whole mob was gone at once whenever no wanderers were allowed (in survival, always).
bool stands_around(const Agent& a);
// v0.66.0 A common catches fire (see Agent::burn_run). True: it died of it just now (it runs on if it has
// the clip). Again, when it stands in the flames already alight: it turns for 0.3 to 0.6 s.
bool catch_fire(Agent* a, const Tuning& t);
// v0.66.0 What an infected is about, as its voice and the music go by it ([Bin] its behaviour, and its
// body's arousal: 0 calm, 1 alert, 2 at its most aroused).
// The last three are a wandering Witch's, whom somebody stands too close to: a quarter, a half and three
// quarters of her patience are gone (Alert: less; Enraged: she attacks).
enum class Mood : uint8_t { Calm, Resting, Alert, Enraged, Punching, Uneasy, Angry, Furious, kCount };
Mood mood(const Agent& a, const Tuning& t);
// A noise (gunshot) at `src`: a calm agent that hears it (Tuning: hear_gunfire_range,
// force_attack_sound_range) reacts as on noticing the survivor. Returns true when it reacted.
bool hear_noise(Agent* a, const float src[3], const coll::World& w, const Tuning& t);
bool alive(const Agent* a);
// [SDK] hitboxes: the ray a + t*d (t in [0, tmax]) against the body's hitbox set (oriented
// boxes on their bones), with `skin` the body's skinning matrices (3x4 per bone: world x
// pose_to_bone, as anim::skin_matrices makes them). Returns the nearest entry t and its hit
// group (1 = head), or -1.
float ray_hitboxes(const vchrfmt::VchrView& body, const float* skin, const float a[3], const float d[3], float tmax, int* group,
                   int* hitbox = nullptr);
// v1.1.0 the same for a box `half` each way that is swept along the ray without turning.
float sweep_hitboxes(const vchrfmt::VchrView& body, const float* skin, const float a[3], const float d[3], float half, float tmax,
                     int* group, int* hitbox = nullptr);
// The AE_HIT_* tag for a hit on `group` from `from` against an agent facing `yaw_deg` at
// `pos` ([Ours] mapping by the tags' names: front or back by the side the shot came from).
const char* hit_tag(int group, const float pos[3], float yaw_deg, const float from[3]);

// Pushes overlapping agents apart (no agent-agent collision otherwise), respecting walls.
void separate(Agent* agents, int count, const coll::World& world, const Tuning& t);

// A free spot on the ground about `distance` from `from` along `yaw_deg`, in line of sight at
// knee height and with room for the hull. False if none.
bool find_spot(const coll::World& world, const float from[3], float yaw_deg, float distance, const Tuning& t, float out[3]);

}  // namespace infected
