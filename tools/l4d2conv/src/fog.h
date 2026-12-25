// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Distance fog for a converted region (task 13a).
//
// L4D2 maps set fog with env_fog_controller entities. The one flagged "Master" (spawnflags 1)
// is the default; fog_volume brush entities switch to the controller named by their FogName
// while the player is inside them (StartDisabled 1: off until triggered). A region gets one
// fog: the smallest enabled fog_volume containing the region's centre, else the master
// controller, else the first controller. The game changes fog as the player moves between
// volumes; the viewer does not.
#pragma once

#include <optional>
#include <string>

#include "vmap_format.h"
#include "vmf.h"
#include "vmf_stats.h"

namespace fog {

struct Choice {
    vmapfmt::Fog fog{};
    std::string controller;  // targetname of the env_fog_controller used
    std::string reason;      // "fog_volume", "master" or "first controller"
};

// nullopt: the map has no env_fog_controller.
std::optional<Choice> pick(const vmf::Map& map, const std::optional<vmf::Bounds>& region);

}  // namespace fog
