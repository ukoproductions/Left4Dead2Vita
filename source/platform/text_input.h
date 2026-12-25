// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.59.0: the Vita's on-screen keyboard dialog, for typing an address (Join by address).
// [Ours]
//
// While it is open the frame must be swapped with vglSwapBuffers(GL_TRUE) (vitaGL then draws the
// system dialog over the game); text_input_active() says when.
#pragma once

#include <string>

namespace plat {

enum class TextInputType { Url, Text };

// Opens the dialog with a title and starting text (UTF-8). False if it could not open.
bool text_input_open(const char* title, const char* initial, int max_len, TextInputType type);
bool text_input_active();
// Each frame while active: 0 still open, 1 done (`out` holds the text, UTF-8), -1 cancelled.
int text_input_poll(std::string* out);

}  // namespace plat
