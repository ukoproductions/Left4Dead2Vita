// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 where the director's infected come from: mobs, special infected and event Tanks. A
// clean-room version of server.dll's ZombieManager (CollectSpawnAreas 0x1035d590 and its filter
// 0x1035cd40, ChooseMobSpawnAreas 0x1035ddf0, ChooseAdjacentMobSpawnArea 0x1035dc50, the mob part of
// StartFrame 0x1035ee80, GetRandomPZSpawnPosition 0x1035ebf0, CanZombieSpawnHere 0x1035a290).
// [Bin] unless marked:
//
// - Candidates, kept for 2 s. In normal play the survivors' active areas (area_state.h); in a finale
//   the map's FINALE areas wherever they are; in a panic event that began in an arena its BATTLEFIELD
//   areas; in a survival round the FINALE areas, or the BATTLEFIELD ones of a map without any, and
//   the survivors' active areas when none of those fits.
// - None of these: CROUCH, JUMP, TANK_ONLY and MOB_ONLY parts of the mesh, the start, the rescue's
//   place and closets, blocked areas, those beyond a zombie border, a saferoom that something lies
//   beyond, NO_MOBS areas (but for special infected), what a survivor sees all of. A FINALE area only
//   in the events that are fought there. A cleared one (area_state.h) never for special infected, and
//   for mobs only outside the events.
// - Which side (the game's SPAWN_* directions): behind the last survivor, in front of the first,
//   around the one covered in bile, above them all, on open ground near them, or anywhere.
// - A mob comes from two areas (four on open ground), drawn by their floor area, chosen again every
//   5..15 s. Each holds 0.0064 infected a square unit (4 on 25 x 25); when it has given them the
//   nearest area not among the last ten takes its place. A few infected a frame are put at random
//   points of the areas in turn; not where a survivor would see one appear, and each point seen brings
//   the next choice 5 s nearer. With no fitting area the mob waits.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <vector>

#include "area_state.h"
#include "navmesh.h"
#include "special_class.h"

namespace mobarea {

// The same order as director::MobAreas.
enum class Rule : uint8_t { Normal, NearFinale, FinaleList, FinaleListOrNormal, Any, Battlefield };

// The game's SPAWN_* numbers (dscript::MobDirection).
enum Direction : int {
    kAnywhere = 0, kBehind = 1, kNearItVictim = 2, kSpecialsInFront = 3, kSpecialsAnywhere = 4, kFarAway = 5,
    kAbove = 6, kInFront = 7, kVersusFinale = 8, kLargeVolume = 9, kNearPosition = 10, kDirections = 11,
};

constexpr float kPopulationDensity = 0.0064f;                 // z_mob_population_density
constexpr float kHeadHeight = 68.f;                           // the second point tested above a spawn point
constexpr int kMostChosen = 4, kRecent = 10;
constexpr float kRechooseMin = 5.f, kRechooseMax = 15.f, kRechooseMaxOpen = 7.5f, kSeenPenalty = 5.f;
constexpr float kListTime = 2.f;
constexpr float kOpenFarXY = 1600.f, kOpenFarZ = 128.f;       // z_large_volume_mob_too_far_xy, _z
constexpr float kSpecialSafety = 550.f;                       // z_spawn_safety_range

// How things stand (the director's Orders).
struct Ask {
    Rule rule = Rule::Normal;
    int direction = kAnywhere;        // of the mob
    int special_direction = -1;       // PreferredSpecialDirection; -1 none
    bool event = false;               // an event, a survival round or an arena panic is on
    bool gauntlet = false, gauntlet_escape = false;
    bool ignore_clear = false;        // ShouldIgnoreClearStateForSpawn
    bool constrain_large = true;      // ShouldConstrainLargeVolumeSpawn
    bool in_fog = false;              // ZombieSpawnInFog: in plain sight, but beyond the fog
    float behind = 0;                 // SpawnBehindSurvivorsDistance
    bool left_start = true;           // a survivor has left the starting safe area
};

class Places {
public:
    void reset();
    // The areas that fit a direction now.
    const std::vector<int>& list(const navm::NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int direction,
                                 float now);
    // A frame of a mob: of `pending` infected puts down a few, never more than `room`; returns how
    // many. `now` in seconds; `rng` xorshift32 state.
    int mob(const navm::NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int pending, int room, float now,
            uint32_t* rng, const areas::Host& host);
    void choose_again() { count_ = 0; }  // a new mob
    // A place for a special infected or an event's Tank: `tries` random points (an ordinary one 5,
    // a Tank 10). False: none was good.
    bool special(const navm::NavMesh& nav, areas::State* st, const areas::Team& team, const Ask& ask, special::Class c, int tries, float now,
                 uint32_t* rng, const areas::Host& host, float at[3], int* area);

    int chosen(int i) const { return i < count_ ? areas_[i].area : -1; }
    int chosen_count() const { return count_; }

private:
    struct List {
        std::vector<int> areas;
        float until = -1;
        Rule rule = Rule::Normal;
    };
    struct Chosen {
        int area;  // -1: used up, and nothing near takes its place
        int population;
    };
    void collect(const navm::NavMesh& nav, const areas::State& st, const areas::Team& team, const Ask& ask, int direction, std::vector<int>* out);
    void choose(const navm::NavMesh& nav, const areas::Team& team, const std::vector<int>& cand, int direction, float now, uint32_t* rng);
    int adjacent(const navm::NavMesh& nav, int full, const std::vector<int>& cand);
    void used(int area);
    List lists_[kDirections];
    Chosen areas_[kMostChosen] = {};
    int count_ = 0;
    int recent_[kRecent] = {};
    int recent_n_ = 0;
    float rechoose_at_ = -1.f;
    std::vector<uint8_t> taken_;
    std::vector<float> weight_;
};

// [Bin] CanZombieSpawnHere for a special infected or a boss: room for its hull, a place it may come
// from, out of every survivor's sight and not near one. An area it was seen in counts as cleared.
bool special_fits(const navm::NavMesh& nav, areas::State* st, const areas::Team& team, const Ask& ask, special::Class c, const float p[3],
                  int area, const areas::Host& host);
// Half the width and the height of a class's hull.
void hull_of(special::Class c, float* half, float* height);

}  // namespace mobarea
