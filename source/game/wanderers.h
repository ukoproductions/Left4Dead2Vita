// v0.43.2: the wandering population. The director places wandering commons over the map's nav
// areas when a chapter starts and spawns each area's share once the survivor comes near.
//
// Sources:
// - [Bin] server.dll: TerrorNavMesh::MaintainWanderingPopulation and its log line "Total
//   wandering zombie population = %d wanderers", the area test IsValidForWanderingPopulation,
//   z_wandering_density 0.03, and cleared_wanderer_respawn_chance 0 ("Chance to replenish
//   wanderers in cleared nav areas"): an area the survivor has cleared is not filled again.
// - [Bin] z_mob_population_density's help text counts density per square inch, with one
//   25 x 25 nav grid cell as the unit it quotes ("0.0064 = 4 per 1x1 nav area").
// - [Data] the nav spawn attributes: EMPTY areas hold no wanderers; the start room and the
//   saferooms (PLAYER_START, CHECKPOINT) hold none either.
// - [Ours] z_wandering_density is read as wanderers per 25 x 25 cell (625 square units); an
//   area's fraction is rounded up or down at random. "Cleared" is read as: the area's flow is
//   below the farthest the survivor has reached. Where in an area each wanderer stands is up to
//   the app.
//
// Platform-independent and host-tested.
#pragma once

#include <stdint.h>

#include <vector>

#include "navmesh.h"

namespace wander {

constexpr float kDensity = 0.03f;     // [Bin] z_wandering_density
constexpr float kCellArea = 625.f;    // [Ours] one 25 x 25 nav grid cell

class Population {
public:
    // Fills every valid area of the mesh (a new chapter, or the chapter started over).
    void populate(const navm::NavMesh& nav, float density, uint32_t seed);
    void clear() { count_.clear(); total_ = 0; }
    int total() const { return total_; }       // as placed by populate()
    int left() const;                          // not spawned yet
    int count(int area) const { return area >= 0 && static_cast<size_t>(area) < count_.size() ? count_[static_cast<size_t>(area)] : 0; }
    // Areas still holding wanderers whose nearest point is min_dist..max_dist from `feet`
    // (straight line), whose flow is known and not below `cleared_flow` (< 0: none cleared),
    // nearest first. Returns how many were written to `out`.
    // v0.62.4 the survivor team: `feet` holds `team` survivors; an area counts within max_dist of
    // any of them and no nearer than min_dist to every one of them, nearest (to any) first.
    int candidates(const navm::NavMesh& nav, const float (*feet)[3], int team, float min_dist, float max_dist, float cleared_flow,
                   int* out, int max) const;
    int candidates(const navm::NavMesh& nav, const float feet[3], float min_dist, float max_dist, float cleared_flow, int* out,
                   int max) const {
        const float one[1][3] = {{feet[0], feet[1], feet[2]}};
        return candidates(nav, one, 1, min_dist, max_dist, cleared_flow, out, max);
    }
    // `n` of an area's wanderers were spawned.
    void take(int area, int n);
    // A wanderer that never noticed the survivor was removed far away: it goes back to its area.
    void give_back(int area);

private:
    std::vector<uint8_t> count_;
    int total_ = 0;
};

}  // namespace wander
