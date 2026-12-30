// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v1.0.6: maps/<map>_commentary.txt, the entities the game adds to a map when it starts. [Bin] server.dll 0x1009bc66:
// without the developers' commentary it makes those of the class info_remarkable (what the survivors remark on as they
// come by: 730 of them on 56 maps) and info_item_position, and every entity marked "mapupdate" (clips that later
// updates put into a map). gamefile --map-notes copies the files as they are.
// Platform-independent; host-tested (tests/host/talker_test.cpp).
#pragma once

#include <stddef.h>

#include <functional>
#include <string>

namespace mapnotes {

// Calls `make` for each entity to add: its class and its keys as entity text ("key" "value" lines, the class left out).
// Returns how many there were.
int read(const char* text, size_t size, const std::function<void(const std::string& cls, const std::string& keys)>& make);

// One key's value in such a text, "" when it is not there.
std::string value(const std::string& keys, const char* key);

}  // namespace mapnotes
