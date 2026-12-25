// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.0 [Bin] the uncommon infected: what the game's own maps' commons are apart from the others. Told by the
// body's type (server.dll 0x10402520, Infected::Spawn), which is one per model.
//
// Platform-independent (host tests and the Vita).
#pragma once

#include <stdint.h>
#include <string.h>

namespace uncommon {

enum Trait : uint8_t {
    kFireproof = 2,   // the hazmat suits: 0x103fe070 no flame takes on them
    kMudman = 4,
    kDeaf = 8,        // the road crew's ear protectors
    kFallen = 16,     // the fallen survivor
    kArmoured = 32,   // the riot police
};

// The traits of a common by its model's name ("common_male_ceda").
inline uint8_t traits_of(const char* model) {
    if (!model) return 0;
    if (strstr(model, "ceda")) return kFireproof;
    if (strstr(model, "mud")) return kMudman;
    if (strstr(model, "roadcrew")) return kDeaf;
    if (strstr(model, "fallen")) return kFallen;
    if (strstr(model, "riot")) return kArmoured;
    return 0;
}

}  // namespace uncommon
