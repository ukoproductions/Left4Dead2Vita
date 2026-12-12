// v0.44: a spreading fire (a molotov's burst, a gas can going up): the game's "inferno". Our own
// code from the rules its cvars describe ([Bin] server.dll defaults and help texts):
//   inferno_max_flames 32                 "Maximum number of flames that can be created"
//   inferno_flame_spacing 50              "Minimum distance between separate flame spawns"
//   inferno_flame_lifetime 15             "Average lifetime of each flame in seconds"
//   inferno_initial_spawn_interval 0.05   "Time between spawning flames for first fire"
//   inferno_child_spawn_interval_multiplier 1  "Amount spawn interval increases for each child"
//   inferno_max_child_spawn_interval 1    "Largest time interval for child flame spawning"
//   inferno_per_flame_spawn_duration 5    "Duration each new flame will attempt to spawn new flames"
//   inferno_child_spawn_max_depth 4
//   inferno_spawn_angle 45                "Angular change from parent"
//   inferno_max_range 500                 "Maximum distance flames can spread from their initial ignition point"
//   inferno_surface_offset 20, inferno_damage 40 ("Damage per second")
// [Ours] the first flame's children go every way; a child keeps its parent's heading within
// the spawn angle; a flame's lifetime is the average +-25%; a flame burns what is within half
// the spacing of it.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

namespace fire {

constexpr int kMaxFlames = 32;
constexpr float kSpacing = 50.f, kLifetime = 15.f, kInitialInterval = 0.05f, kIntervalStep = 1.f, kMaxInterval = 1.f;
constexpr float kSpawnDuration = 5.f, kSpawnAngle = 45.f, kMaxRange = 500.f, kSurfaceOffset = 20.f, kDamage = 40.f;
constexpr int kMaxDepth = 4;

struct Flame {
    float pos[3] = {0, 0, 0};
    float heading = 0;       // degrees
    float life = 0;          // seconds left
    float spawn_for = 0;     // seconds it still tries to spawn children
    float next_spawn = 0;    // seconds to its next try
    int depth = 0;
    bool alive = false;
};

// Where a flame can stand: from `from` (a flame) toward `to` (on the ground plane), the floor
// point below `to` that is reachable from `from`. False if a wall is in the way or no floor.
using GroundFn = bool (*)(void* ctx, const float from[3], const float to[3], float out[3]);

class Inferno {
public:
    void start(const float pos[3], uint32_t seed);
    void update(float dt, GroundFn ground, void* ctx);
    bool active() const { return live_ > 0; }
    int live() const { return live_; }
    const Flame& flame(int i) const { return flames_[i]; }
    int capacity() const { return kMaxFlames; }
    // Is `p` within `radius` (plus half the spacing) of a burning flame (and roughly level)?
    bool burns(const float p[3], float radius) const;
    // Flames that started / went out since the last call (their slot indices).
    int take_started(int* out, int max);
    int take_ended(int* out, int max);
    const float* origin() const { return origin_; }

private:
    float rand01();
    bool add(const float pos[3], float heading, int depth);
    Flame flames_[kMaxFlames];
    int live_ = 0, made_ = 0;
    float origin_[3] = {0, 0, 0};
    uint32_t rng_ = 1;
    int started_[kMaxFlames], ended_[kMaxFlames];
    int nstarted_ = 0, nended_ = 0;
};

}  // namespace fire
