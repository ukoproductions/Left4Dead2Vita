// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6 What one chapter hands to the next.
//
// [Bin] server.dll, CChangeLevel. The two maps share a landmark (info_landmark; the level change names it), and whatever
// goes along stands to it in the new map as it stood in the old one (0x10253bc0). Only c13m3's and c13m4's saferooms face
// opposite ways: about the landmark "coldstream3_coldstream4" everything is turned half round (0x10253710, 0x1025454a).
//
// - The things that lie there (0x10255a80): every weapon somebody put down, with its rounds; every weapon spawn, with
//   how many it has left, the piles of ammunition and what is in a health cabinet among them; and the loose props that
//   are a gas can, an oxygen tank, a propane tank or the gnome (0x1027bb00), one that a survivor had in the hands too (it
//   leaves the hands first, 0x103c1d30). The game takes all that a place at the landmark might see; [Ours] what lies in and
//   up to 150 units around the saferoom, the same box that is emptied for it in the new map.
// - If anything came along, the new map's own weapon spawns in and up to 150 units around its first saferoom are taken
//   away (0x10254b35): the first aid kits of a chapter's end are the next one's, not a second set. If nothing did, they stay.
// - The survivors (saved 0x102b6d30, given back 0x102b8f80): the health, the temporary health, how often they were
//   down, and all they carry but what was in their hands. Who was down is helped up at once (0x102b9ca1). Who was dead
//   starts with z_survivor_respawn_health, 50, and one pistol (0x10258870).
// - They stand where they stood and look where they looked (0x102b933d); if something is in the way there, somewhere
//   within 150 units, else within 1000 (0x102b8820). Who was dead: anywhere in the saferoom (0x102589d0).
// - All of it again whenever the chapter is started over (0x102706fe), but then everybody stands anywhere in the saferoom.
//
// The first saferoom is the one whose middle is nearest to the landmark (0x10257b40).
#pragma once

#include <string.h>
#include <strings.h>

#include <functional>
#include <vector>

#include "navmesh.h"

namespace handover {

constexpr float kAround = 150.f;
constexpr float kRespawnHealth = 50.f;  // z_survivor_respawn_health

struct Join {
    float was[3] = {0, 0, 0}, is[3] = {0, 0, 0};  // the landmark in the last map, and in this one
    bool turned = false;
    // A place of the last map becomes this one's.
    void carry(float p[3]) const {
        for (int k = 0; k < 3; ++k) p[k] += is[k] - was[k];
        for (int k = 0; k < 2 && turned; ++k) p[k] = 2.f * is[k] - p[k];
    }
    float carry_yaw(float yaw) const { return turned ? yaw + 180.f : yaw; }
};
inline bool turns(const char* landmark) { return landmark && !strcasecmp(landmark, "coldstream3_coldstream4"); }

struct Box {
    float lo[3], hi[3];
    bool holds(const float p[3]) const {
        for (int k = 0; k < 3; ++k)
            if (p[k] < lo[k] || p[k] > hi[k]) return false;
        return true;
    }
};

using Rooms = std::vector<navm::NavMesh::Saferoom>;
// Which saferoom is the one at the landmark; -1: the map has none.
int room_at(const Rooms& rooms, const float landmark[3]);
Box around(const navm::NavMesh::Saferoom& room, float margin);

// Of the props that lie loose, these go along.
inline bool prop_goes_along(const char* weapon_class) {
    return !strcmp(weapon_class, "weapon_gascan") || !strcmp(weapon_class, "weapon_oxygentank") || !strcmp(weapon_class, "weapon_propanetank") ||
           !strcmp(weapon_class, "weapon_gnome");
}

// Is a survivor's hull (the low one: `ducked`) free at `feet`?
using Free = std::function<bool(const float feet[3], bool ducked)>;
// A place for who stood at `want`: there, or near by. `floor`: is there something to stand on within 128 units below?
// False: nothing was found, and `out` is where they wanted to be, as in the game.
bool near_spot(const navm::NavMesh& nav, const float want[3], bool ducked, const Free& free, const Free& floor, uint32_t* rng, float out[3]);
// A place anywhere in a saferoom: its areas by their size, but none that one of its doors (three floats each, their
// middles) stands in.
bool room_spot(const navm::NavMesh& nav, const navm::NavMesh::Saferoom& room, const std::vector<float>& doors, const Free& free, uint32_t* rng, float out[3]);

}  // namespace handover
