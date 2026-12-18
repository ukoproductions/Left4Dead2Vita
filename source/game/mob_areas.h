// v0.59.1: where a mob comes from. A clean-room version of server.dll's ZombieManager mob spawn
// areas (CollectSpawnAreas, its area filter, ChooseMobSpawnAreas, ChooseAdjacentMobSpawnArea and
// the mob part of StartFrame). [Bin] unless marked:
//
// - Candidates. In a finale, the map's FINALE areas (nav spawn attribute 0x40) wherever they are;
//   in a survival round the same, else the areas around the survivors; otherwise the areas around
//   the survivors. RESCUE_VEHICLE / RESCUE_CLOSET areas are never candidates.
// - The filter: no CROUCH or JUMP areas (nav attributes 0x3) nor 0x30000; no PLAYER_START,
//   CHECKPOINT (the "clear state" test) or NO_MOBS area; with EnforceFinaleNavSpawnRules a
//   FINALE area is required in a finale, a gauntlet and a survival round and refused otherwise;
//   and not potentially visible to the survivors.
// - Two areas are chosen at random, weighted by their floor area; each holds
//   z_mob_population_density (0.0064 a square unit: 4 on a 25 x 25 area) of its area in
//   infected. Infected go to random points of the chosen areas in turn; a point is used only if
//   neither it nor the point 68 units above is in a survivor's sight. A full area is replaced
//   by the candidate nearest to it, not among the last 10 so chosen. The areas are chosen again
//   every 5..15 s.
// - [Est] "Around the survivors": the game takes each survivor's own set of nearby areas; here,
//   for each survivor, the areas reachable on the nav mesh within ZombieSpawnRange of it, on the
//   director's side of it (behind or ahead), then the other side, then any side ([Ours] the
//   fallback order); v0.62.4 the union over the survivors, and no area within
//   z_spawn_safety_range of any of them. Visibility is a line test from the survivors' eyes
//   ([Ours]; the game reads precomputed visibility).
// - [Ours] the game spreads a mob over frames, a few infected each; here they are placed at once.
#pragma once

#include <stdint.h>

#include <vector>

#include "navmesh.h"

namespace mobarea {

// The same order as director::MobAreas.
enum class Rule : uint8_t { Normal, NearFinale, FinaleList, FinaleListOrNormal, Any };

constexpr float kPopulationDensity = 0.0064f;  // z_mob_population_density
constexpr float kHeadHeight = 68.f;            // the second point tested above a spawn point
constexpr int kChosen = 2;                     // areas chosen at a time
constexpr int kRecent = 10;                    // adjacent areas remembered
constexpr float kRechooseMin = 5.f, kRechooseMax = 15.f;

// Nav spawn attributes (the area's L4D2 flags) and base attributes this module tests.
constexpr uint32_t kFinale = 0x40, kPlayerStart = 0x80, kCheckpoint = 0x800, kNoMobs = 0x2000,
                   kRescue = 0x8000 | 0x10000;
constexpr uint32_t kBaseCrouchJump = 0x3, kBaseOther = 0x30000;

// Callbacks from the game: whether a point is in a survivor's sight; place one infected there
// (false if it could not be).
struct Host {
    bool (*in_sight)(void* ctx, const float p[3]) = nullptr;
    bool (*place)(void* ctx, const float p[3], int area) = nullptr;
    void* ctx = nullptr;
};

class Spawner {
public:
    void reset();
    // Places up to `n` infected; returns how many. `now` in seconds; `rng` xorshift32 state.
    // v0.62.4 `feet` holds `team` survivors (at least one).
    int spawn(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist, float max_dist,
              int n, float now, uint32_t* rng, const Host& host);
    int spawn(const navm::NavMesh& nav, Rule rule, const float feet[3], bool behind, float min_dist, float max_dist, int n,
              float now, uint32_t* rng, const Host& host) {
        const float one[1][3] = {{feet[0], feet[1], feet[2]}};
        return spawn(nav, rule, one, 1, behind, min_dist, max_dist, n, now, rng, host);
    }

    // For tests and the log: the candidate areas for a rule (before the visibility test).
    void collect(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist,
                 float max_dist, std::vector<int>* out);
    void collect(const navm::NavMesh& nav, Rule rule, const float feet[3], bool behind, float min_dist, float max_dist,
                 std::vector<int>* out) {
        const float one[1][3] = {{feet[0], feet[1], feet[2]}};
        collect(nav, rule, one, 1, behind, min_dist, max_dist, out);
    }
    int chosen(int i) const { return i < count_ ? areas_[i].area : -1; }
    int chosen_count() const { return count_; }

private:
    struct Chosen {
        int area;
        int population;
    };
    bool area_ok(const navm::NavMesh& nav, int a, Rule rule) const;
    void collect_near(const navm::NavMesh& nav, Rule rule, const float (*feet)[3], int team, bool behind, float min_dist,
                      float max_dist, std::vector<int>* out);
    bool area_hidden(const navm::NavMesh& nav, int a, const Host& host);
    void choose(const navm::NavMesh& nav, const std::vector<int>& cand, uint32_t* rng, const Host& host);
    int adjacent(const navm::NavMesh& nav, int full, const std::vector<int>& cand, const Host& host);

    Chosen areas_[kChosen] = {};
    int count_ = 0;
    int recent_[kRecent] = {};
    int recent_n_ = 0;
    float rechoose_at_ = -1.f;
    Rule rule_ = Rule::Normal;
    std::vector<int> cand_, queue_;
    std::vector<std::vector<int>> reach_;  // v0.62.4 by survivor: the areas within the spawn range
    std::vector<uint8_t> taken_;
    std::vector<float> dist_;
    std::vector<uint8_t> hidden_;  // per candidate index: 0 untested, 1 hidden, 2 in sight
};

}  // namespace mobarea
