// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.52: the ICE block cipher (Matthew Kwan, 1997; a published, public-domain algorithm),
// "thin" variant (level 0: 8 rounds), as the game uses it for its .nuc scripts.
//
// [Bin] the game reads scripts/vscripts/*.nuc by decrypting them with ICE and a fixed
// 8-byte key; whole 8-byte blocks are decrypted and a tail shorter than a block is kept as
// it is. The output is the script's plain Squirrel text (.nut). Used by l4d2vita-convert to
// put the user's own scripts on the memory card, for the Vita's script VM (game/vscript.h).
#pragma once

#include <cstdint>
#include <vector>

namespace ice {

// Decrypts `data` in place with the thin (8-round) ICE and the 8-byte `key`.
void decrypt_thin(std::vector<uint8_t>& data, const uint8_t key[8]);

// The key the game's .nuc scripts are encrypted with.
extern const uint8_t kNucKey[8];

}  // namespace ice
