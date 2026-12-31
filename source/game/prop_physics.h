// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.1.0 The physics props of a map: each prop_physics*, prop_car_alarm, prop_fuel_barrel and func_physbox is a body of the
// solver (rigid.h), and so is each piece something breaks into. Here is what the game does with them: who moves them (bullets,
// blows, blasts, whoever walks into one, the Tank), what they do to whoever they hit, what they sound like.
//
// Order of a tick (main thread): collect() takes over what the step of the tick before has moved; the entities move
// (ent::System::update); then launch() gives the bodies what pushed them since and starts the next step on a thread of its
// own, below the job workers. While it runs nobody may change the coll::World: whoever wants to waits for it first
// (coll::World::set_before_change). Nothing awake and nothing pushed: no step.
#pragma once

#include <stdint.h>

#include <functional>
#include <vector>

#include "entities.h"
#include "rigid.h"
#include "vsurf_format.h"

namespace phys {

// ---- the game's numbers ----------------------------------------------------------------------------------------------
// [Bin] server.dll. A bullet's push by its ammunition ("BULLET_FORCE"), what a blow and a blast push by their damage.
constexpr float kForcePistol = 2400.f, kForceSmg = 2000.f, kForcePellet = 800.f;
constexpr float kForceBlow = 300.f, kForceBlast = 300.f, kForceBlastMost = 30000.f;
constexpr float kForceShove = 25.f;                  // z_gun_physics_force: units/s
constexpr float kPushEvery = 0.05f, kPushWithin = 3.f, kPushForce = 300000.f, kPushMost = 2000.f, kPushSlowest = 75.f;  // 0x1012adb0
constexpr float kChargeDamage = 20.f, kChargeForce = 3000.f;  // z_charge_prop_damage, z_charger_max_prop_force
constexpr float kSoundFrom = 70.f, kSoundFull = 320.f, kSoundEvery = 0.05f;  // [SDK] physics_impact... PhysCollisionSound

// [SDK] physics_impact_damage.cpp, the tables of L4D2's own server.dll (0x1077bff4 for whoever is no player and for props,
// 0x1077be44 for players): what a blow of that speed does.
struct ImpactTable {
    int steps;
    float speed2[6], damage[6];
    float min_speed2, min_mass, small_mass, small_speed2, small_most, large_mass, large_scale, falling_scale, own_min_speed;
};
extern const ImpactTable kThings, kGlass, kPlayers;  // kGlass: [Data] a prop data's "damage_table" "glass"
// `own` and `other`: how much faster or slower each one got (squared), with its mass; `falling`: how much of the other's
// change was downwards (0..1); `scale`: "physdamagescale".
float impact_damage(const ImpactTable& t, float own_mass, float own_dv2, float other_mass, float other_dv2, float other_speed2, float falling, float scale);
// [Bin] 0x102dd370 what a prop of that mass and speed does to a player it runs into.
float crush_damage(float mass, float speed);
// [Bin] 0x103e59f0 the push of the Tank's fist by the mass of what it hits.
inline float tank_force(float damage, float mass) {
    const float m = mass < 100.f ? 100.f : mass > 1500.f ? 1500.f : mass;
    return damage * 300.f * (1.f + 3.f * (m - 100.f) / 1400.f);
}

struct Person {             // whoever a prop may meet, for one tick
    int id = 0;             // an activator (ent::kPlayerEntity, mate_entity, infected_entity)
    float feet[3] = {0, 0, 0}, vel[3] = {0, 0, 0};
    float radius = 16, height = 71;
    bool player = true, survivor = true, down = false;
};
struct Crushed {            // a prop hit somebody
    int id = 0;
    float damage = 0, force[3] = {0, 0, 0}, at[3] = {0, 0, 0};
    int by = -1;            // whose push it was, an activator; -1 nobody's
    int entity = -1;
};
struct Clank {              // what is heard
    const char* sound = "";
    float at[3] = {0, 0, 0}, volume = 1;
};

class Props : public ent::Physics {
public:
    // The files' views must outlive this. False: the map has none (it was converted before v1.1.0).
    bool init(const vphysfmt::View* v, const vsurffmt::View* surf, const vmapfmt::VmapView& map, ent::System* ents, coll::World* world);
    void clear();
    bool on() const { return sim_.ready(); }
    ~Props() override { clear(); }

    // Where a step runs: posts it to a thread; `wait` returns once it is done. Unset: launch() does it itself.
    std::function<void(void (*)(void*), void*)> post;
    std::function<void()> wait;
    std::function<bool()> done;  // whether wait() would return at once; a step that isn't over yet is left alone: the props are a tick late then

    void collect();
    void launch(float dt, const std::vector<Person>& people);
    void hold();  // until the step is over

    // Pushes: `e` an entity (nothing happens unless it is a body), `by` an activator. Impulses in kg in/s ([SDK] ApplyForceOffset).
    void push(int e, const float impulse[3], const float* at, int by = -1) { struck(e, impulse, at, by); }
    // A bullet that meets `e` at `at`, flying along `dir`.
    void shot(int e, const float dir[3], float force, const float at[3], int by) {
        const float j[3] = {dir[0] * force, dir[1] * force, dir[2] * force};
        struck(e, j, at, by);
    }
    void struck(int e, const float impulse[3], const float* at, int by) override;
    void swing(const float eye[3], const float fwd[3], float range, float cone_cos, float damage, bool shove, int by) override;
    void blast(const float at[3], float radius, float amount, int by = -1) override;
    void explosion(const float at[3], float radius, float magnitude, uint32_t flags, int only) override;
    void impact(const float a[3], const float b[3], float magnitude, uint32_t flags) override;
    float loose(int e) const override { return moves(e) ? mass(e) : 0.f; }
    // Small things have no hull in the coll::World: does a line meet one before `*t` (a share of the way)? Gives its entity, or -1.
    int small_on(const float a[3], const float b[3], float* t) const;
    float mass(int e) const;                    // 0: no body
    bool moves(int e) const;                    // it is a body that somebody can move
    void velocity(int e, float v[3]) const;

    std::vector<Crushed>& crushed() { return crushed_; }   // since they were taken last
    std::vector<Clank>& clanks() { return clanks_; }
    // [Bin] 0x102dd370: a prop that came to where somebody stands puts itself aside, or they are put on its top: whose feet, and
    // where to. (On a joined player's Vita too: there it is for that player to do.)
    struct Lift { int id; float feet[3]; };
    std::vector<Lift>& lifts() { return lifts_; }

    // ent::Physics
    void input(int e, What what) override;
    void damaged(int e, float amount) override;
    void gone(int e, const float lo[3], const float hi[3]) override;
    void back(int e) override;
    void tied(int e) override;
    void mover(const float lo[3], const float hi[3]) override;
    void speed(int e, float v[3], float w[3]) const override;
    bool piece(uint32_t inst, const float xf[12], const float v[3], const float w[3], bool still) override;
    bool piece_now(uint32_t inst, float xf[12]) override;
    void piece_gone(uint32_t inst) override;

    // The multiplayer. A joined player's bodies stand where the host says; only pieces move by themselves there.
    struct Moved { int entity; float xf[12]; bool asleep; };
    void set_follower(bool on);
    bool follower() const { return follower_; }
    void take_moved(std::vector<Moved>* out);              // the host's: what has moved since the last call
    void all_moved(std::vector<Moved>* out) const;         // ... since the map began
    void place(int e, const float xf[12]);                 // the host has it there
    bool stands(int e, float xf[12]) const;                // where its model is now; false: no body
    struct Asked { int entity; float impulse[3], at[3]; bool middle; };  // what this player's blows would do: the host does it
    std::vector<Asked>& asked() { return asked_; }

    int bodies() const { return static_cast<int>(ones_.size()); }
    int awake() const { return awake_; }
    uint32_t steps() const { return steps_; }
    const rigid::Sim& sim() const { return sim_; }         // (after hold())

private:
    struct One {
        int body = -1, entity = -1;
        uint32_t inst = vphysfmt::kNone, shape = 0;
        int model = -1;
        uint32_t spawnflags = 0;
        float enable_force = 0, enable_damage = 0, scale = 0.1f;
        bool piece = false, glass = false, there = true, moved = false, told = true;
        int by = -1;
        float by_until = 0, heard = -1;
        float last_v[3] = {0, 0, 0}, last_w[3] = {0, 0, 0};  // when it left the world
        int pose = -1;                       // a piece's in poses_
    };
    struct Push { int one; float impulse[3], at[3]; bool centre; bool speed; };
    static void step_job(void* self);
    One* of(int e) { return e >= 0 && static_cast<size_t>(e) < by_entity_.size() && by_entity_[static_cast<size_t>(e)] >= 0 ? &ones_[static_cast<size_t>(by_entity_[static_cast<size_t>(e)])] : nullptr; }
    const One* of(int e) const { return const_cast<Props*>(this)->of(e); }
    void enter(One& o);
    void families();                                       // which models go with which body
    void publish(const One& o);
    void take_impacts();
    void sounds(const One& o, uint32_t own, uint32_t other, float speed, const float at[3]);
    void walk_into(const std::vector<Person>& people);
    void run_into(const std::vector<Person>& people);
    void enable(One& o);
    void make_room(const std::vector<Person>& people);
    void join_up(const std::vector<int>& of_entity);

    rigid::Sim sim_;
    rigid::Params params_;
    ent::System* ents_ = nullptr;
    coll::World* world_ = nullptr;
    const vmapfmt::PropInstance* inst_ = nullptr;
    std::vector<uint8_t> materials_;           // per brush of the coll::World
    std::vector<One> ones_;
    std::vector<int> by_entity_, by_inst_, one_of_body_;
    std::vector<Push> pushes_;
    struct Pose { float xf[12]; };
    std::vector<Pose> poses_;                  // the pieces' as of the last step
    std::vector<int> free_poses_;
    std::vector<int> wakes_;
    std::vector<float> wake_boxes_;            // lo, hi: six each
    std::vector<Crushed> crushed_;
    std::vector<Clank> clanks_;
    std::vector<Lift> lifts_;
    std::vector<Asked> asked_;
    std::vector<int> joint_entity_;            // per joint of the Sim: its phys_* entity
    std::vector<std::pair<int, float>> hit_;   // a person and when a prop hit it last
    bool running_ = false, stepped_ = false, follower_ = false;  // stepped_: collect() has yet to look at it
    float dt_ = 0, owed_ = 0, time_ = 0, walk_at_ = 0;
    int awake_ = 0;
    uint32_t steps_ = 0;
};

}  // namespace phys
