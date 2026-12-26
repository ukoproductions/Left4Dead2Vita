// Copyright (C) 2026 UKO_Productions
// SPDX-License-Identifier: GPL-3.0-or-later

// The game's event notices (top left) and the teammates' names over their heads.
//
// Sources:
// - [Data] scripts/hudlayout.res HudDeathNotice: "MaxDeathNotices" 6, "TextFont" "Default";
//   resource/clientscheme.res: "Default" and "PlayerDisplayName" are both Trade Gothic Bold 14
//   on the 360 (our converted "uidefault"); resource/left4dead2_english.txt the texts
//   (L4D_OnAwardProtector "%s1 protected %s2", L4D_OnAwardMedic, L4D_OnAwardSharing,
//   L4D_DEFIBRILLATOR_USED, L4D_KILLED_<special>, ...), read at run time, never copied here.
// - [Obs] the PC game, from screenshots: the notices stack down from about 38% of the screen
//   height, near the left edge, in white; a kill of a special infected is red on a dark red
//   box. Teammates' names float over their heads in light blue while they are in view.
// - [Ours] a notice stays 6 s and fades over its last second; colours read off screenshots.
#pragma once

#include <stdint.h>
#include <strings.h>

#include <string>
#include <vector>

#include "../render/hud_draw.h"
#include "../render/mat4.h"

namespace menu {
class Strings;
}

namespace demo {

class GameFeed {
public:
    // The "uidefault" font from <data_dir>/fonts; `strings` holds left4dead2_english.txt.
    bool load(const char* data_dir, const menu::Strings* strings);
    bool ok() const { return font_.ok(); }

    // A notice from a "%s1 ... %s2" string token (e.g. "#L4D_OnAwardProtector"). `kill`: the red
    // style of a special infected's death. Nothing is added when the token is missing (the
    // strings were not converted).
    void notice(const char* token, const char* s1, const char* s2 = nullptr, bool kill = false);
    void update(float dt);
    void clear() { lines_.clear(); }
    void draw(int screen_w, int screen_h) const;

    // A name over a head (`head`: world position of the top of the head); drawn only when it
    // projects in front of the camera onto the screen. Call between hud_begin and hud_end.
    void draw_name(const rmath::Mat4& vp, const float head[3], const char* name, int screen_w, int screen_h) const;
    // v0.50: a held action's progress ([Data] "L4D_progress_*" strings: the title, then a
    // line like "Your target: %s1"), `frac` 0..1, under the crosshair.
    void draw_progress(const char* title_token, const char* line_token, const char* s1, float frac, int screen_w, int screen_h) const;
    // v0.50: a hint line in the middle of the screen (a use prompt); empty draws nothing.
    void draw_hint(const char* text, int screen_w, int screen_h) const;
    // The string for a token with %s1/%s2 filled ("" if it is not in the strings).
    std::string text_for(const char* token, const char* s1 = nullptr, const char* s2 = nullptr) const;
    // v1.0.1 The same with its %s1 and %s2 still in it.
    std::string pattern(const char* token) const;

    size_t count() const { return lines_.size(); }
    const std::string& text(size_t i) const { return lines_[i].text; }

private:
    struct Line {
        std::string text;
        bool kill = false;
        float age = 0;
    };
    render::HudFont font_;
    const menu::Strings* strings_ = nullptr;
    std::vector<Line> lines_;
};

// v0.62.8 together, a player's survivor goes by the player's name ([Obs] the game's HUD, name
// tags and notices), set per survivor; "" = the character's own name again.
struct PlayerName {
    std::string character, name;
};
inline PlayerName (&player_names())[4] {
    static PlayerName names[4];
    return names;
}
inline void set_player_name(int i, const char* character, const char* name) {
    PlayerName& p = player_names()[i];
    if (p.name != name) p.name = name;
    if (p.character != character) p.character = character;
}

// v0.62.8 whether a player (with a name) drives that survivor.
inline bool survivor_has_player(const char* character) {
    for (int i = 0; character && i < 4; ++i)
        if (!player_names()[i].name.empty() && player_names()[i].character == character) return true;
    return false;
}

// The name the game shows for a survivor character ("Gambler" -> "Nick"; [Data] the
// l4d360ui strings the team panel uses), or the character itself if unknown.
inline const char* survivor_shown_name(const char* character) {
    static const char* const kShown[][2] = {{"Gambler", "Nick"}, {"Producer", "Rochelle"}, {"Coach", "Coach"}, {"Mechanic", "Ellis"},
                                            {"NamVet", "Bill"},  {"TeenGirl", "Zoey"},      {"TeenAngst", "Zoey"}, {"Biker", "Francis"},
                                            {"Manager", "Louis"}};
    if (!character) return "";
    for (const PlayerName& p : player_names())
        if (!p.name.empty() && strcasecmp(p.character.c_str(), character) == 0) return p.name.c_str();
    for (const auto& n : kShown)
        if (strcasecmp(n[0], character) == 0) return n[1];
    return character;
}

// "%s1 healed %s2" with its arguments put in (exposed for the host test).
inline std::string format_notice(const char* pattern, const char* s1, const char* s2) {
    std::string out;
    for (const char* p = pattern; *p; ++p) {
        if (p[0] == '%' && p[1] == 's' && (p[2] == '1' || p[2] == '2')) {
            const char* a = p[2] == '1' ? s1 : s2;
            if (a) out += a;
            p += 2;
        } else {
            out += *p;
        }
    }
    return out;
}

}  // namespace demo
