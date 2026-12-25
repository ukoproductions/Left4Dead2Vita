// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// [Ours] A message in the system's own window, for what the player has to put right before the game can start.
#pragma once

namespace plat {

// Shows `text` (up to 511 characters) with an OK button and waits until it is closed. It needs vitaGL running, but
// no shader and no file of the game. False when the system would not show it.
bool message_box(const char* text);

}  // namespace plat
