// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.65.0: where a survivor bot backs off to from a Tank, a Boomer, a Witch or a crowd, over the
// nav mesh. [SDK] RetreatPathBuilder (NextBotRetreatPath.h): a search outward from the bot's area
// that prefers short, level steps and adds danger near the threat, ending at the area farthest
// from the threat; [Bin] the survivor bots' own version looks no farther than the threat's danger
// range, and never beyond the threat. Platform-independent; host-tested (survivor_brain_test).
#pragma once

#include <functional>

#include "navmesh.h"

namespace sbot {

// The way from `me` (feet) away from `threat`, among the areas whose centre lies within `range` of
// `me`: waypoints in `out`, the last one the middle of the farthest area. Steps up to `max_climb`.
// False when there is nowhere to go (off the mesh, or cornered): the caller backs straight off.
bool retreat_path(const navm::NavMesh& nav, const float me[3], const float threat[3], float range, float step, float max_climb,
                  navm::Path* out);

// [Bin] SurvivorEscapeFlames / SurvivorEscapeSpit: the nearest nav area, by walking no more than
// `range`, for which `safe` holds; a point of it in `to` (its middle). False if none.
bool nearest_area(const navm::NavMesh& nav, const float me[3], float range, float max_climb, const std::function<bool(int area)>& safe,
                  float to[3]);

}  // namespace sbot
