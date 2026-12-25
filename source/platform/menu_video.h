// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.59.2: the main menu's background video, played by the Vita's hardware decoder
// (sceAvPlayer). [vitaGL source] samples/video_playback: each decoded frame is shown as a GL
// texture without a copy. v0.63.4: the decoder's memory is its own contiguous blocks, free
// only until the first map (vitaGL then takes all of it), so later visits to the menu show
// its still picture.
//
// [Bin] engine.dll: the menu plays media/l4d2_background%02d.bik, its number chosen once per
// session (the -background launch option, else the session's start time in seconds % 5 + 1).
// The converter (hudconv) writes them as media/l4d2_background0N.mp4.
#pragma once

namespace plat {

// [Bin] 1..5: the background this session plays (fixed at first call).
int menu_background_number();

// Starts playing `path` (looped). False if the file is missing or the player did not start.
bool menu_video_open(const char* path);
// Each frame while open: the newest frame's GL texture, or 0 until the first is decoded.
unsigned menu_video_frame();
bool menu_video_is_open();
// Stops and frees the player and its frames (when the menu gives way to a game).
void menu_video_close();
// v0.63.4 close, and unload the player module (before the first map: vitaGL then takes the
// contiguous memory the decoder had).
void menu_video_shutdown();

}  // namespace plat
