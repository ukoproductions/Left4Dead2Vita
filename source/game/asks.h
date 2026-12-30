// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.63.0, v1.0.6: what a joined player's survivor asks the host to say. Only the Vita it happened on knows of these;
// the rules, and the line, are the host's. One text on the wire: the concept, and since 1.0.6 with some of them the one
// fact that goes along and how the look was made ("PlayerSpotWeapon:FirstAidKit:auto"). Anything else is no ask.
// A host from before 1.0.6 knows the first six and lets the others go by.
// Platform-independent; host-tested (tests/host/talker_test.cpp).
#pragma once

#include <string.h>

#include <string>

#include "talker.h"

namespace asks {

struct Kind {
    const char* concept;
    const char* fact;  // the fact that may go along, or none
    bool look;         // "smartlooktype"
};
constexpr Kind kKinds[] = {{"PlayerReloading", nullptr, false},          {"PlayerPourStarted", nullptr, false}, {"PlayerPourFinished", nullptr, false},
                           {"PlayerPourCancelled", nullptr, false},      {"EatPills", nullptr, false},          {"UseAdrenaline", nullptr, false},
                           {"PlayerLook", nullptr, true},                {"PlayerLookHere", nullptr, true},     {"PlayerIncoming", nullptr, true},
                           {"PlayerSpotWeapon", "weaponname", true},     {"PlayerWarnSpecial", "SpecialType", true},
                           {"PlayerBackUp", nullptr, false},             {"PlayerEmphaticGo", nullptr, false},  {"ChainsawUsed", nullptr, false},
                           {"PlayerDeployingUpgradeAmmo", nullptr, false}, {"PlayerUsingColaBottles", nullptr, false}};

// "" when it is not one of them.
inline std::string write(const std::string& concept, const talker::Facts& facts) {
    for (const Kind& k : kKinds) {
        if (concept != k.concept) continue;
        std::string value, look;
        for (const talker::Fact& f : facts) {
            if (k.fact && f.key == k.fact) value = f.value;
            if (k.look && f.key == "smartlooktype") look = f.value;
        }
        std::string s = concept;
        if (!value.empty() || !look.empty()) s += ":" + value;
        if (!look.empty()) s += ":" + look;
        return s;
    }
    return std::string();
}

inline bool read(const char* text, std::string* concept, talker::Facts* facts) {
    const char* colon = strchr(text, ':');
    const size_t n = colon ? static_cast<size_t>(colon - text) : strlen(text);
    for (const Kind& k : kKinds) {
        if (strlen(k.concept) != n || memcmp(k.concept, text, n) != 0) continue;
        facts->clear();
        *concept = k.concept;
        if (!colon) return true;
        const char* second = strchr(colon + 1, ':');
        const std::string value = second ? std::string(colon + 1, second) : std::string(colon + 1);
        if (!value.empty()) {  // a name of the rules' own kind, nothing more
            if (!k.fact || value.size() > 31) return false;
            for (const char c : value)
                if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) return false;
            facts->push_back({k.fact, value});
        }
        if (!second) return true;
        if (!k.look || (strcmp(second + 1, "auto") != 0 && strcmp(second + 1, "manual") != 0)) return false;
        facts->push_back({"smartlooktype", second + 1});
        return true;
    }
    return false;
}

}  // namespace asks
