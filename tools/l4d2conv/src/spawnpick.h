// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// Where the player starts in a converted map.
//
// [Obs] L4D2's .nav areas carry the game's spawn attributes (the 4 extra L4D2 bytes per area,
// nav::Area::l4d2_flags): PLAYER_START (0x80) marks where a campaign's first map starts (its
// intro info_survivor_positions stand there); CHECKPOINT (0x800) marks the safe rooms. A later
// map has no start marks: the survivors arrive in the safe room at the landmark the previous
// map's info_changelevel names. [Data] missions/*.txt list each campaign's maps in order, so the
// previous map is known; its info_changelevel's "landmark" is the arrival landmark here. (The
// maps' own leftover info_changelevels and their "map" keys are not reliable: c2m4 names
// c2m3_coaster for its arrival.)
#pragma once

#include <string>

#include <vector>

#include "gamefs.h"
#include "nav.h"
#include "vmf.h"

namespace spawnpick {

constexpr uint32_t kPlayerStart = 0x80;
constexpr uint32_t kCheckpoint = 0x800;

struct Pick {
    bool ok = false;
    vmf::Vec3 feet;      // standing point (floor)
    double yaw = 0;      // degrees, Source yaw
    std::string source;  // how it was chosen
};

// The map before `map_name` in its campaign ([Data] missions/*.txt, coop), or "".
std::string previous_map(const gamefs::GameFS& fs, const std::string& map_name);
// The "landmark" names of a map's level changes that lead on (info_changelevel, or
// trigger_changelevel: c3m2, c3m3, c4m2, c4m4 and c10m2 end with one). v0.66.0 the ones the game
// removes at the start (docs/SPEC_maps.md) are left out: c3m3 opened in its END saferoom because the
// leftover one names the landmark of its start.
std::vector<std::string> changelevel_landmarks(const vmf::Map& map, const std::string& map_name);

// arrival: landmark names the previous map's info_changelevel uses (empty for a first map, or
// when unknown: then a landmark this map's own info_changelevel does not name). nav may be null
// (then only the entities are used).
Pick pick_start(const vmf::Map& map, const std::string& map_name, const std::vector<std::string>& arrival, const nav::Mesh* nav);

}  // namespace spawnpick
