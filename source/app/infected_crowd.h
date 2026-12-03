// Task 14c: infected spawned around the player, animated by the runtime (anim::Animator) and
// driven by the viewer's behaviour set (game/infected.h). Loads every converted model in
// <data>/characters/ with its animation libraries once; instances share them.
#pragma once

#include <stdint.h>

#include "../game/collision.h"
#include "../game/infected.h"
#include "../render/character_renderer.h"
#include "../platform/jobs.h"
#include "../render/mat4.h"

namespace demo {

constexpr int kMaxModels = 8, kMaxLibs = 8, kMaxAgents = 32;

struct CrowdStats {
    int agents = 0, by_state[static_cast<int>(infected::State::kCount)] = {};
    uint32_t events = 0, footsteps = 0;  // fired since spawn, all agents
    float behaviour_ms = 0, pose_ms = 0; // last update
    int posed = 0;                       // agents in view, posed and drawn
    int pose_threads = 1;
};

class InfectedCrowd {
public:
    bool init(const char* data_dir, render::TexFilter filter);
    bool active() const { return model_count_ > 0; }
    // Spawns up to `n` infected in front of the player (feet, view yaw), cycling through the
    // models; returns how many found room.
    int spawn_group(const coll::World& world, const float feet[3], float yaw_deg, int n);
    void clear();
    // Behaviour and animation for every agent, then skinning matrices for those in view of
    // `vp` (all when null), posed across the CPU cores. `nav` may be null.
    void update(float dt, const coll::World& world, const navm::NavMesh* nav, const float player_feet[3], float player_eye_height,
                bool player_down = false, const rmath::Mat4* vp = nullptr);
    void draw(const rmath::Mat4& vp, const float fog[3], const float fog_color[3], render::CharacterDrawStats* stats);
    const CrowdStats& stats() const { return stats_; }
    // Claw hits on the player since the last call: up to `max` attacker positions (feet).
    int take_hits(float (*from)[3], int max);
    // Pushes `feet` (a survivor hull of radius `r`) out of the infected's hulls, sideways.
    // Returns true if it moved.
    bool push_out(float feet[3], float r, float height) const;
    int count() const { return agent_count_; }

    // Task 18/19: weapons. The first living infected whose hitboxes ([SDK] studiohdr hitbox
    // set 0, posed with this frame's bones) the segment a->b crosses: its index, `frac` along
    // the segment and the hit group ([SDK] 1 = head); -1 if none. Only infected posed this
    // frame (in view) can be hit; the shots go forward from the eye, so those are the ones.
    int trace(const float a[3], const float b[3], float* frac, int* group) const;
    // Damages infected `i` (see infected::damage); true if it died.
    bool damage(int i, float amount, bool headshot, const float from[3]);
    // Shoves every living infected within `range` of `eye` and inside the cone of `fwd`
    // (cosine `cone_cos`); returns how many.
    int shove(const float eye[3], const float fwd[3], float range, float cone_cos);
    const infected::Agent& agent(int i) const { return agents_[i]; }
    int kills() const { return kills_; }
    // Idle, shamble, sit, lie / react, chase, landing, climbing.
    int calm() const { return stats_.by_state[0] + stats_.by_state[2] + stats_.by_state[3] + stats_.by_state[4]; }
    int chasing() const { return stats_.by_state[5] + stats_.by_state[6] + stats_.by_state[9] + stats_.by_state[10]; }

private:
    int lib_index(const char* name);
    void remove(int i);
    static void pose_job(void* self, int index, int worker);

    const char* data_dir_ = nullptr;
    render::CharacterRenderer renderer_;
    render::CharacterModel models_[kMaxModels];
    anim::Rig rigs_[kMaxModels];
    int model_count_ = 0;
    render::AnimLibrary libs_[kMaxLibs];
    int lib_count_ = 0;
    infected::Tuning tuning_;
    infected::Agent agents_[kMaxAgents];
    float skin_[kMaxAgents][render::kMaxSkinBones * 12] = {};
    bool visible_[kMaxAgents] = {};
    int posing_[kMaxAgents] = {};          // this frame's visible agents
    plat::Jobs jobs_;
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
};

}  // namespace demo
