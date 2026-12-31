// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Task 14c: infected spawned around the player, animated by the runtime (anim::Animator) and
// driven by the viewer's behaviour set (game/infected.h). Loads every converted model in
// <data>/characters/ with its animation libraries once; instances share them.
#pragma once

#include "common_mind.h"
#include "bot_path.h"
#include "area_state.h"
#include "../net/interp.h"  // v0.62.5
#include <stdint.h>

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "../anim/jiggle.h"
#include "../game/blow.h"
#include "../game/body_limit.h"
#include "../game/collision.h"
#include "../game/cutouts.h"
#include "../game/damage.h"
#include "../game/inferno.h"
#include "../game/infected.h"
#include "../game/uncommon.h"
#include "../game/weapon.h"
#include "../game/area_state.h"
#include "../game/population.h"
#include "../game/ragdoll.h"
#include "../game/rock.h"
#include "../game/spit.h"
#include "../render/character_renderer.h"
#include "../platform/jobs.h"
#include "../render/mat4.h"

namespace fire {
struct MapGround;
}
namespace ent {
class System;
struct Body;
struct Effects;
}

namespace demo {

// v0.50: the commons' model slots, then one per special infected class.
// The commons' models come first, then one of each special infected (special_slot).
constexpr int kMaxCommonModels = 10, kMaxModels = kMaxCommonModels + special::kClassCount, kMaxLibs = 32, kMaxAgents = 32;
constexpr int special_slot(int cls) { return kMaxCommonModels + cls - 1; }  // cls: special::Class, from 1 on
constexpr int kSheBoomerSlot = kMaxModels - 1;  // v1.0.6 the Boomer that is a woman
constexpr const char* kSheBoomer = "boomette";

struct CrowdStats {
    int agents = 0, by_state[static_cast<int>(infected::State::kCount)] = {};
    uint32_t events = 0, footsteps = 0;  // fired since spawn, all agents
    float behaviour_ms = 0, pose_ms = 0; // last update, of the main thread
    float think_ms = 0;                  // v1.0.6 what the thinking took on all threads
    float ragdoll_ms = 0;                // of behaviour_ms: stepping the awake ragdolls
    int ragdolls = 0, ragdolls_awake = 0;
    int living = 0;                      // v0.67.0 of `agents`; the rest are bodies
    int posed = 0;                       // agents in view, posed and drawn
    int pvs_culled = 0;                  // in the frustum but outside the camera's PVS
    int pose_threads = 1;
};

class InfectedCrowd {
public:
    // v1.1.0 a bullet's way: the fallen it meets twitch. And the force of a magnet for the dead that reaches `mid`.
    void shot_dead(const float from[3], const float to[3]);
    std::function<bool(const float mid[3], float force[3])> magnet;

    // The skinning program and [Data] scripts/population.txt (v0.43). Without the table, every
    // converted characters/common_*.vchr is loaded here, as before.
    // v0.49: `core3`: also try a posing worker on CPU3 (plat::Jobs::init).
    bool init(const char* data_dir, render::TexFilter filter, bool core3 = false);
    plat::Jobs& jobs() { return jobs_; }
    // v0.49: the stable id of infected i (indices shift when one is removed).
    uint32_t uid(int i) const { return uid_[i]; }
    // v0.61.0 multiplayer. The host: each infected as the network sends it (state and
    // appearance). A client: the crowd is a puppet of the host's; nothing thinks, every
    // infected stands and plays as the host says, and damage and shoves go to the host
    // (net_damage, net_shove) instead of being done here.
    struct NetAgent {
        uint32_t uid = 0;
        float pos[3] = {}, yaw = 0;
        anim::SeqRef cur, gest;
        float cycle = 0, rate = 1, gcycle = 0;
        bool dead = false, burning = false;
        // v0.66.0 for its voice and the music there; `fallen`: its ragdoll lies here already.
        infected::Mood mood = infected::Mood::Calm;
        bool sees = false, fallen = false, head_shot = false;
        // v1.0.1 a Smoker's tongue: 0 in, 1 on its way, 2 it holds somebody; and its tip.
        uint8_t tongue = 0;
        float tip[3] = {};
    };
    int export_net(NetAgent* out, int max);
    // The appearance of the infected of that number (NetAgent::uid): its model's name, class, variant and body parts.
    void net_look(uint32_t uid, const char** model, uint8_t* cls, uint8_t* variant, uint32_t* body) const;
    void set_puppet(bool on) { puppet_ = on; }
    bool puppet() const { return puppet_; }
    bool puppet_spawn(uint32_t uid, const char* model, uint8_t cls, uint8_t variant, uint32_t body);
    void puppet_apply(const NetAgent* a, int n);  // those not in the list are gone
    // v0.62.5 a host snapshot taken at `t` (the host's seconds), kept; update_puppets shows the
    // host's infected as they were at the time given by set_puppet_time (each snapshot applied
    // when its time comes, the infected between it and the next; net/interp.h).
    void puppet_push(double t, const NetAgent* a, int n);
    void set_puppet_time(double t) { puppet_show_ = t; }
    // v1.0.6 with the looks: another host counts its infected from 1 again, and a number that this Vita knew from the last
    // game brought that one's look with it (a special walked about as a common one).
    void clear_puppet_snaps() { snaps_.clear(), puppet_looks_.clear(); }
    void update_puppets(float dt, const coll::World& world, const rmath::Mat4* vp);
    // v1.0.7 what the host says of survivor `who` (-1 the player, 0.. a bot): the infected with the number `uid` holds it, since
    // `since` seconds (Pin::None: nobody does). Every frame before the player's step; pin_of knows it from then on.
    void puppet_hold(int who, uint32_t uid, infected::Pin pin, float since, held::Pound pound, bool carried);
    // ... it begins to stumble along `dir`, for `left` seconds (staggered).
    void puppet_stumble(int who, const float dir[2], float left);
    // How much longer survivor `who` stumbles, 0 not at all.
    float stagger_left(int who) const { return who >= -1 && who < kMaxOthers ? fmaxf(stagger_t_[who + 1], 0.f) : 0.f; }
    std::function<void(uint32_t uid, float amount, bool headshot, const float from[3], int group, uint8_t round, const blow::Blow* blow)> net_damage;
    std::function<void(const float eye[3], const float fwd[3])> net_shove;
    // v0.63.0 (the hints, the survivors' talk): an infected hurt by survivor `by` (-1 this Vita's,
    // -2 nobody's), or shoved by whoever set_attacker names.
    void (*on_hurt)(uint32_t uid, special::Class cls, int by, float amount, int group, bool died) = nullptr;
    void (*on_shove)(uint32_t uid, special::Class cls, int by) = nullptr;
    // v1.1.0 (the host) the blood of a hit, for the other Vitas.
    std::function<void(const blow::Bleed& b)> on_bleed;
    bool in_acid(int who) const { return who + 1 >= 0 && who + 1 < kSurvivors && surv_acid_t_[who + 1] > 0; }
    // The host: damage from a client's hit (false: no such infected or already dead).
    bool damage_uid(uint32_t uid, float amount, bool headshot, const float from[3], int group);
    // v0.66.0 a joined player's round burst on `uid`, shot from `from`: those within 60 of it stagger ([Ours]).
    // v0.51.2: ready once the skinning program is up, with or without common models (a map
    // whose commons fail still runs its director, specials, shots and glass).
    bool active() const { return ready_; }
    // v0.43: a new map. Loads the common models its population sets use (by the nav mesh's
    // region and place names), heaviest weight first while model slots last. Agents must be
    // cleared first.
    void set_map(const navm::NavMesh& nav);
    // Spawns up to `n` infected in front of the player (feet, view yaw), cycling through the
    // models; returns how many found room.
    int spawn_group(const coll::World& world, const float feet[3], float yaw_deg, int n);
    void clear();
    // v0.66.0 the director's infected, at the places its rules chose (app/spawning.h).
    // [Bin] (server.dll 0x103595c0) a common at `at`, in nav area `area`: a box of 15 to each side and
    // 70 high must be free there, else it comes in from 18 higher. `mob`: it rushes in at once.
    // False: no room, or no more infected can be shown.
    bool place_common(const coll::World& world, const navm::NavMesh& nav, const float at[3], int area, bool mob);
    // A special infected, a Tank or a Witch, facing `yaw_deg`. False: the class has no model.
    bool place_special(special::Class c, const float at[3], float yaw_deg);
    // [Ours] for test rounds (app/play_script.h) alone: the infected placed last has this much health.
    void set_newest_health(float health) { if (agent_count_) agents_[agent_count_ - 1].health = health; }
    uint32_t newest() const { return agent_count_ ? uid_[agent_count_ - 1] : 0; }
    // [Bin] (0x10358b70) room for a hull `half` to each side and `height` high; infected do not count.
    static bool fits(const coll::World& world, const float at[3], float half, float height);
    // [Bin] what takes infected away again out of everyone's sight. A common (0x10400280): one that
    // stands around once it has lived 2 s, or at once while the director allows no wanderers; one that
    // hunts after 30 s, or when it has been stuck for 3 s (0x104129c0). Its area must be out of every
    // survivor's sight, and it farther than `range` from the nearest one or out of their way for a
    // while; its area gets it back. A special infected that fell behind (0x1031d720): farther than
    // `range` from the nearest survivor, or unseen for 5 s and as far behind along the map, dies after
    // half a second.
    struct Removal {
        float range = 2500.f;    // ZombieDiscardRange
        bool wanderers = true;   // the director allows them
    };
    // Returns how many went; `*back`: how many of them the running mob makes up for.
    int discard(float dt, const navm::NavMesh& nav, areas::State* st, const areas::Team& team, const areas::Host& host, const Removal& r,
                int* back);
    // [Bin] NumReservedWanderers: that many wanderers stay until the survivors have passed them.
    void set_reserve(int n) { reserve_ = n; }
    // [Ours] the basic spawner (the fallback when the director is off): a group of up to `n`
    // infected around a nav area reachable from the player, `min_dist`..`max_dist` away and out of
    // sight of the eye. Areas marked EMPTY, PLAYER_START or CHECKPOINT ([Data] nav spawn
    // attributes) are skipped. Returns how many were placed.
    int spawn_away(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height, int n,
                   float min_dist, float max_dist);
    // Infected that died since the last call, up to `max`; `speed`: how fast each was moving.
    struct Death {
        float pos[3];
        special::Class cls;
        float speed;
        uint8_t load = 0;    // v1.0.6 uncommon::Load: what falls from it
        bool punctured = false;  // ... a hazmat suit a bullet went through
    };
    int take_deaths(Death* out, int max);
    // v1.0.6 what the uncommon ones carry this round (game/uncommon.h); and the mall's finale has begun: he may come.
    void set_odds(const uncommon::Odds& o) { odds_ = o; }
    // v1.0.6 what each kind of special infected comes to life as (mutation::Things::zombie, the game's numbers).
    void set_turned(const uint8_t zombie[9]);
    void jimmy_may_come() { jimmy_at_ = clock_ + uncommon::kJimmyFrom + random01() * (uncommon::kJimmyTo - uncommon::kJimmyFrom); }
    // Living infected chasing or attacking within `range` of `feet`.
    bool threat_near(const float feet[3], float range) const;
    int living() const;
    int living_of(special::Class c) const;  // v0.66.0
    int area_of(int i) const { return stay_[i].area; }  // v0.66.0 the nav area agent i stood in last; -1 not known
    // v0.66.0 every living infected for the entity system (up to `max`), and what it did to them: those on
    // something that moves ride it, others are pushed along, crushed, burnt or taken away. `all`: the
    // list the entity system had.
    int bodies(ent::Body* out, int max) const;
    void world_moved(float dt, const coll::World& world, const ent::System& ents, const ent::Body* all, int count, const ent::Effects& fx);
    // The map's inputs to one of them ("!activator"): "Kill" it is gone, "SetHealth", "Ignite".
    void map_input(int entity, const char* input, const char* param);
    // Behaviour and animation for every agent, then skinning matrices for those in view of
    // `vp` (all when null), posed across the CPU cores. `nav` may be null.
    void update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3], float player_eye_height,
                bool player_down = false, const rmath::Mat4* vp = nullptr) {
        begin_update(dt, world, nav, player_feet, player_eye_height, player_down, vp);
        end_update();
    }
    // v1.0.6 The same in two halves. Between them the workers think for the infected and the caller can do something
    // that has nothing to do with them, the entities or the survivors (it draws the world).
    void begin_update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3], float player_eye_height,
                      bool player_down = false, const rmath::Mat4* vp = nullptr);
    void end_update();
    // Optional PVS test for the posing and drawing (the world renderer's box_in_pvs from the
    // camera): an infected outside it is skipped like one outside the frustum. Null = none.
    void set_visibility(bool (*in_pvs)(void* ctx, const float mn[3], const float mx[3]), void* ctx) {
        in_pvs_ = in_pvs;
        pvs_ctx_ = ctx;
    }
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats);
    const CrowdStats& stats() const { return stats_; }
    // Claw hits on the player since the last call: up to `max` attacker positions (feet), and
    // (when `cls` is given) each attacker's class (None: a common; Tank, Witch: theirs).
    int take_hits(float (*from)[3], int max, special::Class* cls = nullptr, uint32_t* uids = nullptr);
    // v1.0.3 whose take_special_damage(who) / take_acid_damage(who) was, once that was more than 0.
    dmg::By damage_by(int who) const { return dmg::By::infected(surv_damage_by_[who + 1]); }
    dmg::By acid_by(int who) const { return dmg::By::infected(surv_acid_by_[who + 1]); }
    // v1.0.3 an infected's feet and how high its eyes are ([Bin] its model's "forward" point). False: it is gone.
    bool eyes_of(uint32_t uid, float at[3]) const;
    // v0.51: 0 Easy .. 3 Expert (the Tank's health and damage, the Witch's anger on Easy).
    void set_difficulty(int d);
    // v1.0.6 `cv(name, usual)`: a convar's value; the Tank's health before the difficulty's share.
    void set_numbers(const std::function<float(const char*, float)>& cv, float tank_health);
    // v0.51: the player's unit view direction (the Witch notices being looked at).
    void set_player_look(const float f[3]) { for (int k = 0; k < 3; ++k) player_look_[k] = f[k]; have_look_ = true; }
    // v0.51.1: the player's flashlight is on ([Bin] the Witch takes it as hostile).
    void set_player_flashlight(bool on) { flashlight_ = on; }
    void set_player_fired_ago(float s) { fired_ago_ = s; }  // v0.51.2: seconds since the player fired
    // v0.65.0 what the infected run into (game/obstacle.h): `obstacle` as infected::Context (asked
    // from the job workers), `blow` gets each agent's blows at it after they have all thought.
    bool (*obstacle)(int model, obst::By by, obst::Obstacle* out) = nullptr;
    void (*blow)(int model, obst::Striker who, int count, const float from[3], uint32_t uid) = nullptr;
    // v0.51.1 [Data] the chapter's special models (missions "TankVariant" ...: "Tank=hulk_l4d1,...");
    // a class not named gets its own model back. Call between maps (with no specials up).
    void set_special_variants(const char* list);
    // v0.51 [Bin] the Tank's hit on a survivor (punch or rock) in co-op: 24 on Easy and Normal, 33
    // on Advanced, 100 on Expert (times the TankHitDamageModifierCoop script value, 1).
    static float tank_damage(int difficulty) {
        static const float k[4] = {24.f, 24.f, 33.f, 100.f};
        return k[difficulty < 0 ? 0 : difficulty > 3 ? 3 : difficulty];
    }
    // v0.51.3 [Bin] info_zombie_spawn's SpawnZombie for a Witch population: one Witch at `feet`
    // facing `yaw_deg`. Her uid, or 0 when she has no model or there is no room.
    uint32_t spawn_witch_at(const float feet[3], float yaw_deg);
    // v0.51.3 [Bin] Witches spawned from now on wander (WitchWander) when the map's worldspawn
    // "timeofday" is 2-4 (morning to dusk) or witch_force_wander is set; otherwise they sit.
    void set_witches_wander(bool w) { witch_wander_ = w; }
    bool witches_wander() const { return witch_wander_; }
    const char* special_model(special::Class c) const { return special_name_[static_cast<int>(c)]; }  // v0.62.8
    // v0.51.3 [Bin] the mission is lost (no survivor standing): every living Tank on the ground
    // plays ACT_TERROR_HULK_VICTORY, or ACT_TERROR_HULK_VICTORY_B when another Tank already
    // plays the first. Returns how many. clear_victory() when the round starts again.
    int mission_lost();
    void clear_victory();
    // StartleZombie: startles that Witch (if still there and alive); and whether she is.
    void startle(uint32_t uid);
    bool startled(uint32_t uid) const;
    // v1.0.6 [Bin] 0x102661a0: his fist on one who is down.
    static float tank_damage_down(int difficulty) { return difficulty >= 3 ? 150.f : 75.f; }
    // v1.0.6 the Tanks' rocks (game/rock.h): those in the air, and one in his hands (`flies` false).
    int rocks() const { return rock_count_; }
    const rock::Rock& rock(int k) const { return rock_[k]; }
    struct RockSeen {
        uint32_t id;
        float pos[3];
        bool trunk, flies;
    };
    int rocks_seen(RockSeen* out, int max);
    // A shot from a to b: the rock it meets (-1: none) and how far along; what it does to it (true: in pieces).
    int trace_rock(const float a[3], const float b[3], float* frac) const;
    bool hurt_rock(uint32_t id, float amount, const float from[3]);
    void puppet_rock(const rock::Rock& r);           // a joined player's: the host's rock flies here too ...
    void puppet_rock_gone(uint32_t id, const float at[3]);  // ... and bursts where it did there
    bool rock_end(uint32_t id, float at[3]) const;          // the host's: where one has burst (false: it just left)
    // What it asks the map: the kind of ground under someone's feet ([Data] "gamematerial"); a shut door this near; and
    // what the rock does to a brush model (true: that is gone, and the rock flies on).
    char (*ground_under)(const float feet[3]) = nullptr;
    int (*door_near)(const float at[3], float range) = nullptr;
    bool (*rock_on)(int model, const float at[3]) = nullptr;
    // Pushes `feet` (a survivor hull of radius `r`) out of the infected's hulls, sideways.
    // Returns true if it moved.
    bool push_out(float feet[3], float r, float height) const;
    int count() const { return agent_count_; }
    const infected::Tuning& tuning() const { return tuning_; }
    // v0.45: the other survivors (the bots). Each infected goes for whichever survivor is
    // nearest ([Obs]), the player or one of these; dead ones are skipped. Call before update.
    struct Other {
        float feet[3] = {0, 0, 0};
        float eye_height = 64.f;
        bool down = false;   // incapacitated
        bool dead = false;
        float vel[3] = {0, 0, 0};  // v0.62.9 units/s, worked out by update()
        float height = 72.f;       // v0.66.1 its hull, and the game's number for who it is (held.h)
        int character = 0;
        bool on_ladder = false, flashlight = false;  // v0.66.6
        float look[3] = {1, 0, 0};
    };
    // v0.66.6 what the commons go by besides the survivors (cmind::Around), before update().
    struct Scene {
        bool panic = false;        // the director's mob comes in waves, or survival runs: all of them are told
        bool daylight = false;     // [Data] worldspawn "timeofday" 2 to 4
        bool ready = true;         // the survivors have been set down
        float fog_end = 0;         // 0: no fog
        const areas::State* areas = nullptr;
        bool player_on_ladder = false;
        lurk::Scene specials;      // v1.0.6
    };
    void set_scene(const Scene& s) { scene_ = s; }
    bpath::Thing (*thing)(int model) = nullptr;  // beside `obstacle`: what their legs make of it
    // Survivor `slot` (0 the player, 1 + k bot k) made a sound; `shot`: it was a gun's.
    void survivor_sound(int slot, bool shot = false) {
        if (slot < 0 || slot >= kSurvivors) return;
        heard_ |= static_cast<uint8_t>(1u << slot);
        if (shot) shot_ago_[slot] = 0;
    }
    void set_player_body(int character, float height) { player_character_ = character, player_height_ = height; }  // v0.66.1
    void set_player_feet(const float at[3]) { memcpy(last_player_, at, sizeof last_player_); }  // v0.66.2 a client (update() does it)
    // v1.1.0 The infected that players are (app/play_infected.h). `slot`: their place in the lobby. It must have been placed;
    // from then on it does what set_drive says, and nothing takes it away but its death.
    bool give(uint32_t uid, int slot);
    void take_back(int slot);  // the game's own again (their player left, or the Tank slipped away)
    void set_drive(int slot, const infected::Drive& d) { if (slot >= 0 && slot < 4) drive_[slot] = d; }
    const infected::Agent* driven(int slot, uint32_t* uid = nullptr) const;
    void set_unseen(uint32_t uid) { unseen_ = uid; }  // this player's own body, in their own eyes (0: none)
    static float claw_damage(special::Class c);       // [Est] what a player's claws do
    static constexpr int kMaxOthers = 4;  // v1.1.0 (SurvivorBots::kMax)
    // `player_dead`: the player is not a target (a dead player's body is left alone).
    void set_others(const Other* o, int n, bool player_dead);
    // Claw hits on other survivor `k` since the last call (attacker feet in `from`, up to `max`).
    int take_other_hits(int k, float (*from)[3], int max, special::Class* cls = nullptr, uint32_t* uids = nullptr);

    // Task 18/19: weapons. The first living infected whose hitboxes ([SDK] studiohdr hitbox
    // set 0, posed with this frame's bones) the segment a->b crosses: its index, `frac` along
    // the segment and the hit group ([SDK] 1 = head); -1 if none. Only infected posed this
    // frame (in view) can be hit; the shots go forward from the eye, so those are the ones.
    // `skip`: agents to ignore (already hit by this bullet).
    int trace(const float a[3], const float b[3], float* frac, int* group, const int* skip = nullptr, int nskip = 0,
              int* hitbox = nullptr) const;
    // Damages infected `i` (see infected::damage; `group` the hitbox group hit); true if it died.
    bool damage(int i, float amount, bool headshot, const float from[3], int group = 0, bool short_pain = true, uint32_t by_infected = 0);
    // v1.0.6 what a round of `gun` takes from infected `i` where `amount` is its damage there (uncommon::round_takes).
    float round_takes(int i, float amount, bool head, const weapon::Script& gun, bool realism) const;
    // v0.65.0 the agent's footstep events since the last call (1 left, 2 right).
    uint8_t take_steps(int i) {
        if (i < 0 || i >= agent_count_) return 0;
        const uint8_t s = agents_[i].steps;
        agents_[i].steps = 0;
        return s;
    }
    // v0.59.1: the agent's sounds were played (infected::consume_sounds).
    void consume_sounds(int i, bool voice_busy) {
        if (i >= 0 && i < agent_count_) infected::consume_sounds(&agents_[i], voice_busy);
    }
    // v0.50.2: an explosion killed infected i: [Bin] one of its list's explosion wounds.
    void blast_wound(int i, const float from[3]);
    // Task 19b: corpses simulating (awake ragdolls) and lying still.
    int ragdolls_awake() const { return rag_awake_; }
    int ragdolls() const { return rag_count_; }
    // Shoves every living infected within `range` of `eye` and inside the cone of `fwd`
    // (cosine `cone_cos`); returns how many.
    int shove(const float eye[3], const float fwd[3], float range, float cone_cos);
    void shoved_too_often(int i, const float from[3]);  // v1.0.6
    // v0.44: a melee swing: `damage` to every infected within `range` (plus their hull) inside the
    // cone, at most `max_hits`. Returns how many died.
    // `damage` < 0: a melee weapon's swing ([Bin] the game's melee damage per victim: below).
    // v1.1.0 only the chainsaw's: a weapon that is swung has the next.
    int melee(const float eye[3], const float fwd[3], float range, float cone_cos, float damage, int max_hits, int* hit_count);
    // v1.1.0 a frame of a melee weapon's swing (game/melee_swing.h) from `eye`, looking along `pitch` and `yaw` (degrees).
    struct Swung {
        int met = 0, killed = 0;
        bool world = false;              // it met a wall
        float at[3] = {0, 0, 0};         // ... there
        float normal[3] = {0, 0, 0};
        int model = -1;                  // ... of this brush model
    };
    void swing(swing::Swing* s, float dt, const float eye[3], float pitch, float yaw, uint8_t flags, const float force_dir[3],
               const coll::World& world, Swung* out);
    // v0.44: where a live pipe bomb is (null: none; every common forgets it). Commons that heard
    // it (hear_lure) run to it and claw at it instead of the survivor.
    void set_lure(const float* pos);
    // v0.44.1: a pipe bomb's beep at `pos`: [Data] PipeBomb.TimerBeep's GameData Reaction
    // "SeekAndDestroy"; [Bin] such a sound is heard within z_force_attack_from_sound_range
    // (`range`), and the hearer goes after the sound's source. Returns how many heard it.
    int hear_lure(const float pos[3], float range);
    // v0.44.1: a noise that draws every living common within `range` of `src` (the chainsaw:
    // [Bin] chainsaw_attract_distance). Returns how many.
    int alert_within(const float src[3], float range, int slot = 0);  // v0.66.6 [Bin] they go for the one who saws
    // v0.44: a bile jar's splash: the commons within `radius` are covered for `seconds`; while
    // any are, the commons within `range` of them attack them instead of the survivor.
    int bile(const float pos[3], float radius, float seconds, float range);
    // v0.44: fire: commons whose feet are within `radius` of `pos` catch fire. Returns how many.
    int ignite(const float pos[3], float radius, float seconds);
    int ignite_in(const fire::Inferno& f, float seconds);  // v0.65.0 those a fire touches
    // An explosion (game/blast.h has its rules). v0.65.0 [Bin] Infected::OnTakeDamage 0x10405e80: a common
    // that takes more than a quarter of `amount` dies. Returns kills.
    struct Blast {
        float at[3] = {0, 0, 0};
        float radius = 400.f, amount = 25.f;
        bool by_survivor = true;       // whose bomb it is: the map's makes nobody stumble
        bool launcher = false;         // [Bin] a grenade launcher's: any of it kills a common, a Tank takes three times it
        bool spare_commons = false;    // the commons and the Witch take none of it ([Bin] env_explosion's "ignoredClass")
        bool spare_specials = false;   // the special infected
        bool round = false;            // v1.1.0 an explosive round's
        uint32_t spare = 0;            // whom the round itself hit (its uid)
    };
    int explode(const Blast& b, const coll::World& world);
    // v0.66.0 the map's own infected (info_zombie_spawn, commentary_zombie_spawner): one with the body `model`
    // ("tank", "hunter", "common_male_ceda"), or one of population set `set`, at `at` facing `yaw_deg`. It does
    // not wander: it rushes in at once ([Bin] 0x1029bd80 sets m_mobRush). Its uid, 0 if it has no model here.
    uint32_t spawn_named(const char* model, const float at[3], float yaw_deg);
    uint32_t spawn_from(const char* set, const float at[3], float yaw_deg);
    special::Class class_of_uid(uint32_t uid) const;
    bool alive_uid(uint32_t uid) const;
    // Population sets and bodies the map's entities ask for, besides those of its places: for set_map.
    void set_map_wants(std::vector<std::string> sets, std::vector<std::string> models) {
        want_sets_ = std::move(sets);
        want_models_ = std::move(models);
    }
    // v0.66.0 a rock like a Tank's, thrown by the map (env_rock_launcher): at `to`, or along `dir` without one
    // ([Bin] 0x1036a300). `damage` 0: a Tank's.
    void throw_rock(const float from[3], const float* to, const float dir[3], float damage);
    // v0.66.0 spit pools that touch the box go away; how many.
    int clear_spit(const float mins[3], const float maxs[3]);
    // v0.66.0 survivor `who` (-1 the player, k bot k) stumbles away from `from`.
    void stagger_survivor(int who, const float from[3]) { if (who >= -1 && who < kMaxOthers) stagger(who + 1, from); }
    int take_ignited() { const int n = ignited_; ignited_ = 0; return n; }
    // v0.66.0 a common that runs on fire (it is dead already).
    bool runs_on_fire(int i) const {
        const infected::Agent& a = agents_[i];
        return a.state == infected::State::Dead && !rag_on_[i] && (a.burn_run > 0 || (puppet_ && a.burning && a.death_clip));
    }
    // Burning or biled commons' feet, for their effects (at most `max`).
    int burning(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    int biled(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    // A gunshot at `src`: calm agents that hear it react (infected::hear_noise). Returns how many.
    int hear_noise(const coll::World& world, const float src[3]);
    // v0.66.0 what infected `i` is about, and whether it sees the survivor it is after.
    infected::Mood mood(int i) const { return mood_[i]; }
    bool sees(int i) const { return sees_[i]; }
    const infected::Agent& agent(int i) const { return agents_[i]; }
    // v1.0.6 for the outlines through walls (team_glow.h): agent i stands in a jar's bile; its body as posed for this
    // picture (null: it is not); and those that are to be posed from now on though nothing of them can be seen.
    bool in_bile(int i) const { return biled_left_[i] > 0; }
    const render::CharacterModel* posed_body(int i, const float** skin) const;
    // v1.1.0 The ghosts of the other infected players: drawn, nothing more. They are no agents, so nothing meets, hears or
    // counts them. Each frame: where they are.
    static constexpr int kGhosts = 3;
    struct Ghost {
        int slot = 0;  // whose
        special::Class cls = special::Class::None;
        infected::Drive d;
    };
    void show_ghosts(float dt, const Ghost* g, int n, const rmath::Mat4* vp);
    int ghosts() const { return kGhosts; }
    int ghost_slot(int k) const { return shade_[k].on ? shade_[k].slot : -1; }
    const float* ghost_pos(int k) const { return shade_[k].a.pos; }
    const render::CharacterModel* ghost_body(int k, const float** skin) const;
    void show_through(const int* agents, int n) {
        through_n_ = 0;
        for (int k = 0; k < n && k < 8; ++k)
            if (agents[k] >= 0) through_[through_n_++] = uid_[agents[k]];
    }
    int kills() const { return kills_; }
    // v0.50.1: kills this chapter by survivor (-1 the player, 0.. the bots), for the report.
    // v0.60.0: also kills by class, melee kills, shots and hits (for accuracy) and the damage
    // done to Tanks and Witches, for the stats screens (game/campaign_stats.h).
    struct Tally {
        int commons = 0, specials = 0, headshots = 0;
        int killed[special::kClassCount] = {};
        int melee = 0, shots = 0, hits = 0, hit_headshots = 0;
        float tank_damage = 0, witch_damage = 0;
    };
    // v0.60.0: a bullet (one pellet) fired by `who` (-1 the player, 0.. a bot).
    void note_shot(int who) {
        if (who >= -1 && who + 1 < kTallies) ++tally_[who + 1].shots;
    }
    static constexpr int kTallies = 5;
    const Tally& tally(int who) const { return tally_[(who + 1) < 0 ? 0 : (who + 1) >= kTallies ? kTallies - 1 : who + 1]; }
    void reset_tallies() {
        for (Tally& t : tally_) t = Tally();
    }
    // Who the damage calls that follow come from: -1 the player, 0.. a bot, -2 nobody known
    // (fire, explosions). Reset to -2 by take_protects().
    // v0.66.0 what the next damage() comes from, until set to 0 again: a shotgun's pellets, a round that burns
    // or one that bursts.
    enum Round : uint8_t { kBuckshot = 1, kFireRound = 2, kBlastRound = 4, kBurst = 8 };  // v1.1.0 kBurst: no hit, a burst (net::HitMsg)
    void set_round(uint8_t round) { round_ = round; }
    // v1.1.0 what struck, for the blood and the wound (game/blow.h), until set to null again; it has to live that long.
    void set_blow(const blow::Blow* b) { blow_ = b; }
    // ... and the blood of all hits since the last call, up to `max`, to be drawn.
    int take_bleeds(blow::Bleed* out, int max);
    // ... a joined Vita's: what the host says of a hit. False: no such infected here.
    bool puppet_bleed(const blow::Bleed& b);
    // ... which of i's hitboxes a ray meets first (-1: none, or it has no pose), and where.
    int hitbox_on(int i, const float from[3], const float dir[3], float reach, float at[3]) const;
    bool has(uint32_t uid) const { return by_uid(uid) >= 0; }
    bool muddy(uint32_t uid) const {  // a mud man
        const int i = by_uid(uid);
        return i >= 0 && agents_[i].cls == special::Class::None && (agents_[i].mind.traits & uncommon::kMudman);
    }
    // v1.0.6 a mutation's (game/mutation.h): only a hit in the head hurts a common; who is as good as covered in bile
    // (by survivor, -1 the player); no Charger goes for `who` for so many seconds.
    void set_headshots_only(bool on) { headshots_only_ = on; }
    bool headshots_only() const { return headshots_only_; }
    void set_marked(int who, bool on) { marked_[who + 1] = on; }
    void spare(int who, float seconds) { spared_[who + 1] = seconds; }
    void set_attacker(int who) { attacker_ = who; }
    int attacker() const { return attacker_; }  // v0.62.0
    // [Obs] "%s1 protected %s2" (L4D_OnAwardProtector): an infected killed while attacking a
    // survivor other than its killer. Since the last call: killer and protected survivor (-1 the
    // player, 0.. a bot), up to `max`.
    struct Protect {
        int by, saved;
    };
    int take_protects(Protect* out, int max);
    // Task 26: "female" for the common_female models, else "male" ([Data] the model names;
    // the game's "$gender" sound scripts).
    const char* gender(int i) const { return female_[agents_[i].model] ? "female" : "male"; }
    // Idle, shamble, sit, lie / react, chase, landing, climbing.
    int calm() const { return stats_.by_state[0] + stats_.by_state[2] + stats_.by_state[3] + stats_.by_state[4]; }
    int chasing() const { return stats_.by_state[5] + stats_.by_state[6] + stats_.by_state[9] + stats_.by_state[10]; }

    // ---- v0.50 special infected ----
    // Survivor slots: 0 the player, k + 1 bot k (the `who` elsewhere is slot - 1).
    static constexpr int kSurvivors = 1 + kMaxOthers;
    bool has_special(special::Class c) const { return special_model_[static_cast<int>(c)] >= 0; }
    // Living specials by class.
    void specials_alive(int out[special::kClassCount]) const;
    // Specials killed since the last call: their class and killer (-1 the player, 0.. a bot,
    // -2 unknown), up to `max`.
    struct SpecialKill {
        special::Class cls;
        int by;
    };
    int take_special_kills(SpecialKill* out, int max);
    // What holds survivor `who` (-1 the player, 0.. a bot), if anything.
    struct PinInfo {
        special::Class cls = special::Class::None;
        infected::Pin pin = infected::Pin::None;
        int agent = -1;          // the special's index (bots shoot or shove it)
        float at[3] = {0, 0, 0}; // the special's feet
        float dir[2] = {0, 0};   // Tongue: towards the Smoker; Ride: where the Jockey steers
        float speed = 0;         // Tongue / Ride: how fast the survivor is moved
        float least = 1.f;       // v0.65.0 Ride: at least this share of its own speed
        // v0.66.1 the pair ([Bin] held.h): for how long, which way the held one's body faces, and the
        // special's clip, with which the held one's keeps step: where it is, and its cycles a second.
        float since = 0, yaw = 0, cycle = 0, rate = 0;
        held::Pound pound = held::Pound::Down;
        bool carried = false;    // Slam: it had carried it before
    };
    bool pin_of(int who, PinInfo* out) const;  // `out` may be null
    // v0.66.1 a Charger that has the player takes its step before the player does: they move as one.
    // Before the player's step, once a frame; update() then leaves it out.
    void lead(float dt, const coll::World& world, const navm::NavMesh* nav);
    // v0.66.1 what a Charger did to survivor `who` since the last call, besides holding it.
    struct Knock {
        enum Kind : uint8_t { None, Thrown, Slammed, Rock } kind = None;  // Rock v1.0.6: a Tank's hit it
        bool wall = false;             // Slammed against a wall, not on the ground
        float dir[3] = {0, 0, 0};      // Thrown: which way (unit length), and how hard
        float force = 0;
        float yaw = 0;                 // Slammed: the way its body lies, if it was carried
        bool carried = false;
        float damage = 0;
        uint32_t type = 0;             // dmg::Type
        float from[3] = {0, 0, 0};
        uint32_t uid = 0;              // v1.0.3 the Charger's
    };
    // Once each; it counts until the next lead().
    bool take_knock(int who, Knock* out);
    // v0.65.0 [Bin] survivor `who` caught hold of an edge: a tongue lets go of it and a Jockey is
    // thrown off (0x10320830).
    void let_go_of(int who);
    // v0.50: survivor `who` (-1 the player, k bot k) stumbles, pushed along `dir` (horizontal, unit length):
    // no control. False when not. (v0.66.1 its clip moves it: SurvivorBots::stumble.)
    bool staggered(int who, float dir[2]) const {
        const int sl = who + 1;
        if (sl < 0 || sl >= kSurvivors || stagger_t_[sl] <= 0) return false;
        dir[0] = stagger_dir_[sl][0];
        dir[1] = stagger_dir_[sl][1];
        return true;
    }
    void end_stagger(int who) { if (who >= -1 && who < kMaxOthers) stagger_t_[who + 1] = 0; }  // v0.66.1
    // Damage from specials (pins, spit, charge impacts) on survivor `who` since the last call.
    float take_special_damage(int who);
    float take_acid_damage(int who);  // v0.66.1 what the acid it stands in dealt in this step (dmg::kAcid)
    // v0.66.6 a common on its way to somebody covered in bile ran survivor `who` (-1 the player) aside since the last
    // call: the push for player::run_aside.
    bool take_run_aside(int who, float push[3]);
    // Seconds survivor `who` stays covered in a Boomer's bile (0: not).
    float bile_left(int who) const { return surv_bile_[who + 1]; }
    void put_bile(int who) { cover(who + 1); }  // v0.66.0 the test script's
    // Survivors newly vomited on since the last call, up to kSurvivors, and for each how many
    // infected within 1500 heard of it ([Bin] a mob makes up for the rest).
    int take_vomited(int told[kSurvivors]) {
        const int n = vomited_;
        for (int k = 0; k < n; ++k) told[k] = told_[k];
        vomited_ = 0;
        return n;
    }
    // v0.66.0 the last survivor covered in bile, while it lasts (a slot; -1 none).
    int last_biled() const { return last_biled_ >= 0 && surv_bile_[last_biled_] > 0 ? last_biled_ : -1; }
    // v0.66.0 [Bin] living Tanks that are not calm.
    int tanks_awake() const;
    // The Smokers' tongues that are out, up to `max`: from the mouth ([Bin] client.dll 0x1028eef2: the
    // "smoker_mouth" attachment) to the tip; whom it holds (-1 the player, 0.. a bot; -2 nobody yet).
    struct Tongue {
        uint32_t id;
        float from[3], to[3];
        int who;
    };
    int tongues(Tongue* out, int max);
    // Spit in flight and acid on the ground (centres), for their effects.
    int spit_blobs(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    int acid_pools(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    // v0.66.2 pool k of acid_pools: its pieces.
    int acid_count() const { return acid_count_; }
    const fire::Inferno& acid(int k, uint32_t* id) const { return *id = acid_[k].id, acid_[k].pieces; }
    int spit_count() const { return spit_count_; }
    const spit::Blob& spit(int k) const { return spit_[k]; }
    // A client: what the host says of them (net::SpitMsg). They fly on and grow old here, and hurt nobody.
    void puppet_spit(const spit::Blob& b);
    void puppet_spit_gone(uint32_t id);
    void puppet_pool(uint32_t id, float age, const float (*at)[3], int n);
    // Whether something at `at` stands within `pad` of what the acid reaches (the bots keep out of it).
    bool near_acid(const float at[3], float pad) const;
    // Where spit bounced off something since the last call.
    int take_bounces(float (*out)[3], int max);
    // [Bin] outside survival and scavenge, once a survivor has left the start: acid stays small in a saferoom.
    void set_small_acid(bool in_saferooms) { small_acid_ = in_saferooms; }
    // One-off effects the specials set off since the last call ([Data] particles/*_fx.pcf names).
    struct FxEvent {
        const char* name;   // null: none, only `thud`
        float pos[3];
        float yaw;
        // v1.0.6 a clip's own: how the point it is at lies (else by `yaw`), and whom and which point it goes along with.
        bool turned = false;
        float axis[3][3] = {};
        uint32_t uid = 0;
        int point = -1;
        bool thud = false;  // a Tank's rock met something
        bool on_body = false;  // v1.1.0 it stays with the dead as well (a wound's)
    };
    int take_fx(FxEvent* out, int max);
    // v1.0.6 where a point of its model is now (false: it is gone, or not to be seen).
    bool point_on(uint32_t uid, int point, float at[3], float axis[3][3], bool on_body = false);
    // v1.0.1 Effects that go with a piece of a burst Boomer, or with his legs: which, and where it is now.
    struct Trailing {
        uint32_t id;
        const char* name;
        float pos[3];
    };
    int trailing(Trailing* out, int max) const;

private:
    int lib_index(const char* name);
    // v0.51.2: frees the libraries no loaded model binds (their slots are reused by name).
    void release_unused_libs();
    int load_model(const char* name, int slot = -1);  // index, or -1 (slot -1: the next common slot)
    int special_model_[special::kClassCount] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
    int she_boomer_ = -1;                    // v1.0.6 her model
    bool she_comes_ = false;                 // ... and whether the mission has her
    char special_name_[special::kClassCount][32] = {};  // v0.51.1 the model in each special's slot
    bool flashlight_ = false;
    float fired_ago_ = 1e9f;
    int surv_slot_pinned_[kSurvivors] = {};  // agent uid holding each survivor (0 none), last step
    float surv_bile_[kSurvivors] = {};
    float spared_[kSurvivors] = {};   // v1.0.6
    bool marked_[kSurvivors] = {};
    bool headshots_only_ = false;
    float surv_damage_[kSurvivors] = {};
    uint32_t surv_damage_by_[kSurvivors] = {}, surv_acid_by_[kSurvivors] = {};  // v1.0.3 uids
    float stagger_t_[kSurvivors] = {}, stagger_dir_[kSurvivors][2] = {};
    void stagger(int sl, const float from[3]);
    // v0.66.1 the team as a charge sees it; the Charger that took its step already (its uid, 0 none).
    infected::Context::Body team_[kSurvivors];
    void line_up(infected::Context* ctx);
    // v0.66.6 the commons' share of a frame: what is round them, and what they did.
    void gather(const coll::World& world, const navm::NavMesh* nav, float dt, infected::Context* ctx);
    void hand_over(int i);
    int by_uid(uint32_t uid) const;
    void look_up_eyes(int i);  // [Bin] by its model's "forward" point (cmind::set_eyes)
    int16_t forward_[kMaxModels];              // that point of each model, -1: it has none
    int16_t mouth_[kMaxModels];                // v1.0.1 the Smoker's "smoker_mouth", -1: it has none
    bool tongue_of(int i, Tongue* out);        // agent i's, when it is out (not a puppet's)
    void mouth_of(int i, float out[3]);
    Scene scene_;
    cmind::Around around_;
    cmind::Other near_[cmind::kMaxOthers];
    bpath::World way_;
    std::vector<uint8_t> in_area_;            // how many of them are in each area
    uint8_t heard_ = 0;                       // the survivors who made a sound since the last frame
    float ran_for_[kSurvivors] = {};
    float hurt_ago_[kSurvivors] = {1e9f, 1e9f, 1e9f, 1e9f, 1e9f};  // v1.0.6 seconds since an infected hurt them
    int seen_turn_ = 0;                                      // whose being seen was last looked at
    float shot_ago_[kSurvivors] = {1e9f, 1e9f, 1e9f, 1e9f, 1e9f};
    float puddle_[3] = {0, 0, 0}, puddle_left_ = 0, puddle_in_ = 0;  // a jar's bile on the floor
    bool club_ = false;                       // the blow is a club's or a hand's
    bool player_down_ = false;
    float player_height_ = 72.f, player_eye_ = 64.f;
    int player_character_ = 0;
    uint32_t led_ = 0;
    Knock knock_[kSurvivors];
    void settle_charge(int i);
    void hit_by_charge(infected::Agent& a, uint32_t uid);
    float surv_acid_t_[kSurvivors] = {};
    float surv_acid_[kSurvivors] = {};  // v0.66.1
    cmind::Mind::Push run_aside_[kSurvivors];  // v0.66.6 (slot: whom, -1 nobody)
    int vomited_ = 0, told_[kSurvivors] = {}, last_biled_ = -1;
    void cover(int slot);  // a Boomer's bile gets on it
    SpecialKill special_kills_[16];
    int special_kill_count_ = 0;
    FxEvent fx_[16];
    int fx_count_ = 0;
    void add_fx(const char* name, const float pos[3], float yaw) {
        if (fx_count_ == 16) return;
        FxEvent& e = fx_[fx_count_++] = FxEvent();
        e.name = name;
        memcpy(e.pos, pos, sizeof e.pos);
        e.yaw = yaw;
    }
    std::set<std::string> fx_names_;  // v1.0.6 the clips' effects by name, kept
    void take_clip_fx(int i);
    void where(int i, int point, float w[12]);  // agent i's, by its pose now
    spit::Blob spit_[8];
    int blob_part_ = -2;  // v0.66.2 the Part with its model (as rock_part_)
    float bounce_[8][3];
    int bounce_count_ = 0;
    // v0.51 the Tank's rocks (v1.0.6 infected_rocks.cpp).
    static constexpr int kMaxRocks = 10;  // v0.66.0 c7m3's end throws six
    rock::Rock rock_[kMaxRocks];
    int rock_count_ = 0;
    int rock_part_[2] = {-2, -2};  // the Parts with their models (-2 not loaded yet, -1 none)
    int rock_part(rock::Kind k);
    int16_t hands_[kMaxModels];    // the point of each model he holds it at ("debris"), -1: it has none
    struct RockEnd {
        uint32_t id = 0;
        float at[3] = {0, 0, 0};
    };
    RockEnd rock_end_[kMaxRocks];
    int rock_end_next_ = 0;
    rock::Kind held_kind(int i);   // which one he has torn out
    void rock_through_infected(rock::Rock& r, const float from[3]);
    void thud(const float at[3]);
    void let_go_of_rock(int i, const coll::World& world);
    void step_rocks(float dt, const coll::World& world);
    void burst_rock(int k);
    void draw_held_rock(int i, render::CharacterDrawStats* stats);
    void draw_rocks(render::CharacterDrawStats* stats);
    int difficulty_ = 1;
    float player_look_[3] = {1, 0, 0};
    bool have_look_ = false;
    int spit_count_ = 0;
    struct Acid {
        fire::Inferno pieces;  // v0.66.2
        uint32_t id = 0;
        uint32_t by = 0;       // v1.0.3 the Spitter's uid
    };
    Acid acid_[8];
    int acid_count_ = 0;
    uint32_t next_acid_ = 1;
    bool small_acid_ = false;
    void pour(const float at[3], const float normal[3], int most, fire::MapGround* g, uint32_t by);
    void step_spit(float dt, const coll::World& world);
    static float body_in_way(void* self, const float a[3], const float b[3], float feet[3]);
    const navm::NavMesh* nav_now_ = nullptr;  // the last update's
    float dying_at_[8][3];
    uint32_t dying_by_[8];  // v1.0.3
    int dying_count_ = 0;  // Spitters that died since the last step: they leave a little acid
    void survivor_feet(int slot, float out[3]) const;
    bool survivor_alive(int slot) const;
    void specials_step(float dt, const coll::World& world);  // pins, vomit, spit, impacts (main thread)
    int model_for(int set);            // a model of population set `set` (-1: round robin)
    int set_at(const navm::NavMesh& nav, int area, bool mob) const;
    population::Table population_;
    bool have_population_ = false;
    int region_set_ = -1;
    std::vector<std::string> want_sets_, want_models_;  // v0.66.0
    render::TexFilter filter_ = render::TexFilter::Bilinear;
    void remove(int i);
    static void pose_job(void* self, int index, int worker);

    const char* data_dir_ = nullptr;
    render::CharacterRenderer renderer_;
    render::CharacterModel models_[kMaxModels];
    anim::Rig rigs_[kMaxModels];
    int model_count_ = 0;
    bool ready_ = false;
    bool female_[kMaxModels] = {};
    // v0.50.2: wounds and gibs (game/cutouts.h). The lists by file; each common model's list
    // (-1 none); the wound and gib models (loaded per map for the lists in use) and, per body
    // model, each one's rebind to that body's bones (12 floats per bone; empty until needed).
    std::vector<cutout::Cutout> cut_lists_[cutout::kListCount];
    int cut_list_[kMaxModels];
    struct Part {
        std::string name;
        render::CharacterModel m;
        bool tried = false;
        std::vector<float> rebind[kMaxModels];
        float ref[ragdoll::kMaxBodies][4];  // v1.0.1 its ragdoll's joints (ragdoll::bind_reference)
        bool rag_ok = false;
    };
    std::vector<Part*> parts_;
    int part(const char* name);  // loads on first use; -1 when missing
    const std::vector<float>* rebind(int part, int body_model);
    void part_skin(int p, int body_model, const float* body_skin, float* out);
    // The oldest gib goes first. v0.67.0 as many as bodies, as on the console (game/body_limit.h; until now the PC's
    // cl_ragdoll_maxcount_gib 30).
    static constexpr int kMaxGibs = bodies::kMost;
    struct Gib {
        int part = -1;
        float skin[16 * 12];  // [Ours] gibs of at most 16 bones
        float pivot[3], pos[3], vel[3], axis[3], angle, spin;
        bool resting = false;
    };
    Gib gibs_[kMaxGibs];
    int gib_count_ = 0, gib_next_ = 0;
    uint32_t cut_rng_ = 0x51ed270bu;
    void wound_flies(int i, int w, const blow::Bleed& b);  // v1.1.0
    // `gib`: how fast its piece flies off, null: along `dir`.
    void apply_wound(int i, int w, const float at[3], const float dir[3], const float* gib = nullptr);
    void step_gibs(float dt, const coll::World& world);
    void ready_parts(float dt);  // v1.1.0 what a Boomer or a Tank that lives will need
    float ready_in_ = 0;
    void draw_wounds_and_gibs(const rmath::Mat4& vp, render::CharacterDrawStats* stats);
    // v1.0.1 What a Boomer leaves when he bursts: his legs fall in his place (rag_ with the model legs_ says),
    // and his head, an arm and three chunks fly off, small ragdolls of their own. The oldest five go first.
    int16_t legs_[kMaxAgents];
    struct Piece {
        int part = -1;
        uint32_t id = 0;
        ragdoll::Ragdoll rag;
    };
    static constexpr int kMaxPieces = 10;
    Piece pieces_[kMaxPieces];
    int piece_next_ = 0;
    uint32_t next_piece_ = 1;
    bool burst(int i, const vchrfmt::VchrView& body, const float* prev, const float* now, float back);
    const render::CharacterModel& body_model(int i) const { return legs_[i] >= 0 ? parts_[static_cast<size_t>(legs_[i])]->m : models_[agents_[i].model]; }
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    void read_ahead(int model);  // v1.0.1 what this model can show, before it is needed
    infected::Tuning tuning_;
    infected::Agent agents_[kMaxAgents];
    float skin_[kMaxAgents][render::kMaxSkinBones * 12] = {};
    float cube_[kMaxAgents][6][3] = {};  // v1.0.6 the light on it, worked out with its pose
    bool visible_[kMaxAgents] = {};
    struct Shade {
        bool on = false, seen = false;
        int slot = -1, model = -1;
        infected::Agent a;
        float cube[6][3] = {};
        float skin[render::kMaxSkinBones * 12] = {};
    } shade_[kGhosts];
    Death death_[32];
    int deaths_n_ = 0;
    void note_death(int i, bool shot = false);
    uncommon::Odds odds_;             // v1.0.6
    special::Class turned_[special::kClassCount] = {};  // None: itself
    uint8_t load_[kMaxAgents] = {};
    double fallen_from_ = 0, jimmy_at_ = -1;  // by clock_: the next fallen survivor may come; Jimmy Gibbs may
    bool (*in_pvs_)(void*, const float*, const float*) = nullptr;
    uint32_t through_[8] = {};  // v1.0.6 show_through()
    int through_n_ = 0;
    bool shows_through(int i) const {
        for (int k = 0; k < through_n_; ++k)
            if (through_[k] == uid_[i]) return true;
        return false;
    }
    void* pvs_ctx_ = nullptr;
    int posing_[kMaxAgents] = {};          // this frame's visible agents
    plat::Jobs jobs_;
    bool benched_ = false;  // v0.49: the CPU3 posing benchmark has run
    bool simd_benched_ = false;  // v0.63.3: NEON against scalar posing, once
    anim::PoseScratch scratch_[plat::Jobs::kMaxWorkers];
    anim::Pose pose_[plat::Jobs::kMaxWorkers];
    int agent_count_ = 0;
    int next_model_ = 0;
    uint32_t seed_ = 0x2545f491u;
    float last_player_[3] = {0, 0, 0};  // for the player's velocity (hearing)
    bool have_last_player_ = false;
    float player_vel_[3] = {0, 0, 0};
    CrowdStats stats_;
    int kills_ = 0;
    Tally tally_[kTallies];
    // Task 19b: ragdolls. Per model, the joints' reference rotations (its bind pose).
    float rag_ref_[kMaxModels][ragdoll::kMaxBodies][4] = {};
    bool rag_ok_[kMaxModels] = {};
    ragdoll::Ragdoll rag_[kMaxAgents];
    jiggle::Body swing_[kMaxAgents];  // v1.1.0 the hair, the bellies, the ties
    uint32_t swing_uid_[kMaxAgents] = {};  // whose
    bool rag_on_[kMaxAgents] = {};
    uint32_t died_at_[kMaxAgents] = {};  // order of death (oldest corpse retired first)
    // v0.67.0 (game/body_limit.h) below 1: a body that fades out.
    float body_left_[kMaxAgents] = {};
    bodies::Rate body_rate_;
    void trim_bodies(float dt, const rmath::Mat4* vp);
    // v0.66.0 what the rules of removal go by.
    struct Stay {
        int area = -1;                   // the nav area it stands in, or stood in last
        float alive = 0;                 // for so long
        float open = 1e9f, near = 1e9f;  // since its area had a survivor's in sight, since it was in one's active set
        float behind = 0;                // a special infected left behind, for so long
        bool reserved = false;           // one of NumReservedWanderers
        float look_in = 0;               // [Ours] looked for by the survivors' eyes five times a second
        uint8_t told = 0;                // a special: the last lurk::Act a test build has logged
    };
    Stay stay_[kMaxAgents];
    int area_turn_ = 0, reserve_ = 0;
    bool ruled_ = false;                 // discard() looks after them (else [Ours] gone beyond 3000)
    infected::Agent* new_agent(int model, const float spot[3], float yaw_deg, uint32_t seed);  // null: no room for more
    // v0.44: throwables and fire.
    float burn_left_[kMaxAgents] = {};   // > 0: burning (seconds)
    bool set_alight(int i, float seconds);  // v0.66.0 true: it burns from now on
    bool alight_ = false;                // damage() is told of a death by fire
    infected::Mood mood_[kMaxAgents] = {};  // v0.66.0 (a client: the host's)
    bool sees_[kMaxAgents] = {};
    int look_next_ = 0;                  // whose sight is tested next
    float look_owed_ = 0;
    void look_for_victims(float dt, const coll::World& world);
    float biled_left_[kMaxAgents] = {};  // > 0: covered in bile (seconds)
    bool lured_[kMaxAgents] = {};
    Other others_[kMaxOthers];
    float others_last_[kMaxOthers][3] = {};  // v0.62.9 their feet at the last update
    int others_seen_ = 0;
    int other_count_ = 0;
    bool player_dead_ = false;
    struct OtherHit {
        int who;
        float from[3];
        special::Class cls;
        uint32_t uid;
    };
    OtherHit other_hits_[64];
    int other_hit_count_ = 0;
    bool lure_heard_[kMaxAgents] = {};
    bool witch_wander_ = false;  // v0.51.3
    uint32_t uid_[kMaxAgents] = {};      // v0.45: stable id per infected (effects follow it)
    uint32_t next_uid_ = 1;   // heard the pipe bomb's beep
    bool lure_on_ = false;
    float lure_pos_[3] = {0, 0, 0};
    float bile_range_ = 0;
    int ignited_ = 0;                    // set on fire since the last take_ignited()
    uint32_t deaths_ = 0;
    int rag_awake_ = 0, rag_count_ = 0;
    ragdoll::Params rag_params_;
    void start_ragdoll(int i);
    // v0.49 (phase 10): one infected's behaviour or ragdoll step on a worker (update()).
    static void think_job(void* self, int index, int worker);
    struct Plan {
        enum Mode { Think, RagStep, RagAsleep } mode = Think;
        infected::Context ctx;
        float target[3] = {0, 0, 0};  // a lure's or biled victim's position, copied
        int victim = -1, who = -1;    // biled victim, or the bot it goes for
        bool lured = false, dead = false, clip_done = false;
        bool led = false;             // v0.66.1 it has taken this frame's step (lead)
    };
    Plan plan_[kMaxAgents];
    int attacker_ = -2;
    infected::Drive drive_[4];  // v1.1.0
    uint32_t unseen_ = 0;
    uint8_t round_ = 0;             // v0.66.0 set_round
    const blow::Blow* blow_ = nullptr;  // v1.1.0 set_blow
    static constexpr int kBleeds = 48;
    blow::Bleed bleeds_[kBleeds];
    int bleed_n_ = 0;
    void struck(int i, float amount, bool head, int group, bool died);
    void add_bleed(const blow::Bleed& b);
    bool melee_ = false;  // v0.60.0: the damage calls come from melee()
    bool puppet_ = false;  // v0.61.0
    struct PuppetSpawn {   // v0.61.0 appearances that came before their first state
        uint32_t uid;
        int model;
        uint8_t cls, variant;
        uint32_t body;
    };
    std::vector<PuppetSpawn> puppet_looks_;
    // v0.62.5 the host's recent snapshots (10 at 30 a second: a third of a second).
    struct PuppetSnap {
        double t = 0;
        int n = 0;
        NetAgent a[kMaxAgents];
        bool applied = false;
    };
    netinterp::History<PuppetSnap, 10> snaps_;
    double puppet_show_ = 0;
    void puppet_place();  // every puppet where the host had it at puppet_show_
    void pose_visible(const rmath::Mat4* vp, CrowdStats& s);
    Protect protects_[8];
    int protect_count_ = 0;
    // v0.63.5 each agent's feet and facing (x, y, z, yaw) at the start of its last frames, and
    // when, for a ragdoll's start motion over the last 0.1 s; stamped with the agent's uid.
    static constexpr int kTrail = 8;
    float trail_[kMaxAgents][kTrail][4] = {};
    double trail_t_[kMaxAgents][kTrail] = {};
    uint8_t trail_n_[kMaxAgents] = {}, trail_head_[kMaxAgents] = {};
    uint32_t trail_uid_[kMaxAgents] = {};
    double clock_ = 0;  // seconds of crowd updates
    void note_trail(int i, double t);
    float plan_ms_[kMaxAgents] = {};
    float think_total_ms_ = 0;  // v0.49: the think pass's summed work last frame
    float think_dt_ = 0;
    const coll::World* think_world_ = nullptr;
    // v1.0.6 from begin_update to end_update
    CrowdStats step_;
    float begin_ms_ = 0;
    bool aside_ = false;  // the workers have it
    rmath::Mat4 think_vp_;
    bool think_seen_ = false;
    bool retire_corpse();
    bool add_agent(const float spot[3], int set = -1);
    bool add_model(const float spot[3], int model);     // v0.66.0 one with this body
    float random01();
};

}  // namespace demo
