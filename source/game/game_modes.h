// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// v0.56.0: the game modes, from the game's own table ([Data] scripts/gamemodes.txt, in the
// update folder: "GameModes" { "<name>" { "base" ... "maxplayers" ... "convar" { ... } } }).
//
// [Bin] server.dll, facts only (our own code):
// - Each mode question looks up the current mode (mp_gamemode) in the table and compares its
//   "base" case-insensitively: coop (0x102d99f0), realism (0x102d9a60), versus (0x102d9ad0),
//   survival (0x102d9b40), scavenge (0x102d9bb0). "Co-op" is base coop or base realism
//   (0x102d9de0). A mode not in the table answers no to all of them.
// - Single player: "maxplayers" is 1 (0x102d9c20). Player-controlled infected:
//   "playercontrolledzombies" above 0 (0x102d9c70). One chapter only: the mode's
//   "singlechapter", or its base mode's when the mode has none (0x102d9d10).
// - Changing mp_gamemode (0x102d8f??): a name not in the table is refused ("Invalid
//   mp_gamemode value"). The old mode's convars, then its base's, go back to their defaults;
//   then the new mode's base mode's "convar" block is applied (when the base is another mode
//   in the table), then the mode's own block, so the mode's own values win. Keys starting
//   "360_" are left out on PC.
//
// Header-only, platform-independent.
#pragma once

#include <strings.h>

#include <string>
#include <utility>
#include <vector>

#include "kv_text.h"

namespace modes {

struct Mode {
    std::string name, base;
    int maxplayers = 0;
    bool has_difficulty = false;
    int single_chapter = -1;  // -1: the key is absent
    int player_controlled_zombies = 0;
    bool hidden = false;  // v0.57.1 [Data] "hidden" (mutation12 and 15: menu entries of their own)
    std::vector<std::pair<std::string, std::string>> convars;  // in the file's order
};

class Table {
public:
    // Parses the file's text; false if it has no "GameModes" block with any mode.
    bool load(const char* text, size_t size) {
        modes_.clear();
        std::vector<kvt::Node> root;
        kvt::KvLexer lx(text, text + size);
        kvt::parse_block(lx, root, 0);
        for (const kvt::Node& top : root) {
            if (!top.block || strcasecmp(top.key.c_str(), "GameModes") != 0) continue;
            for (const kvt::Node& m : top.kids) {
                if (!m.block) continue;
                Mode md;
                md.name = m.key;
                for (const kvt::Node& k : m.kids) {
                    if (k.block) {
                        if (strcasecmp(k.key.c_str(), "convar") == 0)
                            for (const kvt::Node& c : k.kids)
                                if (!c.block) md.convars.emplace_back(c.key, c.value);
                        continue;
                    }
                    const char* key = k.key.c_str();
                    if (strcasecmp(key, "base") == 0) md.base = k.value;
                    else if (strcasecmp(key, "maxplayers") == 0) md.maxplayers = atoi(k.value.c_str());
                    else if (strcasecmp(key, "hasdifficulty") == 0) md.has_difficulty = atoi(k.value.c_str()) != 0;
                    else if (strcasecmp(key, "singlechapter") == 0) md.single_chapter = atoi(k.value.c_str());
                    else if (strcasecmp(key, "playercontrolledzombies") == 0) md.player_controlled_zombies = atoi(k.value.c_str());
                    else if (strcasecmp(key, "hidden") == 0) md.hidden = atoi(k.value.c_str()) != 0;
                }
                modes_.push_back(std::move(md));
            }
        }
        return !modes_.empty();
    }

    const Mode* find(const char* name) const {
        if (!name) return nullptr;
        for (const Mode& m : modes_)
            if (strcasecmp(m.name.c_str(), name) == 0) return &m;
        return nullptr;
    }
    size_t size() const { return modes_.size(); }
    const std::vector<Mode>& all() const { return modes_; }  // v0.57.1, in the file's order

    // The mode's base compared with `base` (coop, realism, versus, survival, scavenge).
    bool base_is(const char* mode, const char* base) const {
        const Mode* m = find(mode);
        return m && strcasecmp(m->base.c_str(), base) == 0;
    }
    bool is_coop(const char* mode) const { return base_is(mode, "coop") || base_is(mode, "realism"); }
    bool is_realism(const char* mode) const { return base_is(mode, "realism"); }
    bool is_versus(const char* mode) const { return base_is(mode, "versus"); }
    bool is_survival(const char* mode) const { return base_is(mode, "survival"); }
    bool is_scavenge(const char* mode) const { return base_is(mode, "scavenge"); }
    bool single_player(const char* mode) const {
        const Mode* m = find(mode);
        return m && m->maxplayers == 1;
    }
    bool player_controlled_zombies(const char* mode) const {
        const Mode* m = find(mode);
        return m && m->player_controlled_zombies > 0;
    }
    bool single_chapter(const char* mode) const {
        const Mode* m = find(mode);
        const Mode* b = m ? find(m->base.c_str()) : nullptr;
        if (!m || !b) return false;  // [Bin] both must be in the table
        if (m->single_chapter >= 0) return m->single_chapter != 0;
        return b->single_chapter > 0;
    }

    // The convars a mode sets, in the order the game applies them: its base mode's block (when
    // the base is another mode in the table), then its own. "360_" keys are left out.
    std::vector<std::pair<std::string, std::string>> convars(const char* mode) const {
        std::vector<std::pair<std::string, std::string>> out;
        const Mode* m = find(mode);
        if (!m) return out;
        auto add = [&](const Mode& from) {
            for (const auto& kv : from.convars)
                if (strncasecmp(kv.first.c_str(), "360_", 4) != 0) out.push_back(kv);
        };
        if (!m->base.empty() && strcasecmp(m->base.c_str(), m->name.c_str()) != 0)
            if (const Mode* b = find(m->base.c_str())) add(*b);
        add(*m);
        return out;
    }

private:
    std::vector<Mode> modes_;
};

}  // namespace modes
