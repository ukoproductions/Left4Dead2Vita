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

#include "animator.h"
#include "collision.h"
#include "navmesh.h"
#include "vmap_format.h"

namespace infected {

enum class State : uint8_t { Idle, Wander, Shamble, Sit, Lie, React, Chase, Attack, Lost, Land, Climb, Shoved, Dead, kCount };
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
    float hear_min_speed = 2.f;        // [Bin] survivor speed that counts as moving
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
    // is needed ([Bin] the ragdoll manager retires the oldest past sv_ragdoll_maxcount_generic 45).
    float corpse_discard_range = 2000.f;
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
};

struct Agent : anim::EventSink {
    const anim::Rig* rig = nullptr;
    anim::Animator anim;
    uint32_t rng = 1;
    float pos[3] = {0, 0, 0};  // feet
    float yaw_deg = 0;         // facing (model +X)
    float vz = 0;              // vertical speed while falling
    bool on_ground = true;
    float fall_from = 0;       // height the current fall started at
    State state = State::Idle;
    State after_land = State::Idle;
    State reacted_from = State::Idle;
    float timer = 0;           // state timer (meaning per state)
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
    // Claw hits (task 19): AE_ATTACK_HIT events fired by the animation this tick, and those
    // that reached the player (within attack_max_range of the hull [Bin]); the app takes
    // `hits_on_player` and applies the damage.
    uint8_t pending_hits = 0, hits_on_player = 0;
    float health = 50.f;       // set from Tuning::health at spawn
    float shove_dir[2] = {0, 0};  // Shoved: unit push direction (world), moved along by the clip
    float dead_for = 0;        // Dead: seconds since the death clip ended
    bool death_clip = false;   // Dead: a death clip is playing (none: straight to the ragdoll)
    const char* death_tag = "";  // Dead: the AE_HIT_* tag the death clip was chosen by ("" none)
    int model = 0;             // owner's bookkeeping
    uint32_t variant = 0;

    void on_event(const char* name, int32_t id, const char* options) override;
    void model_matrix(float m[12]) const;
};

// Starts an agent at `feet` facing `yaw_deg` (Idle, or Sit/Lie by ambient_chance).
bool spawn(Agent* a, const anim::Rig* rig, const float feet[3], float yaw_deg, uint32_t seed, const Tuning& t);

// One behaviour, movement and animation step.
void update(Agent* a, float dt, const Context& ctx, const Tuning& t);

// Task 19. Damage from a survivor's weapon at `from` (the shooter's position). [Bin] a headshot
// is fatal for a common; otherwise health goes down by `amount` (the caller applies the
// non-head factor). Returns true if this killed the agent.
// `group`: the hitbox group hit ([SDK] 1 head, 2 chest, 3 stomach, 4/5 left/right arm, 6/7
// left/right leg; 0 unknown): a death clip is chosen among those tagged for where the shot
// landed and from which side ([Data] the clips' AE_HIT_* events).
bool damage(Agent* a, float amount, bool headshot, const float from[3], const Tuning& t, int group = 0);
// A shove from `from`: the stagger clip for the push direction relative to the agent's facing
// (ACT_TERROR_SHOVED_BACKWARD when pushed from the front, ...). Ignored when dead.
void shove(Agent* a, const float from[3], const Tuning& t);
// A mob member: spawned already after the survivors, it starts chasing at once ([Obs] the
// director's mobs rush in).
void rush(Agent* a, const Tuning& t);
bool alive(const Agent* a);
// [SDK] hitboxes: the ray a + t*d (t in [0, tmax]) against the body's hitbox set (oriented
// boxes on their bones), with `skin` the body's skinning matrices (3x4 per bone: world x
// pose_to_bone, as anim::skin_matrices makes them). Returns the nearest entry t and its hit
// group (1 = head), or -1.
float ray_hitboxes(const vchrfmt::VchrView& body, const float* skin, const float a[3], const float d[3], float tmax, int* group);
// The AE_HIT_* tag for a hit on `group` from `from` against an agent facing `yaw_deg` at
// `pos` ([Ours] mapping by the tags' names: front or back by the side the shot came from).
const char* hit_tag(int group, const float pos[3], float yaw_deg, const float from[3]);

// Pushes overlapping agents apart (no agent-agent collision otherwise), respecting walls.
void separate(Agent* agents, int count, const coll::World& world, const Tuning& t);

// A free spot on the ground about `distance` from `from` along `yaw_deg`, in line of sight at
// knee height and with room for the hull. False if none.
bool find_spot(const coll::World& world, const float from[3], float yaw_deg, float distance, const Tuning& t, float out[3]);

}  // namespace infected
