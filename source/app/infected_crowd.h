// Task 14c: infected spawned around the player, animated by the runtime (anim::Animator) and
// driven by the viewer's behaviour set (game/infected.h). Loads every converted model in
// <data>/characters/ with its animation libraries once; instances share them.
#pragma once

#include "../net/interp.h"  // v0.62.5
#include <stdint.h>

#include <functional>
#include <vector>

#include "../game/collision.h"
#include "../game/cutouts.h"
#include "../game/infected.h"
#include "../game/mob_areas.h"
#include "../game/population.h"
#include "../game/wanderers.h"
#include "../game/ragdoll.h"
#include "../render/character_renderer.h"
#include "../platform/jobs.h"
#include "../render/mat4.h"

namespace demo {

// v0.50: the commons' model slots, then one per special infected class.
constexpr int kMaxCommonModels = 10, kMaxModels = kMaxCommonModels + special::kClassCount, kMaxLibs = 32, kMaxAgents = 32;

struct CrowdStats {
    int agents = 0, by_state[static_cast<int>(infected::State::kCount)] = {};
    uint32_t events = 0, footsteps = 0;  // fired since spawn, all agents
    float behaviour_ms = 0, pose_ms = 0; // last update
    float ragdoll_ms = 0;                // of behaviour_ms: stepping the awake ragdolls
    int ragdolls = 0, ragdolls_awake = 0;
    int posed = 0;                       // agents in view, posed and drawn
    int pvs_culled = 0;                  // in the frustum but outside the camera's PVS
    int pose_threads = 1;
};

class InfectedCrowd {
public:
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
    };
    int export_net(NetAgent* out, int max) const;
    // The appearance of infected `i`: its model's name, class, variant and body parts.
    void net_look(int i, const char** model, uint8_t* cls, uint8_t* variant, uint32_t* body) const;
    void set_puppet(bool on) { puppet_ = on; }
    bool puppet() const { return puppet_; }
    bool puppet_spawn(uint32_t uid, const char* model, uint8_t cls, uint8_t variant, uint32_t body);
    void puppet_apply(const NetAgent* a, int n);  // those not in the list are gone
    // v0.62.5 a host snapshot taken at `t` (the host's seconds), kept; update_puppets shows the
    // host's infected as they were at the time given by set_puppet_time (each snapshot applied
    // when its time comes, the infected between it and the next; net/interp.h).
    void puppet_push(double t, const NetAgent* a, int n);
    void set_puppet_time(double t) { puppet_show_ = t; }
    void clear_puppet_snaps() { snaps_.clear(); }
    void update_puppets(float dt, const coll::World& world, const rmath::Mat4* vp);
    std::function<void(uint32_t uid, float amount, bool headshot, const float from[3], int group)> net_damage;
    std::function<void(const float eye[3], const float fwd[3])> net_shove;
    // The host: damage from a client's hit (false: no such infected or already dead).
    bool damage_uid(uint32_t uid, float amount, bool headshot, const float from[3], int group);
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
    // v0.62.4 the survivor team the director's spawns, mobs, wanderers and discards measure from
    // (every survivor standing or down, as the game's): their feet and eye heights. While a team
    // is set, the `feet` (and eye height) given to spawn_special, maintain_wanderers, spawn_mob,
    // recruit and cull_far are not used; n 0 clears it.
    static constexpr int kMaxTeam = 8;
    void set_team(const float (*feet)[3], const float* eye_height, int n);
    // [Ours] the basic spawner (the fallback when the director is off): a group of up to `n`
    // infected around a nav area reachable from the player, `min_dist`..`max_dist` away and out of
    // sight of the eye. Areas marked EMPTY, PLAYER_START or CHECKPOINT ([Data] nav spawn
    // attributes) are skipped. Returns how many were placed.
    int spawn_away(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height, int n,
                   float min_dist, float max_dist);
    // v0.43.2: the wandering population (game/wanderers.h). Placed over the map's nav areas when
    // the chapter starts (or starts over); `nav` needs its flow.
    void populate_wanderers(const navm::NavMesh& nav, uint32_t seed);
    void reset_population() { wanderers_.clear(); }
    const wander::Population& wanderers() const { return wanderers_; }
    // Spawns the population of the nearest areas `min_dist`..`max_dist` away that are out of sight
    // of the eye and not cleared (flow below `cleared_flow`), up to `n` infected; each stands
    // somewhere in its area. Returns how many.
    int maintain_wanderers(const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height, int n,
                           float min_dist, float max_dist, float cleared_flow);
    // [Bin] a mob first grabs living wanderers ("wanderers grabbed for an IT mob"): up to `n`
    // not yet chasing, nearest first within `range`, are sent at the player. `reserve` of them
    // are never taken ([Data] the scripts' NumReservedWanderers). Returns how many.
    int recruit(const float feet[3], int n, float range, int reserve = 0);
    // Director mobs: up to `n` infected that all rush the player, placed by the game's mob spawn
    // areas (game/mob_areas.h, v0.59.1) under `rule`, out of sight of every eye in `eyes`
    // (`eye_count` points, the player's first). Returns how many.
    int spawn_mob(const coll::World& world, const navm::NavMesh& nav, const float feet[3], const float (*eyes)[3], int eye_count, int n,
                  bool behind, float min_dist, float max_dist, mobarea::Rule rule);
    void reset_mob_areas() { mob_areas_.reset(); }
    // Where infected died since the last call (feet), up to `max`; returns how many.
    int take_deaths(float (*pos)[3], int max);
    // Living infected chasing or attacking within `range` of `feet`.
    bool threat_near(const float feet[3], float range) const;
    // [Bin] z_discard_range ("Discard Zombies farther away than this"): removes infected,
    // chasing or not, and corpses farther than `dist` from `feet` that are not drawn (outside
    // the view or the PVS). A wanderer that never noticed the survivor goes back to its area's
    // population. Returns how many.
    int cull_far(const float feet[3], float dist);
    int living() const;
    // v0.50.1: feet of every living infected, commons and specials (3 floats each, up to `max`).
    int living_feet(float* out, int max) const;
    // Behaviour and animation for every agent, then skinning matrices for those in view of
    // `vp` (all when null), posed across the CPU cores. `nav` may be null.
    void update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3], float player_eye_height,
                bool player_down = false, const rmath::Mat4* vp = nullptr);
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
    int take_hits(float (*from)[3], int max, special::Class* cls = nullptr);
    // v0.51: 0 Easy .. 3 Expert (the Tank's health and damage, the Witch's anger on Easy).
    void set_difficulty(int d);
    // v0.51: the player's unit view direction (the Witch notices being looked at).
    void set_player_look(const float f[3]) { for (int k = 0; k < 3; ++k) player_look_[k] = f[k]; have_look_ = true; }
    // v0.51.1: the player's flashlight is on ([Bin] the Witch takes it as hostile).
    void set_player_flashlight(bool on) { flashlight_ = on; }
    void set_player_fired_ago(float s) { fired_ago_ = s; }  // v0.51.2: seconds since the player fired
    // v0.53.6: doors the infected break. `is_door` as infected::Context; `door_hit` gets each
    // infected's blows on a door model (tank: a Tank's).
    bool (*is_door)(int model) = nullptr;
    void (*door_hit)(int model, int blows, bool tank) = nullptr;
    // v0.51.1 [Data] the chapter's special models (missions "TankVariant" ...: "Tank=hulk_l4d1,...");
    // a class not named gets its own model back. Call between maps (with no specials up).
    void set_special_variants(const char* list);
    // v0.51 [Bin] the Tank's hit on a survivor (punch or rock) in co-op: 24 on Easy and Normal, 33
    // on Advanced, 100 on Expert (times the TankHitDamageModifierCoop script value, 1).
    static float tank_damage(int difficulty) {
        static const float k[4] = {24.f, 24.f, 33.f, 100.f};
        return k[difficulty < 0 ? 0 : difficulty > 3 ? 3 : difficulty];
    }
    // v0.51: places a Tank or Witch on the nav area nearest `flow` along the map ([Bin] the
    // director's boss spawn: an area near that flow out of every survivor's sight), random yaw.
    // False when the class has no model or no hidden area is there.
    bool spawn_boss(special::Class c, const coll::World& world, const navm::NavMesh& nav, float flow);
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
    // v0.51: rocks in flight, for the HUD/debug.
    int rocks() const { return rock_count_; }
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
    };
    static constexpr int kMaxOthers = 3;
    // `player_dead`: the player is not a target (a dead player's body is left alone).
    void set_others(const Other* o, int n, bool player_dead);
    // Claw hits on other survivor `k` since the last call (attacker feet in `from`, up to `max`).
    int take_other_hits(int k, float (*from)[3], int max, special::Class* cls = nullptr);

    // Task 18/19: weapons. The first living infected whose hitboxes ([SDK] studiohdr hitbox
    // set 0, posed with this frame's bones) the segment a->b crosses: its index, `frac` along
    // the segment and the hit group ([SDK] 1 = head); -1 if none. Only infected posed this
    // frame (in view) can be hit; the shots go forward from the eye, so those are the ones.
    // `skip`: agents to ignore (already hit by this bullet).
    int trace(const float a[3], const float b[3], float* frac, int* group, const int* skip = nullptr, int nskip = 0,
              int* hitbox = nullptr) const;
    // Damages infected `i` (see infected::damage; `group` the hitbox group hit); true if it died.
    bool damage(int i, float amount, bool headshot, const float from[3], int group = 0, bool short_pain = true);
    // v0.59.1: the agent's sounds were played (infected::consume_sounds).
    void consume_sounds(int i, bool voice_busy) {
        if (i >= 0 && i < agent_count_) infected::consume_sounds(&agents_[i], voice_busy);
    }
    // v0.50.2: a bullet's wound (game/cutouts.h) after damage(): `hitbox` hit at `at` along `dir`;
    // `wound_ammo` [Bin] the ammo's damage type carries the wound flag, `sniper` a hunting or
    // sniper rifle; `died` whether the hit killed.
    void bullet_wound(int i, int hitbox, const float at[3], const float dir[3], bool wound_ammo, bool sniper, bool died);
    // v0.50.2: an explosion killed infected i: [Bin] one of its list's explosion wounds.
    void blast_wound(int i, const float from[3]);
    // Task 19b: corpses simulating (awake ragdolls) and lying still.
    int ragdolls_awake() const { return rag_awake_; }
    int ragdolls() const { return rag_count_; }
    // Shoves every living infected within `range` of `eye` and inside the cone of `fwd`
    // (cosine `cone_cos`); returns how many.
    int shove(const float eye[3], const float fwd[3], float range, float cone_cos);
    // v0.44: a melee swing: `damage` to every infected within `range` (plus their hull) inside the
    // cone, at most `max_hits`. Returns how many died.
    // `damage` < 0: a melee weapon's swing ([Bin] the game's melee damage per victim: below).
    int melee(const float eye[3], const float fwd[3], float range, float cone_cos, float damage, int max_hits, int* hit_count);
    // v0.44: where a live pipe bomb is (null: none; every common forgets it). Commons that heard
    // it (hear_lure) run to it and claw at it instead of the survivor.
    void set_lure(const float* pos);
    // v0.44.1: a pipe bomb's beep at `pos`: [Data] PipeBomb.TimerBeep's GameData Reaction
    // "SeekAndDestroy"; [Bin] such a sound is heard within z_force_attack_from_sound_range
    // (`range`), and the hearer goes after the sound's source. Returns how many heard it.
    int hear_lure(const float pos[3], float range);
    // v0.44.1: a noise that draws every living common within `range` of `src` (the chainsaw:
    // [Bin] chainsaw_attract_distance). Returns how many.
    int alert_within(const float src[3], float range);
    // v0.44: a bile jar's splash: the commons within `radius` are covered for `seconds`; while
    // any are, the commons within `range` of them attack them instead of the survivor.
    int bile(const float pos[3], float radius, float seconds, float range);
    // v0.44: fire: commons whose feet are within `radius` of `pos` catch fire. Returns how many.
    int ignite(const float pos[3], float radius, float seconds);
    // v0.44: an explosion: commons within `radius` die (the near ones) or are shoved. Returns kills.
    // v0.62.8 `amount` >= 0: that much damage, less with the distance ([SDK] RadiusDamage: none
    // at kill_radius), times `tank_scale` for a Tank.
    int explode(const float pos[3], float kill_radius, float shove_radius, float amount = -1.f, float tank_scale = 1.f);
    int take_ignited() { const int n = ignited_; ignited_ = 0; return n; }
    // Burning or biled commons' feet, for their effects (at most `max`).
    int burning(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    int biled(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    // A gunshot at `src`: calm agents that hear it react (infected::hear_noise). Returns how many.
    int hear_noise(const coll::World& world, const float src[3]);
    const infected::Agent& agent(int i) const { return agents_[i]; }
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
    // One special of class `c` placed like a mob (out of sight, `min_dist`..`max_dist` away);
    // it rushes the survivors. False when there was no room or no model.
    bool spawn_special(special::Class c, const coll::World& world, const navm::NavMesh& nav, const float feet[3], float eye_height,
                       float min_dist, float max_dist);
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
    };
    bool pin_of(int who, PinInfo* out) const;
    // v0.50: survivor `who` (-1 the player, k bot k) is staggered or knocked aside: no control,
    // pushed along `vel` (horizontal, fading out). False when not.
    bool staggered(int who, float vel[2]) const {
        const int sl = who + 1;
        if (sl < 0 || sl >= kSurvivors || stagger_t_[sl] <= 0) return false;
        const float k = stagger_t_[sl] / stagger_len_[sl];
        vel[0] = stagger_vel_[sl][0] * k;
        vel[1] = stagger_vel_[sl][1] * k;
        return true;
    }
    // Damage from specials (pins, spit, charge impacts) on survivor `who` since the last call.
    float take_special_damage(int who);
    // Seconds survivor `who` stays covered in a Boomer's bile (0: not).
    float bile_left(int who) const { return surv_bile_[who + 1]; }
    // Survivors newly vomited on since the last call ([Bin] each calls a mob).
    int take_vomited() { const int n = vomited_; vomited_ = 0; return n; }
    // Smokers' tongues (mouth to the survivor or the tongue's tip), up to `max`.
    int tongues(float (*from)[3], float (*to)[3], int max) const;
    // Spit in flight and acid on the ground (centres), for their effects.
    int spit_blobs(float (*out)[3], int max) const;
    int acid_pools(float (*out)[3], int max, uint32_t* ids = nullptr) const;
    int spit_ids(uint32_t* out, int max) const;
    // One-off effects the specials set off since the last call ([Data] particles/*_fx.pcf names).
    struct FxEvent {
        const char* name;
        float pos[3];
        float yaw;
    };
    int take_fx(FxEvent* out, int max);

private:
    int lib_index(const char* name);
    // v0.51.2: frees the libraries no loaded model binds (their slots are reused by name).
    void release_unused_libs();
    int load_model(const char* name, int slot = -1);  // index, or -1 (slot -1: the next common slot)
    int special_model_[special::kClassCount] = {-1, -1, -1, -1, -1, -1, -1, -1, -1};
    char special_name_[special::kClassCount][32] = {};  // v0.51.1 the model in each special's slot
    bool flashlight_ = false;
    float fired_ago_ = 1e9f;
    int surv_slot_pinned_[kSurvivors] = {};  // agent uid holding each survivor (0 none), last step
    float surv_bile_[kSurvivors] = {};
    float surv_damage_[kSurvivors] = {};
    float stagger_t_[kSurvivors] = {}, stagger_len_[kSurvivors] = {}, stagger_vel_[kSurvivors][2] = {};
    void stagger(int sl, const float from[3], float speed, float len);
    float surv_acid_t_[kSurvivors] = {};
    int vomited_ = 0;
    SpecialKill special_kills_[16];
    int special_kill_count_ = 0;
    struct Spit {
        float pos[3], vel[3];
        float age;
        uint32_t id;
    };
    FxEvent fx_[16];
    int fx_count_ = 0;
    void add_fx(const char* name, const float pos[3], float yaw) {
        if (fx_count_ < 16) fx_[fx_count_++] = {name, {pos[0], pos[1], pos[2]}, yaw};
    }
    Spit spit_[8];
    // v0.51 the Tank's rocks ([Data] tank_rock_throw_rock: models/props_debris/concrete_chunk01a).
    struct Rock {
        float pos[3], vel[3];
        float age, spin;
    };
    Rock rock_[4];
    int rock_count_ = 0;
    int rock_part_ = -2;  // the Part with the rock's model (-2 not loaded yet, -1 none)
    void step_rocks(float dt, const coll::World& world);
    int difficulty_ = 1;
    float player_look_[3] = {1, 0, 0};
    bool have_look_ = false;
    int spit_count_ = 0;
    struct Acid {
        float pos[3];
        float age;
        uint32_t id;
    };
    Acid acid_[8];
    int acid_count_ = 0;
    // v0.59.1: the mob spawn areas, and the clock they are chosen again by.
    mobarea::Spawner mob_areas_;
    float mob_clock_ = 0;
    uint32_t next_acid_ = 1;
    void survivor_feet(int slot, float out[3]) const;
    bool survivor_alive(int slot) const;
    void specials_step(float dt, const coll::World& world);  // pins, vomit, spit, impacts (main thread)
    int model_for(int set);            // a model of population set `set` (-1: round robin)
    int set_at(const navm::NavMesh& nav, int area, bool mob) const;
    population::Table population_;
    bool have_population_ = false;
    int region_set_ = -1;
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
    };
    std::vector<Part*> parts_;
    int part(const char* name);  // loads on first use; -1 when missing
    const std::vector<float>* rebind(int part, int body_model);
    void part_skin(int p, int body_model, const float* body_skin, float* out);
    // [Bin] cl_ragdoll_maxcount_gib 30: the oldest gib goes first.
    static constexpr int kMaxGibs = 30;
    struct Gib {
        int part = -1;
        float skin[16 * 12];  // [Ours] gibs of at most 16 bones
        float pivot[3], pos[3], vel[3], axis[3], angle, spin;
        bool resting = false;
    };
    Gib gibs_[kMaxGibs];
    int gib_count_ = 0, gib_next_ = 0;
    uint32_t cut_rng_ = 0x51ed270bu;
    void apply_wound(int i, int w, const float at[3], const float dir[3]);
    void step_gibs(float dt, const coll::World& world);
    void draw_wounds_and_gibs(render::CharacterDrawStats* stats);
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    infected::Tuning tuning_;
    infected::Agent agents_[kMaxAgents];
    float skin_[kMaxAgents][render::kMaxSkinBones * 12] = {};
    bool visible_[kMaxAgents] = {};
    float deaths_pos_[32][3] = {};
    int deaths_n_ = 0;
    bool (*in_pvs_)(void*, const float*, const float*) = nullptr;
    void* pvs_ctx_ = nullptr;
    int posing_[kMaxAgents] = {};          // this frame's visible agents
    plat::Jobs jobs_;
    bool benched_ = false;  // v0.49: the CPU3 posing benchmark has run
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
    // Task 19b: ragdolls. Per model, the joints' reference rotations (its "ragdoll" pose).
    float rag_ref_[kMaxModels][ragdoll::kMaxBodies][4] = {};
    bool rag_ok_[kMaxModels] = {};
    ragdoll::Ragdoll rag_[kMaxAgents];
    bool rag_on_[kMaxAgents] = {};
    uint32_t died_at_[kMaxAgents] = {};  // order of death (oldest corpse retired first)
    wander::Population wanderers_;
    int home_[kMaxAgents] = {};          // the nav area a wanderer came from (-1: a mob's)
    // v0.44: throwables and fire.
    float burn_left_[kMaxAgents] = {};   // > 0: burning (seconds)
    float biled_left_[kMaxAgents] = {};  // > 0: covered in bile (seconds)
    bool lured_[kMaxAgents] = {};
    Other others_[kMaxOthers];
    int other_count_ = 0;
    bool player_dead_ = false;
    struct OtherHit {
        int who;
        float from[3];
        special::Class cls;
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
    void start_ragdoll(int i, const anim::Animator& before, float dt);
    // v0.49 (phase 10): one infected's behaviour or ragdoll step on a worker (update()).
    static void think_job(void* self, int index, int worker);
    struct Plan {
        enum Mode { Think, RagStep, RagAsleep } mode = Think;
        infected::Context ctx;
        float target[3] = {0, 0, 0};  // a lure's or biled victim's position, copied
        int victim = -1, who = -1;    // biled victim, or the bot it goes for
        bool lured = false, dead = false, clip_done = false;
    };
    Plan plan_[kMaxAgents];
    int attacker_ = -2;
    bool melee_ = false;  // v0.60.0: the damage calls come from melee()
    bool puppet_ = false;  // v0.61.0
    struct PuppetSpawn {   // v0.61.0 appearances that came before their first state
        uint32_t uid;
        int model;
        uint8_t cls, variant;
        uint32_t body;
    };
    std::vector<PuppetSpawn> puppet_looks_;
    float team_feet_[kMaxTeam][3] = {};
    float team_eye_[kMaxTeam][3] = {};
    int team_n_ = 0;
    // The team, or the one survivor given; returns how many.
    int team_or(const float feet[3], float eye_height, float (*f)[3], float (*e)[3]) const;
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
    anim::Animator before_[kMaxAgents];  // a dying one's animation before this frame
    float plan_ms_[kMaxAgents] = {};
    float think_total_ms_ = 0;  // v0.49: the think pass's summed work last frame (split above 2 ms)
    float think_dt_ = 0;
    const coll::World* think_world_ = nullptr;
    bool retire_corpse();
    bool add_agent(const float spot[3], int set = -1);
    float random01();
};

}  // namespace demo
