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
// the spawn angle; a flame's lifetime is the average +-25%.
// v0.65.0 what it burns, and for how much, is the game's own rule (box, centres, tick, touches).
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

namespace fire {

constexpr int kMaxFlames = 32;
constexpr float kSpacing = 50.f, kLifetime = 15.f, kInitialInterval = 0.05f, kIntervalStep = 1.f, kMaxInterval = 1.f;
constexpr float kSpawnDuration = 5.f, kSpawnAngle = 45.f, kMaxRange = 500.f, kSurfaceOffset = 20.f, kDamage = 40.f;
constexpr int kMaxDepth = 4;
// [Bin] CInferno's think (server.dll 0x103856d0, 0x10383df0): every 0.2 s, whatever has its box
// within 60 of a flame's middle, 40 above the flame.
constexpr float kFlameWidth = 30.f, kFlameHeight = 80.f, kFlameMiddle = 40.f, kReach = 60.f;
constexpr float kTick = 0.2f, kGrow = 2.f;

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
    // v0.66.0 `most`: the flames it may make in all (a fuel barrel's 8).
    void start(const float pos[3], uint32_t seed, int most = kMaxFlames);
    void update(float dt, GroundFn ground, void* ctx);
    void put_out();  // v0.66.0 every flame, at once
    bool active() const { return live_ > 0; }
    int live() const { return live_; }
    const Flame& flame(int i) const { return flames_[i]; }
    int capacity() const { return kMaxFlames; }
    // The damage due in this step to all it touches: inferno_damage a second dealt every 0.2 s,
    // growing from none over its first 2 s; 0 between those. DMG_BURN.
    float tick(float dt);
    // The box it looks in: 30 to each side of its flames, from the lowest to 80 above the highest.
    bool box(float mins[3], float maxs[3]) const;
    // Where its flames burn from; returns how many.
    int centres(float (*out)[3]) const;
    // Whether the box [mins, maxs] burns. `clear` ([Bin] asked for players only): nothing solid
    // between a flame's middle and the nearest point of the box.
    using LineFn = bool (*)(void* ctx, const float from[3], const float to[3]);
    bool touches(const float mins[3], const float maxs[3], LineFn clear = nullptr, void* ctx = nullptr) const;
    // Flames that started / went out since the last call (their slot indices).
    int take_started(int* out, int max);
    int take_ended(int* out, int max);
    const float* origin() const { return origin_; }

private:
    float rand01();
    bool add(const float pos[3], float heading, int depth);
    Flame flames_[kMaxFlames];
    int live_ = 0, made_ = 0, most_ = kMaxFlames;
    float age_ = 0, next_tick_ = 0;
    float origin_[3] = {0, 0, 0};
    uint32_t rng_ = 1;
    int started_[kMaxFlames], ended_[kMaxFlames];
    int nstarted_ = 0, nended_ = 0;
};

}  // namespace fire
