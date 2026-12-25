// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.56.0: the game's console variables that the current game mode sets ([Data]
// scripts/gamemodes.txt "convar" blocks) and the scripts read and set (Convars.GetFloat /
// GetStr / SetValue). A value is stored only once something sets it; a reader passes the
// convar's default, which is the [Bin] default in server.dll unless the reader says otherwise.
// Names are matched case-insensitively ([SDK] the cvar system's lookup).
//
// Header-only and platform-independent: one store for the whole program.
#pragma once

#include <cstdlib>
#include <string>
#include <unordered_map>

namespace cvar {

inline std::unordered_map<std::string, std::string>& store() {
    static std::unordered_map<std::string, std::string> s;
    return s;
}

inline std::string lower(const char* name) {
    std::string k = name ? name : "";
    for (char& c : k)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return k;
}

// Every value back to its default (a new game mode starts from the defaults).
inline void reset() { store().clear(); }

inline void set(const char* name, const char* value) {
    if (!name || !*name) return;
    store()[lower(name)] = value ? value : "";
}

// The value if something set it, else nullptr.
inline const char* get(const char* name) {
    const auto it = store().find(lower(name));
    return it == store().end() ? nullptr : it->second.c_str();
}

// [SDK] ConVar::GetFloat: the string read as a number (atof).
inline float get_float(const char* name, float def) {
    const char* v = get(name);
    return v ? static_cast<float>(std::atof(v)) : def;
}

// [SDK] ConVar::GetBool: GetInt() != 0 (the number truncated).
inline bool get_bool(const char* name, bool def) {
    const char* v = get(name);
    return v ? static_cast<int>(std::atof(v)) != 0 : def;
}

}  // namespace cvar
