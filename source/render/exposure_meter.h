// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.66.4: what the picture on the screen shows, as counts of its points by brightness, for the exposure
// (game/auto_exposure.h). The game counts with occlusion queries, one step of brightness a frame [SDK]
// viewpostprocess.cpp; here a few hundred points of every finished frame are read as it goes to the display,
// on the display queue's own thread, and all of them have been read after kTurns frames.
#pragma once

#include <stdint.h>

namespace render {
namespace meter {

constexpr int kCoverW = 60, kCoverH = 34;  // squares of 16 pixels

// Once, after vitaGL is up and before the first frame is shown.
void install();
// A map begins: what was seen before does not count.
void start();
// Every frame, before it is shown: the squares the HUD drew over (a bit each, from the left). They are not part
// of the scene, and are left out.
void covered(const uint64_t rows[kCoverH]);
// How many points lie in each step of brightness (autoexp::kSteps of them). False: none was seen lately.
bool seen(uint32_t* bins);
// The time a frame's points take, in microseconds (the mean since the last call), for the log.
float cost();

}  // namespace meter
}  // namespace render
