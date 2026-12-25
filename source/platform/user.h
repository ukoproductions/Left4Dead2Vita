// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.51.5: the console's user name (the Vita's system "username" parameter), for the loading
// screen's "Starring" line.
#pragma once

#include <string>

namespace plat {

// The signed-in user's name; empty if the system will not say.
std::string user_name();

}  // namespace plat
